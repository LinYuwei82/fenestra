// 深链接协议注册：校验、三平台注册计划与 dry-run 行为（不触碰系统状态）。
#include <iostream>
#include <string>

#include "fns/kernel/protocol_registration.h"

namespace {

using fns::kernel::plan_protocol_registration;
using fns::kernel::ProtocolRegistration;
using fns::kernel::register_protocol;
using fns::kernel::Status;
using fns::kernel::unregister_protocol;
using fns::kernel::validate_protocol_registration;

int g_failures = 0;

void check(bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << "\n";
        ++g_failures;
    }
}

bool contains(const std::string& text, const std::string& needle) {
    return text.find(needle) != std::string::npos;
}

ProtocolRegistration sample() {
    return ProtocolRegistration{"fenestra", "Fenestra", "\"C:\\Apps\\fenestra.exe\" \"%1\""};
}

}  // namespace

int main() {
    check(validate_protocol_registration(sample()) == Status::Ok, "valid registration rejected");

    auto bad = sample();
    bad.scheme = "1abc";
    check(validate_protocol_registration(bad) == Status::InvalidArgument,
          "scheme starting with digit must fail");
    bad.scheme = "fenestra://";
    check(validate_protocol_registration(bad) == Status::InvalidArgument,
          "scheme with :// must fail");
    bad = sample();
    bad.app_name.clear();
    check(validate_protocol_registration(bad) == Status::InvalidArgument,
          "empty app name must fail");
    bad = sample();
    bad.command = "fenestra.exe";
    check(validate_protocol_registration(bad) == Status::InvalidArgument,
          "command without %1 must fail");
    bad = sample();
    bad.scheme = "my-app.v2";
    check(validate_protocol_registration(bad) == Status::Ok, "RFC 3986 scheme characters rejected");

    const auto plan = plan_protocol_registration(sample());
    check(plan.windows.size() == 3, "windows plan must contain three values");
    if (plan.windows.size() == 3) {
        check(plan.windows[0].value == "URL:Fenestra", "windows default value mismatch");
        check(plan.windows[1].name == "URL Protocol", "windows URL Protocol marker missing");
        check(contains(plan.windows[2].subkey, "shell\\open\\command"),
              "windows command key mismatch");
        check(plan.windows[2].value == "\"C:\\Apps\\fenestra.exe\" \"%1\"",
              "windows command value mismatch");
    }
    check(contains(plan.macos_plist, "CFBundleURLTypes"), "macOS plist missing URL types");
    check(contains(plan.macos_plist, "<string>fenestra</string>"), "macOS plist missing scheme");
    check(contains(plan.macos_plist, "<string>Fenestra</string>"), "macOS plist missing app name");
    check(contains(plan.linux_desktop_entry, "MimeType=x-scheme-handler/fenestra;"),
          "linux desktop missing mime handler");
    check(contains(plan.linux_desktop_entry, "Exec=\"C:\\Apps\\fenestra.exe\" \"%u\""),
          "linux Exec must use %u placeholder");
    check(!plan.linux_commands.empty() && contains(plan.linux_commands.front(), "xdg-mime default"),
          "linux registration command missing");

    const auto registered = register_protocol(sample(), true);
    check(registered.has_value(), "dry-run register must succeed");
    if (registered.has_value()) {
        check(!registered->applied, "dry-run must not apply changes");
        check(registered->plan.windows.size() == 3, "dry-run must return the plan");
    }
    const auto unregistered = unregister_protocol(sample(), true);
    check(unregistered.has_value(), "dry-run unregister must succeed");
    if (unregistered.has_value()) {
        check(!unregistered->applied, "dry-run unregister must not apply changes");
    }

    auto invalid = sample();
    invalid.command = "no-placeholder";
    check(!register_protocol(invalid, true).has_value(), "invalid registration must fail");

    if (g_failures == 0) {
        std::cout << "protocol registration verified\n";
    }
    return g_failures == 0 ? 0 : 1;
}
