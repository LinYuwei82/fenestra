#include "fns/updater/electron_feed.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base64.h"
#include "fns/updater/manifest.h"
#include "fns/updater/version.h"
#include "json.h"

namespace fns::updater {
namespace {

std::string_view trim(std::string_view text) {
    const auto is_blank = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!text.empty() && is_blank(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && is_blank(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

// 去掉成对引号；与发布侧 strip_scalar 严格同规：只有首尾同字符且是引号才剥，剥完不再二次去空白。
std::string strip_scalar(std::string_view text) {
    std::string_view value = trim(text);
    if (value.size() >= 2 && value.front() == value.back() &&
        (value.front() == '"' || value.front() == '\'')) {
        value.remove_prefix(1);
        value.remove_suffix(1);
    }
    return std::string(value);
}

std::optional<std::uint64_t> parse_uint(std::string_view text) {
    if (text.empty()) {
        return std::nullopt;
    }
    std::uint64_t value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') {
            return std::nullopt;
        }
        const std::uint64_t digit = static_cast<std::uint64_t>(c - '0');
        if (value > (0xFFFFFFFFFFFFFFFFull - digit) / 10ull) {
            return std::nullopt;  // 溢出＝宁可报错，不下一个错体积的包
        }
        value = value * 10ull + digit;
    }
    return value;
}

// 产物地址解析：electron 的 url／path 是相对清单文件的裸文件名（老版还出现过反斜杠形态）。
// 已带 scheme 的原样保留；以 '/' 开头按站点根解析；否则相对「清单所在目录」。
std::optional<std::string> resolve_url(std::string_view base, std::string_view ref) {
    std::string out;
    out.reserve(ref.size());
    for (const char c : ref) {
        out.push_back(c == '\\' ? '/' : c);
    }
    if (out.empty()) {
        return std::nullopt;
    }
    if (out.find("://") != std::string::npos) {
        return out;
    }
    const auto scheme = base.find("://");
    if (scheme == std::string_view::npos) {
        return std::nullopt;  // 清单地址本身不像 URL，无法解出产物绝对地址
    }
    const auto path_start = base.find('/', scheme + 3);
    const std::string origin(path_start == std::string_view::npos
                                ? base
                                : base.substr(0, path_start));
    if (out.front() == '/') {
        return origin + out;
    }
    std::string_view dir = path_start == std::string_view::npos
                               ? base
                               : base.substr(0, base.find_first_of("?#", path_start));
    const auto last = dir.rfind('/');
    std::string prefix =
        (last == std::string_view::npos || last < scheme + 3) ? origin : std::string(dir.substr(0, last));
    return prefix + "/" + out;
}

// electron 的 latest.yml 没有发布序号格，按版本打包出一个单调递增值，好让 v2 的游标与
// 防重放判定原样复用（同版本重复下发＝AlreadySeen，版本回退＝ReplayDetected）。
// 代价如实记在这里：electron 侧无法表达「同一版本号重发包体」，这类发布必须换版本号。
std::optional<std::uint64_t> electron_seq(const Version& version) {
    if (version.minor > 0xFFFFu || version.patch > 0xFFFFu) {
        return std::nullopt;
    }
    const auto seq = (static_cast<std::uint64_t>(version.major) << 32) |
                     (static_cast<std::uint64_t>(version.minor) << 16) |
                     static_cast<std::uint64_t>(version.patch);
    if (seq == 0) {
        return std::nullopt;  // 0 是游标「从未提交」的哨兵，清单不得占用
    }
    return seq;
}

struct YmlEntry {
    std::string url;
    std::string sha512;
    std::string size;
};

bool opens_block(std::string_view value) {
    return value.empty() || value.front() == '|' || value.front() == '>';
}

}  // namespace

std::expected<std::string, UpdateError> electron_yml_to_v2_payload(std::string_view yml,
                                                                   std::string_view base_url,
                                                                   std::string_view platform,
                                                                   std::string_view arch,
                                                                   std::string_view product) {
    const auto invalid = std::unexpected<UpdateError>(UpdateError::InvalidManifest);

    std::string version;
    std::string notes;
    std::string legacy_path;
    std::string legacy_sha;
    bool has_version = false;
    std::vector<YmlEntry> entries;
    bool has_current = false;
    bool in_files = false;

    std::size_t pos = 0;
    while (pos <= yml.size()) {
        const auto newline = yml.find('\n', pos);
        std::string_view line =
            yml.substr(pos, newline == std::string_view::npos ? std::string_view::npos
                                                              : newline - pos);
        pos = newline == std::string_view::npos ? yml.size() + 1 : newline + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) {
            line.remove_suffix(1);
        }
        const auto bare = trim(line);
        if (bare.empty() || bare.front() == '#') {
            continue;
        }
        const bool indented = line.front() == ' ' || line.front() == '\t';

        const std::string_view scope = indented ? bare : line;
        const auto colon = scope.find(':');
        if (colon == std::string_view::npos) {
            return invalid;
        }
        const auto key = trim(scope.substr(0, colon));
        const auto value = trim(scope.substr(colon + 1));

        if (!indented) {
            if (key == "files") {
                if (!value.empty() && value != "[]") {
                    return invalid;  // 行内流式 files 列表：不猜，直接拒
                }
                in_files = true;
                has_current = false;
                continue;
            }
            in_files = false;
            has_current = false;
            if (opens_block(value)) {
                return invalid;  // 顶层块（含块标量）不在读取范围内
            }
            if (key == "version") {
                has_version = true;
                version = strip_scalar(value);
            } else if (key == "releaseNotes") {
                notes = strip_scalar(value);
            } else if (key == "path") {
                legacy_path = strip_scalar(value);
            } else if (key == "sha512") {
                legacy_sha = strip_scalar(value);
            }
            // 其余顶层标量（releaseDate／sha256／stagingPercentage／…）跳过：
            // electron-builder 会加字段，读取面对未知标量宽容，对结构缺失严格。
            continue;
        }

        if (!in_files) {
            return invalid;  // 缩进内容不在 files 之下＝结构不认，宁可报错
        }
        std::string_view body = bare;
        bool starts_entry = false;
        if (body.front() == '-') {
            body = trim(body.substr(1));
            if (body.empty()) {
                return invalid;  // 裸 '-' 起的新条目（键在下一行）不在读取范围内
            }
            starts_entry = true;
        }
        const auto entry_colon = body.find(':');
        if (entry_colon == std::string_view::npos) {
            return invalid;
        }
        const auto entry_key = trim(body.substr(0, entry_colon));
        const auto entry_value = trim(body.substr(entry_colon + 1));
        if (opens_block(entry_value)) {
            return invalid;  // 条目内嵌套
        }
        if (starts_entry) {
            entries.push_back(YmlEntry{});
            has_current = true;
        }
        if (!has_current) {
            return invalid;  // 没有 '- ' 起始的悬空字段
        }
        auto& entry = entries.back();
        if (entry_key == "url") {
            entry.url = strip_scalar(entry_value);
        } else if (entry_key == "sha512") {
            entry.sha512 = strip_scalar(entry_value);
        } else if (entry_key == "size") {
            entry.size = strip_scalar(entry_value);
        }
        // 条目内未知标量（blockMapSize 等）忽略：多认一格不会漏产物。
    }

