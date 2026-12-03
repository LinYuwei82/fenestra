// 关于页单元测试：数据 JSON、默认页、品牌注入、页面替换与内置资源路由。
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <string_view>

#include "fns/kernel/about.h"
#include "fns/kernel/asset.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

class CustomPage final : public fns::kernel::AboutPage {
   public:
    std::string render(const fns::kernel::AboutInfo& info, const fns::kernel::AboutBrand& brand,
                       const fns::kernel::AboutExtensions&) const override {
        return "custom:" + brand.product_name + ":" + info.app_version;
    }
};

fns::kernel::AboutOptions sample_options() {
    fns::kernel::AboutOptions options;
    options.app_version = "1.2.3";
    options.build_number = "20261203.1";
    options.diagnostics_path = "/tmp/mdpad_update_test/mdpad.log";
    options.brand.product_name = "mdpad";
    options.brand.copyright = "© 2026 mdpad";
    options.extensions.extra_fields = {
        {"更新通道", "stable", ""},
        {"官网", "mdpad.example", "https://mdpad.example/"},
    };
    options.extensions.links = {{"官网与下载", "https://mdpad.example/download"}};
    options.extensions.actions = {{"check_updates", "检查更新…", "", [] {}}};
    options.update_status = [] {
        fns::kernel::AboutUpdateStatus status;
        status.current_version = "1.2.3";
        status.has_update = true;
        status.available_version = "2.0.0";
        status.last_result = fns::kernel::UpdateCheckResult::UpdateAvailable;
        status.last_checked_at = "2026-12-03T05:00:00Z";
        return status;
    };
    return options;
}

void test_info_json() {
    fns::kernel::AboutService service(sample_options());
    const auto info = service.info();
    CHECK(info.app_version == "1.2.3");
    CHECK(info.build_number == "20261203.1");
    CHECK(info.framework_version == "0.1.0");
    CHECK(info.diagnostics_path == "/tmp/mdpad_update_test/mdpad.log");
    CHECK(info.update.has_update);
    CHECK(info.update.available_version == "2.0.0");

    const std::string json = service.info_json();
    CHECK(json.find("\"appVersion\":\"1.2.3\"") != std::string::npos);
    CHECK(json.find("\"buildNumber\":\"20261203.1\"") != std::string::npos);
    CHECK(json.find("\"frameworkVersion\":\"0.1.0\"") != std::string::npos);
    CHECK(json.find("\"diagnosticsPath\":\"/tmp/mdpad_update_test/mdpad.log\"") !=
          std::string::npos);
    CHECK(json.find("\"hasUpdate\":true") != std::string::npos);
    CHECK(json.find("\"lastResult\":\"update_available\"") != std::string::npos);
    CHECK(json.find("\"lastCheckedAt\":\"2026-12-03T05:00:00Z\"") != std::string::npos);
}

void test_default_page() {
    fns::kernel::AboutService service(sample_options());
    const std::string html = service.page_html();
    CHECK(html.find("<!doctype html>") == 0);
    CHECK(html.find("mdpad") != std::string::npos);
    CHECK(html.find("1.2.3") != std::string::npos);
    CHECK(html.find("20261203.1") != std::string::npos);
    CHECK(html.find("有新版本 2.0.0") != std::string::npos);
    CHECK(html.find("2026-12-03T05:00:00Z") != std::string::npos);
    CHECK(html.find("/__fenestra/about.css") != std::string::npos);
    CHECK(html.find("/__fenestra/about.js") != std::string::npos);
    CHECK(html.find("复制诊断信息") != std::string::npos);

    const std::string text = fns::kernel::about_diagnostics_text(service.info(), service.brand());
    CHECK(text.find("mdpad 诊断信息") == 0);
    CHECK(text.find("诊断信息路径: /tmp/mdpad_update_test/mdpad.log") != std::string::npos);
}

void test_extensions_render() {
    fns::kernel::AboutService service(sample_options());
    const std::string html = service.page_html();
    // 扩展字段：字符串键值行，带链接的字段渲染为 <a>。
    CHECK(html.find("更新通道") != std::string::npos);
    CHECK(html.find("stable") != std::string::npos);
    CHECK(html.find("<a href=\"https://mdpad.example/\"") != std::string::npos);
    // 链接区。
    CHECK(html.find("https://mdpad.example/download") != std::string::npos);
    CHECK(html.find("官网与下载") != std::string::npos);
    // 动作区：只暴露稳定 id，不暴露回调。
    CHECK(html.find("data-fns-about-action=\"check_updates\"") != std::string::npos);
    CHECK(html.find("检查更新…") != std::string::npos);
    // 默认页需要 IPC 客户端才能转发动作。
    CHECK(html.find("/__fenestra/ipc.js") != std::string::npos);
}

void test_diagnostics_self_contained() {
    auto options = sample_options();
    bool executed = false;
    options.extensions.actions[0].handler = [&executed] { executed = true; };
    fns::kernel::AboutService service(options);
    const std::string text = fns::kernel::about_diagnostics_text(
        service.info(), service.brand(), service.extensions());
    CHECK(text.find("[扩展字段]") != std::string::npos);
    CHECK(text.find("更新通道: stable") != std::string::npos);
    CHECK(text.find("https://mdpad.example/") != std::string::npos);
    CHECK(text.find("[链接]") != std::string::npos);
    CHECK(text.find("官网与下载: https://mdpad.example/download") != std::string::npos);
    CHECK(text.find("[动作]") != std::string::npos);
    CHECK(text.find("检查更新… [check_updates]") != std::string::npos);
    // 生成诊断文本绝不能执行动作。
    CHECK(!executed);
}

