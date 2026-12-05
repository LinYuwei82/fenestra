// `fns package`（#10 WP-C）：zip 直出／mac DMG 收编（mdpad make_dmg.sh 判例）／
// AppImage 收编 linuxdeploy／nsis·msi·deb 走 CPack 开关转发（§6，不重造轮子）。
#include "package_cmd.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "cli_common.h"
#include "icon.h"
#include "package_resources.h"
#include "proc.h"
#include "release_config.h"

namespace fns::cli {
namespace fs = std::filesystem;

namespace {

std::string lower(std::string text) {
    for (char& c : text) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

std::string platform_token() {
#if defined(_WIN32)
    return "windows";
#elif defined(__APPLE__)
    return "macos";
#else
    return "linux";
#endif
}

std::string arch_token() {
#if defined(_WIN32)
    const char* raw = std::getenv("PROCESSOR_ARCHITECTURE");
    return raw != nullptr && *raw != '\0' ? lower(raw) : "x64";
#else
    const Captured probe = run_capture("uname -m 2>/dev/null", false);
    std::string out = probe.code == 0 ? probe.output : "";
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) {
        out.pop_back();
    }
    return out.empty() ? "x64" : out;
#endif
}

fs::path project_binary_like_build(const fs::path& project, const std::string& name) {
#if defined(_WIN32)
    return project / "build" / "Release" / (name + ".exe");
#else
    return project / "build" / name;
#endif
}

// 在指定目录里跑 shell 命令（fns 既有链＝shell 字符串，调用方负责引号）。
int run_in(const fs::path& cwd, const std::string& command) {
#if defined(_WIN32)
    const std::string full = "cd /d \"" + cwd.string() + "\" && " + command;
#else
    const std::string full = "cd \"" + cwd.string() + "\" && " + command;
#endif
    std::cout << "fns: " << full << "\n";
    return std::system(full.c_str());
}

void copy_file_or_fail(const fs::path& from, const fs::path& to, std::string& error) {
    std::error_code ec;
    fs::create_directories(to.parent_path(), ec);
    fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        error = "拷贝失败: " + from.string() + " -> " + to.string() + "（" + ec.message() + "）";
    }
}

// 产物暂存＝exe＋[package].resources（$APPDIR 相对布局，与 fns build 落盘同口径）。
bool stage_app_dir(const fs::path& project, const fs::path& staging, const fs::path& exe,
                   std::string& error) {
    std::error_code ec;
    fs::create_directories(staging, ec);
    if (ec) {
        error = "无法创建暂存目录 " + staging.string();
        return false;
    }
    copy_file_or_fail(exe, staging / exe.filename(), error);
    if (!error.empty()) {
        return false;
    }
    std::string toml_error;
    const auto resources = parse_package_resources(project / "Fenestra.toml", toml_error);
    if (!toml_error.empty()) {
        error = "Fenestra.toml " + toml_error;
        return false;
    }
    if (!resources.empty() && copy_package_resources(project, staging, resources) != 0) {
        error = "打包资源拷贝失败（见上方 fns: 输出）";
        return false;
    }
    return true;
}

// 可选图标：assets/icon_src.png → fns icon 全套（mdpad 判例口径）。空＝无图标。
fs::path maybe_icons(const fs::path& project, const fs::path& scratch) {
    const fs::path source = project / "assets" / "icon_src.png";
    std::error_code ec;
    if (!fs::exists(source, ec)) {
        return {};
    }
    const fs::path outdir = scratch / "iconset";
    if (generate_icons(source, outdir) != 0) {
        std::cout << "fns: 图标生成失败（继续无图标打包）\n";
        return {};
    }
    return outdir;
}

// —— zip 直出（§6：散装脚本无增益，不再依赖 CPack）——
int package_zip(const fs::path& project, const fs::path& dist, const std::string& name,
                const std::string& version, const fs::path& exe, std::string& error) {
    std::error_code ec;
    const fs::path scratch = dist / ".stage-zip";
    fs::remove_all(scratch, ec);
    if (!stage_app_dir(project, scratch, exe, error)) {
        return 1;
    }
    const fs::path artifact = dist / (name + "-" + version + "-" + platform_token() + "-" +
                                      arch_token() + ".zip");
    if (!tool_on_path("cmake")) {
        error = "zip 直出需要 cmake（cmake -E tar）在 PATH";
        return 1;
    }
    const int code = run_in(scratch, "cmake -E tar cf \"" + artifact.string() +
                                         "\" --format=zip -- .");
    fs::remove_all(scratch, ec);
    if (code != 0) {
        error = "cmake -E tar 打包失败";
        return 1;
    }
    std::cout << "fns: packaged " << artifact.string() << "\n";
    return 0;
}

// —— DMG 收编（mdpad make_dmg.sh 三段式：图标→.app 组装→hdiutil UDZO）——
std::string default_info_plist(const std::string& name, const std::string& identifier,
                               const std::string& version) {
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
           "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
           "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
           "<plist version=\"1.0\"><dict>\n"
           "  <key>CFBundleName</key><string>" + name + "</string>\n"
           "  <key>CFBundleExecutable</key><string>" + name + "</string>\n"
           "  <key>CFBundleIdentifier</key><string>" + identifier + "</string>\n"
           "  <key>CFBundleShortVersionString</key><string>" + version + "</string>\n"
           "  <key>CFBundleVersion</key><string>" + version + "</string>\n"
           "  <key>CFBundlePackageType</key><string>APPL</string>\n"
           "  <key>NSHighResolutionCapable</key><true/>\n"
           "</dict></plist>\n";
}

int package_dmg(const fs::path& project, const fs::path& dist, const std::string& name,
                const std::string& version, const std::string& identifier, const fs::path& exe,
                std::string& error) {
#if !defined(__APPLE__)
    error = "dmg 仅在 macOS 产出（Q1 已标灰，不应到达此处）";
    return 1;
#endif
    if (!tool_on_path("hdiutil")) {
        error = "DMG 需要 hdiutil（macOS 自带）";
        return 1;
    }
    std::error_code ec;
    const fs::path scratch = dist / ".stage-dmg";
    fs::remove_all(scratch, ec);
    const fs::path staging = scratch / "staging";
    const fs::path app = staging / (name + ".app");
    const fs::path macos_dir = app / "Contents" / "MacOS";
    fs::create_directories(app / "Contents" / "Resources", ec);
    fs::create_directories(macos_dir, ec);
    copy_file_or_fail(exe, macos_dir / exe.filename(), error);
    if (!error.empty()) {
        return 1;
    }
    // [package].resources 进 $APPDIR＝可执行文件目录＝Contents/MacOS。
    std::string toml_error;
    const auto resources = parse_package_resources(project / "Fenestra.toml", toml_error);
    if (!toml_error.empty()) {
        error = "Fenestra.toml " + toml_error;
        return 1;
    }
    if (!resources.empty() && copy_package_resources(project, macos_dir, resources) != 0) {
        error = "DMG 捆绑资源拷贝失败";
        return 1;
    }
    // Info.plist：项目模板优先（版本串替换＝mdpad sed 同法），否则按 [app] 生成。
    std::string plist;
    const fs::path template_path = project / name / "Contents" / "Info.plist";
    const fs::path bundle_template = project / (name + ".app") / "Contents" / "Info.plist";
    const fs::path use_template =
        fs::exists(bundle_template, ec) ? bundle_template
                                        : (fs::exists(template_path, ec) ? template_path : "");
    if (!use_template.empty()) {
        std::ifstream file(use_template);
        std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        const std::string needle = "<string>0.1.0</string>";
        const std::string replacement = "<string>" + version + "</string>";
        std::size_t at = 0;
        while ((at = text.find(needle, at)) != std::string::npos) {
            text.replace(at, needle.size(), replacement);
            at += replacement.size();
        }
        plist = text;
    } else {
        plist = default_info_plist(name, identifier, version);
    }
    {
        std::ofstream out(app / "Contents" / "Info.plist");
        out << plist;
    }
    const fs::path icons = maybe_icons(project, scratch);
    if (!icons.empty() && fs::exists(icons / "icon.icns", ec)) {
        copy_file_or_fail(icons / "icon.icns", app / "Contents" / "Resources" / (name + ".icns"),
                          error);
        if (!error.empty()) {
            return 1;
        }
    }
    fs::create_directory_symlink("/Applications", staging / "Applications", ec);
    const fs::path artifact = dist / (name + "-" + version + ".dmg");
    const int code =
        run_in(scratch, "hdiutil create -volname \"" + name + " " + version +
                            "\" -srcfolder \"staging\" -format UDZO -ov \"" + artifact.string() +
                            "\"");
    fs::remove_all(scratch, ec);
    if (code != 0) {
        error = "hdiutil create 失败";
        return 1;
    }
    std::cout << "fns: packaged " << artifact.string() << "\n";
    return 0;
}

// 最近修改的指定后缀产物（CPack/linuxdeploy 输出名不由我们完全掌控）。
fs::path newest_with_suffix(const fs::path& dir, const std::string& suffix) {
    std::error_code ec;
    fs::path best;
    fs::file_time_type best_time{};
    if (!fs::is_directory(dir, ec)) {
        return {};
    }
    for (const fs::directory_entry& entry : fs::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) {
            continue;
        }
        const std::string filename = lower(entry.path().filename().string());
        if (!filename.ends_with(suffix)) {
            continue;
        }
        const auto stamp = fs::last_write_time(entry.path(), ec);
        if (!ec && (best.empty() || stamp > best_time)) {
            best = entry.path();
            best_time = stamp;
        }
    }
    return best;
}

