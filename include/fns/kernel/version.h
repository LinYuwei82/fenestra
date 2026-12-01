#pragma once

#include <string_view>

namespace fns::kernel {

// 内核骨架版本号；与生成器、updater 的版本相互独立。
inline constexpr int kVersionMajor = 0;
inline constexpr int kVersionMinor = 1;
inline constexpr int kVersionPatch = 0;
inline constexpr std::string_view kVersionString = "0.1.0";

}  // namespace fns::kernel
