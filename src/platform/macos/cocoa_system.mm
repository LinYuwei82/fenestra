// 本文件按 MRC 编译（未启用 -fobjc-arc）：ObjC 对象只在主线程使用，
// 不跨线程/block 传递；跨调用持有的是进程级单例（有意不释放）。
#include "cocoa_system.h"

#import <Cocoa/Cocoa.h>
#import <Security/Security.h>

#include <string>
#include <utility>
#include <vector>

namespace {

std::string to_utf8(NSString* text) {
    if (text == nil) {
        return {};
    }
    const char* raw = text.UTF8String;
    return raw == nullptr ? std::string{} : std::string(raw);
}

NSString* to_ns(std::string_view text) {
    return [[NSString alloc] initWithBytes:text.data()
                                    length:text.size()
                                  encoding:NSUTF8StringEncoding];
}

}  // namespace

// 菜单命令转发：representedObject 保存命令 id。
@interface FnsMenuTarget : NSObject
@property(nonatomic, copy) void (^on_command)(NSString*);
- (void)onMenu:(id)sender;
@end

@implementation FnsMenuTarget

- (void)onMenu:(id)sender {
    if (self.on_command == nil) {
        return;
    }
    id identifier = [sender representedObject];
    if ([identifier isKindOfClass:[NSString class]]) {
        self.on_command((NSString*)identifier);
    }
}

@end

// 托盘图标点击：仅在未设置菜单时触发（设置菜单后由 NSMenu 接管点击）。
@interface FnsTrayTarget : NSObject
@property(nonatomic, copy) void (^on_activate)(void);
- (void)onActivate:(id)sender;
@end

@implementation FnsTrayTarget

- (void)onActivate:(id)sender {
    (void)sender;
    if (self.on_activate != nil) {
        self.on_activate();
    }
}

@end

