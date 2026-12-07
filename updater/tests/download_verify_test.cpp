// v2 下载层的校验与命名回归（WP-4 验收面之二）：整包校验不过＝不重试、不留残、
// 且调用方永远看不到「已完成」的终态进度；清单侧不合法＝挡在联网之前；partial 命名
// 既可读（URL 末段消毒）又按内容寻址（摘要前 6 字节），坏摘要另有固定标记。
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "base64.h"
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
    // ---------- 全量档摘要不符＝kMaxAttempts 用尽前不重复下载（无可信前缀＝重下无意义） ----------
    {
        const std::string pkg = pattern(kPkgLen);
        const auto dir = temp_dir("full-hash-mismatch");
        auto client = std::make_shared<FakeClient>();
        client->replies.push_back(full(pattern(kPkgLen, 1)));  // 同长度、不同内容
        Progress prog;
        UpdateDownloader downloader(client, dir);
        auto got = downloader.download(make_info(kUrl, pkg, kPkgLen), "macos", "x64", prog.sink());
        CHECK(!got.has_value());
        CHECK(got.has_value() || got.error() == UpdateError::HashMismatch);
        CHECK(client->requests.size() == 1);
        CHECK(partial_count(dir) == 0);                        // 坏包不留盘
        CHECK(read_file(dir / "app-1.0.0.dmg").empty());       // 也没有成品
        CHECK(prog.terminal(kPkgLen) == 0);                    // 校验不过＝永不见「已完成」
    }

    // ---------- 长度不足＝SizeMismatch（同一套清盘＋无终态进度语义） ----------
    {
        const std::string pkg = pattern(kPkgLen);
        const auto dir = temp_dir("short-body");
        auto client = std::make_shared<FakeClient>();
        client->replies.push_back(full(pkg.substr(0, 12)));
        Progress prog;
        UpdateDownloader downloader(client, dir);
        auto got = downloader.download(make_info(kUrl, pkg, kPkgLen), "macos", "x64", prog.sink());
        CHECK(!got.has_value());
        CHECK(got.has_value() || got.error() == UpdateError::SizeMismatch);
        CHECK(client->requests.size() == 1);
        CHECK(partial_count(dir) == 0);
        CHECK(prog.terminal(kPkgLen) == 0);
    }

    // ---------- 反向锚：交付超出声明体积＝同样红，不得静默截断接受 ----------
    {
        const std::string pkg = pattern(kPkgLen);
        const auto dir = temp_dir("long-body");
        auto client = std::make_shared<FakeClient>();
        client->replies.push_back(full(pattern(kPkgLen + 4)));
        Progress prog;
        UpdateDownloader downloader(client, dir);
        auto got = downloader.download(make_info(kUrl, pkg, kPkgLen), "macos", "x64", prog.sink());
        CHECK(!got.has_value());
        CHECK(got.has_value() || got.error() == UpdateError::SizeMismatch);
        CHECK(partial_count(dir) == 0);
        CHECK(prog.terminal(kPkgLen) == 0);
    }

    // ---------- 续传档校验不过＝删段＋全量重下；第二轮仍坏＝红且不再第三轮 ----------
    {
        const std::string pkg = pattern(kPkgLen);
        const auto dir = temp_dir("retry-exhausted");
        auto client = std::make_shared<FakeClient>();
        client->replies.push_back(ranged("bytes 8-15/16", pattern(kPkgLen, 1).substr(8)));
        client->replies.push_back(full(pattern(kPkgLen, 2)));  // 第二轮仍是坏包
        Progress prog;
        UpdateDownloader downloader(client, dir);
        const UpdateInfo info = make_info(kUrl, pkg, kPkgLen);
        write_file(downloader.partial_path(info.artifacts[0]), pattern(kPkgLen, 1).substr(0, 8));
        auto got = downloader.download(info, "macos", "x64", prog.sink());
        CHECK(!got.has_value());
        CHECK(got.has_value() || got.error() == UpdateError::HashMismatch);
        CHECK(client->requests.size() == 2);  // 一轮续传＋一轮全量，封顶两次
        CHECK(client->requests[0].range == "bytes=8-");
        CHECK(client->requests[1].range.empty());
        CHECK(partial_count(dir) == 0);
        CHECK(read_file(dir / "app-1.0.0.dmg").empty());
        CHECK(prog.terminal(kPkgLen) == 0);
    }

    // ---------- 清单未给体积（size=0）＝跳过体积校验，摘要仍是硬门 ----------
    {
        const std::string pkg = pattern(kPkgLen);
        const auto dir = temp_dir("size-unknown");
        auto client = std::make_shared<FakeClient>();
        client->replies.push_back(full(pkg, 4));
        Progress prog;
        UpdateDownloader downloader(client, dir);
        auto got = downloader.download(make_info(kUrl, pkg, 0), "macos", "x64", prog.sink());
        CHECK(got.has_value());
        CHECK(got.has_value() && got->bytes == kPkgLen);
        CHECK(read_file(dir / "app-1.0.0.dmg") == pkg);
        // total=0 时无「终态」可言：末块不被压制（4 次过程量），校验通过后另发一次完成信号。
        CHECK(prog.events.size() == 5);
        CHECK(prog.terminal(0) == 0);
    }

    // ---------- 成品同名旧文件＝校验通过后被原子替换，不留旧内容 ----------
    {
        const std::string pkg = pattern(kPkgLen);
        const auto dir = temp_dir("overwrite");
        auto client = std::make_shared<FakeClient>();
        client->replies.push_back(full(pkg));
        UpdateDownloader downloader(client, dir);
        write_file(dir / "app-1.0.0.dmg", "stale-bytes");
        auto got = downloader.download(make_info(kUrl, pkg, kPkgLen), "macos", "x64");
        CHECK(got.has_value());
        CHECK(read_file(dir / "app-1.0.0.dmg") == pkg);
        CHECK(partial_count(dir) == 0);
    }

    // ---------- 清单侧硬门：无适配产物／摘要不合法＝挡在联网与建目录之前 ----------
    {
        const std::string pkg = pattern(kPkgLen);
        const auto dir = temp_dir("manifest-guards");
        auto client = std::make_shared<FakeClient>();
        UpdateDownloader downloader(client, dir);

        auto other_platform = downloader.download(make_info(kUrl, pkg, kPkgLen, "windows"), "macos",
                                                 "x64");
        CHECK(!other_platform.has_value());
        CHECK(other_platform.has_value() ||
              other_platform.error() == UpdateError::InvalidManifest);

        auto other_arch = downloader.download(make_info(kUrl, pkg, kPkgLen, "macos", "arm64"),
                                             "macos", "x64");
        CHECK(!other_arch.has_value());

        UpdateInfo short_digest = make_info(kUrl, pkg, kPkgLen);
        short_digest.artifacts[0].sha512_b64 = fns::updater::base64_encode(bytes_of("8-bytes!!"));
        auto short_got = downloader.download(short_digest, "macos", "x64");
        CHECK(!short_got.has_value());
        CHECK(short_got.has_value() || short_got.error() == UpdateError::InvalidManifest);

        UpdateInfo unaddressable = make_info(kUrl, pkg, kPkgLen);
        unaddressable.artifacts[0].sha512_b64 = "not base64!!";
        CHECK(!downloader.download(unaddressable, "macos", "x64").has_value());

        CHECK(client->requests.empty());  // 四例都不得碰网络
        CHECK(client->get_calls == 0);
        CHECK(std::filesystem::is_empty(dir));
    }

    // ---------- 通用包（platform 留空）命中；落盘名只取 URL 末段 ----------
    {
        const std::string pkg = pattern(kPkgLen);
        const auto dir = temp_dir("generic");
        auto client = std::make_shared<FakeClient>();
        client->replies.push_back(full(pkg));
        UpdateDownloader downloader(client, dir);
        auto got = downloader.download(make_info(kUrl, pkg, kPkgLen, "", ""), "anyos", "anyarch");
        CHECK(got.has_value());
        CHECK(got.has_value() && got->path.filename() == "app-1.0.0.dmg");
        CHECK(read_file(dir / "app-1.0.0.dmg") == pkg);
    }

    // ---------- partial 命名：可读＋按内容寻址＋坏摘要另标记 ----------
    {
        const std::string pkg = pattern(kPkgLen);
        const auto dir = temp_dir("naming");
        auto client = std::make_shared<FakeClient>();
        UpdateDownloader downloader(client, dir);

        const Artifact good = make_info(kUrl, pkg, kPkgLen).artifacts[0];
        const std::string good_name = downloader.partial_path(good).filename().string();
        const std::string tag = digest_hex6(pkg);
        CHECK(good_name == "app-1.0.0.dmg." + tag + ".partial");
        CHECK(downloader.partial_path(good) == downloader.partial_path(good));  // 同包同名＝可续

        Artifact other;
        other.url = "https://example.test/releases/app-1.0.0.dmg";
        other.sha512_b64 = b64_digest_of(pattern(kPkgLen, 1));
        CHECK(downloader.partial_path(other) != downloader.partial_path(good));  // 异包不同名

        Artifact dirty;
        dirty.url = "https://e.test/a b<u>x|y?.exe?tok=1#z";  // 摘要格留空＝坏值走固定标记
        CHECK(downloader.partial_path(dirty).filename() == "a b_u_x_y.invalid.partial");

        Artifact empty_name;
        empty_name.url = "https://e.test/";
        empty_name.sha512_b64 = b64_digest_of(pkg);
        CHECK(downloader.partial_path(empty_name).filename() == "update.bin." + tag + ".partial");
    }

    cleanup_temp_dirs();
    std::printf("download_verify_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
