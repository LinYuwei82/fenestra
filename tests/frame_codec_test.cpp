#include <array>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "fns/ipc/frame_codec.h"

namespace {

using fns::ipc::Errc;
using fns::ipc::FrameType;
using fns::ipc::FrameView;
using fns::ipc::decode;
using fns::ipc::encode;
using fns::ipc::encoded_size;

int g_failures = 0;

#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                  \
        }                                                                  \
    } while (false)

std::vector<std::byte> bytes_of(std::string_view text) {
    std::vector<std::byte> out(text.size());
    if (!text.empty()) {
        std::memcpy(out.data(), text.data(), text.size());
    }
    return out;
}

void set_u32(std::vector<std::byte>& buf, std::size_t offset, std::uint32_t value) {
    buf[offset + 0] = static_cast<std::byte>(value & 0xFFu);
    buf[offset + 1] = static_cast<std::byte>((value >> 8) & 0xFFu);
    buf[offset + 2] = static_cast<std::byte>((value >> 16) & 0xFFu);
    buf[offset + 3] = static_cast<std::byte>((value >> 24) & 0xFFu);
}

void test_round_trip() {
    const auto payload = bytes_of(R"({"path":"a.txt"})");
    FrameView frame{FrameType::Invoke, fns::ipc::kBinary | fns::ipc::kOneWay, 42u,
                    "read_file", payload};

    std::vector<std::byte> buffer(encoded_size(frame));
    auto written = encode(buffer, frame);
    CHECK(written.has_value());
    CHECK(written && *written == buffer.size());

    auto decoded = decode(buffer);
    CHECK(decoded.has_value());
    if (decoded) {
        CHECK(decoded->type == FrameType::Invoke);
        CHECK(decoded->flags == (fns::ipc::kBinary | fns::ipc::kOneWay));
        CHECK(decoded->id == 42u);
        CHECK(decoded->method == "read_file");
        CHECK(decoded->payload.size() == payload.size());
        CHECK(std::memcmp(decoded->payload.data(), payload.data(), payload.size()) == 0);
    }
}

void test_header_layout() {
    FrameView frame{FrameType::Response, 0, 7u, "x", {}};
    std::vector<std::byte> buffer(encoded_size(frame));
    auto written = encode(buffer, frame);
    CHECK(written.has_value());

    CHECK(static_cast<char>(buffer[0]) == 'F');
    CHECK(static_cast<char>(buffer[1]) == 'N');
    CHECK(static_cast<char>(buffer[2]) == 'S');
    CHECK(static_cast<char>(buffer[3]) == '1');
    CHECK(static_cast<std::uint8_t>(buffer[4]) == fns::ipc::kVersion);
    CHECK(static_cast<std::uint8_t>(buffer[5]) ==
          static_cast<std::uint8_t>(FrameType::Response));
    CHECK(static_cast<std::uint8_t>(buffer[12]) == 1u);  // method_len 小端
    CHECK(static_cast<std::uint8_t>(buffer[16]) == 0u);  // payload_len
}

void test_bad_magic() {
    FrameView frame{FrameType::Invoke, 0, 1u, "m", {}};
    std::vector<std::byte> buffer(encoded_size(frame));
    (void)encode(buffer, frame);
    buffer[0] = std::byte{0};
    auto decoded = decode(buffer);
    CHECK(!decoded.has_value());
    CHECK(decoded.error().code == Errc::BadMagic);
}

void test_unsupported_version() {
    FrameView frame{FrameType::Invoke, 0, 1u, "m", {}};
    std::vector<std::byte> buffer(encoded_size(frame));
    (void)encode(buffer, frame);
    buffer[4] = std::byte{2};
    auto decoded = decode(buffer);
    CHECK(!decoded.has_value());
    CHECK(decoded.error().code == Errc::UnsupportedVersion);
}

void test_invalid_type() {
    FrameView frame{FrameType::Invoke, 0, 1u, "m", {}};
    std::vector<std::byte> buffer(encoded_size(frame));
    (void)encode(buffer, frame);
    buffer[5] = std::byte{99};
    auto decoded = decode(buffer);
    CHECK(!decoded.has_value());
    CHECK(decoded.error().code == Errc::InvalidType);
}

void test_truncated() {
    FrameView frame{FrameType::Invoke, 0, 1u, "hello", {}};
    std::vector<std::byte> buffer(encoded_size(frame));
    (void)encode(buffer, frame);

    auto short_input = std::span<const std::byte>(buffer.data(), 10);
    auto decoded = decode(short_input);
    CHECK(!decoded.has_value());
    CHECK(decoded.error().code == Errc::Truncated);
}

void test_declared_length_exceeds_buffer() {
    std::vector<std::byte> buffer(fns::ipc::kHeaderSize, std::byte{0});
    set_u32(buffer, 0, fns::ipc::kMagic);
    buffer[4] = std::byte{fns::ipc::kVersion};
    buffer[5] = std::byte{static_cast<std::uint8_t>(FrameType::Invoke)};
    set_u32(buffer, 12, 5u);  // method_len = 5，但缓冲区根本没有方法名
    auto decoded = decode(buffer);
    CHECK(!decoded.has_value());
    CHECK(decoded.error().code == Errc::Truncated);
}

void test_buffer_too_small() {
    const auto payload = bytes_of("payload");
    FrameView frame{FrameType::Invoke, 0, 1u, "method", payload};
    std::vector<std::byte> buffer(encoded_size(frame) - 1);
    auto written = encode(buffer, frame);
    CHECK(!written.has_value());
    CHECK(written.error().code == Errc::BufferTooSmall);
}

void test_frame_too_large() {
    const std::span<const std::byte> huge(
        static_cast<const std::byte*>(nullptr),
        static_cast<std::size_t>(fns::ipc::kMaxFrame) + 1u);
    FrameView frame{FrameType::Invoke, 0, 1u, "", huge};
    std::vector<std::byte> buffer;
    auto written = encode(buffer, frame);
    CHECK(!written.has_value());
    CHECK(written.error().code == Errc::FrameTooLarge);
}

void test_empty_fields() {
    FrameView frame{FrameType::Hello, 0, 0u, "", {}};
    std::vector<std::byte> buffer(encoded_size(frame));
    auto written = encode(buffer, frame);
    CHECK(written.has_value());
    CHECK(written && *written == fns::ipc::kHeaderSize);

    auto decoded = decode(buffer);
    CHECK(decoded.has_value());
    if (decoded) {
        CHECK(decoded->type == FrameType::Hello);
        CHECK(decoded->method.empty());
        CHECK(decoded->payload.empty());
        CHECK(decoded->id == 0u);
    }
}

}  // namespace

int main() {
    test_round_trip();
    test_header_layout();
    test_bad_magic();
    test_unsupported_version();
    test_invalid_type();
    test_truncated();
    test_declared_length_exceeds_buffer();
    test_buffer_too_small();
    test_frame_too_large();
    test_empty_fields();

    if (g_failures == 0) {
        std::printf("frame_codec_test: ALL PASS\n");
        return 0;
    }
    std::fprintf(stderr, "frame_codec_test: %d failure(s)\n", g_failures);
    return 1;
}
