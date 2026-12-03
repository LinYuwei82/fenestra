#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <type_traits>

#include "fns/kernel/command.h"

namespace fns {

// 命令层错误载体：对应生成物里 std::expected<T, fns::Error> 的错误类型。
struct Error {
    std::string message;
};

// 线程策略沿用内核定义，生成物只写 fns::ExecOn。
using ExecOn = ::fns::kernel::ExecOn;

// 命令参数的运行时值：内部保存一段合法 JSON 文本，另带错误标志。
// 生成物只通过 Value::View 读取参数，不直接触碰底层文本。
class Value {
   public:
    class View;

    // 校验并解析任意 JSON 值；非法输入返回 nullopt。
    static std::optional<Value> parse(std::string_view json);

    static Value from(const std::string& text);
    static Value from(std::string_view text);
    static Value from(const char* text);
    static Value from(bool value);
    static Value from(double value);

    // 模板覆盖其余算术类型，避免为每种整型重复写重载。
    template <class T>
        requires(std::is_integral_v<T> && !std::is_same_v<T, bool> && sizeof(T) < 8)
    static Value from(T value) {
        return Value(std::to_string(value), false);
    }

    // 64 位整型：JSON number 在 JS 侧超过 2^53 会静默丢精度，按带引号字符串出。
    // json_text 标志阻止 to_json 把这对引号当字符串包装剥掉。
    template <class T>
        requires(std::is_integral_v<T> && !std::is_same_v<T, bool> && sizeof(T) == 8)
    static Value from(T value) {
        return Value("\"" + std::to_string(value) + "\"", false, true);
    }

    // 错误值：标志置位，文本为 {"error":"..."}。
    static Value error(const Error& error);

    bool is_error() const;
    // 错误值时返回 error 字段解码后的消息文本；非错误值返回空。
    std::string error_message() const;
    // 返回可回传给前端的文本：字符串取解码后的内容，其余保持 JSON 文本；
    // 带 json_text 标志的值（如 64 位整型的引号串）原样透传，不解码。
    std::string to_json() const;
    View view() const;

   private:
    Value(std::string text, bool is_error, bool json_text = false);

    std::string text_;
    bool error_ = false;
    // text_ 已是最终 JSON 文本，to_json 不得按字符串包装解码。
    bool json_text_ = false;
};

// 零拷贝参数视图：引用一段 JSON 值文本，按需提取字段。
class Value::View {
   public:
    View() = default;
    explicit View(std::string_view text) : text_(text) {}

    // 支持 std::string / int / bool / double；缺失或类型不符抛 std::runtime_error，
    // CommandRegistry::invoke 会把异常统一转成 Failed。
    template <class T>
    T require(std::string_view key) const {
        static_assert(std::is_same_v<T, std::string> || std::is_same_v<T, int> ||
                          std::is_same_v<T, bool> || std::is_same_v<T, double>,
                      "Value::View::require supports std::string/int/bool/double only");
        if constexpr (std::is_same_v<T, std::string>) {
            return require_string(key);
        } else if constexpr (std::is_same_v<T, int>) {
            return require_int(key);
        } else if constexpr (std::is_same_v<T, bool>) {
            return require_bool(key);
        } else {
            return require_double(key);
        }
    }

    // 返回嵌套值视图；键缺失时指向 "null"。
    View at(std::string_view key) const;

   private:
    std::string require_string(std::string_view key) const;
    int require_int(std::string_view key) const;
    bool require_bool(std::string_view key) const;
    double require_double(std::string_view key) const;

    std::string_view text_;
};

// 静态命令表条目：字段顺序与生成物初始化列表严格一致。
struct CommandEntry {
    const char* name;
    Value (*fn)(Value::View);
    const char* capability;
    ExecOn exec_on;
    int timeout_ms;
    bool one_way;
    bool sync_ok;
    // 交互式命令：执行器豁免超时（与 CommandDescriptor::interactive 对应）。
    bool interactive;
};

// 结构体参数的编解码入口；返回值侧由 cmdgen 聚合序列化生成（见
// docs/cmdgen-serialization.md），应用只需特化 from。
template <class T>
struct Codec {
    static T from(Value::View view);
};

}  // namespace fns
