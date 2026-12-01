// 文件关联：纯校验、注册表计划与 dry-run 默认行为。绝不触碰真实系统状态。
#include <cstdio>
#include <string>
#include <vector>

#include "fns/kernel/file_association.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

using fns::kernel::FileAssociation;
using fns::kernel::Status;

FileAssociation sample() {
    FileAssociation association;
    association.extension = ".fns";
    association.prog_id = "Fenestra.Document";
    association.description = "Fenestra Document";
    association.command = "\"C:\\Fenestra\\fenestra.exe\" \"%1\"";
    association.icon = "C:\\Fenestra\\app.ico";
    return association;
}

void check_validation() {
    CHECK(fns::kernel::validate_file_association(sample()) == Status::Ok);

    FileAssociation bad = sample();
    bad.extension = "fns";
    CHECK(fns::kernel::validate_file_association(bad) == Status::InvalidArgument);

    bad = sample();
    bad.extension = ".f.ns";
    CHECK(fns::kernel::validate_file_association(bad) == Status::InvalidArgument);

    bad = sample();
    bad.extension = ".f ns";
    CHECK(fns::kernel::validate_file_association(bad) == Status::InvalidArgument);

    bad = sample();
    bad.prog_id = "Fenestra";
    CHECK(fns::kernel::validate_file_association(bad) == Status::InvalidArgument);

    bad = sample();
    bad.prog_id = "Fenestra Doc";
    CHECK(fns::kernel::validate_file_association(bad) == Status::InvalidArgument);

    bad = sample();
    bad.description.clear();
    CHECK(fns::kernel::validate_file_association(bad) == Status::InvalidArgument);

    bad = sample();
    bad.command = "\"C:\\Fenestra\\fenestra.exe\"";
    CHECK(fns::kernel::validate_file_association(bad) == Status::InvalidArgument);
}

void check_plan() {
    const auto plan = fns::kernel::plan_file_association(sample());
    CHECK(plan.size() == 4);
    CHECK(plan[0].subkey == ".fns");
    CHECK(plan[0].name.empty());
    CHECK(plan[0].value == "Fenestra.Document");
    CHECK(plan[1].subkey == "Fenestra.Document");
    CHECK(plan[1].value == "Fenestra Document");
    CHECK(plan[2].subkey == "Fenestra.Document\\DefaultIcon");
    CHECK(plan[2].value == "C:\\Fenestra\\app.ico");
    CHECK(plan[3].subkey == "Fenestra.Document\\shell\\open\\command");
    CHECK(plan[3].value == "\"C:\\Fenestra\\fenestra.exe\" \"%1\"");

    // 无图标时省略 DefaultIcon 项。
    FileAssociation no_icon = sample();
    no_icon.icon.clear();
    CHECK(fns::kernel::plan_file_association(no_icon).size() == 3);

    const auto removals = fns::kernel::plan_unregister_file_association(sample());
    CHECK(removals.size() == 2);
    CHECK(removals[0] == "Fenestra.Document");
    CHECK(removals[1] == ".fns");
}

void check_dry_run() {
    // 默认 dry-run：返回计划但绝不写入系统。
    const auto registered = fns::kernel::register_file_association(sample());
    CHECK(registered.has_value());
    CHECK(registered.has_value() && !registered->applied);
    CHECK(registered.has_value() && registered->writes.size() == 4);

    const auto unregistered = fns::kernel::unregister_file_association(sample());
    CHECK(unregistered.has_value());
    CHECK(unregistered.has_value() && !unregistered->applied);
    CHECK(unregistered.has_value() && unregistered->removals.size() == 2);

    // 显式 dry-run 同样只生成计划。
    const auto explicit_dry = fns::kernel::register_file_association(sample(), true);
    CHECK(explicit_dry.has_value() && !explicit_dry->applied);

    // 非法输入在任何模式下都被拒绝，且不会进入写入路径。
    FileAssociation bad = sample();
    bad.extension = "bad";
    const auto rejected = fns::kernel::register_file_association(bad, true);
    CHECK(!rejected.has_value());
    CHECK(!rejected.has_value() && rejected.error() == Status::InvalidArgument);

#if !defined(_WIN32)
    // 非 Windows 平台不提供真实写入，必须明确报告不支持。
    const auto unsupported = fns::kernel::register_file_association(sample(), false);
    CHECK(!unsupported.has_value());
    CHECK(!unsupported.has_value() && unsupported.error() == Status::NotSupported);
#endif
    // Windows 上不执行 dry_run=false 的测试，避免改动本机关联。
}

}  // namespace

int main() {
    check_validation();
    check_plan();
    check_dry_run();

    if (g_failures != 0) {
        std::fprintf(stderr, "file_association_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("file_association_test: ALL PASS\n");
    return 0;
}
