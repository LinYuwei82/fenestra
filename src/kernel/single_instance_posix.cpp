#include <fcntl.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <thread>

#include "single_instance_channel.h"

namespace fns::kernel::detail {
namespace {

int send_flags() {
#if defined(MSG_NOSIGNAL)
    return MSG_NOSIGNAL;
#else
    return 0;
#endif
}

// exec 后旧实例生命周期终结（updater relaunch 用 execl 替换映像）：锁与监听
// fd 必须不跨 exec，否则新映像继承 flock 会误判 Secondary 而静默退出。
void set_cloexec(const int fd) { (void)::fcntl(fd, F_SETFD, FD_CLOEXEC); }

bool write_all(int fd, std::string_view data) {
    std::size_t offset = 0;
    while (offset < data.size()) {
        const ssize_t written =
            ::send(fd, data.data() + offset, data.size() - offset, send_flags());
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (written == 0) {
            return false;
        }
        offset += static_cast<std::size_t>(written);
    }
    return true;
}

bool read_all(int fd, char* data, std::size_t size) {
    std::size_t offset = 0;
    while (offset < size) {
        const ssize_t received = ::recv(fd, data + offset, size - offset, 0);
        if (received < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (received == 0) {
            return false;
        }
        offset += static_cast<std::size_t>(received);
    }
    return true;
}

bool read_message(int fd, std::string& body) {
    char header[4] = {};
    if (!read_all(fd, header, sizeof(header))) {
        return false;
    }
    std::uint32_t size = 0;
    for (int index = 3; index >= 0; --index) {
        size = (size << 8) | static_cast<unsigned char>(header[index]);
    }
    if (size > kMaxInstancePayload) {
        return false;
    }
    body.assign(size, '\0');
    return size == 0 || read_all(fd, body.data(), size);
}

std::string temp_path(const std::string& app_id, std::string_view suffix) {
    std::error_code code;
    const std::filesystem::path dir = std::filesystem::temp_directory_path(code);
    if (code) {
        return {};
    }
    return (dir / ("fenestra-" + app_id + std::string(suffix))).string();
}

// POSIX：临时目录文件锁判重，UNIX 域套接字接收后续实例转发的命令行。
class PosixInstanceChannel final : public InstanceChannel {
   public:
    explicit PosixInstanceChannel(std::string_view app_id)
        : app_id_(sanitized_instance_id(app_id)) {}

    ~PosixInstanceChannel() override {
        stop_listener();
        if (lock_fd_ >= 0) {
            ::close(lock_fd_);
            lock_fd_ = -1;
        }
    }

    InstanceState acquire() override {
        const std::string path = temp_path(app_id_, ".lock");
        if (path.empty()) {
            return InstanceState::Failed;
        }
        const int fd = ::open(path.c_str(), O_CREAT | O_RDWR, 0600);
        if (fd < 0) {
            return InstanceState::Failed;
        }
        // exec 后旧实例生命周期终结（updater relaunch 用 execl 替换映像）：
        // 继承锁会让新映像误判 Secondary 而静默退出，必须不跨 exec。
        set_cloexec(fd);
        if (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
            ::close(fd);
            return InstanceState::Secondary;
        }
        lock_fd_ = fd;
        return InstanceState::Primary;
    }

    bool listen(std::function<void(InstanceCommandLine)> handler) override {
        const std::string path = temp_path(app_id_, ".sock");
        if (!valid_socket_path(path)) {
            return false;
        }
        // 清理上次异常退出遗留的套接字文件。
        ::unlink(path.c_str());
        const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
        if (fd < 0) {
            return false;
        }
        // 监听线程在 exec 时已死，继承 fd 只会留下无人 accept 的僵尸 socket。
        set_cloexec(fd);
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
        if (::bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 ||
            ::listen(fd, 8) != 0) {
            ::close(fd);
            return false;
        }
        // 仅允许当前用户访问。
        ::chmod(path.c_str(), 0600);
        listen_fd_ = fd;
        socket_path_ = path;
        handler_ = std::move(handler);
        thread_ = std::jthread([this] { listen_loop(); });
        return true;
    }

    bool forward(const InstanceCommandLine& args) const override {
        std::string message;
        if (!encode_instance_message(args, message)) {
            return false;
        }
        const std::string path = temp_path(app_id_, ".sock");
        if (!valid_socket_path(path)) {
            return false;
        }
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        std::memcpy(address.sun_path, path.c_str(), path.size() + 1);

        const int attempts = kInstanceConnectRetryMs / kInstanceRetryIntervalMs;
        for (int attempt = 0; attempt < attempts; ++attempt) {
            const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
            if (fd < 0) {
                return false;
            }
#if defined(SO_NOSIGPIPE)
            int enabled = 1;
            ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled));
#endif
            if (::connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0) {
                const bool ok = write_all(fd, message);
                ::close(fd);
                return ok;
            }
            ::close(fd);
            std::this_thread::sleep_for(std::chrono::milliseconds(kInstanceRetryIntervalMs));
        }
        return false;
    }

    void release() override {
        stop_listener();
        if (lock_fd_ >= 0) {
            ::close(lock_fd_);
            lock_fd_ = -1;
        }
    }

   private:
    static bool valid_socket_path(const std::string& path) {
        return !path.empty() && path.size() < sizeof(sockaddr_un::sun_path);
    }

    void listen_loop() {
        const int fd = listen_fd_;
        while (!stopping_.load()) {
            pollfd entry{fd, POLLIN, 0};
            const int ready = ::poll(&entry, 1, 100);
            if (ready < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return;
            }
            if (ready == 0) {
                continue;
            }
            const int client = ::accept(fd, nullptr, nullptr);
            if (client < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return;
            }
            set_cloexec(client);
            // 防止恶意客户端连上后不发送数据，阻塞监听线程退出。
            timeval timeout{2, 0};
            ::setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
            std::string body;
            const bool ok = read_message(client, body);
            ::close(client);
            if (ok && handler_) {
                handler_(decode_instance_message(body));
            }
        }
    }

    void stop_listener() {
        if (!thread_.joinable()) {
            return;
        }
        stopping_ = true;
        // poll 超时 100ms，join 不会长时间阻塞。
        thread_.join();
        if (listen_fd_ >= 0) {
            ::close(listen_fd_);
            listen_fd_ = -1;
        }
        if (!socket_path_.empty()) {
            ::unlink(socket_path_.c_str());
            socket_path_.clear();
        }
    }

    std::string app_id_;
    int lock_fd_ = -1;
    int listen_fd_ = -1;
    std::string socket_path_;
    std::function<void(InstanceCommandLine)> handler_;
    std::jthread thread_;
    std::atomic<bool> stopping_{false};
};

}  // namespace

std::unique_ptr<InstanceChannel> make_instance_channel(std::string_view app_id) {
    return std::make_unique<PosixInstanceChannel>(app_id);
}

}  // namespace fns::kernel::detail
