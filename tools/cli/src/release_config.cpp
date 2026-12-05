// [release] 段解析＋secret_key_ref 只读探测（#10 WP-B）。
// 词法与 kernel config_lexical / CLI package_resources 同源：strip_comment 引号值尾注释
// 判例（e065073）、parse_list 判例（b47cd6c）在三处须同步改＋互引测试。
#include "release_config.h"

#include <cctype>
#include <cstdlib>
#include <fstream>
#include <set>
#include <string>
#include <string_view>

#include "proc.h"

namespace fns::cli {
namespace fs = std::filesystem;

namespace {

std::string trim(std::string_view text) {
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

std::string unquote(std::string_view value) {
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
        return std::string(value.substr(1, value.size() - 2));
    }
    return std::string(value);
}

// 同 package_resources 判例：调用方先 trim；引号值按闭引号剥尾注释，闭引号后杂项＝原样。
std::string_view strip_comment(std::string_view value) {
    if (!value.empty() && value.front() == '"') {
        const std::size_t close = value.find('"', 1);
        if (close == std::string_view::npos) {
            return value;
        }
        const std::string tail = trim(value.substr(close + 1));
        if (tail.empty() || tail.front() == '#') {
            return value.substr(0, close + 1);
        }
        return value;
    }
    const std::size_t hash = value.find('#');
    return hash == std::string_view::npos ? value : value.substr(0, hash);
}

// 同 kernel config_lexical::parse_list：`[a, b]` 或逗号串，引号内逗号不切分。
// CLI 侧用 std::string 持有中间量（kernel 原样的 string_view 指向 trim 临时＝悬挂）。
std::vector<std::string> parse_list(std::string_view value) {
    std::string body = trim(value);
    if (body.size() >= 2 && body.front() == '[' && body.back() == ']') {
        body = trim(std::string_view(body).substr(1, body.size() - 2));
    } else if (body.size() >= 2 && body.front() == '"' && body.back() == '"') {
        body = std::string(body.substr(1, body.size() - 2));
    }
    std::vector<std::string> items;
    std::size_t start = 0;
    bool in_quotes = false;
    for (std::size_t pos = 0; pos <= body.size(); ++pos) {
        if (pos < body.size() && body[pos] == '"') {
            in_quotes = !in_quotes;
        }
        const bool boundary = pos == body.size() || (!in_quotes && body[pos] == ',');
        if (!boundary) {
            continue;
        }
        const std::string item = trim(std::string_view(body).substr(start, pos - start));
        if (!item.empty()) {
            items.push_back(unquote(item));
        }
        start = pos + 1;
    }
    return items;
}

bool is_hex(std::string_view text) {
    if (text.empty()) {
        return false;
    }
    for (const char c : text) {
        const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        if (!hex) {
            return false;
        }
    }
    return true;
}

const std::set<std::string>& known_targets() {
    static const std::set<std::string> kKnown{"dmg", "zip", "nsis", "msi", "deb", "appimage"};
    return kKnown;
}

fs::path expand_home(std::string_view raw) {
    if (raw.empty()) {
        return {};
    }
    if (raw.front() == '~' && (raw.size() == 1 || raw[1] == '/' || raw[1] == '\\')) {
        const char* home = nullptr;
#if defined(_WIN32)
        home = std::getenv("USERPROFILE");
#else
        home = std::getenv("HOME");
#endif
        if (home != nullptr) {
            return fs::path(home) / fs::path(std::string(raw.substr(2)));
        }
    }
    return fs::path(std::string(raw));
}

// git 工作树根探测（§5.2 入库门禁锚点）；不在仓库内＝空路径。
fs::path worktree_root(const fs::path& project) {
    const Captured probe = run_capture(
        "git -C \"" + project.string() + "\" rev-parse --show-toplevel 2>&1", false);
    if (probe.code != 0) {
        return {};
    }
    const std::string root = trim(probe.output);
    if (root.empty()) {
        return {};
    }
    return fs::path(root);
}

bool path_under(const fs::path& candidate, const fs::path& root) {
    const std::string path_str = candidate.string();
    const std::string root_str = root.string();
    if (root_str.empty() || path_str.size() <= root_str.size() ||
        path_str.compare(0, root_str.size(), root_str) != 0) {
        return false;
    }
    return path_str[root_str.size()] == '/' || path_str[root_str.size()] == '\\';
}

// 路径探测公共尾段：存在性＋仓内门禁。文案不回显完整路径内容。
SecretRefState probe_ref_path(std::string_view raw, const fs::path& project, std::string& note) {
    std::error_code ec;
    fs::path candidate = expand_home(raw);
    if (candidate.is_relative()) {
        candidate = project / candidate;
    }
    const fs::path canonical = fs::weakly_canonical(candidate, ec);
    if (ec || !fs::exists(canonical, ec)) {
        note = "secret_key_ref 指向的文件不存在";
        return SecretRefState::kMissing;
    }
    fs::path root = worktree_root(project);
    if (root.empty()) {
        root = project;  // 非 git 目录：以项目根为工作树保守判定
    }
    std::error_code ec2;
    if (path_under(canonical, fs::weakly_canonical(root, ec2))) {
        note = "secret_key_ref 指向仓内文件（§5.2 防泄漏门禁）：把私钥移出工作树（仅加 "
               ".gitignore 不解除本门禁）";
        return SecretRefState::kInRepo;
    }
    return SecretRefState::kFileOk;
}

}  // namespace

SecretRefState probe_secret_ref(const std::string& ref, const fs::path& project,
                                std::string& note) {
    const std::string value = trim(ref);
    if (value.empty()) {
        note = "secret_key_ref 为空";
        return SecretRefState::kBadRef;
    }
    if (value.rfind("keychain:", 0) == 0) {
        note = "keychain: 引用为 v2 预留，当前不支持";
        return SecretRefState::kBadRef;
    }
    if (value.rfind("env:", 0) == 0) {
        const std::string var = trim(value.substr(4));
        if (var.empty()) {
            note = "env: 后缺变量名";
            return SecretRefState::kBadRef;
        }
        const char* raw = std::getenv(var.c_str());
        if (raw == nullptr || *raw == '\0') {
            note = "env:" + var + " 未设置";
            return SecretRefState::kMissing;
        }
        // 兼容 gen_release_manifest 旧约定（128-hex 直接值）；§5.1 规范形态仍是路径。
        const std::string env_value = trim(raw);
        if (env_value.size() == 128 && is_hex(env_value)) {
            note = "env:" + var + " 为 128-hex 直接值（执行阶段物化 0600 临时文件后删除）";
            return SecretRefState::kValueOk;
        }
        return probe_ref_path(env_value, project, note);
    }
    if (value.rfind("file:", 0) == 0) {
        const std::string path = trim(value.substr(5));
        if (path.empty()) {
            note = "file: 后缺路径";
            return SecretRefState::kBadRef;
        }
        return probe_ref_path(path, project, note);
    }
    // 无 env:/file: 前缀：hex 形态＝疑似明文私钥；错误文案一律不回显值（§5.1）。
    if (is_hex(value) && value.size() >= 32) {
        note = "secret_key_ref 疑似明文私钥，禁止内联（须 env:VAR 或 file:PATH）";
    } else {
        note = "secret_key_ref 文法非法（须 env:VAR、file:PATH，或 v2 预留 keychain:）";
    }
    return SecretRefState::kBadRef;
}

bool parse_release_config(const fs::path& toml_path, ReleaseConfig& out, std::string& error) {
    std::error_code ec;
    if (!fs::exists(toml_path, ec)) {
        error = "未找到 " + toml_path.string() +
                "。修复：fns release --dir 指向含 Fenestra.toml 的项目根（[release] 段参考 "
                "fns init 模板注释与 docs/catchup-release-chain.md §3）";
        return false;
    }
    std::ifstream file(toml_path);
    if (!file) {
        error = "无法读取 " + toml_path.string();
        return false;
    }
    enum class Section { kNone, kApp, kRelease, kOther };
    Section section = Section::kNone;
    bool has_release = false;
    std::string line;
    std::size_t line_number = 0;
    auto set_field = [&](const std::string& key, std::string_view value, std::size_t at) -> bool {
        const std::string tag = "line " + std::to_string(at) + ": release.";
        if (key == "targets") {
            out.targets = parse_list(value);
        } else if (key == "channel") {
            out.channel = unquote(trim(value));
        } else if (key == "secret_key_ref") {
            out.secret_key_ref = unquote(trim(value));
        } else if (key == "public_key") {
            out.public_key = unquote(trim(value));
        } else if (key == "github_repo") {
            out.github_repo = unquote(trim(value));
        } else if (key == "tag_prefix") {
            out.tag_prefix = unquote(trim(value));
        } else if (key == "notarize_profile") {
            out.notarize_profile = unquote(trim(value));
        } else if (key == "notes_file") {
            out.notes_file = unquote(trim(value));
        } else {
            error = tag + key + ": 未知键（合法键：targets/channel/secret_key_ref/public_key/"
                    "github_repo/tag_prefix/notarize_profile/notes_file）";
            return false;
        }
        return true;
    };
    while (std::getline(file, line)) {
        ++line_number;
        const std::string trimmed = trim(line);
        if (trimmed.empty() || trimmed.front() == '#') {
            continue;
        }
        if (trimmed.starts_with("[[")) {
            // 其它数组段（含 [[package.resources]]）整段跳过，键值不落入 [release]。
            section = Section::kOther;
            continue;
        }
        if (trimmed.front() == '[') {
            const std::size_t close = trimmed.find(']');
            const std::string name = trim(trimmed.substr(1, close == std::string::npos
                                                              ? std::string::npos
                                                              : close - 1));
            if (name == "release") {
                if (has_release) {
                    error = "line " + std::to_string(line_number) + ": [release] 段重复";
                    return false;
                }
                has_release = true;
                section = Section::kRelease;
            } else {
                section = name == "app" ? Section::kApp : Section::kOther;
            }
            continue;
        }
        if (section != Section::kRelease && section != Section::kApp) {
            continue;
        }
        const std::size_t equals = trimmed.find('=');
        if (equals == std::string::npos) {
            error = "line " + std::to_string(line_number) + ": 缺少 '='";
            return false;
        }
        const std::string key = trim(std::string_view(trimmed).substr(0, equals));
        // 必须落 std::string：strip_comment 返回的 view 指向 trim 的临时串。
        const std::string value =
            std::string(strip_comment(trim(std::string_view(trimmed).substr(equals + 1))));
        if (section == Section::kApp) {
            if (key == "version") {
                out.version = unquote(value);
            }
            continue;
        }
        if (!set_field(key, value, line_number)) {
            return false;
        }
    }
    if (!has_release) {
        error = "Fenestra.toml 缺 [release] 段。修复字段：targets, channel, secret_key_ref, "
                "public_key（可选 github_repo/tag_prefix/notarize_profile/notes_file，见 "
                "docs/catchup-release-chain.md §3）";
        return false;
    }
    // 必填与取值校验（§3：不猜默认）。错误只列字段名，不回显 secret 形态内容。
    if (out.targets.empty()) {
        error = "release.targets 为空。修复：targets = [\"dmg\", \"zip\"] 等，取值限 "
                "dmg/zip/nsis/msi/deb/appimage";
        return false;
    }
    for (const std::string& target : out.targets) {
        if (known_targets().count(target) == 0) {
            error = "release.targets 未知产物 \"" + target +
                    "\"（合法：dmg/zip/nsis/msi/deb/appimage）";
            return false;
        }
    }
    if (out.channel.empty()) {
        error = "release.channel 缺失（必填，进清单与 tag 命名）";
        return false;
    }
    if (out.public_key.size() != 64 || !is_hex(out.public_key)) {
        error = "release.public_key 须为 64-hex（应用侧钉扎公钥，可入库）";
        return false;
    }
    if (out.tag_prefix.empty()) {
        error = "release.tag_prefix 不能为空字符串";
        return false;
    }
    std::string ref_note;
    const SecretRefState ref_state =
        probe_secret_ref(out.secret_key_ref, toml_path.parent_path(), ref_note);
    if (ref_state == SecretRefState::kBadRef || ref_state == SecretRefState::kInRepo) {
        error = "release.secret_key_ref：" + ref_note;
        return false;
    }
    if (out.version.empty()) {
        out.version = "0.1.0";  // 与 kernel AppConfig::version 默认同值
    }
    return true;
}

bool parse_app_meta(const fs::path& toml_path, AppMeta& out, std::string& error) {
    std::error_code ec;
    if (!fs::exists(toml_path, ec)) {
        return true;  // 无 toml＝全默认（打包按目录名推导），与 parse_release_config 相反
    }
    std::ifstream file(toml_path);
    if (!file) {
        error = "无法读取 " + toml_path.string();
        return false;
    }
    bool in_app = false;
    std::string line;
    std::size_t line_number = 0;
    while (std::getline(file, line)) {
        ++line_number;
        const std::string trimmed = trim(line);
        if (trimmed.empty() || trimmed.front() == '#') {
            continue;
        }
        if (trimmed.front() == '[') {
            const std::size_t close = trimmed.find(']');
            const std::string name =
                trim(trimmed.substr(trimmed.front() == '[' && trimmed.size() > 1 &&
                                            trimmed[1] == '['
                                        ? 2
                                        : 1,
                                    close == std::string::npos ? std::string::npos : close - 1));
            in_app = !trimmed.starts_with("[[") && name == "app";
            continue;
        }
        if (!in_app) {
            continue;
        }
        const std::size_t equals = trimmed.find('=');
        if (equals == std::string::npos) {
            error = "line " + std::to_string(line_number) + ": [app] 缺少 '='";
            return false;
        }
        const std::string key = trim(std::string_view(trimmed).substr(0, equals));
        const std::string value = std::string(unquote(strip_comment(
            trim(std::string_view(trimmed).substr(equals + 1)))));
        if (key == "name") {
            out.name = value;
        } else if (key == "version") {
            if (!value.empty()) {
                out.version = value;
            }
        } else if (key == "identifier") {
            out.identifier = value;
        }
        // 其余 [app] 键（window/updater 等）由 kernel 消费，此处静默跳过。
    }
    return true;
}

}  // namespace fns::cli
