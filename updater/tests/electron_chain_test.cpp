// WP-10 接入面：electron 清单进 v2 编排之后，信任根一格都不能松。
// 要钉住的是「适配器不是后门」——裸 yml 只在 Simple＋零凭据下成立，登记了密钥或切到 High
// 一律 InvalidEnvelope；明文 yml 地址不看档位先挡；游标／重放／鉴权门照旧生效。
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "fns/updater/electron_feed.h"
#include "fns/updater/keyring.h"
#include "fns/updater/updater.h"
#include "electron_feed_test_support.h"

int g_failures = 0;

namespace {

using namespace fns_electron_test;
using namespace fns_updater_test;
using fns::updater::AutoUpdater;
using fns::updater::ElectronFeedOptions;
using fns::updater::Keyring;
using fns::updater::SecurityLevel;
using fns::updater::UpdateError;
using fns::updater::UpdaterOptions;
using fns::updater::make_electron_feed_source;

// 8) 端到端（Simple＋零凭据）：electron 源进整条 v2 链，游标按派生序号前移。
void test_end_to_end_simple() {
    const auto dir = scratch("e2e");
    const std::string feed_url = "https://dl.example.test/app/stable/latest.yml";
    UpdaterOptions opts;
    opts.feed_url = feed_url;
    opts.product = "demo";
    opts.current_version = Version{1, 2, 2};
    opts.security_level = SecurityLevel::Simple;
    opts.download_dir = (dir / "dl").string();
    opts.state_path = (dir / "state.json").string();

    auto client = std::make_shared<YmlClient>(electron_yml());
    auto store = memory_store(dir);
    ElectronFeedOptions feed_opts;
    feed_opts.feed_url = feed_url;
    feed_opts.platform = "windows";
    feed_opts.arch = "x64";
    feed_opts.product = "demo";
    auto feed = make_electron_feed_source(client, feed_opts);
    AutoUpdater updater(opts, client, store, nullptr, feed);

    auto checked = updater.check_for_updates();
    CHECK(checked.has_value());
    CHECK(checked.has_value() && checked->has_value());
    CHECK(checked.has_value() && checked->has_value() &&
          (*checked)->release_seq == seq_of(1, 2, 3));
    CHECK(client->requests == 1);  // 只走注入源，不再去 feed_url 兜底抓一次
    CHECK(cursor_seq(store, cursor_key()) == seq_of(1, 2, 3));

    // 同版本重发＝AlreadySeen：不报错也不回滚游标（electron 侧没有「同号重发包」的概念）。
    AutoUpdater again(opts, client, store, nullptr, feed);
    auto repeated = again.check_for_updates();
    CHECK(repeated.has_value());
    CHECK(cursor_seq(store, cursor_key()) == seq_of(1, 2, 3));

    // 序号回退的 electron 清单＝重放，照旧拒绝，且游标不被污染。
    auto old_client = std::make_shared<YmlClient>(electron_yml("1.0.1"));
    auto old_feed = make_electron_feed_source(old_client, feed_opts);
    AutoUpdater rolled_back(opts, old_client, store, nullptr, old_feed);
    CHECK_ERR(rolled_back.check_for_updates(), UpdateError::ReplayDetected, "electron 序号回退");
    CHECK(cursor_seq(store, cursor_key()) == seq_of(1, 2, 3));
    std::filesystem::remove_all(dir);
}

// 9) 档位与传输门：登记了密钥或切到 High，裸 yml 就不是合法降级；明文地址先于取数挡下。
void test_tiers_and_transport_gate() {
    const std::string feed_url = "https://dl.example.test/app/stable/latest.yml";
    ElectronFeedOptions feed_opts;
    feed_opts.feed_url = feed_url;
    feed_opts.platform = "windows";
    feed_opts.arch = "x64";

    {
        const auto dir = scratch("keys");
        auto opts = base_options();  // 已登记 Manifest 公钥
        opts.security_level = SecurityLevel::Simple;
        opts.download_dir = (dir / "dl").string();
        opts.state_path = (dir / "state.json").string();
        auto client = std::make_shared<YmlClient>(electron_yml());
        AutoUpdater updater(opts, client, memory_store(dir), nullptr,
                            make_electron_feed_source(client, feed_opts));
        CHECK_ERR(updater.check_for_updates(), UpdateError::InvalidEnvelope, "Simple 带密钥");
        std::filesystem::remove_all(dir);
    }
    {
        const auto dir = scratch("high");
        auto opts = base_options();
        opts.security_level = SecurityLevel::High;
        opts.download_dir = (dir / "dl").string();
        opts.state_path = (dir / "state.json").string();
        auto client = std::make_shared<YmlClient>(electron_yml());
        AutoUpdater updater(opts, client, memory_store(dir), nullptr,
                            make_electron_feed_source(client, feed_opts));
        CHECK_ERR(updater.check_for_updates(), UpdateError::InvalidEnvelope, "High 吃裸 yml");
        std::filesystem::remove_all(dir);
    }
    {
        // 明文 electron 清单：不看档位一律拒绝，且一次请求都不发（传输层是这份清单唯一的作者性证据）。
        const auto dir = scratch("plain");
        ElectronFeedOptions plain;
        plain.feed_url = "http://dl.example.test/app/stable/latest.yml";
        plain.platform = "windows";
        auto opts = base_options();
        opts.security_level = SecurityLevel::Simple;
        opts.keyring = Keyring{};
        opts.feed_url = plain.feed_url;
        opts.download_dir = (dir / "dl").string();
        opts.state_path = (dir / "state.json").string();
        auto client = std::make_shared<YmlClient>(electron_yml());
        AutoUpdater updater(opts, client, memory_store(dir), nullptr,
                            make_electron_feed_source(client, plain));
        CHECK_ERR(updater.check_for_updates(), UpdateError::InsecureTransport, "明文 yml");
        CHECK(client->requests == 0);
        std::filesystem::remove_all(dir);
    }
}

// 10) 鉴权头与回调否决走完整通路；非 200＝HttpStatus；坏结构不退化成「再抓一次 feed_url」。
void test_headers_status_auth() {
    const std::string feed_url = "https://private.example.test/app/latest.yml";
    const auto dir = scratch("auth");
    auto opts = base_options();
    opts.security_level = SecurityLevel::Simple;
    opts.keyring = Keyring{};
    opts.current_version = Version{1, 2, 2};  // 否则 1.2.3 先被判降级，测不到取数面
    opts.feed_url = feed_url;
    opts.download_dir = (dir / "dl").string();
    opts.state_path = (dir / "state.json").string();

    auto client = std::make_shared<YmlClient>(electron_yml());
    ElectronFeedOptions feed_opts;
    feed_opts.feed_url = feed_url;
    feed_opts.platform = "windows";
    feed_opts.product = "demo";  // 与 opts.product 同值，否则按身份不认领（读取面 §6）
    feed_opts.headers = {{"Authorization", "Bearer private"}};
    const AuthChallenge add = [](std::string_view, std::vector<HttpHeaderEntry>& headers) {
        headers.push_back({"X-Nonce", "7"});
        return true;
    };
    feed_opts.auth = add;
    AutoUpdater updater(opts, client, memory_store(dir), nullptr,
                        make_electron_feed_source(client, feed_opts));
    CHECK(updater.check_for_updates().has_value());
    CHECK(client->last_headers.size() == 2);
    CHECK(!client->last_headers.empty() && client->last_headers[0].name == "Authorization");
    CHECK(client->last_headers.size() > 1 && client->last_headers[1].name == "X-Nonce");

    ElectronFeedOptions vetoed = feed_opts;
    vetoed.auth = [](std::string_view, std::vector<HttpHeaderEntry>&) { return false; };
    auto veto_client = std::make_shared<YmlClient>(electron_yml());
    AutoUpdater veto_updater(opts, veto_client, memory_store(dir), nullptr,
                             make_electron_feed_source(veto_client, vetoed));
    CHECK_ERR(veto_updater.check_for_updates(), UpdateError::AuthFailed, "鉴权否决");
    CHECK(veto_client->requests == 0);

    auto missing = std::make_shared<YmlClient>("not found", 404);
    AutoUpdater not_found(opts, missing, memory_store(dir), nullptr,
                          make_electron_feed_source(missing, feed_opts));
    CHECK_ERR(not_found.check_for_updates(), UpdateError::HttpStatus, "yml 404");

    auto junk = std::make_shared<YmlClient>("version: 1.0.0\n");
    AutoUpdater junk_updater(opts, junk, memory_store(dir), nullptr,
                             make_electron_feed_source(junk, feed_opts));
    CHECK_ERR(junk_updater.check_for_updates(), UpdateError::InvalidManifest, "只有 version");
    std::filesystem::remove_all(dir);
}

}  // namespace

int main() {
    test_end_to_end_simple();
    test_tiers_and_transport_gate();
    test_headers_status_auth();

    if (g_failures != 0) {
        std::fprintf(stderr, "electron_chain 用例失败 %d 项\n", g_failures);
        return 1;
    }
    std::fprintf(stderr, "electron_chain 用例全部通过\n");
    return 0;
}
