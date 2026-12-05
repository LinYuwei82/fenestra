// Fenestra CLI：工程脚手架、资源嵌入、构建与开发态启动。
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#if !defined(_WIN32)
#include <sys/wait.h>
#endif

#include "cli_common.h"
#include "cmdgen/generator.h"
#include "dev_server.h"
#include "embed.h"
#include "icon.h"
#include "package_resources.h"
#include "release.h"
#include "templates.h"
#include "templates_project.h"

namespace {

int g_failures = 0;

}  // namespace

namespace fns::cli {

void fail(const std::string& message) {
    std::cerr << "fns: " << message << "\n";
    ++g_failures;
}

}  // namespace fns::cli

namespace {

namespace fs = std::filesystem;

using fns::cli::fail;

// 从目标目录推导合法项目名：`fns init .` 等相对路径不能退化成 "."。
// 非法字符统一替换为下划线，保证 CMake 工程/目标名与可执行文件名可用。
std::string project_name_from_dir(const fs::path& dir) {
    std::error_code ec;
    // weakly_canonical 把 "." / ".." 解析成真实目录，避免 filename() 退化成 "."。
    fs::path resolved = fs::weakly_canonical(dir, ec);
    if (ec) {
        resolved = fs::absolute(dir, ec);
    }
    std::string raw = (ec ? dir : resolved).filename().string();
    if (raw.empty() || raw == "." || raw == "..") {
        raw = "my_fenestra";
    }
    std::string name;
    name.reserve(raw.size());
    for (const char c : raw) {
        const auto byte = static_cast<unsigned char>(c);
        if (std::isalnum(byte) != 0 || c == '_' || c == '-') {
            name.push_back(c);
        } else {
            name.push_back('_');
        }
    }
    if (name.empty()) {
        name = "my_fenestra";
    }
    if (std::isdigit(static_cast<unsigned char>(name.front())) != 0) {
        name.insert(0, "app_");
    }
    return name;
}

int command_init(const fs::path& dir, const std::string& template_name) {
    if (!fns::cli::is_known_template(template_name)) {
        fail("未知模板: " + template_name + "（可选: " + std::string(fns::cli::template_names()) +
             "）");
        return 1;
    }

    std::error_code ec;
    const std::string name = project_name_from_dir(dir);
    fs::create_directories(dir / "src", ec);
    fs::create_directories(dir / "frontend", ec);
    fns::cli::remove_template_frontend_files(dir / "frontend");

    std::string error;
    if (!fns::cli::scaffold_project(name, dir, error) ||
        !fns::cli::write_frontend_template(template_name, dir / "frontend", name, error) ||
        !fns::cli::scaffold_commands(dir, error)) {
        fail(error);
        return 1;
    }

    std::cout << "fns: created " << name << " (" << template_name << ") in " << dir.string()
              << "\n";
    if (template_name != "plain") {
        std::cout << "fns: next: cd " << dir.string() << " && npm install && npm run build\n"
                  << "fns:       fns build --dir " << dir.string() << "\n";
    } else {
        std::cout << "fns: next: fns build --dir " << dir.string() << "\n";
    }
    return 0;
}

int run_shell(const std::string& command) {
    std::cout << "fns: " << command << "\n";
    return std::system(command.c_str());
}

// 构建命令：实时透传合并后的 stdout/stderr，失败时再补打末尾输出，
// 避免上层只看到 "build failed" 而丢失编译器错误上下文。
int run_build_command(const std::string& command) {
    std::cout << "fns: " << command << "\n";
    std::cout.flush();

    const std::string redirected = command + " 2>&1";
#if defined(_WIN32)
    std::FILE* pipe = _popen(redirected.c_str(), "rb");
#else
    std::FILE* pipe = ::popen(redirected.c_str(), "r");
#endif
    if (pipe == nullptr) {
        return std::system(command.c_str());
    }

    std::vector<std::string> tail;
    char buffer[4096];
    while (std::fgets(buffer, sizeof(buffer), pipe) != nullptr) {
        std::fputs(buffer, stdout);
        tail.emplace_back(buffer);
        if (tail.size() > 40) {
            tail.erase(tail.begin());
        }
    }

#if defined(_WIN32)
    const int status = _pclose(pipe);
    const int code = status;
#else
    const int status = ::pclose(pipe);
    const int code = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
#endif

    if (code != 0 && !tail.empty()) {
        std::cout << "\nfns: command failed (exit " << code << "); last output:\n";
        for (const std::string& line : tail) {
            std::cout << line;
            if (line.empty() || line.back() != '\n') {
                std::cout << '\n';
            }
        }
    }
    return code;
}

fs::path executable_path(const fs::path& project, const std::string& name) {
#if defined(_WIN32)
    return project / "build" / "Release" / (name + ".exe");
#else
    return project / "build" / name;
#endif
}

void set_env_var(const char* name, const std::string& value) {
#if defined(_WIN32)
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

fs::path project_binary(const fs::path& project) {
    return executable_path(project, project_name_from_dir(project));
}

// 选择要嵌入/加载的前端目录：优先 Vite 构建产物 dist。
fs::path frontend_assets(const fs::path& project) {
    const fs::path source_root = fs::absolute(project / "frontend");
    std::error_code ec;
    const fs::path dist = source_root / "dist";
    const fs::path frontend = fs::is_directory(dist, ec) ? dist : source_root;
    if (frontend != source_root) {
        std::cout << "fns: using built frontend assets from " << frontend.string() << "\n";
    }
    return frontend;
}

int build_project(const fs::path& project) {
    const fs::path frontend = frontend_assets(project);
    if (fns::cli::command_embed(frontend, project / "generated" / "assets.gen.cpp") != 0) {
        return 1;
    }

    const std::string quote = "\"";
#if defined(_WIN32)
    const std::string configure = "cmake -S " + quote + project.string() + quote + " -B " + quote +
                                  (project / "build").string() + quote +
                                  " -G \"Visual Studio 17 2022\" -A x64";
#else
    const std::string configure = "cmake -S " + quote + project.string() + quote + " -B " + quote +
                                  (project / "build").string() + quote +
                                  " -DCMAKE_BUILD_TYPE=Release";
#endif
    if (run_build_command(configure) != 0) {
        fail("configure failed");
        return 1;
    }
    const std::string build = "cmake --build " + quote + (project / "build").string() + quote +
                              " --config Release --parallel";
    if (run_build_command(build) != 0) {
        fail("build failed");
        return 1;
    }
    // [package] resources 落盘（#9 WP3）：产物目录＝运行期 $APPDIR 锚点。
    {
        std::string toml_error;
        const auto resources = fns::cli::parse_package_resources(project / "Fenestra.toml",
                                                                 toml_error);
        if (!toml_error.empty()) {
            fail("Fenestra.toml " + toml_error);
            return 1;
        }
        if (!resources.empty() &&
            fns::cli::copy_package_resources(project, project_binary(project).parent_path(),
                                             resources) != 0) {
            return 1;
        }
    }
    std::cout << "fns: built " << project_binary(project).string() << "\n";
    return 0;
}

int launch_binary(const fs::path& project) {
    return run_shell("\"" + project_binary(project).string() + "\"");
}

int command_build(const fs::path& project, bool include_dev_assets) {
    if (build_project(project) != 0) {
        return 1;
    }
    if (!include_dev_assets) {
        return 0;
    }
    const fs::path frontend = frontend_assets(project);
    set_env_var("FNS_DEV_ASSETS", frontend.string());
    set_env_var("FNS_DEV_RELOAD", "1");
    std::cout << "fns: dev assets = " << frontend.string() << " (hot reload on)\n";
    return launch_binary(project);
}

struct DevOptions {
    unsigned port = 5173;
    std::string host = "127.0.0.1";
    bool strict_csp = false;
    bool no_vite = false;
};

int command_dev(const fs::path& project, const DevOptions& options) {
    // 绑定地址在此硬性校验：除回环外的任何主机（尤其 0.0.0.0）直接拒绝。
    if (!fns::cli::is_loopback_dev_host(options.host)) {
        fail("拒绝绑定 " + options.host + "：开发服务器只允许 127.0.0.1 / localhost");
        return 1;
    }
    if (options.strict_csp) {
        set_env_var("FNS_STRICT_CSP", "1");
    }

    std::optional<fns::cli::DevServer> server;
    if (!options.no_vite) {
        auto started =
            fns::cli::DevServer::start({project / "frontend", options.port, options.host});
        if (started) {
            server = std::move(*started);
            set_env_var("FNS_DEV_SERVER_URL", server->url());
            std::cout << "fns: vite dev server = " << server->url() << " (HMR on)\n";
        } else {
            std::cerr << "fns: " << started.error() << "；回退到开发目录资源\n";
        }
    }

    if (build_project(project) != 0) {
        return 1;
    }

    if (!server) {
        const fs::path frontend = frontend_assets(project);
        set_env_var("FNS_DEV_ASSETS", frontend.string());
        set_env_var("FNS_DEV_RELOAD", "1");
        std::cout << "fns: dev assets = " << frontend.string() << " (hot reload on)\n";
    }

    const int code = launch_binary(project);
    if (server) {
        server->stop();
    }
    return code;
}

int command_gen(int argc, char** argv) {
    if (argc < 4 || std::string_view(argv[2]) != "bindings") {
        fail("用法: fns gen bindings <input.h> [outdir] [--ts-out <dir>] [--check]");
        return 1;
    }

    bool check = false;
    bool outdir_set = false;
    const fs::path input = argv[3];
    fs::path outdir = "generated";
    fs::path ts_outdir;
    for (int i = 4; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--check") {
            check = true;
            continue;
        }
        if (arg == "--no-compress") {
            continue;
        }
        if (arg == "--ts-out") {
            if (i + 1 >= argc) {
                fail("--ts-out 缺少目录参数");
                return 1;
            }
            ts_outdir = fs::path(argv[++i]);
            continue;
        }
        if (outdir_set) {
            fail("多余参数: " + std::string(arg));
            return 1;
        }
        outdir = fs::path(arg);
        outdir_set = true;
    }
    return fns::cmdgen::generate(input, outdir, check, ts_outdir);
}

void print_usage() {
    std::cout
        << "usage: fns <command> [options]\n"
           "  fns init <dir> [--template NAME]     创建工程脚手架\n"
           "      模板: plain | vue | react | vanilla-ts | vue-ts | react-ts | svelte | solid\n"
           "  fns embed <frontend> <out.cpp>       嵌入为 C++ 资源表（默认 zstd + 清单）\n"
           "  --compress=zstd|none                 资源压缩策略（默认 zstd；none 仅本地调试）\n"
           "  --no-compress                        等价于 --compress=none（显式，仅本地调试）\n"
           "  fns gen bindings <input.h> [outdir] [--ts-out <dir>] [--check]\n"
           "                                       生成命令注册表与前端绑定（--ts-out 指定 TS "
           "输出目录）\n"
           "  fns icon <source.png> [outdir]       生成 icon.ico / icon.icns 与 PNG 集\n"
           "  fns build --dir <project>            嵌入资源并构建\n"
           "  fns dev --dir <project>              启动内置 Vite（127.0.0.1）并运行应用\n"
           "  dev 选项: --port <n> --host <loopback> --strict-csp --no-vite\n"
           "  fns release --dir <project> --dry-run\n"
           "                                       发布计划表＋只读探测（零写；执行链 WP-D 接线）\n"
           "  fns release status --dir <project>   线上 tag/Release/资产/清单验签实况复查\n";
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        print_usage();
        return 2;
    }

