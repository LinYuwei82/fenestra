#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace fns::kernel {

// 语义化版本 major.minor.patch；仅支持数字段，不支持预发布与构建元数据。
struct SemanticVersion {
    int major = 0;
    int minor = 0;
    int patch = 0;

    std::string to_string() const;
};

// 解析 "major.minor.patch"；段数不足、非数字或溢出返回 nullopt。
std::optional<SemanticVersion> parse_semantic_version(std::string_view text);

// 版本比较：lhs 小于/等于/大于 rhs 分别返回 -1/0/1。
int compare_semantic_version(const SemanticVersion& lhs, const SemanticVersion& rhs);

// 清单错误；line 为 1 起的行号，0 表示文件级错误（如无法读取）。
struct PluginManifestError {
    std::size_t line = 0;
    std::string message;

    std::string to_string() const;
};

// 插件清单（`<plugin>.manifest`）：标识插件身份、ABI 与宿主版本范围。
// 键值行格式：name=、version=、abi= 必填；min_host=、max_host= 可选且闭区间。
struct PluginManifest {
    std::string name;
    SemanticVersion version;
    std::uint32_t abi = 0;
    std::optional<SemanticVersion> min_host;
    std::optional<SemanticVersion> max_host;
};

// 清单文件路径：插件路径追加 ".manifest"。
std::filesystem::path plugin_manifest_path(const std::filesystem::path& plugin);

// 解析清单文本；空行与以 '#' 开头的注释行会被忽略。
std::expected<PluginManifest, PluginManifestError> parse_plugin_manifest(std::string_view text);

// 读取并解析清单；文件不可读时返回行号 0 的错误。
std::expected<PluginManifest, PluginManifestError> load_plugin_manifest(
    const std::filesystem::path& path);

struct PluginCompatibility {
    bool compatible = false;
    std::string message;
};

// 校验清单与宿主是否兼容：ABI 必须相等，宿主版本必须落在闭区间内。
PluginCompatibility check_plugin_compatibility(const PluginManifest& manifest,
                                               std::uint32_t host_abi,
                                               const SemanticVersion& host_version);

}  // namespace fns::kernel
