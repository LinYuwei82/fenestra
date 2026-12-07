#pragma once
// WP-10 electron 清单用例的公共桩：yml 样本、取数桩、游标目录与「规范化后按 v2 解析」的通路。
// 两个 TU（读取面 electron_feed／接入面 electron_chain）共用同一套构造器，
// 否则「读取面绿」与「整条信任根绿」会各自依赖各写一遍的桩，断言会失真。
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "fns/updater/electron_feed.h"
#include "fns/updater/error.h"
#include "fns/updater/http.h"
#include "fns/updater/manifest.h"
#include "fns/updater/state.h"
#include "updater_test_support.h"

namespace fns_electron_test {

using fns::updater::AuthChallenge;
using fns::updater::ElectronFeedOptions;
using fns::updater::electron_yml_to_v2_payload;
using fns::updater::HttpClient;
using fns::updater::HttpHeaderEntry;
using fns::updater::HttpResponse;
using fns::updater::make_file_release_state_store;
using fns::updater::ReleaseStateStore;
using fns::updater::StreamRequest;
using fns::updater::UpdateError;
using fns::updater::UpdateInfo;
using fns_updater_test::fake_sha512;
using fns_updater_test::Version;

// electron-builder 实际写出的形态：顶层一堆已知标量＋files[] 里带未知字段（blockMapSize）。
inline std::string electron_yml(std::string_view version = "1.2.3",
                                std::string_view note = "fixed the thing") {
    return "version: " + std::string(version) +
           "\nfiles:\n"
           "  - url: app-" +
           std::string(version) +
           "-x64.exe\n"
           "    sha512: " +
           fake_sha512() +
           "\n"
           "    size: 47185912\n"
           "    blockMapSize: 49211\n"
           "  - url: app-" +
           std::string(version) +
           "-x64-install.exe\n"
           "    sha512: " +
           fake_sha512() +
           "\n"
           "    size: 47185913\n"
           "path: app-" +
           std::string(version) +
           "-x64.exe\n"
           "sha512: " +
           fake_sha512() +
           "\nreleaseDate: '2026-12-07T09:00:00.000Z'\nreleaseNotes: \"" + std::string(note) +
           "\"\n";
}

// 版本→序号的打包约定（本模块为 electron 谱系定的口径，见 electron_feed.h）。
inline constexpr std::uint64_t seq_of(std::uint32_t major, std::uint32_t minor,
                                      std::uint32_t patch) {
    return (static_cast<std::uint64_t>(major) << 32) | (static_cast<std::uint64_t>(minor) << 16) |
           static_cast<std::uint64_t>(patch);
}

// 记录请求头的取数桩（带 headers 的 get() 必须覆写，否则头被默认实现丢掉＝断言失真）。
class YmlClient final : public HttpClient {
   public:
    YmlClient(std::string body, int status = 200) : body_(std::move(body)), status_(status) {}

    std::expected<HttpResponse, UpdateError> get(std::string_view) override {
        ++requests;
        return response();
    }

    std::expected<HttpResponse, UpdateError> get(std::string_view url,
                                                 const std::vector<HttpHeaderEntry>& headers) override {
        ++requests;
        last_url = std::string(url);
        last_headers = headers;
        return response();
    }

    std::expected<void, UpdateError> get_stream(const StreamRequest&,
                                                const fns::updater::HttpChunkSink&,
                                                std::stop_token) override {
        ++stream_calls;
        return {};
    }

    int requests = 0;
    int stream_calls = 0;
    std::string last_url;
    std::vector<HttpHeaderEntry> last_headers;

   private:
    std::expected<HttpResponse, UpdateError> response() {
        HttpResponse out;
        out.status = status_;
        out.body = body_;
        return out;
    }

    std::string body_;
    int status_;
};

inline std::filesystem::path scratch(const char* tag) {
    static int counter = 0;
    const auto dir = std::filesystem::temp_directory_path() /
                     (std::string("fns-electron-") + tag + "-" + std::to_string(++counter));
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    return dir;
}

inline std::shared_ptr<ReleaseStateStore> memory_store(const std::filesystem::path& dir) {
    return make_file_release_state_store((dir / "state.json").string());
}

// 把 yml 规范化后交给内置 v2 profile 解析：证明输出确实落在本模块认领的清单形态里。
inline std::expected<UpdateInfo, UpdateError> parse_as_v2(std::string_view yml,
                                                          std::string_view base,
                                                          std::string_view platform,
                                                          std::string_view arch,
                                                          std::string_view product = {}) {
    auto payload = electron_yml_to_v2_payload(yml, base, platform, arch, product);
    if (!payload) {
        return std::unexpected(payload.error());
    }
    auto identity = fns::updater::parse_manifest_identity(*payload);
    if (!identity) {
        return std::unexpected(identity.error());
    }
    auto profile = fns::updater::make_v2_profile(std::string(product));
    if (!profile->supports(*identity)) {
        return std::unexpected(UpdateError::UnsupportedSchema);
    }
    return profile->parse(*payload);
}

}  // namespace fns_electron_test