    if (entries.empty()) {
        // 旧形态（无 files[]）：顶层 path ＋ sha512 合成单格；缺一即视为读不懂这份清单。
        if (legacy_path.empty() || legacy_sha.empty()) {
            return invalid;
        }
        entries.push_back(YmlEntry{legacy_path, legacy_sha, {}});
    }
    if (!has_version || version.empty()) {
        return invalid;
    }
    auto parsed_version = parse_version(version);
    if (!parsed_version) {
        return invalid;  // 含预发布标记／段数不符：不属于三段版本模型
    }
    auto seq = electron_seq(*parsed_version);
    if (!seq) {
        return invalid;
    }

    std::string out;
    out.reserve(yml.size() + 128);
    out += "{\"schema\":";
    out += std::to_string(static_cast<int>(kManifestSchema));
    out += ",\"format\":";
    out += json::quote(kManifestFormat);
    out += ",\"version\":";
    out += json::quote(version);
    out += ",\"release_seq\":";
    out += std::to_string(*seq);
    if (!product.empty()) {
        out += ",\"product\":";
        out += json::quote(product);
    }
    if (!notes.empty()) {
        out += ",\"releaseNotes\":";
        out += json::quote(notes);
    }
    out += ",\"files\":[";
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const auto& entry = entries[i];
        if (entry.url.empty() || entry.sha512.empty()) {
            return invalid;  // 产物格缺 url／sha512＝没有可比对的下载证据
        }
        auto absolute = resolve_url(base_url, entry.url);
        if (!absolute) {
            return invalid;
        }
        auto digest = base64_decode(entry.sha512);
        if (!digest || digest->size() != 64) {
            return invalid;  // 摘要形态就地拦下，不带到下载阶段
        }
        std::uint64_t size = 0;
        if (!entry.size.empty()) {
            auto digits = parse_uint(entry.size);
            if (!digits) {
                return invalid;
            }
            size = *digits;
        }
        if (i != 0) {
            out += ",";
        }
        out += "{\"url\":";
        out += json::quote(*absolute);
        out += ",\"sha512\":";
        out += json::quote(entry.sha512);
        out += ",\"size\":";
        out += std::to_string(size);
        if (!platform.empty()) {
            out += ",\"platform\":";
            out += json::quote(platform);
        }
        if (!arch.empty()) {
            out += ",\"arch\":";
            out += json::quote(arch);
        }
        out += "}";
    }
    out += "]}";
    return out;
}

namespace {

class ElectronFeedSource final : public FeedSource {
   public:
    ElectronFeedSource(std::shared_ptr<HttpClient> client, ElectronFeedOptions options)
        : client_(std::move(client)), options_(std::move(options)) {}

    std::expected<std::string, UpdateError> fetch() override {
        // 不看 SecurityLevel 的 HTTPS 硬门：electron 清单没有签名，明文通道上「改清单」与
        // 「改包」无法区分，传输层是这份清单唯一的作者性证据。
        if (!url_is_https(options_.feed_url)) {
            return std::unexpected(UpdateError::InsecureTransport);
        }
        std::vector<HttpHeaderEntry> headers;
        if (!compose_request_headers(options_.feed_url, options_.headers, options_.auth,
                                     headers)) {
            return std::unexpected(UpdateError::AuthFailed);
        }
        auto response = client_->get(options_.feed_url, headers);
        if (!response) {
            return std::unexpected(response.error());
        }
        if (response->status != 200) {
            return std::unexpected(UpdateError::HttpStatus);
        }
        return electron_yml_to_v2_payload(response->body, options_.feed_url, options_.platform,
                                          options_.arch, options_.product);
    }

   private:
    std::shared_ptr<HttpClient> client_;
    ElectronFeedOptions options_;
};

}  // namespace

std::shared_ptr<FeedSource> make_electron_feed_source(std::shared_ptr<HttpClient> client,
                                                     ElectronFeedOptions options) {
    return std::make_shared<ElectronFeedSource>(std::move(client), std::move(options));
}

}  // namespace fns::updater
