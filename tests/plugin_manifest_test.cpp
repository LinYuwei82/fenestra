// 插件清单：语义化版本解析/比较、键值校验、行号错误与宿主兼容性判断。
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

#include "fns/kernel/plugin.h"
#include "fns/kernel/plugin_manifest.h"
#include "fns/kernel/version.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

using fns::kernel::check_plugin_compatibility;
using fns::kernel::compare_semantic_version;
using fns::kernel::load_plugin_manifest;
using fns::kernel::parse_plugin_manifest;
using fns::kernel::parse_semantic_version;
using fns::kernel::plugin_manifest_path;
using fns::kernel::PluginManifest;
using fns::kernel::SemanticVersion;

void test_semantic_version() {
    const auto version = parse_semantic_version("1.2.3");
    CHECK(version.has_value());
    CHECK(version.has_value() && version->major == 1 && version->minor == 2 && version->patch == 3);
    CHECK(version.has_value() && version->to_string() == "1.2.3");

    CHECK(!parse_semantic_version("1.2").has_value());
    CHECK(!parse_semantic_version("1").has_value());
    CHECK(!parse_semantic_version("1.2.3.4").has_value());
    CHECK(!parse_semantic_version("1.2.x").has_value());
    CHECK(!parse_semantic_version("").has_value());
    CHECK(!parse_semantic_version("1..2").has_value());
    CHECK(!parse_semantic_version("1.2.-3").has_value());

    const auto low = parse_semantic_version("0.9.9");
    const auto high = parse_semantic_version("0.10.0");
    CHECK(low.has_value() && high.has_value());
    if (low && high) {
        CHECK(compare_semantic_version(*low, *high) < 0);
        CHECK(compare_semantic_version(*high, *low) > 0);
        CHECK(compare_semantic_version(*low, *low) == 0);
    }
}

void test_parse_valid() {
    constexpr std::string_view text =
        "# 插件清单\n"
        "\n"
        "name = demo.plugin\r\n"
        "version=2.3.4\r\n"
        "abi = 7\r\n"
        "min_host=0.1.0\n"
        "max_host = 1.0.0\n";
    const auto manifest = parse_plugin_manifest(text);
    CHECK(manifest.has_value());
    if (!manifest) {
        std::fprintf(stderr, "parse failed: %s\n", manifest.error().to_string().c_str());
        return;
    }
    CHECK(manifest->name == "demo.plugin");
    CHECK(manifest->version.to_string() == "2.3.4");
    CHECK(manifest->abi == 7);
    CHECK(manifest->min_host.has_value() && manifest->min_host->to_string() == "0.1.0");
    CHECK(manifest->max_host.has_value() && manifest->max_host->to_string() == "1.0.0");

    // min_host / max_host 可省略。
    const auto minimal = parse_plugin_manifest("name=x\nversion=0.0.1\nabi=1\n");
    CHECK(minimal.has_value());
    CHECK(minimal.has_value() && !minimal->min_host && !minimal->max_host);
}

void test_parse_errors() {
    const auto bad_version = parse_plugin_manifest("name=x\nversion=1.2\nabi=1\n");
    CHECK(!bad_version.has_value());
    CHECK(bad_version.error().line == 2);
    CHECK(bad_version.error().to_string().starts_with("line 2: "));

    const auto unknown = parse_plugin_manifest("name=x\nversion=1.2.3\nabi=1\nfoo=bar\n");
    CHECK(!unknown.has_value());
    CHECK(unknown.error().line == 4);
    CHECK(unknown.error().message.find("foo") != std::string::npos);

    const auto duplicate = parse_plugin_manifest("name=x\nname=y\nversion=1.2.3\nabi=1\n");
    CHECK(!duplicate.has_value());
    CHECK(duplicate.error().line == 2);

    const auto no_equals = parse_plugin_manifest("name=x\nversion 1.2.3\nabi=1\n");
    CHECK(!no_equals.has_value());
    CHECK(no_equals.error().line == 2);

    const auto bad_abi = parse_plugin_manifest("name=x\nversion=1.2.3\nabi=-1\n");
    CHECK(!bad_abi.has_value());
    CHECK(bad_abi.error().line == 3);

    const auto missing_name = parse_plugin_manifest("version=1.2.3\nabi=1\n");
    CHECK(!missing_name.has_value());
    CHECK(missing_name.error().line == 0);
    CHECK(missing_name.error().message.find("name") != std::string::npos);

    const auto missing_abi = parse_plugin_manifest("name=x\nversion=1.2.3\n");
    CHECK(!missing_abi.has_value());
    CHECK(missing_abi.error().line == 0);

    const auto reversed = parse_plugin_manifest(
        "name=x\nversion=1.2.3\nabi=1\nmin_host=2.0.0\nmax_host=1.0.0\n");
    CHECK(!reversed.has_value());
    CHECK(reversed.error().line == 5);
    CHECK(reversed.error().message.find("min_host") != std::string::npos);
}

void test_load_file() {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "fenestra-plugin-manifest-test";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root, ec);

    const std::filesystem::path plugin = root / "demo.fnsplugin";
    {
        std::ofstream out(fns::kernel::plugin_manifest_path(plugin), std::ios::binary);
        out << "name=demo\nversion=1.0.0\nabi=1\n";
    }
    const auto loaded = load_plugin_manifest(fns::kernel::plugin_manifest_path(plugin));
    CHECK(loaded.has_value());
    CHECK(loaded.has_value() && loaded->name == "demo");

    const auto missing = load_plugin_manifest(root / "missing.manifest");
    CHECK(!missing.has_value());
    CHECK(missing.error().line == 0);
    CHECK(!missing.error().message.empty());

    std::filesystem::remove_all(root, ec);
}

void test_compatibility() {
    const auto host = parse_semantic_version(std::string(fns::kernel::kVersionString));
    CHECK(host.has_value());
    if (!host) {
        return;
    }

    PluginManifest manifest;
    manifest.name = "demo";
    manifest.version = SemanticVersion{1, 0, 0};
    manifest.abi = fns::kernel::kPluginAbiVersion;

    // 无版本约束时只校验 ABI。
    auto result = check_plugin_compatibility(manifest, fns::kernel::kPluginAbiVersion, *host);
    CHECK(result.compatible);
    CHECK(result.message.empty());

    result = check_plugin_compatibility(manifest, fns::kernel::kPluginAbiVersion + 1, *host);
    CHECK(!result.compatible);
    CHECK(result.message.find("ABI") != std::string::npos);

    // 闭区间边界：等于下限/上限都兼容。
    manifest.min_host = *host;
    manifest.max_host = *host;
    CHECK(check_plugin_compatibility(manifest, fns::kernel::kPluginAbiVersion, *host).compatible);

    manifest.min_host = SemanticVersion{host->major, host->minor, host->patch + 1};
    result = check_plugin_compatibility(manifest, fns::kernel::kPluginAbiVersion, *host);
    CHECK(!result.compatible);
    CHECK(result.message.find("低于") != std::string::npos);

    manifest.min_host.reset();
    manifest.max_host = SemanticVersion{0, 0, 0};
    result = check_plugin_compatibility(manifest, fns::kernel::kPluginAbiVersion, *host);
    CHECK(!result.compatible);
    CHECK(result.message.find("高于") != std::string::npos);

    CHECK(fns::kernel::plugin_manifest_path("a/b/plugin.dll") ==
          std::filesystem::path("a/b/plugin.dll.manifest"));
}

}  // namespace

int main() {
    test_semantic_version();
    test_parse_valid();
    test_parse_errors();
    test_load_file();
    test_compatibility();

    std::printf("plugin_manifest_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
