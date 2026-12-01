// Fenestra CLI：工程脚手架、资源嵌入、构建与开发态启动。
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "templates.h"

namespace {

namespace fs = std::filesystem;

int g_failures = 0;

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

std::string generate_embedded_source(const std::vector<FileEntry>& entries) {
    std::ostringstream out;
    out << "// 自动生成，请勿手改\n"
           "#include <cstddef>\n"
           "#include <map>\n"
           "#include <memory>\n"
           "#include <string>\n"
           "#include <utility>\n"
           "#include \"fns/kernel/asset.h\"\n\n"
           "namespace fns::gen {\n"
           "namespace {\n\n";

    for (std::size_t index = 0; index < entries.size(); ++index) {
        const FileEntry& entry = entries[index];
        out << "const unsigned char kFile" << index << "[] = {";
        if (entry.bytes.empty()) {
            out << "0x00";
        } else {
            for (std::size_t i = 0; i < entry.bytes.size(); ++i) {
                if (i % 16 == 0) {
                    out << "\n    ";
                }
                const auto byte = static_cast<unsigned char>(entry.bytes[i]);
                static constexpr char kHex[] = "0123456789abcdef";
                out << "0x" << kHex[byte >> 4] << kHex[byte & 0x0F] << ",";
            }
            out << "\n";
        }
        out << "};\n";
        out << "constexpr std::size_t kFile" << index << "Size = " << entry.bytes.size() << ";\n\n";
    }

    out << "}  // namespace\n\n"
           "std::unique_ptr<::fns::kernel::AssetProvider> make_embedded_assets() {\n"
           "    std::map<std::string, std::string> assets;\n";
    for (std::size_t index = 0; index < entries.size(); ++index) {
        out << "    assets.emplace(\"" << escape_cpp(entries[index].logical)
            << "\", std::string(reinterpret_cast<const char*>(kFile" << index << "), kFile" << index
            << "Size));\n";
    }
    out << "    return ::fns::kernel::make_memory_asset_provider(std::move(assets));\n"
           "}\n\n"
           "}  // namespace fns::gen\n";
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

constexpr std::string_view kMainTemplate = R"CPP(#include <memory>
#include <utility>

#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"

                                                 namespace fns::gen {
                                                 std::unique_ptr<::fns::kernel::AssetProvider> make_embedded_assets();
                                                 }

                                                 int main() {
                                                     fns::kernel::RuntimeConfig config;
                                                     config.window.title = "@NAME@";
                                                     config.asset_provider = fns::gen::make_embedded_assets();
                                                     config.start_url =
                                                         "app://localhost/"
                                                         "index.html";

#if defined(_WIN32)
                                                     auto platform = fns::kernel::make_win32_platform();
#elif defined(__APPLE__)
                                                     auto platform = fns::kernel::make_cocoa_platform();
#else
                                                     auto platform = fns::kernel::make_x11_platform();
#endif

                                                     fns::kernel::Runtime runtime(config, std::move(platform));
                                                     if (!runtime.initialize()) {
                                                         return 1;
                                                     }
                                                     return runtime.run();
                                                 }
)CPP";

constexpr std::string_view kCMakeTemplate = R"CMAKE(cmake_minimum_required(VERSION 3.28)
project(@NAME@ LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(MSVC)
    add_compile_options(/utf-8)
endif()

# FENESTRA_ROOT 指向 Fenestra 仓库根目录（CMake 变量或环境变量）。
if(NOT FENESTRA_ROOT)
    set(FENESTRA_ROOT "$ENV{FENESTRA_ROOT}")
endif()
if(NOT FENESTRA_ROOT)
    message(FATAL_ERROR "请设置 FENESTRA_ROOT 指向 Fenestra 仓库")
endif()

add_subdirectory(${FENESTRA_ROOT} fenestra)

add_executable(@NAME@ src/main.cpp generated/assets.gen.cpp)
target_link_libraries(@NAME@ PRIVATE fns_kernel fns_platform)
)CMAKE";

std::string replace_name(std::string_view text, const std::string& name) {
    constexpr std::string_view token = "@NAME@";
    std::string out;
    out.reserve(text.size() + name.size());
    std::size_t pos = 0;
    while (pos < text.size()) {
        const std::size_t found = text.find(token, pos);
        if (found == std::string_view::npos) {
            out.append(text.substr(pos));
            break;
        }
        out.append(text.substr(pos, found - pos));
        out.append(name);
        pos = found + token.size();
    }
    return out;
}

int command_init(const fs::path& dir, const std::string& template_name) {
    if (!fns::cli::is_known_template(template_name)) {
        fail("未知模板: " + template_name + "（可选: " + std::string(fns::cli::template_names()) +
             "）");
        return 1;
    }

    std::error_code ec;
    const std::string name = dir.filename().empty() ? "my_fenestra" : dir.filename().string();
    fs::create_directories(dir / "src", ec);
    fs::create_directories(dir / "frontend", ec);
    fs::create_directories(dir / "generated", ec);

    if (!write_text(dir / "CMakeLists.txt", replace_name(kCMakeTemplate, name)) ||
        !write_text(dir / "src" / "main.cpp", replace_name(kMainTemplate, name))) {
        fail("cannot scaffold " + dir.string());
        return 1;
    }

    std::string error;
    if (!fns::cli::write_frontend_template(template_name, dir / "frontend", name, error)) {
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

fs::path executable_path(const fs::path& project, const std::string& name) {
#if defined(_WIN32)
    return project / "build" / "Release" / (name + ".exe");
#else
    return project / "build" / name;
#endif
}

int command_build(const fs::path& project, bool include_dev_assets) {
    const fs::path source_root = fs::absolute(project / "frontend");
    // 框架模板（Vite）把构建产物放在 frontend/dist，优先嵌入该目录。
    std::error_code ec;
    const fs::path dist = source_root / "dist";
    const fs::path frontend = fs::is_directory(dist, ec) ? dist : source_root;
    if (frontend != source_root) {
        std::cout << "fns: using built frontend assets from " << frontend.string() << "\n";
    }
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
    if (run_shell(configure) != 0) {
        fail("configure failed");
        return 1;
    }
    const std::string build = "cmake --build " + quote + (project / "build").string() + quote +
                              " --config Release --parallel";
    if (run_shell(build) != 0) {
        fail("build failed");
        return 1;
    }

    const std::string name =
        project.filename().empty() ? "my_fenestra" : project.filename().string();
    const fs::path binary = executable_path(project, name);
    std::cout << "fns: built " << binary.string() << "\n";

    if (!include_dev_assets) {
        return 0;
    }

#if defined(_WIN32)
    _putenv_s("FNS_DEV_ASSETS", frontend.string().c_str());
    _putenv_s("FNS_DEV_RELOAD", "1");
#else
    setenv("FNS_DEV_ASSETS", frontend.string().c_str(), 1);
    setenv("FNS_DEV_RELOAD", "1", 1);
#endif
    std::cout << "fns: dev assets = " << frontend.string() << " (hot reload on)\n";
    return run_shell("\"" + binary.string() + "\"");
}

void print_usage() {
    std::cout << "usage: fns <command> [options]\n"
                 "  fns init <dir> [--template NAME]     创建工程脚手架（plain|vue|react）\n"
                 "  fns embed <frontend> <out.cpp>       把前端目录嵌入为 C++ 资源表\n"
                 "  fns build --dir <project>            嵌入资源并构建\n"
                 "  fns dev --dir <project>              构建后以开发目录资源启动（自动热更新）\n";
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        print_usage();
        return 2;
    }

    const std::string command = argv[1];
    if (command == "init" && argc >= 3) {
        std::string template_name = "plain";
        for (int i = 3; i + 1 < argc; ++i) {
            if (std::string_view(argv[i]) == "--template") {
                template_name = argv[++i];
            }
        }
        return command_init(argv[2], template_name);
    }
    if (command == "embed" && argc >= 4) {
        return command_embed(argv[2], argv[3]);
    }
    if (command == "build" || command == "dev") {
        fs::path project = ".";
        for (int i = 2; i + 1 < argc; ++i) {
            if (std::string_view(argv[i]) == "--dir") {
                project = argv[++i];
            }
        }
        return command_build(project, command == "dev");
    }

    print_usage();
    return 2;
}
