// WP-9「update-cancelled」用例：中止（pre_apply 否决／宿主主动取消）必须走独立事件格子，
// 不再被静默吞掉，也不计入退避用的连续失败数。
// 钉的是三件事：事件序列里出现 update-cancelled、同序列里不出现 error、待装标记在取消后仍在。
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base64.h"
#include "fns/crypto/sha512.h"
#include "fns/updater/electron_compat.h"
#include "fns/updater/error.h"
#include "fns/updater/events.h"
#include "fns/updater/install.h"
#include "fns/updater/service.h"
#include "fns/updater/updater.h"
#include "service_test_support.h"
#include "updater_test_support.h"

int g_failures = 0;

namespace fs = std::filesystem;
using namespace fns_updater_test;
using namespace fns_service_test;
using fns::crypto::Sha512;
using fns::updater::AutoUpdater;
using fns::updater::base64_encode;
using fns::updater::DeferredInstallOutcome;
using fns::updater::electron::kOnNextLaunch;
using fns::updater::HttpHeaderEntry;
using fns::updater::HttpResponse;
using fns::updater::InstallPolicy;
using fns::updater::PendingInstall;
using fns::updater::ServiceOptions;
using fns::updater::UpdateError;
using fns::updater::UpdateEvent;
using fns::updater::UpdateEventBus;
using fns::updater::UpdateInfo;
using fns::updater::UpdaterService;
using fns::updater::write_pending_install;

namespace {

// pre_apply 否决＝宿主的「用户取消确认框」形态：apply 一次都不该被调到。
struct VetoStrategy final : ApplyStrategy {
    bool pre_apply(const fs::path& package) override {
        ++pre_calls;
        veto_path = package;
        return false;
    }
    std::expected<fs::path, UpdateError> apply(const fs::path& package) override {
        ++apply_calls;
        applied = package;
        return package;
    }
    fs::path veto_path;
    fs::path applied;
    int pre_calls = 0;
    int apply_calls = 0;
};

// apply 里返回 Cancelled＝「已经进入安装动作后被中止」，回执同样不能是 error。
struct CancelInApplyStrategy final : ApplyStrategy {
    std::expected<fs::path, UpdateError> apply(const fs::path& package) override {
        ++apply_calls;
        applied = package;
        return std::unexpected(UpdateError::Cancelled);
    }
    fs::path applied;
    int apply_calls = 0;
};

// feed 请求即被取消：tick() 侧的 Cancelled 路由与退避计数。
struct CancelClient final : HttpClient {
    std::expected<HttpResponse, UpdateError> get(std::string_view) override {
        ++requests;
        return std::unexpected(UpdateError::Cancelled);
    }
    std::expected<HttpResponse, UpdateError> get(std::string_view url,
                                                 const std::vector<HttpHeaderEntry>&) override {
        return get(url);
    }    int requests = 0;
};

// 抓最后一个 Cancelled 事件的载荷字段（Recorder 只钉序列，载荷契约在这里钉）。
class CancelCaptor {
   public:
    explicit CancelCaptor(UpdateEventBus& bus) {
        handle_ = bus.subscribe([this](const UpdateEvent& event) {
            if (event.kind != UpdateEventKind::Cancelled) {
                return;
            }
            ++cancelled;
            info = event.info;
            package = event.package;
        });
    }
    int cancelled = 0;
    std::optional<UpdateInfo> info;
    fs::path package;

   private:
    std::shared_ptr<UpdateEventBus::Subscription> handle_;
};

// 真在盘上的成品＋它的 SHA-512（base64），供 install_pending_at_startup 的复算步骤通过。
fs::path write_package(const fs::path& dir, std::string_view content, std::string& digest_b64) {
    const fs::path package = dir / "Payload.pkg";
    write_file(package, content);
    Sha512 hasher;
    hasher.update(std::span<const std::byte>(reinterpret_cast<const std::byte*>(content.data()),
                                             content.size()));
    const auto digest = hasher.finish();
    digest_b64 = base64_encode(std::span<const std::byte>(digest.data(), digest.size()));
    return package;
}

}  // namespace

