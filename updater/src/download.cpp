// v2 下载层：流式落盘＋SHA-512 边下边算＋断点续传，以及裁决 B 的四类回退。
// 顺序纪律：本文件只在清单已过信任根之后被调用，自身不解析清单、不判定版本。
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include "base64.h"
#include "fns/crypto/sha512.h"
#include "fns/kernel/http_range.h"
#include "fns/updater/download.h"
#include "fns/updater/pkg_sign.h"

namespace fns::updater {
namespace {

using Digest = std::array<std::byte, fns::crypto::kSha512DigestSize>;

// 一轮最多两次：首轮可按盘上前缀发 Range，回退档一律无 Range 全量。
constexpr std::size_t kMaxAttempts = 2;

std::string hex_of(std::span<const std::byte> bytes) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (const auto byte : bytes) {
        const auto value = static_cast<unsigned char>(byte);
        out.push_back(kDigits[value >> 4]);
        out.push_back(kDigits[value & 0x0F]);
    }
    return out;
}

// URL 末段＝落盘名：先剥 query/fragment，再把路径分隔与保留字符换成下划线。
// 名称只影响可读性，唯一性由摘要前缀保证，故此处宁可退化也不接受可疑名字。
std::string artifact_filename(std::string_view url) {
    std::string_view tail = url;
    for (const char cut : {'?', '#'}) {
        const std::size_t pos = tail.find(cut);
        if (pos != std::string_view::npos) {
            tail = tail.substr(0, pos);
        }
    }
    const std::size_t slash = tail.find_last_of("/\\");
    if (slash != std::string_view::npos) {
        tail = tail.substr(slash + 1);
    }
    std::string name;
    name.reserve(tail.size());
    for (const char raw : tail) {
        const auto c = static_cast<unsigned char>(raw);
        const bool forbidden = c < 0x20 || c == 0x7F || raw == '/' || raw == '\\' || raw == ':' ||
                               raw == '*' || raw == '?' || raw == '"' || raw == '<' || raw == '>' ||
                               raw == '|';
        name.push_back(forbidden ? '_' : raw);
    }
    if (name.empty() || name == "." || name == "..") {
        return "update.bin";
    }
    return name;
}

// 盘上已有字节数；文件不存在＝0（首次下载），读取失败按 0 处理（后续以写打开的结果为准）。
std::uint64_t existing_size(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
        return 0;
    }
    const auto size = std::filesystem::file_size(path, ec);
    return ec ? 0 : static_cast<std::uint64_t>(size);
}

// 把已落盘的前缀喂进摘要：续传的正确性依赖「哈希覆盖整包」，而不是只覆盖新下的一段。
bool feed_prefix(const std::filesystem::path& path, std::uint64_t bytes, fns::crypto::Sha512& hasher,
                 std::uint64_t& fed) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return false;
    }
    fed = 0;
    std::vector<char> buffer(64 * 1024);
    while (fed < bytes) {
        const std::uint64_t want = bytes - fed;
        const std::size_t chunk =
            static_cast<std::size_t>(want < buffer.size() ? want : buffer.size());
        input.read(buffer.data(), static_cast<std::streamsize>(chunk));
        const std::streamsize got = input.gcount();
        if (got <= 0) {
            return false;
        }
        hasher.update(std::span<const std::byte>(reinterpret_cast<const std::byte*>(buffer.data()),
                                                 static_cast<std::size_t>(got)));
        fed += static_cast<std::uint64_t>(got);
    }
    return true;
}

void remove_quietly(const std::filesystem::path& path) {
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

}  // namespace

UpdateDownloader::UpdateDownloader(std::shared_ptr<HttpClient> client,
                                   std::filesystem::path download_dir, DownloadPolicy policy)
    : client_(client ? std::move(client) : make_system_http_client()),
      download_dir_(std::move(download_dir)),
      policy_(std::move(policy)) {}

std::filesystem::path UpdateDownloader::partial_path(const Artifact& artifact) const {
    const auto decoded = base64_decode(artifact.sha512_b64);
    // 摘要非法时不给「按内容寻址」的名字（那样两个坏值会撞同一文件），退回 URL 名＋固定标记。
    std::string tag = decoded.has_value() && decoded->size() == fns::crypto::kSha512DigestSize
                          ? hex_of(std::span<const std::byte>(decoded->data(), 6))
                          : std::string("invalid");
    return download_dir_ / (artifact_filename(artifact.url) + "." + tag + ".partial");
}

