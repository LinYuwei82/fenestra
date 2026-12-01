// 内嵌资源清单：原样条目、zstd 条目、损坏数据与非法清单的边界行为。
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

#if defined(FENESTRA_HAS_ZSTD)
#include <zstd.h>
#endif

#include "fns/kernel/asset_bundle.h"

namespace {

using fns::kernel::AssetCompression;
using fns::kernel::AssetEntry;
using fns::kernel::make_asset_bundle;
using fns::kernel::zstd_available;

int g_failures = 0;

void check(bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << "\n";
        ++g_failures;
    }
}

}  // namespace

int main() {
    const std::string text = "hello fenestra embedded assets";
    const auto* raw = reinterpret_cast<const std::uint8_t*>(text.data());

    const auto plain = make_asset_bundle(
        {AssetEntry{"index.html", raw, text.size(), text.size(), AssetCompression::None}});
    check(plain != nullptr, "uncompressed manifest rejected");
    if (plain != nullptr) {
        const auto loaded = plain->load("index.html");
        check(loaded.has_value() && *loaded == text, "uncompressed payload mismatch");
        check(!plain->load("missing.html").has_value(), "missing asset must return empty");
    }

    const auto empty =
        make_asset_bundle({AssetEntry{"empty.txt", nullptr, 0, 0, AssetCompression::None}});
    check(empty != nullptr, "empty asset rejected");
    if (empty != nullptr) {
        const auto loaded = empty->load("empty.txt");
        check(loaded.has_value() && loaded->empty(), "empty asset must load as empty string");
    }

    check(make_asset_bundle({AssetEntry{"../escape", raw, text.size(), text.size(),
                                        AssetCompression::None}}) == nullptr,
          "path traversal must be rejected");
    check(make_asset_bundle({AssetEntry{"/abs", raw, text.size(), text.size(),
                                        AssetCompression::None}}) == nullptr,
          "absolute path must be rejected");
    check(make_asset_bundle({AssetEntry{"a.txt", raw, text.size(), text.size() + 1,
                                        AssetCompression::None}}) == nullptr,
          "size mismatch must be rejected");
    check(
        make_asset_bundle({AssetEntry{"a.txt", nullptr, 4, 4, AssetCompression::None}}) == nullptr,
        "null data with non-zero size must be rejected");
    check(make_asset_bundle(
              {AssetEntry{"a.txt", raw, text.size(), text.size(), AssetCompression::None},
               AssetEntry{"a.txt", raw, text.size(), text.size(), AssetCompression::None}}) ==
              nullptr,
          "duplicate logical paths must be rejected");

#if defined(FENESTRA_HAS_ZSTD)
    check(zstd_available(), "zstd_available must report true when compiled with zstd");
    // 与 CLI 一致：压缩时写入校验和，损坏数据应被解压端识别。
    auto compress_fixture = [](const std::string& input) {
        std::string out(ZSTD_compressBound(input.size()), '\0');
        ZSTD_CCtx* context = ZSTD_createCCtx();
        if (context == nullptr) {
            return std::string();
        }
        ZSTD_CCtx_setParameter(context, ZSTD_c_checksumFlag, 1);
        const std::size_t written =
            ZSTD_compress2(context, out.data(), out.size(), input.data(), input.size());
        ZSTD_freeCCtx(context);
        if (ZSTD_isError(written)) {
            return std::string();
        }
        out.resize(written);
        return out;
    };
    const std::string packed = compress_fixture(text);
    check(!packed.empty(), "test fixture compression failed");

    const auto compressed = make_asset_bundle(
        {AssetEntry{"app.js", reinterpret_cast<const std::uint8_t*>(packed.data()), packed.size(),
                    text.size(), AssetCompression::Zstd}});
    check(compressed != nullptr, "compressed manifest rejected");
    if (compressed != nullptr) {
        const auto loaded = compressed->load("app.js");
        check(loaded.has_value() && *loaded == text, "zstd roundtrip mismatch");
    }

    std::string corrupt = packed;
    corrupt[corrupt.size() / 2] = static_cast<char>(corrupt[corrupt.size() / 2] ^ 0x5A);
    const auto broken = make_asset_bundle(
        {AssetEntry{"bad.js", reinterpret_cast<const std::uint8_t*>(corrupt.data()), corrupt.size(),
                    text.size(), AssetCompression::Zstd}});
    check(broken != nullptr, "corrupt manifest structure rejected");
    if (broken != nullptr) {
        check(!broken->load("bad.js").has_value(), "corrupt payload must return empty");
    }
#else
    check(!zstd_available(), "zstd_available must report false without zstd");
    const auto unsupported = make_asset_bundle(
        {AssetEntry{"app.js", raw, text.size(), text.size(), AssetCompression::Zstd}});
    check(unsupported != nullptr, "compressed manifest structure should still be accepted");
    if (unsupported != nullptr) {
        check(!unsupported->load("app.js").has_value(),
              "compressed asset must not decode without zstd");
    }
#endif

    if (g_failures == 0) {
        std::cout << "asset bundle verified (zstd=" << (zstd_available() ? "on" : "off") << ")\n";
    }
    return g_failures == 0 ? 0 : 1;
}
