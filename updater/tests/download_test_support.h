#pragma once
// WP-4 下载层用例的公共桩：脚本化网络、进度记录器与临时目录。两个下载 TU（续传回退面／
// 校验与命名面）共用同一份桩，保证「Fake 按真实通道语义发 on_head、非 2xx 零交付」只写一次。
// 桩覆写 get_stream 而非依赖 HttpClient 的退回实现：退回路径带不了 Range 请求头。
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base64.h"
#include "fns/crypto/sha512.h"
#include "fns/updater/download.h"
#include "fns/updater/http.h"
#include "fns/updater/manifest.h"

namespace fns_dl_test {

inline constexpr std::size_t kPkgLen = 16;
inline const std::string kUrl = "https://example.test/releases/app-1.0.0.dmg";

using Digest = std::array<std::byte, fns::crypto::kSha512DigestSize>;
using fns::updater::Artifact;
using fns::updater::HttpClient;
using fns::updater::HttpHeaderEntry;
using fns::updater::HttpResponse;
using fns::updater::StreamRequest;
using fns::updater::UpdateError;
using fns::updater::UpdateInfo;

inline std::span<const std::byte> bytes_of(std::string_view text) {
    return std::span<const std::byte>(reinterpret_cast<const std::byte*>(text.data()), text.size());
}

inline std::string read_file(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return {};
    }
    return std::string((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
}

inline void write_file(const std::filesystem::path& path, std::string_view data) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
}

// 包体＝可复现字节序列；salt 改变内容但不改长度，用来造「长度对、摘要不对」的包。
inline std::string pattern(std::size_t n, std::uint64_t salt = 0) {
    std::string text;
    text.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        text[i] = static_cast<char>((i * 31 + 7 + salt) & 0xFF);
    }
    return text;
}

inline Digest digest_of(std::string_view text) {
    return fns::crypto::sha512(bytes_of(text));
}

// 清单摘要格＝SHA-512 摘要的 base64（与 latest.yml 同形），不是包体本身。
inline std::string b64_digest_of(std::string_view text) {
    const Digest digest = digest_of(text);
    return fns::updater::base64_encode(std::span<const std::byte>(digest));
}

// 下载器给 partial 打的寻址标签＝摘要前 6 字节的十六进制（12 位）。
inline std::string digest_hex6(std::string_view text) {
    static constexpr char kDigits[] = "0123456789abcdef";
    const Digest digest = digest_of(text);
    std::string out;
    for (std::size_t i = 0; i < 6; ++i) {
        const auto value = static_cast<unsigned char>(digest[i]);
        out.push_back(kDigits[value >> 4]);
        out.push_back(kDigits[value & 0x0F]);
    }
    return out;
}

inline std::vector<std::filesystem::path>& temp_dirs() {
    static std::vector<std::filesystem::path> dirs;
    return dirs;
}

inline std::filesystem::path temp_dir(std::string_view tag) {
    static std::uint64_t seq = 0;
    const auto nonce = static_cast<unsigned long long>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const std::filesystem::path dir = std::filesystem::temp_directory_path() /
                                      ("fns-dl-" + std::string(tag) + "-" + std::to_string(nonce) +
                                       "-" + std::to_string(++seq));
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    temp_dirs().push_back(dir);
    return dir;
}

inline void cleanup_temp_dirs() {
    for (const auto& dir : temp_dirs()) {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
    temp_dirs().clear();
}

// 目录里的 .partial 残留数：断点回退是否清盘，只看这一个可观测量。
inline int partial_count(const std::filesystem::path& dir) {
    int count = 0;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (entry.is_regular_file() &&
            entry.path().filename().string().find(".partial") != std::string::npos) {
            ++count;
        }
    }
    return count;
}

// partial 当前字节数（文件不存在按 0 计）：在「发起第二轮请求」那一刻取，量的是
// 坏前缀有没有被带进新档——下载器总是先截断重开再发请求，故回退正确时恒为 0。
inline std::uint64_t partial_bytes(const std::filesystem::path& path) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    return ec ? 0 : static_cast<std::uint64_t>(size);
}

struct Reply {
    int status = 200;
    std::vector<HttpHeaderEntry> headers;
    std::string body;
    std::size_t chunk = 0;             // 0＝整块交付
    bool net_error = false;            // 以 error 收尾（连接级失败），与状态码失败分开
    UpdateError error = UpdateError::Network;
};

