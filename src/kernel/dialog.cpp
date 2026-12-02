#include "fns/kernel/dialog.h"

#include <string_view>

namespace fns::kernel {
namespace {

bool has_control_character(std::string_view text) noexcept {
    for (const char c : text) {
        if (static_cast<unsigned char>(c) < 0x20) {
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
    if (!options.default_path.empty() &&
        has_control_character(options.default_path.string())) {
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