// —— AppImage 收编（§6：沿用 linuxdeploy，脚本判例 APPIMAGE_EXTRACT_AND_RUN）——
int package_appimage(const fs::path& project, const fs::path& dist, const std::string& name,
                     const std::string& version, const fs::path& exe, std::string& error) {
#if defined(_WIN32) || defined(__APPLE__)
    error = "appimage 仅在 Linux 产出（Q1 已标灰，不应到达此处）";
    return 1;
#endif
    const char* hint = std::getenv("LINUXDEPLOY");
    std::string tool = hint != nullptr && *hint != '\0' ? hint : "linuxdeploy";
    if (hint == nullptr || *hint == '\0') {
        if (!tool_on_path("linuxdeploy")) {
            error =
                "AppImage 需要 linuxdeploy（或设 LINUXDEPLOY=路径）。修复：安装 linuxdeploy，或 "
                "--targets 去掉 appimage";
            return 1;
        }
    }
    std::error_code ec;
    const fs::path appdir = dist / ".stage-appimage" / "AppDir";
    fs::remove_all(dist / ".stage-appimage", ec);
    if (!stage_app_dir(project, appdir / "usr" / "bin", exe, error)) {
        return 1;
    }
    const fs::path icons = maybe_icons(project, dist / ".stage-appimage");
    if (!icons.empty() && fs::exists(icons / "icon.png", ec)) {
        copy_file_or_fail(icons / "icon.png",
                          appdir / "usr/share/icons/hicolor/256x256/apps" / (name + ".png"),
                          error);
        if (!error.empty()) {
            return 1;
        }
    }
    {
        std::ofstream desktop(appdir / "usr/share/applications" / (name + ".desktop"));
        desktop << "[Desktop Entry]\nType=Application\nName=" << name << "\nExec=" << name
                << "\nIcon=" << name << "\nCategories=Utility;\n";
    }
    const int code =
        run_in(dist / ".stage-appimage",
               "APPIMAGE_EXTRACT_AND_RUN=1 " + tool + " --appdir AppDir --output appimage");
    fs::path produced = newest_with_suffix(dist / ".stage-appimage", ".appimage");
    if (produced.empty()) {
        produced = newest_with_suffix(appdir, ".appimage");
    }
    const std::string label = name + "-" + version + ".AppImage";
    const bool ok = code == 0 && !produced.empty();
    if (ok) {
        copy_file_or_fail(produced, dist / label, error);
    }
    fs::remove_all(dist / ".stage-appimage", ec);
    if (!ok) {
        error = error.empty() ? "linuxdeploy 产出失败" : error;
        return 1;
    }
    std::cout << "fns: packaged " << (dist / label).string() << "\n";
    return 0;
}

