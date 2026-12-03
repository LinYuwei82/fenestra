// WebView2 用户数据目录解析：默认按应用隔离、覆盖值与 app-id 合法化。
#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>

#include "webview2_user_data.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

using fns::kernel::win32_detail::describe_webview_init_error;
using fns::kernel::win32_detail::resolve_webview_user_data_dir;
using fns::kernel::win32_detail::sanitize_app_id;

void check_sanitize() {
    // 合法标识原样保留；空格、斜杠与中文折叠为单个 '_' 并去掉尾部分隔符。
    CHECK(sanitize_app_id("com.example.demo") == "com.example.demo");
    CHECK(sanitize_app_id("Demo_1.0-beta") == "Demo_1.0-beta");
    CHECK(sanitize_app_id("My App/测试") == "My_App");
    CHECK(sanitize_app_id("  ...  ") == "fenestra");
    CHECK(sanitize_app_id("") == "fenestra");
    // Windows 保留设备名加前缀，避免目录创建失败。
    CHECK(sanitize_app_id("CON") == "_CON");
    CHECK(sanitize_app_id("com1") == "_com1");
    // 过长标识截断后仍不含尾部分隔符。
    const std::string long_id(100, 'a');
    const std::string sanitized = sanitize_app_id(long_id);
    CHECK(sanitized.size() == 64);
    CHECK(sanitized.find('_') == std::string::npos);
}

void check_resolution() {
    namespace fs = std::filesystem;
    const fs::path root = "/tmp/local-app-data";

    // 默认值：root/<app-id>/WebView2。
    CHECK(resolve_webview_user_data_dir("com.example.demo", fs::path(), root) ==
          root / "com.example.demo" / "WebView2");
    // 空 app-id 回退 "fenestra"。
    CHECK(resolve_webview_user_data_dir("", fs::path(), root) == root / "fenestra" / "WebView2");
    // app-id 合法化后参与路径。
    CHECK(resolve_webview_user_data_dir("Demo App", fs::path(), root) ==
          root / "Demo_App" / "WebView2");

    // 覆盖值：绝对路径原样使用，相对路径相对应用数据目录。
    const fs::path absolute_override = fs::path("/var/lib/demo-webview2");
    CHECK(resolve_webview_user_data_dir("com.example.demo", absolute_override, root) ==
          absolute_override);
    const fs::path relative_override = fs::path("profiles/demo");
    CHECK(resolve_webview_user_data_dir("com.example.demo", relative_override, root) ==
          root / relative_override);
}

void check_init_error_detail() {
    // E_ACCESSDENIED：保留错误码，并指向完整性级别与 UDF ACL 的兼容问题。
    const std::string denied = describe_webview_init_error(0x80070005u);
    CHECK(denied.find("0x80070005") != std::string::npos);
    CHECK(denied.find("完整性级别") != std::string::npos);
    CHECK(denied.find("用户数据目录") != std::string::npos);
    CHECK(denied.find("ACL") != std::string::npos);
    CHECK(denied.find("同一 Windows 用户") != std::string::npos);
    CHECK(denied.find("管理员终端") != std::string::npos);
    CHECK(denied.find("普通桌面") != std::string::npos);
    CHECK(denied.find("同一完整性级别下启动") != std::string::npos);

    // 其他错误只保留 HRESULT，不误报为 ACL 问题。
    const std::string other = describe_webview_init_error(0x8007139Fu);
    CHECK(other.find("0x8007139F") != std::string::npos);
    CHECK(other.find("完整性级别") == std::string::npos);
}

}  // namespace

int main() {
    check_sanitize();
    check_resolution();
    check_init_error_detail();
    std::printf("webview_user_data_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
