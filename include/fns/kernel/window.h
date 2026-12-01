#pragma once

#include <string>
#include <string_view>

namespace fns::kernel {

// 窗口创建参数：宽高按窗口尺寸处理，具体客户区换算由平台层决定。
struct WindowOptions {
    std::string title = "Fenestra";
    int width = 1280;
    int height = 800;
    bool resizable = true;
};

// 窗口抽象：只暴露生命周期与标题等最小表面，具体实现由平台层提供。
class Window {
   public:
    virtual ~Window() = default;

    virtual void show() = 0;
    virtual void hide() = 0;
    virtual void close() = 0;
    virtual bool is_open() const = 0;
    virtual void set_title(std::string_view title) = 0;
};

}  // namespace fns::kernel
