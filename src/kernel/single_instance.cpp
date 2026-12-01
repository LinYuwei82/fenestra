#include "fns/kernel/single_instance.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "single_instance_channel.h"

namespace fns::kernel {

namespace detail {
namespace {

void append_u32(std::string& out, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) {
        out.push_back(static_cast<char>((value >> shift) & 0xFF));
    }
}

std::uint32_t read_u32(const char* data) {
    std::uint32_t value = 0;
    for (int index = 3; index >= 0; --index) {
        value = (value << 8) | static_cast<unsigned char>(data[index]);
    }
    return value;
}

}  // namespace

std::string sanitized_instance_id(std::string_view app_id) {
    std::string out(app_id);
    for (char& c : out) {
        const bool safe = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                          (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        if (!safe) {
            c = '_';
        }
    }
    return out;
}

bool encode_instance_message(const InstanceCommandLine& args, std::string& out) {
    std::string body;
    for (const std::string& arg : args) {
        body += arg;
        body.push_back('\0');
    }
    if (body.size() > kMaxInstancePayload) {
        return false;
    }
    out.clear();
    out.reserve(body.size() + 4);
    append_u32(out, static_cast<std::uint32_t>(body.size()));
    out += body;
    return true;
}

InstanceCommandLine decode_instance_message(std::string_view body) {
    InstanceCommandLine args;
    std::size_t start = 0;
    for (std::size_t i = 0; i < body.size(); ++i) {
        if (body[i] != '\0') {
            continue;
        }
        args.emplace_back(body.substr(start, i - start));
        start = i + 1;
    }
    if (start < body.size()) {
        args.emplace_back(body.substr(start));
    }
    return args;
}

}  // namespace detail

class SingleInstance::Impl {
   public:
    explicit Impl(std::string_view app_id)
        : enabled_(!app_id.empty()), channel_(detail::make_instance_channel(app_id)) {}

    InstanceState acquire() {
        if (attempted_) {
            return state_;
        }
        attempted_ = true;
        state_ = enabled_ ? channel_->acquire() : InstanceState::Disabled;
        return state_;
    }

    bool is_primary() const noexcept { return state_ == InstanceState::Primary; }

    bool listen(std::function<void(InstanceCommandLine)> handler) {
        if (state_ != InstanceState::Primary || listener_started_) {
            return false;
        }
        if (!channel_->listen(std::move(handler))) {
            return false;
        }
        listener_started_ = true;
        return true;
    }

    bool forward(const InstanceCommandLine& args) const { return channel_->forward(args); }

   private:
    bool enabled_ = false;
    bool attempted_ = false;
    InstanceState state_ = InstanceState::Disabled;
    bool listener_started_ = false;
    std::unique_ptr<detail::InstanceChannel> channel_;
};

SingleInstance::SingleInstance(std::string_view app_id) : impl_(std::make_unique<Impl>(app_id)) {}

SingleInstance::~SingleInstance() = default;

InstanceState SingleInstance::acquire() { return impl_->acquire(); }

bool SingleInstance::is_primary() const noexcept { return impl_->is_primary(); }

bool SingleInstance::listen(std::function<void(InstanceCommandLine)> handler) {
    return impl_->listen(std::move(handler));
}

bool SingleInstance::forward(const InstanceCommandLine& args) const { return impl_->forward(args); }

}  // namespace fns::kernel
