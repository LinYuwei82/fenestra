#pragma once

#include <string>
#include <string_view>

namespace fns::kernel {

// 统一诊断文案：错误信息三要素 = 发生了什么 + 具体哪个值 + 改哪个配置字段。
// 文案面向前端与开发者，只暴露能力名 / URL / 配置字段等必要信息，
// 不得包含内部路径、栈或环境细节。各失败路径经此产出 detail，
// 而不是各处手写字符串，避免风格漂移。
class Diagnostic {
   public:
    Diagnostic() = delete;

    // 能力拒绝：说明被拒的 capability 并给出两种修复路径
    // （Fenestra.toml [permissions] allow 或 runtime.security().allow）。
    // 返回值已做 JSON 转义，可直接嵌入 Error 帧 detail 字段。
    static std::string forbidden(std::string_view capability);
};

}  // namespace fns::kernel