void test_extension_json() {
    fns::kernel::AboutService service(sample_options());
    const std::string json = service.info_json();
    CHECK(json.find("\"extraFields\":[{\"label\":\"更新通道\",\"value\":\"stable\"") !=
          std::string::npos);
    CHECK(json.find("\"links\":[{\"label\":\"官网与下载\",\"url\":\"https://mdpad.example/download\"}") !=
          std::string::npos);
    CHECK(json.find("\"actions\":[{\"id\":\"check_updates\",\"label\":\"检查更新…\",\"command\":\"\"}") !=
          std::string::npos);
}

void test_action_lookup() {
    fns::kernel::AboutService service(sample_options());
    CHECK(service.find_action("check_updates") != nullptr);
    CHECK(service.find_action("missing") == nullptr);
}

void test_status_writeback_keeps_page_and_copy_in_sync() {
    fns::kernel::AboutService service(sample_options());
    fns::kernel::AboutUpdateStatus status;
    status.current_version = "1.0.0";
    status.last_result = fns::kernel::UpdateCheckResult::UpToDate;
    status.last_checked_at = "2026-12-03T07:15:25Z";
    service.set_update_status(status);

    const fns::kernel::AboutInfo info = service.info();
    CHECK(info.update.last_result == fns::kernel::UpdateCheckResult::UpToDate);
    CHECK(service.page_html().find("已是最新版本") != std::string::npos);

    // 刷新后复制的诊断文本必须拿到同一份最新状态。
    const std::string text =
        fns::kernel::about_diagnostics_text(info, service.brand(), service.extensions());
    CHECK(text.find("更新状态: 已是最新版本") != std::string::npos);
    CHECK(text.find("最近检查: 2026-12-03T07:15:25Z") != std::string::npos);
}

void test_brand_injection_and_escape() {
    auto options = sample_options();
    options.brand.product_name = "<mdpad & co>";
    options.brand.copyright = "\"2026\"";
    options.brand.icon_url = "data:image/png;base64,AAAA";
    fns::kernel::AboutService service(options);
    const std::string html = service.page_html();
    CHECK(html.find("<h1>&lt;mdpad &amp; co&gt;</h1>") != std::string::npos);
    CHECK(html.find("&quot;2026&quot;") != std::string::npos);
    CHECK(html.find("data:image/png;base64,AAAA") != std::string::npos);
}

void test_page_replacement() {
    fns::kernel::AboutService service(sample_options());
    service.set_page(std::make_shared<CustomPage>());
    CHECK(service.page_html() == "custom:mdpad:1.2.3");
    // 置空恢复默认实现。
    service.set_page(nullptr);
    CHECK(service.page_html().find("<!doctype html>") == 0);
}

void test_asset_routes() {
    fns::kernel::AboutService service(sample_options());
    std::map<std::string, std::string> assets{{"index.html", "<html>app</html>"}};
    auto inner = std::shared_ptr<fns::kernel::AssetProvider>(
        fns::kernel::make_memory_asset_provider(std::move(assets)));
    auto provider = fns::kernel::make_about_asset_provider(inner, service);

    const auto page = provider->load("__fenestra/about.html");
    CHECK(page.has_value());
    CHECK(page->find("mdpad") != std::string::npos);
    const auto css = provider->load("__fenestra/about.css");
    CHECK(css.has_value());
    CHECK(css->find("textarea") != std::string::npos);
    const auto js = provider->load("__fenestra/about.js");
    CHECK(js.has_value());
    CHECK(js->find("clipboard") != std::string::npos);
    CHECK(js->find("about.action") != std::string::npos);
    const auto ipc = provider->load("__fenestra/ipc.js");
    CHECK(ipc.has_value());
    CHECK(ipc->find("__fns") != std::string::npos);
    const auto app = provider->load("index.html");
    CHECK(app.has_value() && *app == "<html>app</html>");
    CHECK(!provider->load("missing.html").has_value());
}

void test_not_checked_defaults() {
    fns::kernel::AboutOptions options;
    options.app_version = "0.1.0";
    fns::kernel::AboutService service(options);
    const auto info = service.info();
    CHECK(info.update.last_result == fns::kernel::UpdateCheckResult::NotChecked);
    CHECK(info.update.current_version == "0.1.0");
    CHECK(service.page_html().find("尚未检查") != std::string::npos);
}

}  // namespace

int main() {
    test_info_json();
    test_default_page();
    test_extensions_render();
    test_diagnostics_self_contained();
    test_extension_json();
    test_action_lookup();
    test_status_writeback_keeps_page_and_copy_in_sync();
    test_brand_injection_and_escape();
    test_page_replacement();
    test_asset_routes();
    test_not_checked_defaults();
    if (g_failures == 0) {
        std::printf("about tests passed\n");
    }
    return g_failures == 0 ? 0 : 1;
}