// —— CPack 开关转发（§6：沿用生成器，fns 只搬运不重造）——
int package_cpack(const fs::path& project, const fs::path& dist, const std::string& target,
                  std::string& error) {
    static const std::vector<std::pair<std::string, std::string>> kGens = {
        {"nsis", "NSIS"}, {"msi", "WIX"}, {"deb", "DEB"}};
    std::string generator;
    std::string suffix;
    for (const auto& [key, gen] : kGens) {
        if (key == target) {
            generator = gen;
            suffix = key == "deb" ? ".deb" : (key == "msi" ? ".msi" : ".exe");
            break;
        }
    }
    const fs::path build = project / "build";
    if (!fs::exists(build / "CPackConfig.cmake")) {
        error =
            "项目未配置 CPack（build/CPackConfig.cmake 不存在）。修复：项目 CMakeLists 增加 "
            "install() + include(CPack)，先 fns build/cmake --build 生成配置";
        return 1;
    }
    if (run_in(build, "cpack -G " + generator + " --config CPackConfig.cmake -C Release") != 0) {
        error = "cpack -G " + generator + " 失败";
        return 1;
    }
    const fs::path produced = newest_with_suffix(build, suffix);
    if (produced.empty()) {
        error = "cpack 未产出 " + suffix + " 文件";
        return 1;
    }
    const fs::path dest = dist / produced.filename();
    copy_file_or_fail(produced, dest, error);
    if (!error.empty()) {
        return 1;
    }
    std::cout << "fns: packaged " << dest.string() << "（CPack " << generator << " 转发）\n";
    return 0;
}

}  // namespace

