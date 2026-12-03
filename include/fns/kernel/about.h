#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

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

// 应用扩展字段：只支持字符串值（最多附带一个链接），不引入任意 widget。
// 框架只负责按注入顺序渲染键值行，并让复制出的诊断信息包含这些字段。
struct AboutExtraField {
    std::string label;
    std::string value;
    // 可选；非空时值渲染为可点击链接。
    std::string link;
};

// 链接区：应用注入的纯链接，框架不预设语义，点击交给平台导航策略。
struct AboutLink {
    std::string label;
    std::string url;
};

// 动作区：语义完全由应用决定。
// id 是稳定标识，用于诊断文本与前端 IPC；command 与 handler 二选一：
// - command 非空：框架经命令注册表执行；
// - 否则调用 handler（UI 线程）。
// 框架不执行检查、不解释动作含义。
struct AboutAction {
    std::string id;
    std::string label;
    std::string command;
    std::function<void()> handler;
};

// 应用注入的扩展内容：键值字段、链接与动作。
struct AboutExtensions {
    std::vector<AboutExtraField> extra_fields;
    std::vector<AboutLink> links;
    std::vector<AboutAction> actions;
};

// 关于页渲染接口：接口与默认实现分离，应用可整体替换（与 ApplyStrategy 同一思路）。
class AboutPage {
   public:
    virtual ~AboutPage() = default;
    // 返回完整 HTML 文档；自定义页面自行决定样式与脚本。
    // extensions 为应用注入的扩展字段、链接与动作。
    virtual std::string render(const AboutInfo& info, const AboutBrand& brand,
                               const AboutExtensions& extensions) const = 0;
};

// 默认最小关于页：展示框架级信息，并提供「复制诊断信息」。
// 页面引用 __fenestra/about.css 与 __fenestra/about.js，由框架内置路由提供。
std::unique_ptr<AboutPage> make_default_about_page();

struct AboutOptions {
    std::string app_version;
    std::string build_number;
    std::filesystem::path diagnostics_path;
    AboutBrand brand;
    // 应用扩展内容：键值字段、链接与动作；默认页负责渲染，不解释语义。
    AboutExtensions extensions;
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
    void set_extensions(AboutExtensions extensions);
    void set_update_status(std::function<AboutUpdateStatus()> provider);
    // 直接写回最近一次检查结果；动作回调拿到新状态后可经此更新数据。
    void set_update_status(AboutUpdateStatus status);

    const AboutBrand& brand() const noexcept;
    const AboutExtensions& extensions() const noexcept;
    // 按 id 查找动作；未找到返回 nullptr。指针在 options 生命周期内有效。
    const AboutAction* find_action(std::string_view id) const;
    AboutInfo info() const;
    std::string info_json() const;
    std::string page_html() const;

   private:
    AboutOptions options_;
    std::shared_ptr<AboutPage> default_page_;
};

// 把 AboutInfo 与应用扩展内容序列化为 camelCase JSON（稳定字段顺序）。
std::string about_info_json(const AboutInfo& info, const AboutExtensions& extensions = {});

// 诊断信息纯文本（框架字段 + 扩展字段 + 链接/动作标识），供用户复制到反馈里。
// 只读取数据，不执行动作；复制结果自包含。
std::string about_diagnostics_text(const AboutInfo& info, const AboutBrand& brand,
                                   const AboutExtensions& extensions = {});

// 内置路由：__fenestra/about.html / about.css / about.js。
// 其余路径透传给 inner（应用资源）；框架路由优先于应用同名资源。
std::shared_ptr<AssetProvider> make_about_asset_provider(std::shared_ptr<AssetProvider> inner,
                                                         AboutService& service);

}  // namespace fns::kernel
