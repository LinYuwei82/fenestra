// Fenestra CLI：工程脚手架、资源嵌入、构建与开发态启动。
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#if !defined(_WIN32)
#include <sys/wait.h>
#endif

#if defined(FENESTRA_HAS_ZSTD)
#include <zstd.h>
#endif

#include "cmdgen/generator.h"
#include "dev_server.h"
#include "icon.h"
#include "templates.h"
#include "templates_project.h"

namespace {

namespace fs = std::filesystem;

int g_failures = 0;
// 默认压缩内嵌资源；--no-compress 可关闭（未链接 zstd 时自动退化为原样存储）。
bool g_compress_assets = true;

struct FileEntry {
    std::string logical;
    std::string bytes;
};

void fail(const std::string& message) {
    std::cerr << "fns: " << message << "\n";
    ++g_failures;
}

bool read_binary(const fs::path& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    out = buffer.str();
    return true;
}

bool write_text(const fs::path& path, std::string_view content) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        return false;
    }
    out << content;
    return static_cast<bool>(out);
}

// 递归收集前端目录下的普通文件，按逻辑路径排序，保证生成结果稳定。
std::vector<FileEntry> collect_assets(const fs::path& root) {
    std::vector<FileEntry> entries;
    std::error_code ec;
    if (!fs::is_directory(root, ec)) {
        return entries;
    }
    for (const auto& item : fs::recursive_directory_iterator(root, ec)) {
        if (!item.is_regular_file(ec)) {
            continue;
        }
        const fs::path relative = fs::relative(item.path(), root, ec);
        if (ec) {
            continue;
        }
        std::string bytes;
        if (!read_binary(item.path(), bytes)) {
            continue;
        }
        entries.push_back(FileEntry{relative.generic_string(), std::move(bytes)});
    }
    std::sort(entries.begin(), entries.end(), [](const FileEntry& left, const FileEntry& right) {
        return left.logical < right.logical;
    });
    return entries;
}

// C 字符串字面量转义：路径中的反斜杠与引号需转义。
std::string escape_cpp(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        if (c == '\\' || c == '"') {
            out.push_back('\\');
        }
        out.push_back(c);
    }
    return out;
}

// 单个资源的存储视图：压缩成功时保存压缩字节，否则原样保存。
struct StoredAsset {
    const FileEntry* entry = nullptr;
    std::string bytes;  // 实际写入生成代码的字节
    bool compressed = false;
};

std::string compress_zstd(std::string_view input) {
#if defined(FENESTRA_HAS_ZSTD)
    std::string out(ZSTD_compressBound(input.size()), '\0');
    ZSTD_CCtx* context = ZSTD_createCCtx();
    if (context == nullptr) {
        return {};
    }
    // 写入校验和，运行时解压可发现损坏数据而不是返回错误内容。
    ZSTD_CCtx_setParameter(context, ZSTD_c_checksumFlag, 1);
    const std::size_t written =
        ZSTD_compress2(context, out.data(), out.size(), input.data(), input.size());
    ZSTD_freeCCtx(context);
    if (ZSTD_isError(written)) {
        return {};
    }
    out.resize(written);
    return out;
#else
    (void)input;
    return {};
#endif
}

StoredAsset store_asset(const FileEntry& entry) {
    if (g_compress_assets && !entry.bytes.empty()) {
        std::string packed = compress_zstd(entry.bytes);
        // 压缩后反而更大时保留原样，避免小文件膨胀。
        if (!packed.empty() && packed.size() < entry.bytes.size()) {
            return StoredAsset{&entry, std::move(packed), true};
        }
    }
    return StoredAsset{&entry, entry.bytes, false};
}