int command_package(int argc, char** argv) {
    fs::path project = ".";
    fs::path out;
    std::vector<std::string> cli_targets;
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--dir" && i + 1 < argc) {
            project = argv[++i];
        } else if (arg == "--out" && i + 1 < argc) {
            out = argv[++i];
        } else if (arg == "--targets" && i + 1 < argc) {
            std::string csv = argv[++i];
            std::size_t start = 0;
            while (start <= csv.size()) {
                const std::size_t comma = csv.find(',', start);
                std::string item =
                    csv.substr(start, comma == std::string::npos ? std::string::npos
                                                                 : comma - start);
                item.erase(0, item.find_first_not_of(" \t"));
                item.erase(item.find_last_not_of(" \t") + 1);
                if (!item.empty()) {
                    cli_targets.push_back(item);
                }
                start = comma == std::string::npos ? csv.size() + 1 : comma + 1;
            }
        } else {
            fail("fns package 未知参数: " + arg);
            return 2;
        }
    }
    AppMeta meta;
    std::string error;
    if (!parse_app_meta(project / "Fenestra.toml", meta, error)) {
        fail(error);
        return 1;
    }
    const std::string name =
        meta.name.empty() ? project_name_from_dir(project) : meta.name;

    std::vector<std::string> targets = cli_targets;
    if (targets.empty()) {
        ReleaseConfig cfg;
        if (!parse_release_config(project / "Fenestra.toml", cfg, error)) {
            fail(error + "；或显式传 --targets zip,dmg,…");
            return 1;
        }
        targets = cfg.targets;
    } else {
        static const std::vector<std::string> kKnown = {"dmg", "zip", "nsis",  "msi",
                                                        "deb", "appimage"};
        for (const std::string& t : targets) {
            if (std::find(kKnown.begin(), kKnown.end(), t) == kKnown.end()) {
                fail("fns package 未知产物 \"" + t +
                     "\"（合法：dmg/zip/nsis/msi/deb/appimage）");
                return 2;
            }
        }
    }

    const fs::path exe = project_binary_like_build(project, name);
    std::error_code ec;
    if (!fs::exists(exe, ec)) {
        fail("可执行产物不存在: " + exe.string() + "。修复：先 fns build --dir " +
             project.string());
        return 1;
    }
    if (out.empty()) {
        out = project / "dist";
    }
    fs::create_directories(out, ec);
    const std::string version = meta.version;
    const std::string identifier =
        meta.identifier.empty() ? "com.example." + name : meta.identifier;

    int failures = 0;
    for (const std::string& target : targets) {
        if (!target_supported_here(target)) {
            std::cout << "fns: target " << target << ": 标灰跳过（非当前平台，Q1）\n";
            continue;
        }
        std::string one;
        int code = 1;
        if (target == "zip") {
            code = package_zip(project, out, name, version, exe, one);
        } else if (target == "dmg") {
            code = package_dmg(project, out, name, version, identifier, exe, one);
        } else if (target == "appimage") {
            code = package_appimage(project, out, name, version, exe, one);
        } else {
            code = package_cpack(project, out, target, one);
        }
        if (code != 0) {
            fail("package " + target + ": " + one);
            ++failures;
        }
    }
    return failures == 0 ? 0 : 1;
}

}  // namespace fns::cli
