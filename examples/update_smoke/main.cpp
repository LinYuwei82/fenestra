// e2e：页面发起更新检查，主线程完成清单验签、渠道/防重放判定与下载哈希校验，
// 再把结果经 IPC 回传页面。网络与状态目录均为测试内自包含，不访问真实服务。
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>

#include "../platform_factory.h"
#include "fns/frontend/ipc_client.h"
#include "fns/kernel/runtime.h"
#include "fns/updater_back/updater.h"

namespace {

// 与 updater_test 共用的固定签名向量（Ed25519 预生成）。
constexpr std::string_view kPayloadB64 =
    "eyJzY2hlbWEiOjEsInZlcnNpb24iOiIxLjQuMiIsInJlbGVhc2Vfc2VxIjo0MiwidXJsIjoiaHR0cHM6Ly9leGFt"
    "cGxlLmNvbS9zZXR1cC5leGUiLCJzaGEyNTYiOiI5Zjg2ZDA4MTg4NGM3ZDY1OWEyZmVhYTBjNTVhZDAxNWEzYmY0"
    "ZjFiMmIwYjgyMmNkMTVkNmMxNWIwZjAwYTA4Iiwic2l6ZSI6NCwibm90ZXMiOiJ0ZXN0IGJ1aWxkIn0=";

constexpr std::string_view kSignatureB64 =
    "G+NWNFm6ebQ6oKB322j++zLLq7PvPyMltw5c+hiW8FVd804kVoEy+NuDq1ST52D42nxpgzYqJNBPSr04MLubDg==";

constexpr std::string_view kPublicKeyHex =
    "cf9a54dbe68d41be793c6ace2d95b08d88ecf677dc89b9fac3e7418255e75023";

class FakeHttpClient final : public fns::updater_back::HttpClient {
   public:
    std::expected<fns::updater_back::HttpResponse, fns::updater_back::UpdateError> get(
        std::string_view url) override {
        if (url.find("manifest") != std::string_view::npos) {
            return fns::updater_back::HttpResponse{200, envelope_, {}, false};
        }
        return fns::updater_back::HttpResponse{200, "test", {}, false};
    }

    void set_envelope(std::string envelope) { envelope_ = std::move(envelope); }

   private:
    std::string envelope_;
};

}  // namespace

int main() {
    using fns::examples::make_host_platform;
    using fns::kernel::CommandDescriptor;
    using fns::kernel::ExecOn;
    using fns::kernel::Runtime;
    using fns::kernel::RuntimeConfig;
    namespace fs = std::filesystem;
    namespace updater = fns::updater_back;

    std::error_code ec;
    const fs::path root = fs::temp_directory_path(ec) / "fenestra-update-smoke";
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const fs::path state_file = root / "update-state.json";
    const fs::path download_path = root / "setup.exe";

    auto http = std::make_unique<FakeHttpClient>();
    http->set_envelope(std::string(R"({"payload":")") + std::string(kPayloadB64) +
                       R"(","signature":")" + std::string(kSignatureB64) + R"("})");
    updater::UpdateConfig update_config;
    update_config.manifest_url = "https://example.com/manifest.json";
    update_config.public_key_hex = std::string(kPublicKeyHex);
    update_config.current_version = updater::Version{1, 0, 0};
    update_config.state_file = state_file;
    update_config.channel = updater::ReleaseChannel::Stable;
    updater::Updater update(std::move(update_config), std::move(http));

    RuntimeConfig config;
    config.window.title = "Fenestra Update Smoke";
    config.window.width = 720;
    config.window.height = 480;
    config.start_html =
        std::string(
            "<!doctype html><html><head><meta charset=\"utf-8\"><title>Fenestra "
            "Update</title></head><body><h1>update</h1><script>") +
        std::string(fns::frontend::kIpcClientJs) +
        "</script><script>window.__fns.invoke('update.check', '').then(function (value) {"
        " return window.__fns.invoke('app.ack', value); });</script></body></html>";

    Runtime runtime(config, make_host_platform());

    std::string ack;
    const bool check_added = runtime.commands().add(CommandDescriptor{
        .name = "update.check",
        .capability = "",
        .exec_on = ExecOn::Main,
        .timeout_ms = 30000,
        .one_way = false,
        .handler = [&update, &download_path](std::string_view) -> fns::kernel::Result<std::string> {
            const auto info = update.check_now();
            if (!info) {
                return "check-error:" + std::string(updater::to_string(info.error()));
            }
            const auto downloaded = update.download_now(*info, download_path);
            if (!downloaded) {
                return "download-error:" + std::string(updater::to_string(downloaded.error()));
            }
            return "version=" + updater::format(info->version) +
                   "|seq=" + std::to_string(info->release_seq) + "|download=ok";
        }});
    const bool ack_added = runtime.commands().add(CommandDescriptor{
        .name = "app.ack",
        .capability = "",
        .exec_on = ExecOn::Main,
        .timeout_ms = 30000,
        .one_way = false,
        .handler = [&ack, &runtime](std::string_view payload) -> fns::kernel::Result<std::string> {
            ack = std::string(payload);
            runtime.quit();
            return std::string("ack");
        }});
    if (!check_added || !ack_added) {
        std::fprintf(stderr, "update_smoke: command registration failed\n");
        return 1;
    }

    if (!runtime.initialize()) {
        std::fprintf(stderr, "update_smoke: initialize failed\n");
        return 2;
    }

    runtime.run();

    std::string body;
    {
        std::ifstream file(download_path, std::ios::binary);
        body.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    }
    fs::remove_all(root, ec);

    const std::string expected = "version=1.4.2|seq=42|download=ok";
    if (ack == expected && body == "test") {
        std::printf("update_smoke: OK\n");
        return 0;
    }
    std::printf("update_smoke: FAIL (ack=\"%s\", body=\"%s\")\n", ack.c_str(), body.c_str());
    return 1;
}
