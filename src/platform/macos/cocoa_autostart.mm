// Cocoa 开机自启实现：SMAppService.mainApp 登录项（设计口径见 cocoa_autostart.h）。
// ARC 编译（与 cocoa_platform.mm 对齐，CMake 侧 -fobjc-arc）。
#import <Foundation/Foundation.h>
#import <ServiceManagement/ServiceManagement.h>

#include <string>

#include "cocoa_autostart.h"
#include "fns/kernel/status.h"

namespace fns::kernel::cocoa_detail {

bool autostart_supported() {
    if (@available(macOS 13, *)) {
        return true;
    }
    return false;  // macOS 12 及以下：无 SMAppService，也不做 legacy 回落。
}

Status autostart_set(bool enable, std::string_view extra_args) {
    (void)extra_args;  // SMAppService 对主应用无带参拉起能力，mac 如实忽略。
    if (@available(macOS 13, *)) {
        if (![NSThread isMainThread]) {
            return Status::WrongThread;  // 后端自检兜底；Runtime 守卫在前。
        }
        NSError* error = nil;
        const BOOL ok = enable ? [[SMAppService mainAppService] registerAndReturnError:&error]
                               : [[SMAppService mainAppService] unregisterAndReturnError:&error];
        if (ok) {
            return Status::Ok;
        }
        // 未注册项 unregister 报「找不到」：幂等删除视为成功（设计 §3.2 卸载
        // 判据），错误码经 NSFileDoesNotExistError 族呈现，不枚举魔数。
        if (!enable && error != nil && [error.domain isEqualToString:NSPOSIXErrorDomain] &&
            error.code == ENOENT) {
            return Status::Ok;
        }
        return Status::Failed;  // 权限/策略拒绝不假成功，detail 由内核侧补齐。
    }
    return Status::NotSupported;
}

std::optional<bool> autostart_enabled() {
    if (@available(macOS 13, *)) {
        if (![NSThread isMainThread]) {
            return std::nullopt;  // 非主线程无从同步回读，答「无法知晓」。
        }
        const SMAppServiceStatus status = [[SMAppService mainAppService] status];
        switch (status) {
            case SMAppServiceStatusEnabled:
                return true;
            case SMAppServiceStatusRequiresApproval:
                return true;  // 已登记、待用户在系统设置批准；能否拉起以批准为准。
            case SMAppServiceStatusNotRegistered:
                return false;
            case SMAppServiceStatusNotFound:
                return false;  // 主应用身份不可解析（非 bundle 环境）：未自启。
            default:
                return std::nullopt;  // 未来新增状态不猜语义。
        }
    }
    return std::nullopt;
}

}  // namespace fns::kernel::cocoa_detail
