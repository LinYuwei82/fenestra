#include "x11_session.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <unistd.h>

#include <memory>
#include <utility>

namespace fns::kernel::gtk_detail {
namespace {

// 不能把对象指针放进信号处理函数。每个进程只允许一个 SessionIntegration
// 安装 SIGTERM 接管；测试与正常应用均只有一个平台实例。
int g_sigterm_write_fd = -1;

// 信号处理函数只写一个字节；Runtime/GTK 工作全部在主循环回调中执行。
// 该函数必须保持 async-signal-safe；管道非阻塞，EAGAIN 也无需处理。
void sigterm_signal_handler(int) {
    const char byte = 'T';
    // 结果有意弃用，但 glibc 的 write 带 warn_unused_result（Ubuntu 24.04
    // -Werror=unused-result），(void) 转型压不住，先接变量再弃。
    const ssize_t written = ::write(g_sigterm_write_fd, &byte, 1);
    (void)written;
}

}  // namespace

bool parse_session_removed(GVariant* parameters, std::string_view own_session_path,
                           std::string* removed_path) {
    if (parameters == nullptr || !g_variant_is_of_type(parameters, G_VARIANT_TYPE("(so)"))) {
        return false;
    }
    const gchar* removed_session_id = nullptr;
    const gchar* session_path = nullptr;
    g_variant_get(parameters, "(&s&o)", &removed_session_id, &session_path);
    (void)removed_session_id;
    if (session_path == nullptr || own_session_path.empty() || own_session_path != session_path) {
        return false;
    }
    if (removed_path != nullptr) {
        *removed_path = session_path;
    }
    return true;
}

SessionIntegration::SessionIntegration() {
    // 先装信号通道：即使下面的桌面总线不可用，SIGTERM 也不能被拖到无法收尾。
    install_sigterm_handler();
    const char* desktop = g_getenv("XDG_CURRENT_DESKTOP");
    if (desktop == nullptr || *desktop == '\0') {
        desktop = g_getenv("DESKTOP_SESSION");
    }
    application_ = gtk_application_new("org.fenestra.Framework", G_APPLICATION_NON_UNIQUE);
    if (application_ != nullptr && desktop != nullptr && *desktop != '\0') {
        g_object_set(application_, "register-session", TRUE, nullptr);
        g_signal_connect(application_, "query-end", G_CALLBACK(on_query_end), this);
        // g_application_register() 在会话管理器异常时可能同步等待；延后到主循环
        // idle，至少不阻塞窗口、WebView 与 SIGTERM 通道初始化。
        registration_source_ = g_idle_add(
            +[](gpointer data) -> gboolean {
                auto* self = static_cast<SessionIntegration*>(data);
                self->registration_source_ = 0;
                GError* error = nullptr;
                if (!g_application_register(G_APPLICATION(self->application_), nullptr, &error)) {
                    if (error != nullptr) {
                        g_warning("fenestra session: application registration failed: %s",
                                  error->message);
                        g_error_free(error);
                    }
                } else {
                    self->session_registered_ = true;
                    if (self->registered_callback_) {
                        self->registered_callback_();
                    }
                }
                return G_SOURCE_REMOVE;
            },
            this);
    }
    subscribe_logind();
}

SessionIntegration::~SessionIntegration() {
    if (registration_source_ != 0) {
        g_source_remove(registration_source_);
        registration_source_ = 0;
    }
    remove_sigterm_handler();
    if (shutdown_subscription_ != 0 && system_bus_ != nullptr) {
        g_dbus_connection_signal_unsubscribe(system_bus_, shutdown_subscription_);
    }
    if (removed_subscription_ != 0 && system_bus_ != nullptr) {
        g_dbus_connection_signal_unsubscribe(system_bus_, removed_subscription_);
    }
    if (system_bus_ != nullptr) {
        g_object_unref(system_bus_);
    }
    if (application_ != nullptr) {
        g_object_unref(application_);
    }
}

void SessionIntegration::set_handler(SessionEndHandler handler) { handler_ = std::move(handler); }

void SessionIntegration::set_quit_callback(std::function<void()> callback) {
    quit_callback_ = std::move(callback);
}

void SessionIntegration::set_registered_callback(std::function<void()> callback) {
    registered_callback_ = std::move(callback);
}

void SessionIntegration::add_window(GtkWindow* window) {
    // GtkApplication 必须先完成 startup/register，否则会产生 GTK-CRITICAL。
    // 桌面注册是异步的；窗口早于注册完成时不强行加入，logind/SIGTERM 仍生效。
    if (application_ != nullptr && window != nullptr && session_registered_) {
        gtk_application_add_window(application_, window);
    }
}

void SessionIntegration::emit(const SessionEndInfo& info) {
    if (handler_) {
        (void)handler_(info);
    }
}

void SessionIntegration::on_query_end(GtkApplication*, gpointer user_data) {
    auto* self = static_cast<SessionIntegration*>(user_data);
    SessionEndInfo info;
    info.phase = SessionEndPhase::End;
    info.reason = SessionEndReason::Logoff;
    info.source = "gtk_query_end";
    info.cancelable = false;
    info.proceeding = true;
    // handler 在 GTK 线程同步执行；返回时原生订阅者的保存已经结束。
    // 这里不再调用 gtk_application_inhibit：若申请 LOGOUT inhibitor 却没有
    // 异步“保存完成”信号来释放，会留下永久抑制。需要异步保存的应用必须
    // 自行管理 inhibitor，并明确其桌面会话管理器是否支持延迟。
    self->emit(info);
}

void SessionIntegration::subscribe_logind() {
    GError* error = nullptr;
    system_bus_ = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, &error);
    if (error != nullptr) {
        g_error_free(error);
        error = nullptr;
    }
    if (system_bus_ == nullptr) {
        return;
    }

