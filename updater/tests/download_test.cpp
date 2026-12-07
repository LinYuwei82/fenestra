// v2 下载层的断点续传回归（WP-4 验收面之一）：裁决 B 的四类显式回退
// ①服务端忽略 Range 回 200　②206 回显与盘上前缀／清单体积对不上　③416 越界
// ④校验类失败（坏前缀／段长度不足），外加「取消与网络抖动保留前缀、下次真的续上」。
// 每例都同时钉住三件事：请求头里有没有 Range、盘上残留状态、成品字节是否逐字一致。
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

#include "download_test_support.h"
#include "fns/updater/download.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

using namespace fns_dl_test;
using fns::updater::UpdateDownloader;

}  // namespace

int main() {
    // ---------- 全新全量：分块流式＋终态进度恰好一次＋成品落地 ----------
    {
        const std::string pkg = pattern(kPkgLen);
        const auto dir = temp_dir("full");
        auto client = std::make_shared<FakeClient>();
        client->replies.push_back(full(pkg, 4));
        Progress prog;
        UpdateDownloader downloader(client, dir);
        auto got = downloader.download(make_info(kUrl, pkg, kPkgLen), "macos", "x64", prog.sink());
        CHECK(got.has_value());
        CHECK(client->get_calls == 0);  // 反向锚：下载层不得退回整块 get
        CHECK(client->requests.size() == 1);
        CHECK(client->requests[0].range.empty());
        CHECK(got.has_value() && got->bytes == kPkgLen);
        CHECK(got.has_value() && got->digest == digest_of(pkg));
        CHECK(got.has_value() && got->path == dir / "app-1.0.0.dmg");
        CHECK(read_file(dir / "app-1.0.0.dmg") == pkg);
        CHECK(partial_count(dir) == 0);
        CHECK(prog.monotonic());
        CHECK(prog.events.size() == 4);  // 4/8/12 过程量＋终态一次
        CHECK(prog.terminal(kPkgLen) == 1);
    }

    // ---------- 盘上已足量且摘要命中：零网络直接收编为成品 ----------
    {
        const std::string pkg = pattern(kPkgLen);
        const auto dir = temp_dir("precomplete");
        auto client = std::make_shared<FakeClient>();
        Progress prog;
        UpdateDownloader downloader(client, dir);
        const UpdateInfo info = make_info(kUrl, pkg, kPkgLen);
        write_file(downloader.partial_path(info.artifacts[0]), pkg);
        auto got = downloader.download(info, "macos", "x64", prog.sink());
        CHECK(got.has_value());
        CHECK(client->requests.empty());  // 已校验通过＝不必再联网
        CHECK(client->head_calls == 0);
        CHECK(read_file(dir / "app-1.0.0.dmg") == pkg);
        CHECK(partial_count(dir) == 0);
        CHECK(prog.events.size() == 1 && prog.terminal(kPkgLen) == 1);
    }

    // ---------- 206 正常续传：只补尾段，成品逐字一致 ----------
    {
        const std::string pkg = pattern(kPkgLen);
        const auto dir = temp_dir("resume-ok");
        auto client = std::make_shared<FakeClient>();
        client->replies.push_back(ranged("bytes 8-15/16", pkg.substr(8)));
        Progress prog;
        UpdateDownloader downloader(client, dir);
        const UpdateInfo info = make_info(kUrl, pkg, kPkgLen);
        write_file(downloader.partial_path(info.artifacts[0]), pkg.substr(0, 8));
        auto got = downloader.download(info, "macos", "x64", prog.sink());
        CHECK(got.has_value());
        CHECK(client->requests.size() == 1);
        CHECK(client->requests[0].range == "bytes=8-");
        CHECK(client->delivered == 8);  // 服务端只发了尾段
        CHECK(read_file(dir / "app-1.0.0.dmg") == pkg);
        CHECK(partial_count(dir) == 0);
        CHECK(prog.terminal(kPkgLen) == 1);
    }

    // ---------- 裁决 B①：忽略 Range 回 200 全量＝就地转全量，不重复计字节 ----------
    {
        const std::string pkg = pattern(kPkgLen);
        const auto dir = temp_dir("range-ignored");
        auto client = std::make_shared<FakeClient>();
        client->replies.push_back(full(pkg));
        Progress prog;
        UpdateDownloader downloader(client, dir);
        const UpdateInfo info = make_info(kUrl, pkg, kPkgLen);
        write_file(downloader.partial_path(info.artifacts[0]), pkg.substr(0, 8));
        auto got = downloader.download(info, "macos", "x64", prog.sink());
        CHECK(got.has_value());
        CHECK(client->requests.size() == 1);  // 就地转全量＝不需要第二轮
        CHECK(client->requests[0].range == "bytes=8-");
        CHECK(got.has_value() && got->bytes == kPkgLen);
        CHECK(read_file(dir / "app-1.0.0.dmg") == pkg);  // 未截断的话会是 8+16＝24 字节
        CHECK(partial_count(dir) == 0);
        CHECK(prog.terminal(kPkgLen) == 1);
        CHECK(prog.monotonic());
    }

    // ---------- 裁决 B②：206 回显起点不符＝本段作废，删前缀全量重下 ----------
    {
        const std::string pkg = pattern(kPkgLen);
        const auto dir = temp_dir("echo-start");
        auto client = std::make_shared<FakeClient>();
        client->replies.push_back(ranged("bytes 0-15/16", pkg));  // 起点≠盘上长度 8
        client->replies.push_back(full(pkg));
        UpdateDownloader downloader(client, dir);
        const UpdateInfo info = make_info(kUrl, pkg, kPkgLen);
        const auto partial = downloader.partial_path(info.artifacts[0]);
        std::uint64_t prefix_at_retry = 0;
        std::size_t accepted_first_attempt = 0;
        client->on_request = [&](std::size_t index, const Seen&) {
            if (index == 1) {
                prefix_at_retry = partial_bytes(partial);
                accepted_first_attempt = client->delivered;
            }
        };
        write_file(partial, pkg.substr(0, 8));
        auto got = downloader.download(info, "macos", "x64");
        CHECK(got.has_value());
        CHECK(client->requests.size() == 2);
        CHECK(client->requests[1].range.empty());  // 回退档一律无 Range
        CHECK(prefix_at_retry == 0);  // 第二轮开盘即空＝坏前缀没带进新档
        // 反向锚：回显判定若被削弱，首段照样会被收下（尺寸门最后也能出正确成品），
        // 所以必须在这里钉住「一个字节都没往这个档里写」。
        CHECK(accepted_first_attempt == 0);
        CHECK(read_file(dir / "app-1.0.0.dmg") == pkg);  // 拼成 24 字节的坏包必须没出现
    }

    // ---------- 裁决 B②：回显 total 与清单不符＝服务端给的不是这个包 ----------
    {
        const std::string pkg = pattern(kPkgLen);
        const auto dir = temp_dir("echo-total");
        auto client = std::make_shared<FakeClient>();
        client->replies.push_back(ranged("bytes 8-23/24", pkg.substr(8)));  // total 24 != 16
        client->replies.push_back(full(pkg));
        UpdateDownloader downloader(client, dir);
        const UpdateInfo info = make_info(kUrl, pkg, kPkgLen);
        const auto partial = downloader.partial_path(info.artifacts[0]);
        std::size_t accepted_first_attempt = 0;
        client->on_request = [&](std::size_t index, const Seen&) {
            if (index == 1) {
                accepted_first_attempt = client->delivered;
            }
        };
        write_file(partial, pkg.substr(0, 8));
        auto got = downloader.download(info, "macos", "x64");
        CHECK(got.has_value());
        CHECK(client->requests.size() == 2);
        CHECK(client->requests[1].range.empty());
        CHECK(accepted_first_attempt == 0);  // 不是这个包的段＝一格都不收
        CHECK(read_file(dir / "app-1.0.0.dmg") == pkg);
    }

    // ---------- 206 但不带 Content-Range＝语义无从判定，同样回退全量 ----------
    {
        const std::string pkg = pattern(kPkgLen);
        const auto dir = temp_dir("echo-missing");
        auto client = std::make_shared<FakeClient>();
        client->replies.push_back(status_only(206, pkg.substr(8)));
        client->replies.push_back(full(pkg));
        UpdateDownloader downloader(client, dir);
        const UpdateInfo info = make_info(kUrl, pkg, kPkgLen);
        write_file(downloader.partial_path(info.artifacts[0]), pkg.substr(0, 8));
        auto got = downloader.download(info, "macos", "x64");
        CHECK(got.has_value());
        CHECK(client->requests.size() == 2);
        CHECK(read_file(dir / "app-1.0.0.dmg") == pkg);
    }

    // ---------- 裁决 B③：416 越界＝删不可信前缀后全量重下 ----------
    {
        const std::string pkg = pattern(kPkgLen);
        const auto dir = temp_dir("range-416");
        auto client = std::make_shared<FakeClient>();
        client->replies.push_back(status_only(416, "<html>range not satisfiable</html>"));
        client->replies.push_back(full(pkg));
        Progress prog;
        UpdateDownloader downloader(client, dir);
        const UpdateInfo info = make_info(kUrl, pkg, kPkgLen);
        const auto partial = downloader.partial_path(info.artifacts[0]);
        std::uint64_t prefix_at_retry = 0;
        client->on_request = [&](std::size_t index, const Seen&) {
            if (index == 1) {
                prefix_at_retry = partial_bytes(partial);
            }
        };
        write_file(partial, pkg.substr(0, 8));
        auto got = downloader.download(info, "macos", "x64", prog.sink());
        CHECK(got.has_value());
        CHECK(client->requests.size() == 2);
        CHECK(client->requests[0].range == "bytes=8-");
        CHECK(client->requests[1].range.empty());
        CHECK(prefix_at_retry == 0);
        CHECK(read_file(dir / "app-1.0.0.dmg") == pkg);  // 错误页 body 不得进包
        CHECK(prog.terminal(kPkgLen) == 1);
    }

    // ---------- 裁决 B④：坏前缀→摘要不符＝删段重下并成功 ----------
    {
        const std::string pkg = pattern(kPkgLen);
        const auto dir = temp_dir("bad-prefix");
        auto client = std::make_shared<FakeClient>();
        client->replies.push_back(ranged("bytes 8-15/16", pkg.substr(8)));  // 回显完全合法
        client->replies.push_back(full(pkg));
        UpdateDownloader downloader(client, dir);
        const UpdateInfo info = make_info(kUrl, pkg, kPkgLen);
        const auto partial = downloader.partial_path(info.artifacts[0]);
        std::uint64_t prefix_at_retry = 0;
        client->on_request = [&](std::size_t index, const Seen&) {
            if (index == 1) {
                prefix_at_retry = partial_bytes(partial);
            }
        };
        write_file(partial, pattern(kPkgLen, 1).substr(0, 8));  // 盘上前缀已损坏
        auto got = downloader.download(info, "macos", "x64");
        CHECK(got.has_value());
        CHECK(client->requests.size() == 2);
        CHECK(client->requests[1].range.empty());
        CHECK(prefix_at_retry == 0);
        CHECK(read_file(dir / "app-1.0.0.dmg") == pkg);
        CHECK(got.has_value() && got->digest == digest_of(pkg));
    }

    // ---------- 裁决 B④：续传段长度不足＝SizeMismatch 也走删＋全量重下 ----------
    {
        const std::string pkg = pattern(kPkgLen);
        const auto dir = temp_dir("short-resume");
        auto client = std::make_shared<FakeClient>();
        client->replies.push_back(ranged("bytes 8-15/16", pkg.substr(8, 4)));  // 拼出 12 != 16
        client->replies.push_back(full(pkg));
        UpdateDownloader downloader(client, dir);
        const UpdateInfo info = make_info(kUrl, pkg, kPkgLen);
        write_file(downloader.partial_path(info.artifacts[0]), pkg.substr(0, 8));
        auto got = downloader.download(info, "macos", "x64");
        CHECK(got.has_value());
        CHECK(client->requests.size() == 2);
        CHECK(read_file(dir / "app-1.0.0.dmg") == pkg);
        CHECK(partial_count(dir) == 0);
    }

    // ---------- 取消中途＝Cancelled 且前缀保留，下一次调用真的从断点续上 ----------
    {
        const std::string pkg = pattern(kPkgLen);
        const auto dir = temp_dir("cancel");
        auto client = std::make_shared<FakeClient>();
        client->replies.push_back(full(pkg, 4));                // 第一轮：4 字节后停
        client->replies.push_back(ranged("bytes 4-15/16", pkg.substr(4), 4));  // 第二轮：续传
        std::stop_source source;
        client->on_sink = [&](std::size_t index) {
            if (index == 1) {
                source.request_stop();
            }
        };
        Progress prog;
        UpdateDownloader downloader(client, dir);
        const UpdateInfo info = make_info(kUrl, pkg, kPkgLen);
        auto first = downloader.download(info, "macos", "x64", prog.sink(), source.get_token());
        CHECK(!first.has_value());
        CHECK(first.has_value() || first.error() == UpdateError::Cancelled);
        CHECK(client->requests.size() == 1);
        CHECK(partial_count(dir) == 1);                     // 断点续传的全部意义＝前缀留着
        CHECK(read_file(dir / "app-1.0.0.dmg").empty());    // 成品未落
        CHECK(prog.terminal(kPkgLen) == 0);
        auto second = downloader.download(info, "macos", "x64");
        CHECK(second.has_value());
        CHECK(client->requests.size() == 2);
        CHECK(client->requests[1].range == "bytes=4-");
        CHECK(read_file(dir / "app-1.0.0.dmg") == pkg);
        CHECK(partial_count(dir) == 0);
    }

    // ---------- 网络级失败＝保留前缀、错误码原样透传（不毁掉已下字节） ----------
    {
        const std::string pkg = pattern(kPkgLen);
        const auto dir = temp_dir("net-error");
        auto client = std::make_shared<FakeClient>();
        client->replies.push_back(net_failure());
        UpdateDownloader downloader(client, dir);
        const UpdateInfo info = make_info(kUrl, pkg, kPkgLen);
        write_file(downloader.partial_path(info.artifacts[0]), pkg.substr(0, 8));
        auto got = downloader.download(info, "macos", "x64");
        CHECK(!got.has_value());
        CHECK(got.has_value() || got.error() == UpdateError::Network);
        CHECK(client->requests.size() == 1);
        CHECK(partial_count(dir) == 1);
        CHECK(read_file(dir / "app-1.0.0.dmg").empty());
    }

    // ---------- 进入前已请求停止＝零网络、零落盘 ----------
    {
        const std::string pkg = pattern(kPkgLen);
        const auto dir = temp_dir("stop-first");
        auto client = std::make_shared<FakeClient>();
        client->replies.push_back(full(pkg));
        std::stop_source source;
        source.request_stop();
        UpdateDownloader downloader(client, dir);
        auto got = downloader.download(make_info(kUrl, pkg, kPkgLen), "macos", "x64", {},
                                       source.get_token());
        CHECK(!got.has_value());
        CHECK(got.has_value() || got.error() == UpdateError::Cancelled);
        CHECK(client->requests.empty());
        CHECK(client->get_calls == 0);
        CHECK(partial_count(dir) == 0);
    }

    cleanup_temp_dirs();
    std::printf("download_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
