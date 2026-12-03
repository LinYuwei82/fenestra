#include "fns/kernel/dialog.h"

#include <type_traits>

namespace fns::kernel {
namespace {

// 按原生字符检查控制字符：Windows 上 path::string() 会按 ACP 窄化，
// 中文路径可能无法表示而抛异常（本函数是 noexcept，会直接 terminate）。
// 先转无符号再比较：char 有符号时 UTF-8 高位字节（如 0xE4）会被误判成控制字符。
template <typename CharT>
bool has_control_character(const std::basic_string<CharT>& text) noexcept {
    using UnsignedCharT = std::make_unsigned_t<CharT>;
    for (const CharT c : text) {
        if (static_cast<UnsignedCharT>(c) < 0x20) {
            return true;
        }
    }
    return false;
}

}  // namespace

bool valid_file_dialog_options(const FileDialogOptions& options) noexcept {
    // save 与选择目录互斥：保存框只能落在文件系统路径上。
    if (options.save && options.directory) {
        return false;
    }
    // 多选仅对打开文件有意义；目录选择与保存只产生单个结果。
    if (options.multi_select && (options.directory || options.save)) {
        return false;
    }
    if (has_control_character(options.title)) {
        return false;
    }
    if (!options.default_path.empty() && has_control_character(options.default_path.native())) {
        return false;
    }
    // default_extension 约定不含点：带点会被拼成 "..png"。
    if (!options.default_extension.empty() && (options.default_extension.front() == '.' ||
                                               has_control_character(options.default_extension))) {
        return false;
    }
    // 目录选择不使用扩展名过滤；其余模式允许空过滤器，但给出的过滤器必须合法。
    if (options.directory && !options.filters.empty()) {
        return false;
    }
    for (const FileDialogFilter& filter : options.filters) {
        if (filter.name.empty() || filter.patterns.empty()) {
            return false;
        }
        if (has_control_character(filter.name)) {
            return false;
        }
        for (const std::string& pattern : filter.patterns) {
            if (pattern.empty() || has_control_character(pattern)) {
                return false;
            }
        }
    }
    return true;
}

}  // namespace fns::kernel
