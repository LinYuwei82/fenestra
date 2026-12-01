#include "plugin_host_io.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fns::kernel::detail {

std::uint32_t read_u32(const std::byte* p) noexcept {
    return static_cast<std::uint32_t>(
        static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
        (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24));
}

void FrameReader::append(std::span<const std::byte> bytes) {
    buffer_.insert(buffer_.end(), bytes.begin(), bytes.end());
}

std::optional<OwnedFrame> FrameReader::next() {
    if (failed_) {
        return std::nullopt;
    }
    const std::size_t available = buffer_.size() - offset_;
    if (available < ipc::kHeaderSize) {
        return std::nullopt;
    }

    const std::byte* head = buffer_.data() + offset_;
    if (read_u32(head) != ipc::kMagic) {
        failed_ = true;
        return std::nullopt;
    }
    const std::uint32_t method_len = read_u32(head + 12);
    const std::uint32_t payload_len = read_u32(head + 16);
    const std::uint64_t total =
        static_cast<std::uint64_t>(ipc::kHeaderSize) + method_len + payload_len;
    if (total > ipc::kMaxFrame) {
        failed_ = true;
        return std::nullopt;
    }
    if (available < total) {
        return std::nullopt;
    }

    const std::span<const std::byte> chunk(buffer_.data() + offset_,
                                           static_cast<std::size_t>(total));
    const auto decoded = ipc::decode(chunk);
    if (!decoded) {
        failed_ = true;
        return std::nullopt;
    }

    OwnedFrame frame;
    frame.type = decoded->type;
    frame.flags = decoded->flags;
    frame.id = decoded->id;
    frame.method.assign(decoded->method);
    frame.payload.assign(reinterpret_cast<const char*>(decoded->payload.data()),
                         decoded->payload.size());

    offset_ += static_cast<std::size_t>(total);
    compact();
    return frame;
}

void FrameReader::compact() {
    if (offset_ == buffer_.size()) {
        buffer_.clear();
        offset_ = 0;
        return;
    }
    // 半帧残留较少时整体搬移，避免 offset 长期增长。
    if (offset_ >= 64u * 1024u) {
        buffer_.erase(buffer_.begin(), buffer_.begin() + static_cast<std::ptrdiff_t>(offset_));
        offset_ = 0;
    }
}

std::vector<std::byte> encode_frame(ipc::FrameType type, std::uint32_t id, std::string_view method,
                                    std::string_view payload) {
    const ipc::FrameView view{
        type, 0, id, method,
        std::span<const std::byte>(reinterpret_cast<const std::byte*>(payload.data()),
                                   payload.size())};
    std::vector<std::byte> out(ipc::encoded_size(view));
    const auto written = ipc::encode(out, view);
    if (!written) {
        return {};
    }
    out.resize(static_cast<std::size_t>(*written));
    return out;
}

}  // namespace fns::kernel::detail