namespace fns::kernel::cocoa_detail {
namespace {

// 标准编辑项直接挂到响应链，由当前第一响应者（WKWebView 内编辑器）处理。
SEL standard_selector(StandardEditCommand command) {
    switch (command) {
        case StandardEditCommand::Undo:
            return @selector(undo:);
        case StandardEditCommand::Redo:
            return @selector(redo:);
        case StandardEditCommand::Cut:
            return @selector(cut:);
        case StandardEditCommand::Copy:
            return @selector(copy:);
        case StandardEditCommand::Paste:
            return @selector(paste:);
        case StandardEditCommand::Delete:
            return @selector(delete:);
        case StandardEditCommand::SelectAll:
            return @selector(selectAll:);
        case StandardEditCommand::None:
            break;
    }
    return nil;
}

// 把平台无关菜单递归转换为 NSMenu；命令项统一挂到 target。
NSMenu* build_menu(const Menu& items, FnsMenuTarget* target) {
    NSMenu* menu = [[NSMenu alloc] initWithTitle:@""];
    menu.autoenablesItems = NO;
    for (const MenuItem& item : items) {
        switch (item.kind) {
            case MenuItemKind::Separator:
                [menu addItem:[NSMenuItem separatorItem]];
                break;
            case MenuItemKind::Submenu: {
                NSMenuItem* parent = [[NSMenuItem alloc] initWithTitle:to_ns(item.label)
                                                                action:nil
                                                         keyEquivalent:@""];
                if (!item.accessible_name.empty()) {
                    [parent setAccessibilityLabel:to_ns(item.accessible_name)];
                }
                parent.submenu = build_menu(item.children, target);
                [menu addItem:parent];
                break;
            }
            case MenuItemKind::Command: {
                const SEL standard = standard_selector(item.standard);
                NSMenuItem* entry = [[NSMenuItem alloc]
                     initWithTitle:to_ns(item.label)
                            action:standard != nil ? standard : @selector(onMenu:)
                     keyEquivalent:@""];
                if (!item.accessible_name.empty()) {
                    [entry setAccessibilityLabel:to_ns(item.accessible_name)];
                }
                // 标准编辑项 target 为 nil，沿响应链交给 WKWebView 内的编辑器。
                entry.target = standard != nil ? nil : target;
                if (standard == nil) {
                    entry.representedObject = to_ns(item.id);
                }
                entry.enabled = item.enabled ? YES : NO;
                entry.state = item.checked ? NSControlStateValueOn : NSControlStateValueOff;
                [menu addItem:entry];
                break;
            }
        }
    }
    return menu;
}

}  // namespace

SystemIntegration::SystemIntegration() = default;

SystemIntegration::~SystemIntegration() {
    tray_hide();
    bar_menu_ = nullptr;
    tray_menu_ = nullptr;
    tray_menu_target_ = nullptr;
    bar_target_ = nullptr;
    tray_target_ = nullptr;
}

bool SystemIntegration::tray_show(const TrayOptions& options) {
    @autoreleasepool {
        NSStatusItem* status_item = (__bridge NSStatusItem*)status_item_;
        if (status_item == nil) {
            status_item = [[NSStatusBar systemStatusBar]
                statusItemWithLength:NSVariableStatusItemLength];
            status_item_ = (__bridge void*)status_item;
        }
        if (status_item == nil) {
            return false;
        }
        NSStatusBarButton* button = status_item.button;
        if (button != nil) {
            NSImage* image = nil;
            if (!options.icon_path.empty()) {
                image = [[NSImage alloc] initWithContentsOfFile:to_ns(options.icon_path)];
            }
            if (image == nil) {
                image = [NSImage imageNamed:NSImageNameApplicationIcon];
            }
            button.image = image;
            button.toolTip = to_ns(options.tooltip.empty() ? std::string("Fenestra")
                                                           : options.tooltip);
            if (button != nil && !options.accessible_name.empty()) {
                button.accessibilityLabel = to_ns(options.accessible_name);
            }
            FnsTrayTarget* target = (__bridge FnsTrayTarget*)tray_target_;
            if (target == nil) {
                target = [[FnsTrayTarget alloc] init];
                tray_target_ = (__bridge void*)target;
            }
            target.on_activate = ^{
              if (activate_) {
                  activate_();
              }
            };
            button.target = target;
            button.action = @selector(onActivate:);
        }
        if (tray_menu_ != nullptr) {
            status_item.menu = (__bridge NSMenu*)tray_menu_;
        }
        return true;
    }
}

void SystemIntegration::tray_hide() {
    NSStatusItem* status_item = (__bridge NSStatusItem*)status_item_;
    if (status_item != nil) {
        [[NSStatusBar systemStatusBar] removeStatusItem:status_item];
        status_item_ = nullptr;
    }
}

bool SystemIntegration::tray_set_tooltip(std::string_view tooltip) {
    if (tooltip.empty()) {
        return false;
    }
    NSStatusItem* status_item = (__bridge NSStatusItem*)status_item_;
    if (status_item != nil && status_item.button != nil) {
        status_item.button.toolTip = to_ns(tooltip);
    }
    return true;
}

bool SystemIntegration::tray_set_menu(const Menu& menu) {
    if (!validate_menu(menu).empty()) {
        return false;
    }
    if (menu.empty()) {
        tray_menu_ = nullptr;
        tray_menu_target_ = nullptr;
    } else {
        FnsMenuTarget* target = (__bridge FnsMenuTarget*)tray_menu_target_;
        if (target == nil) {
            target = [[FnsMenuTarget alloc] init];
            tray_menu_target_ = (__bridge void*)target;
        }
        target.on_command = ^(NSString* identifier) {
          if (tray_command_) {
              tray_command_(to_utf8(identifier));
          }
        };
        tray_menu_ = (__bridge void*)build_menu(menu, target);
    }
    NSStatusItem* status_item = (__bridge NSStatusItem*)status_item_;
    if (status_item != nil) {
        status_item.menu = (__bridge NSMenu*)tray_menu_;
    }
    return true;
}

void SystemIntegration::tray_set_handlers(
    std::function<void()> activate, std::function<void(std::string_view)> command) {
    activate_ = std::move(activate);
    tray_command_ = std::move(command);
}

bool SystemIntegration::notify(const Notification& notification) {
    if (!valid_notification(notification)) {
        return false;
    }
    @autoreleasepool {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        NSUserNotification* note = [[NSUserNotification alloc] init];
        note.title = to_ns(notification.accessible_name.empty() ? notification.title
                                                               : notification.accessible_name);
        note.informativeText = to_ns(notification.body);
        if (notification.silent) {
            note.soundName = nil;
        }
        [[NSUserNotificationCenter defaultUserNotificationCenter] deliverNotification:note];
#pragma clang diagnostic pop
    }
    return true;
}

bool SystemIntegration::clipboard_set_text(std::string_view text) {
    @autoreleasepool {
        NSPasteboard* pasteboard = [NSPasteboard generalPasteboard];
        [pasteboard clearContents];
        return [pasteboard setString:to_ns(text) forType:NSPasteboardTypeString] != NO;
    }
}

std::optional<std::string> SystemIntegration::clipboard_get_text() const {
    @autoreleasepool {
        NSString* text =
            [[NSPasteboard generalPasteboard] stringForType:NSPasteboardTypeString];
        if (text == nil) {
            return std::nullopt;
        }
        return to_utf8(text);
    }
}

bool SystemIntegration::clipboard_set_html(std::string_view html, std::string_view plain_text) {
    if (html.empty()) {
        return false;
    }
    @autoreleasepool {
        NSPasteboard* pasteboard = [NSPasteboard generalPasteboard];
        [pasteboard clearContents];
        bool ok = [pasteboard setString:to_ns(html) forType:NSPasteboardTypeHTML] != NO;
        if (!plain_text.empty()) {
            ok = [pasteboard setString:to_ns(plain_text) forType:NSPasteboardTypeString] != NO &&
                 ok;
        }
        return ok;
    }
}

std::optional<std::string> SystemIntegration::clipboard_get_html() const {
    @autoreleasepool {
        NSString* html =
            [[NSPasteboard generalPasteboard] stringForType:NSPasteboardTypeHTML];
        if (html == nil) {
            return std::nullopt;
        }
        return to_utf8(html);
    }
}

bool SystemIntegration::clipboard_set_image_png(std::string_view png_bytes) {
    if (png_bytes.empty()) {
        return false;
    }
    @autoreleasepool {
        NSData* data = [NSData dataWithBytes:png_bytes.data() length:png_bytes.size()];
        NSPasteboard* pasteboard = [NSPasteboard generalPasteboard];
        [pasteboard clearContents];
        const bool png_ok =
            [pasteboard setData:data forType:NSPasteboardTypePNG] != NO;
        // 同时写入 TIFF，兼容只读取 TIFF 的目标应用。
        NSImage* image = [[NSImage alloc] initWithData:data];
        if (image != nil && image.TIFFRepresentation != nil) {
            [pasteboard setData:image.TIFFRepresentation forType:NSPasteboardTypeTIFF];
        }
        return png_ok;
    }
}

std::optional<std::string> SystemIntegration::clipboard_get_image_png() const {
    @autoreleasepool {
        NSPasteboard* pasteboard = [NSPasteboard generalPasteboard];
        NSData* png = [pasteboard dataForType:NSPasteboardTypePNG];
        if (png != nil && png.length > 0) {
            return std::string(static_cast<const char*>(png.bytes), png.length);
        }
        NSArray<NSImage*>* images =
            [pasteboard readObjectsForClasses:@[ NSImage.class ] options:nil];
        if (images.count == 0) {
            return std::nullopt;
        }
        NSData* tiff = images.firstObject.TIFFRepresentation;
        if (tiff == nil) {
            return std::nullopt;
        }
        NSBitmapImageRep* rep = [NSBitmapImageRep imageRepWithData:tiff];
        NSData* converted =
            [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
        if (converted == nil || converted.length == 0) {
            return std::nullopt;
        }
        return std::string(static_cast<const char*>(converted.bytes), converted.length);
    }
}

namespace {

// 通用密码查询：service/account 组合唯一定位条目。
NSMutableDictionary* secret_query(std::string_view service, std::string_view account) {
    return [@{
        (__bridge id)kSecClass : (__bridge id)kSecClassGenericPassword,
        (__bridge id)kSecAttrService : to_ns(service),
        (__bridge id)kSecAttrAccount : to_ns(account)
    } mutableCopy];
}

}  // namespace

bool SystemIntegration::secret_write(const Secret& secret) {
    if (validate_secret(secret) != Status::Ok) {
        return false;
    }
    @autoreleasepool {
        NSMutableDictionary* query = secret_query(secret.service, secret.account);
        SecItemDelete((__bridge CFDictionaryRef)query);
        NSMutableDictionary* attributes = [query mutableCopy];
        attributes[(__bridge id)kSecValueData] =
            [NSData dataWithBytes:secret.secret.data() length:secret.secret.size()];
        return SecItemAdd((__bridge CFDictionaryRef)attributes, nullptr) == errSecSuccess;
    }
}

std::optional<std::string> SystemIntegration::secret_read(std::string_view service,
                                                           std::string_view account) const {
    @autoreleasepool {
        NSMutableDictionary* query = secret_query(service, account);
        query[(__bridge id)kSecReturnData] = @YES;
        query[(__bridge id)kSecMatchLimit] = (__bridge id)kSecMatchLimitOne;
        CFTypeRef result = nullptr;
        if (SecItemCopyMatching((__bridge CFDictionaryRef)query, &result) != errSecSuccess ||
            result == nullptr) {
            return std::nullopt;
        }
        // 该文件不启用 ARC：手动平衡 Core Foundation 的 +1 引用。
        NSData* data = (NSData*)result;
        std::string value(static_cast<const char*>(data.bytes), data.length);
        CFRelease(result);
        return value;
    }
}

bool SystemIntegration::secret_delete(std::string_view service, std::string_view account) {
    @autoreleasepool {
        NSMutableDictionary* query = secret_query(service, account);
        const OSStatus status = SecItemDelete((__bridge CFDictionaryRef)query);
        return status == errSecSuccess || status == errSecItemNotFound;
    }
}

bool SystemIntegration::set_menu_bar(void* window, const Menu& menu,
                                     std::function<void(std::string_view)> command) {
    (void)window;
    if (!validate_menu(menu).empty()) {
        return false;
    }
    @autoreleasepool {
        FnsMenuTarget* target = (__bridge FnsMenuTarget*)bar_target_;
        if (target == nil) {
            target = [[FnsMenuTarget alloc] init];
            bar_target_ = (__bridge void*)target;
        }
        target.on_command = ^(NSString* identifier) {
          if (bar_command_) {
              bar_command_(to_utf8(identifier));
          }
        };
        bar_command_ = std::move(command);

        NSMenu* main = [[NSMenu alloc] initWithTitle:@""];
        main.autoenablesItems = NO;

        // macOS 约定：首项为应用菜单，至少提供退出命令。
        // 重建主菜单时复用已有的应用菜单，避免丢掉应用插入的「关于」「检查更新」等项。
        NSMenuItem* app_item = [[NSMenuItem alloc] initWithTitle:@""
                                                          action:nil
                                                   keyEquivalent:@""];
        NSMenu* previous = (__bridge NSMenu*)bar_menu_;
        NSMenu* app_menu = nil;
        if (previous != nil && previous.numberOfItems > 0) {
            NSMenuItem* previous_app = previous.itemArray.firstObject;
            // 复用时必须先和旧主菜单解绑：NSMenuItem.submenu 不允许一个菜单同时
            // 挂两个父项（空菜单装默认主菜单、应用随后 set_menu_bar 会走到这里）。
            app_menu = [[previous_app.submenu retain] autorelease];
            previous_app.submenu = nil;
        }
        if (app_menu == nil) {
            app_menu = [[NSMenu alloc] initWithTitle:@""];
        }
        bool has_quit = false;
        for (NSMenuItem* item in app_menu.itemArray) {
            if (item.action == @selector(terminate:)) {
                has_quit = true;
                break;
            }
        }
        if (!has_quit) {
            NSString* quit_title =
                [@"Quit " stringByAppendingString:NSProcessInfo.processInfo.processName];
            NSMenuItem* quit = [[NSMenuItem alloc] initWithTitle:quit_title
                                                          action:@selector(terminate:)
                                                   keyEquivalent:@"q"];
            [app_menu addItem:quit];
        }
        app_item.submenu = app_menu;
        [main addItem:app_item];

        for (const MenuItem& item : menu) {
            // 顶层命令逐项转换，复用 build_menu 的递归逻辑。
            Menu single{item};
            NSMenu* converted = build_menu(single, target);
            while (converted.numberOfItems > 0) {
                NSMenuItem* entry = [converted itemAtIndex:0];
                [converted removeItemAtIndex:0];
                [main addItem:entry];
            }
        }
        bar_menu_ = (__bridge void*)main;
        [NSApp setMainMenu:main];
    }
    return true;
}

}  // namespace fns::kernel::cocoa_detail
