// §5.2 物化实现。判例约束：错误文案只提引用名，永不带私钥值。
#include "release_secret.h"

#include <cctype>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <string>

#include "cli_common.h"
#include "proc.h"

namespace fns::cli {
namespace fs = std::filesystem;

namespace {

std::string trim_copy(std::string_view text) {
    std::size_t begin = 0;
    while (begin < text.size() && std::isspace(static_cast<unsigned char>(text[begin])) != 0) {
        ++begin;
    }
    std::size_t end = text.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0) {
        --end;
    }
    return std::string(text.substr(begin, end - begin));
}

bool is_hex_lower_or_upper(std::string_view text) {
    if (text.size() != 128) {
        return false;
    }
    for (const char c : text) {
        if (std::isxdigit(static_cast<unsigned char>(c)) == 0) {
            return false;
        }
    }
    return true;
}

fs::path expand_home_local(std::string_view raw) {
    if (!raw.empty() && raw.front() == '~' &&
        (raw.size() == 1 || raw[1] == '/' || raw[1] == '\\')) {
#if defined(_WIN32)
        const std::string home = get_env("USERPROFILE");
#else
        const std::string home = get_env("HOME");
#endif
        if (!home.empty()) {
            return fs::path(home) / fs::path(std::string(raw.substr(2)));
        }
    }
    return fs::path(std::string(raw));
}

std::string random_suffix() {
    std::random_device rd;
    std::string hex;
    hex.reserve(16);
    for (int i = 0; i < 16; ++i) {
        hex.push_back("0123456789abcdef"[rd() & 0xF]);
    }
    return hex;
}

bool read_hex_file(const fs::path& key_file, std::string& hex, std::string& error) {
    std::ifstream file(key_file);
    if (!file) {
        error = "私钥文件不可读: " + key_file.string();
        return false;
    }
    std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    hex = trim_copy(text);
    if (!is_hex_lower_or_upper(hex)) {
        error = "私钥文件内容非 128-hex（seed||public，§5.1）: " + key_file.string();
        return false;
    }
    return true;
}

}  // namespace

SecretKeyFile::~SecretKeyFile() {
    drop();
}

void SecretKeyFile::drop() {
    if (path_.empty()) {
        return;
    }
    std::error_code ec;
    fs::remove(path_, ec);
    path_.clear();
}

bool SecretKeyFile::prepare(const ReleaseConfig& cfg, const fs::path& project,
                            std::string& error) {
    static_cast<void>(project);
    std::string hex;
    const std::string& ref = cfg.secret_key_ref;
    // §5.1 前缀白名单：只认 env:/file:，且 env: 的值＝私钥文件路径（不承载明文私钥）。
    std::string key_path;
    if (ref.rfind("env:", 0) == 0) {
        key_path = trim_copy(get_env(ref.substr(4).c_str()));
        if (key_path.empty()) {
            error = "私钥引用 " + ref + " 解析失败：环境变量未设置";
            return false;
        }
    } else if (ref.rfind("file:", 0) == 0) {
        key_path = ref.substr(5);
    } else {
        error = "私钥引用 " + ref + " 前缀不在白名单（§5.1：env:VAR（值＝路径）| file:PATH）";
        return false;
    }
    if (!read_hex_file(expand_home_local(key_path), hex, error)) {
        error = "私钥引用 " + ref + " 解析失败：" + error;
        return false;
    }

    std::error_code ec;
    const fs::path tmp_dir = fs::temp_directory_path(ec);
    if (ec) {
        error = "无法定位系统临时目录（§5.2 物化前置）";
        return false;
    }
    path_ = tmp_dir / ("T_fns_sign_" + random_suffix() + ".hex");
    {
        std::ofstream out(path_, std::ios::binary);  // 无尾换行＝gen_release_manifest 同形态
        out << hex;
    }
    if (!fs::exists(path_, ec)) {
        error = "私钥临时文件写入失败: " + path_.string();
        return false;
    }
    fs::permissions(path_, fs::perms::owner_read | fs::perms::owner_write, ec);
    std::cout << "fns: 私钥已物化为 0600 临时文件（引用 " << ref << "，阶段结束即删）\n";
    return true;
}

fs::path resolve_signer(const fs::path& self) {
    const std::string override_path = get_env("FNS_SIGN_PATH");
    std::error_code ec;
    if (!override_path.empty()) {
        const fs::path candidate = expand_home_local(override_path);
        if (fs::is_regular_file(candidate, ec)) {
            return candidate;
        }
        return {};
    }
    if (!self.empty()) {
        std::error_code sibling_ec;
        for (const char* name : {"fns-sign.exe", "fns-sign"}) {
            const fs::path sibling = self.parent_path() / name;
            if (fs::is_regular_file(sibling, sibling_ec)) {
                return sibling;
            }
        }
    }
    if (tool_on_path("fns-sign")) {
        return fs::path("fns-sign");
    }
    return {};
}

}  // namespace fns::cli