std::string generate_embedded_source(const std::vector<FileEntry>& entries) {
    std::vector<StoredAsset> stored;
    stored.reserve(entries.size());
    std::size_t compressed_count = 0;
    for (const FileEntry& entry : entries) {
        stored.push_back(store_asset(entry));
        if (stored.back().compressed) {
            ++compressed_count;
        }
    }

    std::ostringstream out;
    out << "// 自动生成，请勿手改；清单记录每个资源的原始大小与压缩方式。\n"
           "#include <cstddef>\n"
           "#include <iterator>\n"
           "#include <memory>\n"
           "#include <vector>\n"
           "#include \"fns/kernel/asset_bundle.h\"\n\n"
           "namespace fns::gen {\n"
           "namespace {\n\n";

    static constexpr char kHex[] = "0123456789abcdef";
    for (std::size_t index = 0; index < stored.size(); ++index) {
        const StoredAsset& asset = stored[index];
        out << "const unsigned char kFile" << index << "[] = {";
        if (asset.bytes.empty()) {
            out << "0x00";
        } else {
            for (std::size_t i = 0; i < asset.bytes.size(); ++i) {
                if (i % 16 == 0) {
                    out << "\n    ";
                }
                const auto byte = static_cast<unsigned char>(asset.bytes[i]);
                out << "0x" << kHex[byte >> 4] << kHex[byte & 0x0F] << ",";
            }
            out << "\n";
        }
        out << "};\n";
        out << "constexpr std::size_t kFile" << index << "Stored = " << asset.bytes.size() << ";\n";
        out << "constexpr std::size_t kFile" << index << "Original = " << asset.entry->bytes.size()
            << ";\n\n";
    }

    out << "const ::fns::kernel::AssetEntry kManifest[] = {\n";
    for (std::size_t index = 0; index < stored.size(); ++index) {
        const StoredAsset& asset = stored[index];
        out << "    {\"" << escape_cpp(asset.entry->logical) << "\", kFile" << index << ", kFile"
            << index << "Stored, kFile" << index
            << "Original, ::fns::kernel::AssetCompression::" << (asset.compressed ? "Zstd" : "None")
            << "},\n";
    }
    out << "};\n\n";
    // 跨机器构建 fail-fast：清单含 zstd 条目而目标构建未启用 zstd 时，运行时
    // 所有资产会静默 404（mdpad H255 狗粮实测）。编译期直接报错并给出两条出路。
    if (compressed_count > 0) {
        out << "#if !defined(FENESTRA_HAS_ZSTD)\n"
               "#error \"嵌入资产含 zstd 压缩条目，但本构建未启用 zstd（运行时会全部 404）。"
               "重新生成请用 fns build --no-compress，或为目标构建环境安装 zstd。\"\n"
               "#endif\n\n";
    }
    out << "}  // namespace\n\n"
           "std::unique_ptr<::fns::kernel::AssetProvider> make_embedded_assets() {\n"
           "    return ::fns::kernel::make_asset_bundle(\n"
           "        std::vector<::fns::kernel::AssetEntry>(std::begin(kManifest), "
           "std::end(kManifest)));\n"
           "}\n\n"
           "}  // namespace fns::gen\n";
    std::cout << "fns: manifest: " << compressed_count << " zstd / "
              << (entries.size() - compressed_count) << " raw\n";
    return out.str();
}

int command_embed(const fs::path& frontend, const fs::path& output) {
    const auto entries = collect_assets(frontend);
    if (entries.empty()) {
        fail("no assets found in " + frontend.string());
        return 1;
    }
    if (!write_text(output, generate_embedded_source(entries))) {
        fail("cannot write " + output.string());
        return 1;
    }
    std::cout << "fns: embedded " << entries.size() << " asset(s) into " << output.string() << "\n";
    return 0;
}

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
    if (command_embed(frontend, project / "generated" / "assets.gen.cpp") != 0) {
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
           "  fns embed <frontend> <out.cpp>       嵌入为 C++ 资源表（zstd 压缩 + 清单）\n"
           "  --no-compress                        嵌入/构建时关闭 zstd 压缩\n"
           "  fns gen bindings <input.h> [outdir] [--ts-out <dir>] [--check]\n"
           "                                       生成命令注册表与前端绑定（--ts-out 指定 TS "
           "输出目录）\n"
           "  fns icon <source.png> [outdir]       生成 icon.ico / icon.icns 与 PNG 集\n"
           "  fns build --dir <project>            嵌入资源并构建\n"
           "  fns dev --dir <project>              启动内置 Vite（127.0.0.1）并运行应用\n"
           "  dev 选项: --port <n> --host <loopback> --strict-csp --no-vite\n";
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        print_usage();
        return 2;
    }

    const std::string command = argv[1];
    for (int i = 2; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--no-compress") {
            g_compress_assets = false;
        }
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
        return command_embed(argv[2], argv[3]);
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

    print_usage();
    return 2;
}