    const std::string command = argv[1];
    // 压缩策略只对会嵌入资源的命令生效（embed/build/dev）。默认 zstd；
    // --no-compress 保留为显式别名，但默认路径不会因为“忘了传”而退化成不压缩。
    const bool embeds_assets = command == "embed" || command == "build" || command == "dev";
    if (embeds_assets) {
        bool compress = true;
        for (int i = 2; i < argc; ++i) {
            const std::string_view arg = argv[i];
            if (arg == "--no-compress") {
                compress = false;
            } else if (arg.rfind("--compress=", 0) == 0) {
                const std::string_view value = arg.substr(std::string_view("--compress=").size());
                if (value == "zstd") {
                    compress = true;
                } else if (value == "none") {
                    compress = false;
                } else {
                    fail("--compress 只接受 zstd 或 none：" + std::string(arg));
                    return 2;
                }
            }
        }
        if (compress && !fns::cli::zstd_available()) {
            fail(
                "默认压缩 zstd 但本构建未链接 zstd。修复：安装 zstd 后重新构建 fns；"
                "或显式传 --compress=none / --no-compress（仅本地调试，发布与 CI 禁用）。");
            return 1;
        }
        fns::cli::set_compress_assets(compress);
    }
    if (command == "init" && argc >= 3) {
        std::string template_name = "plain";
        bool template_selected = false;
        for (int i = 3; i + 1 < argc; ++i) {
            if (std::string_view(argv[i]) == "--template") {
                template_name = argv[++i];
                template_selected = true;
            }
        }
        if (!template_selected) {
            // 未显式选择时仍保持 plain 默认，但必须提示，避免用户误以为用了目录里的模板。
            std::cout << "fns: 未指定 --template，使用 plain 模板；可选模板: "
                      << fns::cli::template_names() << "\n";
        }
        return command_init(argv[2], template_name);
    }
    if (command == "embed" && argc >= 4) {
        return fns::cli::command_embed(argv[2], argv[3]);
    }
    if (command == "gen" && argc >= 3) {
        return command_gen(argc, argv);
    }
    if (command == "icon" && argc >= 3) {
        // 一张源图产出 icon.ico、icon.icns 与 png/ 多尺寸副本。
        const fs::path outdir = argc >= 4 ? fs::path(argv[3]) : fs::path("build/icons");
        return fns::cli::generate_icons(argv[2], outdir);
    }
    if (command == "build" || command == "dev") {
        fs::path project = ".";
        DevOptions dev;
        for (int i = 2; i < argc; ++i) {
            const std::string_view arg = argv[i];
            if (arg == "--dir" && i + 1 < argc) {
                project = argv[++i];
            } else if (command == "dev" && arg == "--host" && i + 1 < argc) {
                dev.host = argv[++i];
            } else if (command == "dev" && arg == "--port" && i + 1 < argc) {
                dev.port = static_cast<unsigned>(std::strtoul(argv[++i], nullptr, 10));
            } else if (command == "dev" && arg == "--strict-csp") {
                dev.strict_csp = true;
            } else if (command == "dev" && arg == "--no-vite") {
                dev.no_vite = true;
            }
        }
        if (command == "dev") {
            if (dev.port == 0 || dev.port > 65535) {
                fail("--port 必须在 1..65535 之间");
                return 2;
            }
            return command_dev(project, dev);
        }
        return command_build(project, false);
    }
    if (command == "release") {
        return fns::cli::command_release(argc, argv);
    }

    print_usage();
    return 2;
}
