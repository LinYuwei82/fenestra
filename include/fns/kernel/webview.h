#pragma once

#include <string_view>

namespace fns::kernel {

// WebView 抽象：骨架阶段只描述导航、脚本求值与尺寸同步，不绑定具体引擎。
class WebView {
   public:
    virtual ~WebView() = default;

    // 导航到 URL / 直接载入 HTML；失败时返回 false。
    virtual bool load_url(std::string_view url) = 0;
    virtual bool load_html(std::string_view html) = 0;

    // 在页面上下文执行脚本；求值结果骨架阶段不回传。
    virtual void eval(std::string_view script) = 0;

    // 与宿主窗口尺寸同步。
    virtual void resize(int width, int height) = 0;
};

}  // namespace fns::kernel
