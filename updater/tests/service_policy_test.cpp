// WP-5 安装策略用例：quit_and_install 三档分派（Q1 默认 DeferredAtStartup）与
// install_pending_at_startup 的事件面。桩共用 service_test_support.h。
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base64.h"
#include "fns/updater/apply.h"
#include "fns/updater/config.h"
#include "fns/updater/error.h"
#include "fns/updater/install.h"
#include "fns/updater/service.h"
#include "fns/updater/updater.h"
#include "service_test_support.h"
#include "updater_test_support.h"

int g_failures = 0;

namespace fs = std::filesystem;
using namespace fns_updater_test;
using namespace fns_service_test;
using fns::updater::AutoUpdater;
using fns::updater::InstallPolicy;
using fns::updater::PendingInstall;
using fns::updater::ServiceOptions;
using fns::updater::UpdateError;
using fns::updater::UpdateInfo;
using fns::updater::UpdaterService;

int main() {
    // ---------- quit_and_install 三档 ----------
    {
        // 默认档：只留标记，一行安装代码都不执行。
        Scratch scratch("fns-service-deferred");
        auto options = scratch.options();
        auto client = std::make_shared<FakeClient>(scratch.payload);
        auto strategy = std::make_unique<SpyStrategy>(std::expected<fs::path, UpdateError>(
            fs::path("/installed/root")));
        SpyStrategy* spy = static_cast<SpyStrategy*>(strategy.get());
        UpdaterService service(AutoUpdater(options, client), ServiceOptions{}, std::move(strategy));
        Recorder recorder(service.events());
        const fs::path package = fs::path(options.download_dir) / "app.pkg";
        write_file(package, "bytes");
        auto info = UpdateInfo{};
        info.version = k_target;
        auto got = fake_result(package, std::byte{0xAB});
        auto deferred = service.quit_and_install(got, info);
        CHECK(deferred.has_value());
        CHECK(deferred && *deferred == package);
        CHECK(spy->apply_calls == 0);  // 反向锚：默认档当场装＝把不可逆动作放回退出路径
        const std::vector<std::string> no_apply{};
        CHECK(recorder.kinds() == no_apply);

        auto marker = fns::updater::read_pending_install(fs::path(options.download_dir));
        CHECK(marker.has_value());
        CHECK(marker && marker->has_value());
        if (marker && marker->has_value()) {
            CHECK(marker->value().package == package);
            CHECK(marker->value().version == "1.4.2");
            CHECK(!marker->value().sha512_b64.empty());  // 证据随标记一起留下
        }
    }

    {
        // ImmediateOnQuit：当场装完，Applying→Applied，且不写待装标记。
        Scratch scratch("fns-service-immediate");
        auto options = scratch.options();
        options.install_policy = InstallPolicy::ImmediateOnQuit;
        auto client = std::make_shared<FakeClient>(scratch.payload);
        auto strategy = std::make_unique<SpyStrategy>(
            std::expected<fs::path, UpdateError>(fs::path("/installed/root")));
        SpyStrategy* spy = static_cast<SpyStrategy*>(strategy.get());
        UpdaterService service(AutoUpdater(options, client), ServiceOptions{}, std::move(strategy));
        Recorder recorder(service.events());
        const fs::path package = fs::path(options.download_dir) / "app.pkg";
        write_file(package, "bytes");
        auto info = UpdateInfo{};
        info.version = k_target;
        auto applied = service.quit_and_install(fake_result(package, std::byte{0x01}), info);
        CHECK(applied.has_value());
        CHECK(applied && *applied == fs::path("/installed/root"));
        CHECK(spy->apply_calls == 1);
        CHECK(spy->applied == package);
        const std::vector<std::string> want{"applying", "applied"};
        CHECK(recorder.kinds() == want);
        auto marker = fns::updater::read_pending_install(fs::path(options.download_dir));
        CHECK(marker && !marker->has_value());  // 当场装完不留下次启动的重复安装
    }

    {
        // RelaunchNow：没交重启目标＝拒绝（框架不猜宿主怎么起），且不先进入 apply。
        Scratch scratch("fns-service-relaunch");
        auto options = scratch.options();
        options.install_policy = InstallPolicy::RelaunchNow;
        auto client = std::make_shared<FakeClient>(scratch.payload);
        auto strategy = std::make_unique<SpyStrategy>(
            std::expected<fs::path, UpdateError>(fs::path("/installed/root")));
        SpyStrategy* spy = static_cast<SpyStrategy*>(strategy.get());
        UpdaterService service(AutoUpdater(options, client), ServiceOptions{}, std::move(strategy));
        const fs::path package = fs::path(options.download_dir) / "app.pkg";
        write_file(package, "bytes");
        auto info = UpdateInfo{};
        info.version = k_target;
        CHECK_ERR(service.quit_and_install(fake_result(package, std::byte{0x02}), info),
                  UpdateError::ApplyUnsupported, "空 relaunch 目标");
        CHECK(spy->apply_calls == 0);  // 反向锚：先装后拒会把宿主已退出路径上的动作做掉

        // 交付了目标就装完调 relaunch：映像不存在＝返回失败，但安装本身仍算完成。
        ServiceOptions service_options;
        service_options.relaunch_exe = scratch.root / "no-such-exe";
        auto second = std::make_unique<SpyStrategy>(
            std::expected<fs::path, UpdateError>(fs::path("/installed/root")));
        SpyStrategy* second_spy = static_cast<SpyStrategy*>(second.get());
        UpdaterService rearmed(AutoUpdater(options, client), service_options, std::move(second));
        Recorder second_recorder(rearmed.events());
        auto done = rearmed.quit_and_install(fake_result(package, std::byte{0x03}), info);
        CHECK(done.has_value());
        CHECK(second_spy->apply_calls == 1);
        const std::vector<std::string> want{"applying", "applied"};
        CHECK(second_recorder.kinds() == want);
    }

    {
        // 没有策略／策略判失败／启动补装缺策略：三处都不得静默成功。
        Scratch scratch("fns-service-nofactory");
        auto options = scratch.options();
        options.install_policy = InstallPolicy::ImmediateOnQuit;
        auto client = std::make_shared<FakeClient>(scratch.payload);
        UpdaterService bare(AutoUpdater(options, client), ServiceOptions{});
        Recorder recorder(bare.events());
        const fs::path package = fs::path(options.download_dir) / "app.pkg";
        write_file(package, "bytes");
        auto info = UpdateInfo{};
        info.version = k_target;
        CHECK_ERR(bare.quit_and_install(fake_result(package, std::byte{0x04}), info),
                  UpdateError::ApplyUnsupported, "无策略不当成已装");

        // 有策略但落地失败：错误码原样回传，且不发 Applied。
        auto failing = std::make_unique<SpyStrategy>(
            std::expected<fs::path, UpdateError>(std::unexpected(UpdateError::ApplyVerifyFailed)));
        UpdaterService broken(AutoUpdater(options, client), ServiceOptions{}, std::move(failing));
        Recorder broken_recorder(broken.events());
        CHECK_ERR(broken.quit_and_install(fake_result(package, std::byte{0x05}), info),
                  UpdateError::ApplyVerifyFailed, "落地失败可见");
        const std::vector<std::string> failed_want{"applying", "error/apply verify failed"};
        CHECK(broken_recorder.kinds() == failed_want);

        // 启动补装缺策略：报拒绝，标记留在原地等宿主交出策略。
        Scratch pending("fns-service-pending");
        auto pending_options = pending.options();
        auto pending_client = std::make_shared<FakeClient>(pending.payload);
        UpdaterService no_strategy(AutoUpdater(pending_options, pending_client), ServiceOptions{});
        auto entry = PendingInstall{};
        entry.package = fs::path(pending_options.download_dir) / "app.pkg";
        entry.version = "1.4.2";
        entry.sha512_b64 = fns::updater::base64_encode(std::vector<std::byte>(64));
        write_file(entry.package, "bytes");
        CHECK(fns::updater::write_pending_install(fs::path(pending_options.download_dir), entry)
                  .has_value());
        CHECK_ERR(no_strategy.install_pending_at_startup(), UpdateError::ApplyUnsupported,
                  "无策略不补装");
        auto kept = fns::updater::read_pending_install(fs::path(pending_options.download_dir));
        CHECK(kept && kept->has_value());  // 反向锚：拒绝时清标记＝把更新永久丢掉
    }

    std::printf("service_policy_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
