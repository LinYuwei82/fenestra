#pragma once

#include <utility>

#include "fns/updater/config.h"

namespace fns::updater {

// v2 更新器。动作入口随工包落地：check_for_updates（WP-3，同时接管 HttpClient 注入面）、
// download_update（WP-4，多产物＋断点续传）、quit_and_install（WP-5，事件流与安装策略）。
// 本骨架只固定配置真源：所有行为默认值都在这一个构造点生效。
class AutoUpdater {
   public:
    explicit AutoUpdater(UpdaterOptions options) : options_(std::move(options)) {}

    const UpdaterOptions& options() const noexcept { return options_; }

   private:
    UpdaterOptions options_;
};

}  // namespace fns::updater
