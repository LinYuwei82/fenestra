#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace fns::kernel {

class AssetProvider;

// 最近一次更新检查的结论。更新语义（渠道、强制、验签）仍由 updater 负责，
// 本枚举只描述「应用观察到什么」。
enum class UpdateCheckResult {
    NotChecked,
    UpToDate,
    UpdateAvailable,
    Failed,
};

std::string_view update_check_result_name(UpdateCheckResult result) noexcept;

// 更新状态：当前版本、是否有新版与最近一次检查结果。
// 由应用经 AboutOptions::update_status 桥接自己的 updater；未接线时为 NotChecked。
struct AboutUpdateStatus {
    std::string current_version;
    bool has_update = false;
    std::string available_version;
    UpdateCheckResult last_result = UpdateCheckResult::NotChecked;
    // ISO-8601 UTC；空表示从未检查。
    std::string last_checked_at;
    // Failed 时的错误码或说明，其余情况为空。
    std::string last_error;
};

// 框架级关于信息：每个应用都会重复的版本、构建、更新与诊断路径。
struct AboutInfo {
    std::string app_version;
    std::string build_number;
    std::string framework_version;
    std::string diagnostics_path;
    AboutUpdateStatus update;
};

// 品牌区：产品名、图标与版权归应用，框架不臆造默认值。
struct AboutBrand {
    std::string product_name;
    // 可为 app:// 资源、相对路径或 data: URI；空表示不显示图标。
    std::string icon_url;
    std::string copyright;
};

// 关于页渲染接口：接口与默认实现分离，应用可整体替换（与 ApplyStrategy 同一思路）。
class AboutPage {
   public:
    virtual ~AboutPage() = default;
    // 返回完整 HTML 文档；自定义页面自行决定样式与脚本。
    virtual std::string render(const AboutInfo& info, const AboutBrand& brand) const = 0;
};

// 默认最小关于页：展示框架级信息，并提供「复制诊断信息」。
// 页面引用 __fenestra/about.css 与 __fenestra/about.js，由框架内置路由提供。
std::unique_ptr<AboutPage> make_default_about_page();

struct AboutOptions {
    std::string app_version;
    std::string build_number;
    std::filesystem::path diagnostics_path;
    AboutBrand brand;
    // 为空时使用 make_default_about_page()；非空时整体替换默认页面。
    std::shared_ptr<AboutPage> page;
    // 最近一次更新检查结果；应用可桥接现有 updater，不改变其语义。
    std::function<AboutUpdateStatus()> update_status;
};

// 关于页能力：数据聚合、品牌注入与页面渲染。
// 线程约束：set_* 应在 initialize 之前完成；info()/page_html() 可在任意线程读取。
class AboutService {
   public:
    explicit AboutService(AboutOptions options = {});

    void set_brand(AboutBrand brand);
    void set_page(std::shared_ptr<AboutPage> page);
    void set_update_status(std::function<AboutUpdateStatus()> provider);

    const AboutBrand& brand() const noexcept;
    AboutInfo info() const;
    std::string info_json() const;
    std::string page_html() const;

   private:
    AboutOptions options_;
    std::shared_ptr<AboutPage> default_page_;
};

// 把 AboutInfo 序列化为 camelCase JSON（稳定字段顺序）。
std::string about_info_json(const AboutInfo& info);

// 诊断信息纯文本（版本、构建、更新状态与诊断路径），供用户复制到反馈里。
std::string about_diagnostics_text(const AboutInfo& info, const AboutBrand& brand);

// 内置路由：__fenestra/about.html / about.css / about.js。
// 其余路径透传给 inner（应用资源）；框架路由优先于应用同名资源。
std::shared_ptr<AssetProvider> make_about_asset_provider(std::shared_ptr<AssetProvider> inner,
                                                         AboutService& service);

}  // namespace fns::kernel
