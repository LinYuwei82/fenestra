#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace fns::cli::detail {

// vanilla-ts / vue-ts / react-ts / svelte；未知名称返回 false 并写入 error。
bool write_extra_template(std::string_view name, const std::filesystem::path& frontend,
                          const std::string& app_name, std::string& error);

}  // namespace fns::cli::detail