int main() {
    // ---------- 别名锚：onNextLaunch 就是本模块的默认档 ----------
    // 编译期事实用 static_assert：CHECK 的常量条件在 MSVC＋/WX 下是 C4127（CI windows Build 实测）。
    static_assert(kOnNextLaunch == InstallPolicy::DeferredAtStartup,
                  "electron 别名必须等于本模块默认档");
    {
        UpdaterOptions opts;
        CHECK(opts.install_policy == kOnNextLaunch);
    }

    // ---------- quit_and_install：pre_apply 否决 → applying + update-cancelled ----------
    {
        Scratch scratch("fns-cancel-quit-veto");
        auto options = scratch.options();
        options.install_policy = InstallPolicy::ImmediateOnQuit;  // 绕开「只留标记」的默认档
        auto client = std::make_shared<FakeClient>(scratch.payload);
        auto strategy = std::make_unique<VetoStrategy>();
        VetoStrategy* raw = strategy.get();
        UpdaterService service(AutoUpdater(options, client), ServiceOptions{}, std::move(strategy));
        Recorder recorder(service.events());
        CancelCaptor captor(service.events());

        auto ticked = service.tick();
        CHECK(ticked && ticked->has_value());
        const UpdateInfo info = **ticked;
        const fs::path package = scratch.root / "dl" / "Payload.pkg";
        write_file(package, "veto-bytes");  // apply_update 先验成品在场，缺席＝IoError
        recorder.clear();

        auto installed = service.quit_and_install(fake_result(package, std::byte{0x01}), info);
        CHECK_ERR(installed, UpdateError::Cancelled, "否决要回传 Cancelled");
        const std::vector<std::string> want{"applying", "update-cancelled"};
        CHECK(recorder.kinds() == want);
        CHECK(raw->pre_calls == 1);
        CHECK(raw->apply_calls == 0);  // 闸门没过＝一行安装代码都不执行
        CHECK(captor.cancelled == 1);
        CHECK(captor.info && captor.info->version == info.version);  // 载荷带清单身份
        CHECK(captor.package == package);                            // 载荷带成品路径
    }

    // ---------- quit_and_install：apply 内取消 → 同样不是 error ----------
    {
        Scratch scratch("fns-cancel-quit-apply");
        auto options = scratch.options();
        options.install_policy = InstallPolicy::ImmediateOnQuit;
        auto client = std::make_shared<FakeClient>(scratch.payload);
        auto strategy = std::make_unique<CancelInApplyStrategy>();
        CancelInApplyStrategy* raw = strategy.get();
        UpdaterService service(AutoUpdater(options, client), ServiceOptions{}, std::move(strategy));
        Recorder recorder(service.events());
        CancelCaptor captor(service.events());

        auto ticked = service.tick();
        const UpdateInfo info = **ticked;
        recorder.clear();
        const fs::path package = scratch.root / "dl" / "Payload.pkg";
        write_file(package, "apply-bytes");

        auto installed = service.quit_and_install(fake_result(package, std::byte{0x02}), info);
        CHECK_ERR(installed, UpdateError::Cancelled, "apply 里的取消要原样回传");
        const std::vector<std::string> want{"applying", "update-cancelled"};
        CHECK(recorder.kinds() == want);
        CHECK(raw->apply_calls == 1);
        CHECK(captor.cancelled == 1);
        CHECK(!recorder.has_error());  // 反向锚：取消不被折算成错误事件
    }

    // ---------- 启动补装被否决：事件照发，待装标记必须留着 ----------
    {
        Scratch scratch("fns-cancel-pending");
        auto options = scratch.options();
        auto client = std::make_shared<FakeClient>(scratch.payload);
        auto strategy = std::make_unique<VetoStrategy>();
        VetoStrategy* raw = strategy.get();
        UpdaterService service(AutoUpdater(options, client), ServiceOptions{}, std::move(strategy));
        Recorder recorder(service.events());
        CancelCaptor captor(service.events());

        const fs::path dir = fs::path(options.download_dir);
        std::string digest_b64;
        const fs::path package = write_package(dir, "pending-bytes", digest_b64);
        PendingInstall entry;
        entry.package = package;
        entry.version = "1.4.2";
        entry.sha512_b64 = digest_b64;
        auto written = write_pending_install(dir, entry);
        CHECK(written.has_value());

        auto pending = service.install_pending_at_startup();
        CHECK_ERR(pending, UpdateError::Cancelled, "补装否决＝Cancelled 而非成功");
        const std::vector<std::string> want{"update-cancelled"};
        CHECK(recorder.kinds() == want);
        CHECK(raw->pre_calls == 1);
        CHECK(captor.cancelled == 1);
        CHECK(captor.package == package);  // 载荷带待装成品，宿主可据此提示「下次再装」
        auto kept = fns::updater::read_pending_install(dir);
        CHECK(kept && kept->has_value());  // 可重试性：取消绝不顺手清标记
        CHECK(fs::exists(package));         // 成品也留着
    }

    // ---------- electron 别名同一条路：无 pending 也算成功，且同样不清坏状态 ----------
    {
        Scratch scratch("fns-cancel-alias");
        const fs::path dir = scratch.root / "dl";
        fs::create_directories(dir);
        auto strategy = std::make_unique<VetoStrategy>();
        VetoStrategy* raw = strategy.get();
        auto empty = fns::updater::electron::installPendingUpdateIfAvailable(dir, *strategy);
        CHECK(empty.has_value());
        CHECK(!empty->installed);  // 没有待装＝普通启动路径
        CHECK(raw->pre_calls == 0);

        std::string digest_b64;
        const fs::path package = write_package(dir, "pending-bytes", digest_b64);
        PendingInstall entry;
        entry.package = package;
        entry.version = "1.4.2";
        entry.sha512_b64 = digest_b64;
        CHECK(write_pending_install(dir, entry).has_value());
        auto vetoed = fns::updater::electron::installPendingUpdateIfAvailable(dir, *strategy);
        CHECK_ERR(vetoed, UpdateError::Cancelled, "别名与真实现同语义");
        auto kept = fns::updater::read_pending_install(dir);
        CHECK(kept && kept->has_value());
    }

    // ---------- tick：取消不发 error、不推高退避 ----------
    {
        Scratch scratch("fns-cancel-tick");
        auto options = scratch.options();
        auto client = std::make_shared<CancelClient>();
        UpdaterService service(AutoUpdater(options, client), ServiceOptions{});
        Recorder recorder(service.events());
        CancelCaptor captor(service.events());

        auto ticked = service.tick();
        CHECK(!ticked.has_value());
        const std::vector<std::string> want{"checking", "update-cancelled"};
        CHECK(recorder.kinds() == want);
        CHECK(captor.cancelled == 1);
        CHECK(!captor.info.has_value());  // 还没拿到清单就被取消＝无载荷，不给半成品
        CHECK(service.consecutive_failures() == 0);
        CHECK(service.next_delay(service.consecutive_failures()) == options.poll_interval);
    }

    // ---------- 反向锚：真失败仍走 error 并推高退避（否则上一段是空断言） ----------
    {
        Scratch scratch("fns-cancel-not-vacuous");
        auto options = scratch.options();
        // 500＝真失败（不是取消）：上一段的「不计失败」必须是相对这条对照才有意义。
        auto client = std::make_shared<FakeClient>(scratch.payload, 500);
        UpdaterService service(AutoUpdater(options, client), ServiceOptions{});
        Recorder recorder(service.events());
        CancelCaptor captor(service.events());

        auto ticked = service.tick();
        CHECK(!ticked.has_value());
        CHECK(recorder.has_error());
        CHECK(captor.cancelled == 0);
        CHECK(service.consecutive_failures() == 1);
    }

    if (g_failures == 0) {
        std::printf("cancel_event_test: ALL PASS\n");
    }
    return g_failures == 0 ? 0 : 1;
}
