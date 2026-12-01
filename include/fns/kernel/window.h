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

// 客户区尺寸（像素）。
struct Extent {
    int width = 0;
    int height = 0;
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

    // 客户区尺寸；无头后端返回创建时配置的尺寸。
    virtual Extent client_size() const { return {}; }

    // 请求窗口获得焦点；无头后端静默忽略。
    virtual void focus() {}

    // 父子层级：parent 为 nullptr 时解除关系；不支持时返回 false。
    virtual bool set_parent(Window* parent) {
        (void)parent;
        return false;
    }

    // 模态：需先建立父窗口；不支持时返回 false。
    virtual bool set_modal(bool modal) {
        (void)modal;
        return false;
    }
};

}  // namespace fns::kernel