std::expected<DownloadResult, UpdateError> UpdateDownloader::download(
    const UpdateInfo& info, std::string_view platform, std::string_view arch,
    const DownloadProgress& progress, std::stop_token stop) const {
    if (stop.stop_requested()) {
        return std::unexpected(UpdateError::Cancelled);
    }
    const auto artifact = select_artifact(info, platform, arch);
    if (!artifact) {
        return std::unexpected(UpdateError::InvalidManifest);  // 无适配产物＝不猜包
    }
    const auto expected_bytes = base64_decode(artifact->sha512_b64);
    if (!expected_bytes || expected_bytes->size() != fns::crypto::kSha512DigestSize) {
        return std::unexpected(UpdateError::InvalidManifest);  // 摘要长度不对＝清单不合法
    }
    Digest expected{};
    std::copy(expected_bytes->begin(), expected_bytes->end(), expected.begin());
    const std::uint64_t declared = artifact->size;

    std::error_code ec;
    std::filesystem::create_directories(download_dir_, ec);
    if (ec) {
        return std::unexpected(UpdateError::IoError);
    }
    const std::filesystem::path partial = partial_path(*artifact);
    const std::filesystem::path final_path = download_dir_ / artifact_filename(artifact->url);

    // 成品已改名落盘后的唯一出口：先过包体证据，不过＝删掉成品且不报「已完成」。
    // 进度终态也排在这里，保证「received==total 的上报」与「成品可安装」同真同假。
    const auto finish = [&](std::uint64_t bytes,
                            const Digest& digest) -> std::expected<DownloadResult, UpdateError> {
        auto trusted = verify_package_trust(final_path, policy_.trust);
        if (!trusted) {
            remove_quietly(final_path);
            return std::unexpected(trusted.error());
        }
        if (progress) {
            progress(bytes, declared);
        }
        return DownloadResult{final_path, bytes, digest};
    };

    // 盘上前缀已足量：不联网，先按成品校验（命中即完成，不命中即删掉重下）。
    std::uint64_t prefix = existing_size(partial);
    if (declared != 0 && prefix >= declared) {
        fns::crypto::Sha512 hasher;
        std::uint64_t fed = 0;
        if (feed_prefix(partial, declared, hasher, fed)) {
            const Digest digest = hasher.finish();
            if (digest == expected) {
                std::filesystem::rename(partial, final_path, ec);
                if (ec) {
                    return std::unexpected(UpdateError::IoError);
                }
                return finish(declared, digest);
            }
        }
        remove_quietly(partial);
        prefix = 0;
    }

    for (std::size_t attempt = 0; attempt < kMaxAttempts; ++attempt) {
        if (stop.stop_requested()) {
            return std::unexpected(UpdateError::Cancelled);
        }
        const bool use_range = attempt == 0 && prefix > 0;
        const std::uint64_t resume_from = use_range ? prefix : 0;

        fns::crypto::Sha512 hasher;
        std::uint64_t written = 0;
        std::uint64_t fed = 0;
        if (use_range && !feed_prefix(partial, resume_from, hasher, fed)) {
            // 前缀读不出来＝续传无从校验，删掉走全量。
            remove_quietly(partial);
            prefix = 0;
            continue;
        }
        written = fed;

        std::ofstream out(partial, use_range ? (std::ios::binary | std::ios::app)
                                             : (std::ios::binary | std::ios::trunc));
        if (!out) {
            return std::unexpected(UpdateError::IoError);
        }

        int head_status = 0;
        bool abandon_resume = false;  // 回显不符／416／服务端忽略 Range 后无法续用＝转全量
        bool io_failure = false;
        bool truncated_to_full = false;

        if (policy_.require_https && !url_is_https(artifact->url)) {
            return std::unexpected(UpdateError::InsecureTransport);
        }
        StreamRequest request{artifact->url};
        if (!compose_request_headers(artifact->url, policy_.headers, policy_.auth, request.headers)) {
            return std::unexpected(UpdateError::AuthFailed);
        }
        if (use_range) {
            request.headers.push_back({"Range", "bytes=" + std::to_string(resume_from) + "-"});
        }
        request.on_head = [&](int status, const std::vector<HttpHeaderEntry>& headers) {
            head_status = status;
            if (!use_range || status < 200 || status > 299) {
                return;  // 全量档无需判定；非 2xx 由 get_stream 侧报错。
            }
            if (status == 200) {
                // 裁决 B①：服务端忽略 Range 回整包＝已交付的字节作废，就地转为全量重写。
                out.close();
                std::ofstream reset(partial, std::ios::binary | std::ios::trunc);
                if (!reset) {
                    io_failure = true;
                    abandon_resume = true;
                    return;
                }
                out.swap(reset);
                hasher.reset();
                written = 0;
                truncated_to_full = true;
                return;
            }
            if (status != 206) {
                abandon_resume = true;  // 意外 2xx＝不按其语义写盘
                return;
            }
            // 裁决 B②：206 回显必须逐条对上（起点＝盘上长度；已知 total 必须＝清单 size）。
            const std::string* echo = fns::kernel::find_header(headers, "Content-Range");
            const auto parsed = echo == nullptr ? std::optional<fns::kernel::ContentRange>{}
                                                : fns::kernel::parse_content_range(*echo);
            if (!parsed) {
                abandon_resume = true;
            } else if (parsed->start != resume_from) {
                abandon_resume = true;
            } else if (parsed->total_known && declared != 0 && parsed->total != declared) {
                abandon_resume = true;  // total 与清单不符＝服务端给的不是这个包
            }
        };

        const HttpChunkSink sink = [&](std::span<const std::byte> chunk) {
            if (abandon_resume || stop.stop_requested()) {
                return false;
            }
            out.write(reinterpret_cast<const char*>(chunk.data()),
                      static_cast<std::streamsize>(chunk.size()));
            if (!out) {
                io_failure = true;
                return false;
            }
            hasher.update(chunk);
            written += static_cast<std::uint64_t>(chunk.size());
            // 终态（写满声明体积）延后到校验通过之后发，这里只发过程量。
            if (progress && !(declared != 0 && written >= declared)) {
                progress(written, declared);
            }
            return true;
        };

        auto streamed = client_->get_stream(request, sink, stop);
        out.flush();
        const bool was_open = out.is_open();
        out.close();
        if (io_failure || !was_open) {
            remove_quietly(partial);
            return std::unexpected(UpdateError::IoError);
        }
        if (abandon_resume) {
            // ②③：这次传输的字节不能与盘上前缀拼接，整段作废重下。
            remove_quietly(partial);
            prefix = 0;
            if (attempt + 1 < kMaxAttempts) {
                continue;
            }
            return std::unexpected(UpdateError::Network);
        }
        if (!streamed) {
            if (streamed.error() == UpdateError::HttpStatus && head_status == 416 && use_range) {
                // 裁决 B③：416＝偏移越界，盘上前缀不可信（长度与声明不符已在上文排除）。
                remove_quietly(partial);
                prefix = 0;
                if (attempt + 1 < kMaxAttempts) {
                    continue;
                }
                return std::unexpected(UpdateError::HttpStatus);
            }
            // 取消／网络失败＝保留可用前缀，下次继续续传（这是断点续传的全部意义）。
            return std::unexpected(streamed.error());
        }

        if (declared != 0 && written != declared) {
            // 裁决 B④：体积对不上＝整包不可信，删 partial（续传档下＝前缀本身坏了）。
            remove_quietly(partial);
            if (use_range || truncated_to_full) {
                prefix = 0;
                if (attempt + 1 < kMaxAttempts) {
                    continue;
                }
            }
            return std::unexpected(UpdateError::SizeMismatch);
        }
        const Digest digest = hasher.finish();
        if (digest != expected) {
            remove_quietly(partial);
            if (use_range || truncated_to_full) {
                prefix = 0;
                if (attempt + 1 < kMaxAttempts) {
                    continue;
                }
            }
            return std::unexpected(UpdateError::HashMismatch);
        }

        std::filesystem::rename(partial, final_path, ec);
        if (ec) {
            return std::unexpected(UpdateError::IoError);
        }
        return finish(written, digest);
    }
    return std::unexpected(UpdateError::Network);
}

}  // namespace fns::updater
