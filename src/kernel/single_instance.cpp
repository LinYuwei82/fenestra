#include "fns/kernel/single_instance.h"

#include <string>
#include <string_view>
#include <utility>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include <filesystem>
#endif

namespace fns::kernel {
namespace {

#if defined(_WIN32)
std::wstring utf8_to_wide(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    const int size =
        MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0) {
        return {};
    }
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), size);
    return wide;
}
#endif

}  // namespace

class SingleInstance::Impl {
   public:
    explicit Impl(std::string_view app_id) : app_id_(app_id) {}

    ~Impl() {
#if defined(_WIN32)
        if (handle_ != nullptr) {
            CloseHandle(handle_);
            handle_ = nullptr;
        }
#else
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
#endif
    }

    InstanceState acquire() {
        if (attempted_) {
            return state_;
        }
        attempted_ = true;
        state_ = try_acquire();
        return state_;
    }

    bool is_primary() const noexcept { return state_ == InstanceState::Primary; }

   private:
    InstanceState try_acquire() {
#if defined(_WIN32)
        const std::wstring name = L"Local\\Fenestra." + utf8_to_wide(app_id_);
        HANDLE handle = CreateMutexW(nullptr, FALSE, name.c_str());
        if (handle == nullptr) {
            return InstanceState::Failed;
        }
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            CloseHandle(handle);
            return InstanceState::Secondary;
        }
        handle_ = handle;
        return InstanceState::Primary;
#else
        std::error_code ec;
        const std::filesystem::path path =
            std::filesystem::temp_directory_path(ec) / ("fenestra-" + app_id_ + ".lock");
        const int fd = ::open(path.c_str(), O_CREAT | O_RDWR, 0600);
        if (fd < 0) {
            return InstanceState::Failed;
        }
        if (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
            ::close(fd);
            return InstanceState::Secondary;
        }
        fd_ = fd;
        return InstanceState::Primary;
#endif
    }

    std::string app_id_;
    bool attempted_ = false;
    InstanceState state_ = InstanceState::Failed;
#if defined(_WIN32)
    HANDLE handle_ = nullptr;
#else
    int fd_ = -1;
#endif
};

SingleInstance::SingleInstance(std::string_view app_id) : impl_(std::make_unique<Impl>(app_id)) {}

SingleInstance::~SingleInstance() = default;

InstanceState SingleInstance::acquire() { return impl_->acquire(); }

bool SingleInstance::is_primary() const noexcept { return impl_->is_primary(); }

}  // namespace fns::kernel
