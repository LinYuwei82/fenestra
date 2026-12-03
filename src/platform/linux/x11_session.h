#pragma once

#include <functional>
#include <string>
#include <string_view>

#include <gio/gio.h>
#include <gtk/gtk.h>

#include "fns/kernel/platform.h"

namespace fns::kernel::gtk_detail {

// logind SessionRemoved 的参数是 (s session_id, o object_path)。
// 单独抽出解析与过滤，避免 GLib 格式串顺序回归；路径不匹配时返回 false。
bool parse_session_removed(GVariant* parameters, std::string_view own_session_path,
                           std::string* removed_path);

// 桌面会话结束与 SIGTERM 的接入点。所有回调都在 GTK 主循环线程执行。
// GTK query-end / logind 通知没有 WM_QUERYENDSESSION 式的否决返回值，
// 因而统一上报 End；SIGTERM 在通知后调用 quit_callback()。
class SessionIntegration {
   public:
    SessionIntegration();
    ~SessionIntegration();

    SessionIntegration(const SessionIntegration&) = delete;
    SessionIntegration& operator=(const SessionIntegration&) = delete;

    void set_handler(SessionEndHandler handler);
    void set_quit_callback(std::function<void()> callback);
    void set_registered_callback(std::function<void()> callback);

    // GtkApplication 仅用于向会话管理器注册；普通 GtkWindow 仍由平台创建。
    GtkApplication* application() const { return application_; }
    bool session_registered() const { return session_registered_; }
    void add_window(GtkWindow* window);

   private:
    void emit(const SessionEndInfo& info);
    void handle_sigterm();
    void handle_prepare_for_shutdown(bool preparing);
    void handle_session_removed(const char* session_path);
    void subscribe_logind();
    void install_sigterm_handler();
    void remove_sigterm_handler();

    static void on_query_end(GtkApplication* application, gpointer user_data);
    static void on_dbus_signal(GDBusConnection* connection, const gchar* sender_name,
                               const gchar* object_path, const gchar* interface_name,
                               const gchar* signal_name, GVariant* parameters, gpointer user_data);
    static gboolean on_sigterm_readable(GIOChannel* channel, GIOCondition condition,
                                        gpointer user_data);

    SessionEndHandler handler_;
    std::function<void()> quit_callback_;
    std::function<void()> registered_callback_;
    GtkApplication* application_ = nullptr;
    GDBusConnection* system_bus_ = nullptr;
    std::string own_session_path_;
    guint shutdown_subscription_ = 0;
    guint removed_subscription_ = 0;
    guint registration_source_ = 0;
    int signal_pipe_[2] = {-1, -1};
    guint signal_watch_ = 0;
    struct sigaction* old_sigterm_action_ = nullptr;
    bool sigterm_installed_ = false;
    bool shutdown_notified_ = false;
    bool session_registered_ = false;
};

}  // namespace fns::kernel::gtk_detail
