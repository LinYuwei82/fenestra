#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace fns::kernel {

// 文件类型过滤器：展示名 + 扩展名模式（如 "*.png"、"*.jpg"）。
struct FileDialogFilter {
    std::string name;
    std::vector<std::string> patterns;
};

// 文件对话框选项：save / directory / multi_select 组合受 valid_file_dialog_options 约束。
struct FileDialogOptions {
    std::string title;
    std::filesystem::path default_path;
    std::vector<FileDialogFilter> filters;
    bool multi_select = false;
    bool directory = false;
    bool save = false;
    // 保存框的默认扩展名（不含点，如 "png"）；用户没写扩展名时由后端补上。
    std::string default_extension;
};

// 对话框结果：取消或失败时 confirmed 为 false 且 paths 为空。
struct FileDialogResult {
    bool confirmed = false;
    std::vector<std::filesystem::path> paths;
};

// 结果回调：恰在平台 UI 线程触发一次；调用方不得假设对话框是同步或异步完成。
using FileDialogCallback = std::function<void(const FileDialogResult&)>;

// 纯校验：save 与 directory 互斥；multi_select 仅打开态允许；filters 仅非目录态允许
// 且展示名与模式均非空；title 与各字符串不得含控制字符；default_extension 不含点。
// 不访问任何系统 API，便于测试。
bool valid_file_dialog_options(const FileDialogOptions& options) noexcept;

}  // namespace fns::kernel
