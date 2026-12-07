#include "fuzz_harness.h"

#include <algorithm>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "cmdgen/parser.h"
#include "fns/ipc/base64.h"
#include "fns/ipc/frame_codec.h"
#include "fns/kernel/http_range.h"

namespace fns::fuzz {
namespace {

bool views_equal(const fns::ipc::FrameView& a, const fns::ipc::FrameView& b) {
    return a.type == b.type && a.flags == b.flags && a.id == b.id && a.method == b.method &&
           a.payload.size() == b.payload.size() &&
           (a.payload.empty() || std::equal(a.payload.begin(), a.payload.end(), b.payload.begin()));
}

// 帧字节流面：解码成功则要求「encode → decode」闭环回到同一视图。
std::uint32_t check_frame_decode(std::span<const std::byte> in) {
    const auto dec = fns::ipc::decode(in);
    if (!dec) {
        return 0;
    }
    std::vector<std::byte> buffer(fns::ipc::encoded_size(*dec));
    const auto written = fns::ipc::encode(buffer, *dec);
    if (!written || *written != buffer.size()) {
        return kEncodeRoundTripMismatch;
    }
    const auto again = fns::ipc::decode(std::span<const std::byte>(buffer.data(), buffer.size()));
    if (!again) {
        return kReDecodeFailed;
    }
    return views_equal(*dec, *again) ? 0u : kFieldMismatch;
}

// WebView 文本通道面：base64 → decode，与 ipc_bridge::handle 同路径。
// 解码成功则要求「规范化重编码（encode+base64_encode）后再解」字段逐项相等。
std::uint32_t check_text_channel(std::string_view text) {
    const auto bytes = fns::ipc::base64_decode(text);
    if (!bytes) {
        return 0;
    }
    std::uint32_t mask = check_frame_decode(std::span<const std::byte>(bytes->data(), bytes->size()));
    if (mask != 0) {
        return mask;
    }
    const auto dec = fns::ipc::decode(*bytes);
    if (!dec) {
        return 0;
    }
    std::vector<std::byte> buffer(fns::ipc::encoded_size(*dec));
    const auto written = fns::ipc::encode(buffer, *dec);
    if (!written) {
        return kEncodeRoundTripMismatch;
    }
    const std::string canonical =
        fns::ipc::base64_encode(std::span<const std::byte>(buffer.data(), *written));
    const auto round_bytes = fns::ipc::base64_decode(canonical);
    if (!round_bytes) {
        return kReDecodeFailed;
    }
    const auto again = fns::ipc::decode(*round_bytes);
    if (!again) {
        return kReDecodeFailed;
    }
    return views_equal(*dec, *again) ? 0u : kFieldMismatch;
}

std::uint32_t check_cmdgen_parse(std::string_view source) {
    // cmdgen 是构建期解析器，判据只有一条：任意输入不得崩溃/触发 UB。
    // 不对 AST 内容加断言，避免与 parser 真实契约不符造成假红。
    (void)fns::cmdgen::parse_module(source);
    return 0;
}

// Content-Range 解析面（#12 续传判定）：任意输入不得崩溃；解析成功则要求区间自洽，
// 且「按解析结果重编码再解析」逐字段相等——回环不稳＝206 判定会随往返漂移。
std::uint32_t check_content_range(std::string_view text) {
    const auto parsed = fns::kernel::parse_content_range(text);
    if (!parsed) {
        return 0;  // 拒绝即安全：调用方据此回退全量重下。
    }
    if (parsed->start > parsed->end) {
        return kRangeInvariantBroken;
    }
    if (parsed->total_known && (parsed->end >= parsed->total || parsed->start >= parsed->total)) {
        return kRangeInvariantBroken;
    }
    const std::string canonical = "bytes " + std::to_string(parsed->start) + "-" +
                                  std::to_string(parsed->end) +
                                  (parsed->total_known ? "/" + std::to_string(parsed->total)
                                                       : "/*");
    const auto again = fns::kernel::parse_content_range(canonical);
    if (!again) {
        return kRangeInvariantBroken;
    }
    return (again->start == parsed->start && again->end == parsed->end &&
            again->total_known == parsed->total_known && again->total == parsed->total)
               ? 0u
               : kRangeInvariantBroken;
}

}  // namespace

std::uint32_t run_once(const std::uint8_t* data, std::size_t size) {
    if (size == 0) {
        return 0;
    }
    const std::uint8_t target = data[0];
    const std::uint8_t* payload = data + 1;
    const std::size_t payload_size = size - 1;
    const std::span<const std::byte> bytes(reinterpret_cast<const std::byte*>(payload), payload_size);
    const std::string_view text(reinterpret_cast<const char*>(payload), payload_size);

    switch (target) {
        case kTargetFrameDecode:
            return check_frame_decode(bytes);
        case kTargetTextChannel:
            return check_text_channel(text);
        case kTargetCmdgenParse:
            return check_cmdgen_parse(text);
        case kTargetContentRange:
            return check_content_range(text);
        default:
            return kUnknownTarget;
    }
}

}  // namespace fns::fuzz