    shutdown_subscription_ = g_dbus_connection_signal_subscribe(
        system_bus_, "org.freedesktop.login1", "org.freedesktop.login1.Manager",
        "PrepareForShutdown", "/org/freedesktop/login1", nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
        on_dbus_signal, this, nullptr);
    removed_subscription_ = g_dbus_connection_signal_subscribe(
        system_bus_, "org.freedesktop.login1", "org.freedesktop.login1.Manager", "SessionRemoved",
        "/org/freedesktop/login1", nullptr, G_DBUS_SIGNAL_FLAGS_NONE, on_dbus_signal, this,
        nullptr);

    GVariant* result = g_dbus_connection_call_sync(
        system_bus_, "org.freedesktop.login1", "/org/freedesktop/login1",
        "org.freedesktop.login1.Manager", "GetSessionByPID",
        g_variant_new("(u)", static_cast<guint32>(::getpid())), G_VARIANT_TYPE("(o)"),
        G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, &error);
    if (result != nullptr) {
        const gchar* path = nullptr;
        g_variant_get(result, "(&o)", &path);
        if (path != nullptr) {
            own_session_path_ = path;
        }
        g_variant_unref(result);
    }
    if (error != nullptr) {
        g_error_free(error);
    }
}

void SessionIntegration::on_dbus_signal(GDBusConnection*, const gchar*, const gchar* object_path,
                                        const gchar*, const gchar* signal_name,
                                        GVariant* parameters, gpointer user_data) {
    auto* self = static_cast<SessionIntegration*>(user_data);
    if (g_strcmp0(signal_name, "PrepareForShutdown") == 0) {
        gboolean preparing = FALSE;
        g_variant_get(parameters, "(b)", &preparing);
        if (preparing) {
            self->handle_prepare_for_shutdown(preparing != FALSE);
        }
        return;
    }
    if (g_strcmp0(signal_name, "SessionRemoved") == 0) {
        std::string session_path;
        if (parse_session_removed(parameters, self->own_session_path_, &session_path)) {
            self->handle_session_removed(session_path.c_str());
        }
    }
    (void)object_path;
}

void SessionIntegration::handle_prepare_for_shutdown(bool preparing) {
    if (!preparing || shutdown_notified_) {
        return;
    }
    shutdown_notified_ = true;
    SessionEndInfo info;
    info.phase = SessionEndPhase::End;
    info.reason = SessionEndReason::Shutdown;
    info.source = "logind_prepare_for_shutdown";
    info.cancelable = false;
    info.proceeding = true;
    emit(info);
}

void SessionIntegration::handle_session_removed(const char*) {
    SessionEndInfo info;
    info.phase = SessionEndPhase::End;
    info.reason = SessionEndReason::Logoff;
    info.source = "logind_session_removed";
    info.cancelable = false;
    info.proceeding = true;
    emit(info);
}

void SessionIntegration::install_sigterm_handler() {
    if (::pipe(signal_pipe_) != 0) {
        return;
    }
    for (int fd : signal_pipe_) {
        const int flags = ::fcntl(fd, F_GETFL, 0);
        (void)::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
        (void)::fcntl(fd, F_SETFD, FD_CLOEXEC);
    }
    g_sigterm_write_fd = signal_pipe_[1];

    struct sigaction action{};
    action.sa_handler = &sigterm_signal_handler;
    sigemptyset(&action.sa_mask);
    action.sa_flags = 0;
    old_sigterm_action_ = new struct sigaction;
    if (::sigaction(SIGTERM, &action, old_sigterm_action_) != 0) {
        delete old_sigterm_action_;
        old_sigterm_action_ = nullptr;
        return;
    }
    sigterm_installed_ = true;

    GIOChannel* channel = g_io_channel_unix_new(signal_pipe_[0]);
    signal_watch_ = g_io_add_watch(channel, G_IO_IN, on_sigterm_readable, this);
    g_io_channel_unref(channel);
}

void SessionIntegration::remove_sigterm_handler() {
    if (sigterm_installed_ && old_sigterm_action_ != nullptr) {
        (void)::sigaction(SIGTERM, old_sigterm_action_, nullptr);
    }
    delete old_sigterm_action_;
    old_sigterm_action_ = nullptr;
    sigterm_installed_ = false;
    g_sigterm_write_fd = -1;
    if (signal_watch_ != 0) {
        g_source_remove(signal_watch_);
        signal_watch_ = 0;
    }
    for (int& fd : signal_pipe_) {
        if (fd >= 0) {
            ::close(fd);
            fd = -1;
        }
    }
}

gboolean SessionIntegration::on_sigterm_readable(GIOChannel*, GIOCondition, gpointer user_data) {
    auto* self = static_cast<SessionIntegration*>(user_data);
    self->handle_sigterm();
    return G_SOURCE_CONTINUE;
}

void SessionIntegration::handle_sigterm() {
    char buffer[32];
    while (::read(signal_pipe_[0], buffer, sizeof(buffer)) > 0) {
    }
    SessionEndInfo info;
    info.phase = SessionEndPhase::End;
    info.reason = SessionEndReason::Sigterm;
    info.source = "sigterm";
    info.cancelable = false;
    info.proceeding = true;
    emit(info);
    if (quit_callback_) {
        quit_callback_();
    }
}

}  // namespace fns::kernel::gtk_detail
