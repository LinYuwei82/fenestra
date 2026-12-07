// #12 WP-A：帧编解码 / base64 / cmdgen 解析的共享 fuzz 夹具。
// 首字节选目标面，其余为不可信输入；libFuzzer 入口与 seed 回放共用本夹具，
// 保证「nightly 找 crash」与「CI 回归语料」走同一条代码路径。
#pragma once

#include <cstddef>
#include <cstdint>

namespace fns::fuzz {

// 目标面选择子（seed 文件首字节）。
inline constexpr std::uint8_t kTargetFrameDecode = 0;
inline constexpr std::uint8_t kTargetTextChannel = 1;
inline constexpr std::uint8_t kTargetCmdgenParse = 2;
// 续传判定面：Content-Range 解析（服务端可控输入，误判代价是把坏前缀拼进成品）。
inline constexpr std::uint8_t kTargetContentRange = 3;

// 不变量违例位（run_once 返回的掩码）。
inline constexpr std::uint32_t kEncodeRoundTripMismatch = 1u << 0;
inline constexpr std::uint32_t kReDecodeFailed = 1u << 1;
inline constexpr std::uint32_t kFieldMismatch = 1u << 2;
inline constexpr std::uint32_t kUnknownTarget = 1u << 3;
inline constexpr std::uint32_t kRangeInvariantBroken = 1u << 4;

// 处理一条 fuzz 输入：data[0]=目标面，data[1..)=不可信负载。
// 返回不变量违例位掩码，0 表示通过（crash/UB 由 sanitizer 直接终止进程）。
std::uint32_t run_once(const std::uint8_t* data, std::size_t size);

}  // namespace fns::fuzz
