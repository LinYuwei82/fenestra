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

#include "cli_common.h"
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

// 仓内锚点＝项目目录本身（§5.2 硬编码路径检查，不调 git：git 是否可达、工作树根在哪、
// 路径大小写与符号链接都属跨平台变量，门禁判据不能建在它上面）。
bool path_under(const fs::path& candidate, const fs::path& root) {
    const std::string path_str = candidate.string();
    const std::string root_str = root.string();
    if (root_str.empty() || path_str.size() <= root_str.size() ||
        path_str.compare(0, root_str.size(), root_str) != 0) {
        return false;
    }
    return path_str[root_str.size()] == '/' || path_str[root_str.size()] == '\\';
}

// 路径探测公共尾段：存在性＋项目树内门禁（.gitignore 兜底＝明确不入库者放行）。
SecretRefState probe_ref_path(std::string_view raw, const fs::path& project, std::string& note) {
    std::error_code ec;
    fs::path candidate = expand_home(raw);
    if (candidate.is_relative()) {
        candidate = project / candidate;
    }
    const fs::path canonical = fs::weakly_canonical(candidate, ec);
    if (ec || !fs::exists(canonical, ec)) {
        note = "secret_key_ref 指向的文件不存在（§5.1：env: 的值须为私钥文件路径）";
        return SecretRefState::kMissing;
    }
    std::error_code ec2;
    const fs::path project_root = fs::weakly_canonical(project, ec2);
    if (path_under(canonical, project_root)) {
        std::string rule;
        if (path_covered_by_ignore_file(project_root, canonical, rule)) {
            note = "secret_key_ref 落在项目目录内，但被 .gitignore 规则 \"" + rule +
                   "\" 覆盖（§5.2 兜底放行）";
            return SecretRefState::kFileOk;
        }
        note = "secret_key_ref 指向项目目录内的文件（§5.2 防泄漏门禁）：把私钥移出项目目录，"
               "或在项目 .gitignore 中覆盖该路径";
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
    if (value.rfind("env:", 0) == 0) {
        const std::string var = trim(value.substr(4));
        if (var.empty()) {
            note = "env: 后缺变量名";
            return SecretRefState::kBadRef;
        }
        const std::string env_value = trim(get_env(var.c_str()));
        if (env_value.empty()) {
            note = "env:" + var + " 未设置";
            return SecretRefState::kMissing;
        }
        // §5.1 裁决：env: 只承载路径（不再兼容 128-hex 直接值），与 file: 同一探测尾段。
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
    // §5.1 裁决：前缀白名单取代 hex 形态黑名单——不以值形状判「疑似明文」，
    // 凡不带 env:/file: 前缀者（含任何形态的明文、keychain: 等未来前缀）一律拒。
    // 错误文案仍只打印引用名，不回显值（私钥永不进日志）。
    note = "secret_key_ref 前缀不在白名单（§5.1：只支持 env:VAR（值＝路径）与 file:PATH）";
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
        } else if (key == "trust_tier") {
            out.trust_tier = unquote(trim(value));
        } else {
            error = tag + key + ": 未知键（合法键：targets/channel/secret_key_ref/public_key/"
                    "github_repo/tag_prefix/notarize_profile/notes_file/trust_tier）";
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
                "public_key（可选 github_repo/tag_prefix/notarize_profile/notes_file/trust_tier，"
                "零凭据发布＝trust_tier = \"simple\" 且不配密钥，见 docs/catchup-release-chain.md §3）";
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
    // trust_tier 只认两个值：拼错的 tier 若静默回落 high，等于把「无凭据通道」悄悄变成「有凭据通道」，
    // 反之亦然，故宁可停手。缺省（键不存在）＝high＝既有必填口径。
    if (!out.trust_tier.empty() && out.trust_tier != "high" && out.trust_tier != "simple") {
        error = "release.trust_tier 取值非法 \"" + out.trust_tier +
                "\"（合法：high | simple；缺省＝high。simple 且不配 secret_key_ref＝零凭据裸清单发布）";
        return false;
    }
    // 公钥：仅 keyless（simple＋未配私钥）时可整体留空；给了就得是 64-hex。配了私钥的 simple
    // 仍走全签全验＝「能签就签」，本档不提供绕过签名的路。
    if (out.keyless()) {
        if (!out.public_key.empty() && (out.public_key.size() != 64 || !is_hex(out.public_key))) {
            error = "release.public_key 已填则须为 64-hex（keyless 通道可整体留空）";
            return false;
        }
    } else if (out.public_key.size() != 64 || !is_hex(out.public_key)) {
        error = "release.public_key 须为 64-hex（应用侧钉扎公钥，可入库）。确要零凭据发布＝"
                "release.trust_tier = \"simple\" 且不配 secret_key_ref";
        return false;
    }
    if (out.tag_prefix.empty()) {
        error = "release.tag_prefix 不能为空字符串";
        return false;
    }
    std::string ref_note;
    if (out.keyless()) {
        // 无引用＝无泄漏面可查：跳过 §5.1/§5.2 探测（该探测以「引用存在」为前提）。
    } else {
        const SecretRefState ref_state =
            probe_secret_ref(out.secret_key_ref, toml_path.parent_path(), ref_note);
        if (ref_state == SecretRefState::kBadRef || ref_state == SecretRefState::kInRepo) {
            error = "release.secret_key_ref：" + ref_note;
            return false;
        }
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

namespace {

// owner/name 形态判定（github.com URL 亦接受，剥前后缀）。
bool parse_owner_repo(const std::string& raw, std::string& repo) {
    std::string text = raw;
    const std::size_t host = text.find("github.com");
    if (host == std::string::npos) {
        const std::size_t slash = text.find('/');
        if (slash == std::string::npos || slash == 0 || slash + 1 >= text.size() ||
            text.find(' ') != std::string::npos) {
            return false;
        }
        repo = trim(text);
        return true;
    }
    text = text.substr(host + std::string_view("github.com").size());
    while (!text.empty() && (text.front() == ':' || text.front() == '/')) {
        text.erase(text.begin());
    }
    if (text.ends_with(".git")) {
        text = text.substr(0, text.size() - 4);
    }
    const std::size_t slash = text.find('/');
    if (slash == std::string::npos || slash == 0 || slash + 1 >= text.size()) {
        return false;
    }
    repo = text.substr(0, slash) + "/" + trim(text.substr(slash + 1));
    return repo.find(' ') == std::string::npos;
}

}  // namespace

bool resolve_github_repo(const ReleaseConfig& cfg, const fs::path& project, std::string& repo,
                         std::string& error) {
    if (!cfg.github_repo.empty()) {
        if (parse_owner_repo(cfg.github_repo, repo)) {
            return true;
        }
        error = "release.github_repo 非 owner/name 也非 github.com URL: \"" + cfg.github_repo + "\"";
        return false;
    }
    for (const char* remote : {"origin", "github"}) {
        const Captured probe = run_capture(
            "git -C \"" + project.string() + "\" remote get-url " + remote + " 2>&1", false);
        if (probe.code == 0 && parse_owner_repo(trim(probe.output), repo)) {
            return true;
        }
    }
    error = "未能探测 GitHub 目标仓。修复：在 Fenestra.toml 声明 release.github_repo = "
            "\"owner/name\"，或为项目配置 origin/github remote";
    return false;
}

}  // namespace fns::cli
