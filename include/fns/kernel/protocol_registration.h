#pragma once

#include <string>
#include <vector>

#include "fns/kernel/file_association.h"
#include "fns/kernel/status.h"

namespace fns::kernel {

// 自定义 URL 协议（深链接）注册描述，如 fenestra://open/path?x=1。
struct ProtocolRegistration {
    // 不含 "://"，需符合 RFC 3986 scheme 语法。
    std::string scheme;
    // 显示名（macOS CFBundleURLName / Linux Desktop Name）。
    std::string app_name;
    // 打开命令，必须包含 %1 占位符。
    std::string command;
};

// 各平台注册计划；纯函数生成，不触碰系统状态。
struct ProtocolPlan {
    // Windows：HKCU\Software\Classes 下的键值。
    std::vector<RegistryValue> windows;
    // macOS：Info.plist 的 CFBundleURLTypes 片段。
    std::string macos_plist;
    // Linux：需写入的 desktop 文件名、内容与 xdg-mime 命令。
    std::string linux_desktop_file;
    std::string linux_desktop_entry;
    std::vector<std::string> linux_commands;
};

struct ProtocolResult {
    bool applied = false;
    ProtocolPlan plan;
};

// 纯校验：scheme 语法、显示名与命令占位符。
Status validate_protocol_registration(const ProtocolRegistration& registration) noexcept;

// 纯函数：生成三平台注册计划。
ProtocolPlan plan_protocol_registration(const ProtocolRegistration& registration);

// 注册/注销深链接协议。dry_run 默认为 true，只返回计划；
// 仅当 dry_run=false 才尝试写系统状态：Windows 写 HKCU，Linux 写 desktop 文件并调用 xdg-mime，
// macOS 需要安装包内 Info.plist，运行期返回 NotSupported。
Result<ProtocolResult> register_protocol(const ProtocolRegistration& registration,
                                         bool dry_run = true);
Result<ProtocolResult> unregister_protocol(const ProtocolRegistration& registration,
                                           bool dry_run = true);

}  // namespace fns::kernel
