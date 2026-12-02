#pragma once

// WebKitGTK 兼容层。
// 2.44 起公共头从 webkit2/ 迁移到 webkit/，具体使用哪一个由 CMake 在配置阶段
// 探测后写入 fns_webkit_config.h。业务代码只包含本头，不直接依赖头文件目录，
// 也不在源码里散落 __has_include 或版本判断。

#include "fns_webkit_config.h"

#include <gtk/gtk.h>
#include <jsc/jsc.h>

#ifdef FNS_WEBKIT_UMBRELLA_HEADER
#include FNS_WEBKIT_UMBRELLA_HEADER
#else
#error "WebKitGTK umbrella header not found; configure with pkg-config webkit2gtk-4.1"
#endif