struct Seen {
    std::string url;
    std::string range;  // 空＝本轮没带 Range
};

// 用例侧的应答构造器：让每条脚本保持一行，回退判定读起来才是「状态码＋回显」而不是初始化列表。
inline Reply full(std::string body, std::size_t chunk = 0) {
    Reply reply;
    reply.body = std::move(body);
    reply.chunk = chunk;
    return reply;
}

inline Reply ranged(std::string echo, std::string body, std::size_t chunk = 0) {
    Reply reply;
    reply.status = 206;
    reply.headers.push_back({"Content-Range", std::move(echo)});
    reply.body = std::move(body);
    reply.chunk = chunk;
    return reply;
}

inline Reply status_only(int code, std::string body = {}) {
    Reply reply;
    reply.status = code;
    reply.body = std::move(body);
    return reply;
}

inline Reply net_failure(UpdateError error = UpdateError::Network) {
    Reply reply;
    reply.net_error = true;
    reply.error = error;
    return reply;
}

class FakeClient final : public HttpClient {
   public:
    std::expected<HttpResponse, UpdateError> get(std::string_view) override {
        ++get_calls;  // 下载层只该走流式面：非零即契约破坏
        return std::unexpected(UpdateError::Network);
    }

    std::expected<void, UpdateError> get_stream(const StreamRequest& request,
                                                const fns::updater::HttpChunkSink& sink,
                                                std::stop_token) override {
        const std::size_t index = requests.size();
        Seen seen;
        seen.url = request.url;
        for (const auto& header : request.headers) {
            if (header.name == "Range") {
                seen.range = header.value;
            }
        }
        requests.push_back(seen);
        if (on_request) {
            on_request(index, seen);
        }
        const Reply& reply = index < replies.size() ? replies[index] : replies.back();
        ++head_calls;
        if (request.on_head) {
            request.on_head(reply.status, reply.headers);
        }
        if (reply.net_error) {
            return std::unexpected(reply.error);
        }
        if (reply.status < 200 || reply.status > 299) {
            return std::unexpected(UpdateError::HttpStatus);
        }
        const std::size_t step = reply.chunk == 0 ? reply.body.size() : reply.chunk;
        std::size_t off = 0;
        while (off < reply.body.size()) {
            const std::size_t len = std::min(step, reply.body.size() - off);
            if (on_sink) {
                on_sink(sink_calls);
            }
            ++sink_calls;
            if (!sink(bytes_of(std::string_view(reply.body).substr(off, len)))) {
                return std::unexpected(UpdateError::Cancelled);
            }
            // 只累计「被接收方收下」的字节：回显不符时下载层应在首块就拒收，
            // 故这个量把「本段作废」与「最后靠摘要兜住」区分开（后者同样能出正确成品）。
            delivered += len;
            off += len;
        }
        return {};
    }

    std::vector<Reply> replies;
    std::vector<Seen> requests;
    int get_calls = 0;
    int head_calls = 0;
    int sink_calls = 0;
    std::size_t delivered = 0;
    std::function<void(std::size_t, const Seen&)> on_request;
    std::function<void(std::size_t)> on_sink;
};

struct Progress {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> events;

    fns::updater::DownloadProgress sink() {
        return [this](std::uint64_t received, std::uint64_t total) {
            events.emplace_back(received, total);
        };
    }

    // 终态上报次数＝received 达到声明体积的事件数（total==0 无从判定，不计）。
    int terminal(std::uint64_t total) const {
        int count = 0;
        for (const auto& event : events) {
            if (total != 0 && event.first >= total) {
                ++count;
            }
        }
        return count;
    }

    bool monotonic() const {
        for (std::size_t i = 1; i < events.size(); ++i) {
            if (events[i].first < events[i - 1].first) {
                return false;
            }
        }
        return true;
    }
};

inline UpdateInfo info_of(Artifact artifact) {
    UpdateInfo info;
    info.artifacts.push_back(std::move(artifact));
    return info;
}

inline UpdateInfo make_info(std::string_view url, std::string_view package,
                            std::uint64_t declared, std::string platform = "macos",
                            std::string arch = "x64") {
    return info_of(Artifact{std::string(url), b64_digest_of(package), declared, std::move(platform),
                            std::move(arch)});
}

}  // namespace fns_dl_test
