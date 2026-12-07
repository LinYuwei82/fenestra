// SHA-512 回归：规范已知答案向量（FIPS 180-5 / RFC 6234）＋流式分块等价＋填充边界。
// 下载校验走的是流式路径，故「分几次喂」必须与「一次喂完」逐位相同，且每种长度都要落对。
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "fns/crypto/sha512.h"
#include "fns/crypto/signature.h"

namespace {

int g_failures = 0;

using fns::crypto::kSha512DigestSize;
using fns::crypto::Sha512;

std::vector<std::byte> bytes_of(std::string_view text) {
    std::vector<std::byte> out;
    out.resize(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        out[i] = static_cast<std::byte>(static_cast<unsigned char>(text[i]));
    }
    return out;
}

// 与测试生成端同式的确定性伪随机字节：长度变化即覆盖不同块数与不同尾长。
std::vector<std::byte> pattern(std::size_t len) {
    std::vector<std::byte> out;
    out.resize(len);
    for (std::size_t i = 0; i < len; ++i) {
        out[i] = static_cast<std::byte>(static_cast<unsigned int>((i * 31 + 7) & 0xFF));
    }
    return out;
}

std::string hex_of(std::span<const std::byte> bytes) { return fns::crypto::encode_hex(bytes); }

void check_hex(std::string_view label, std::span<const std::byte> digest, std::string_view want) {
    const std::string got = hex_of(digest);
    if (got != want) {
        std::fprintf(stderr, "FAIL sha512 %s:\n  want %s\n  got  %s\n", std::string(label).c_str(),
                     std::string(want).c_str(), got.c_str());
        ++g_failures;
    }
}

struct PatternCase {
    std::size_t len;
    std::string want;
};

// 一次性接口：每种长度的规范摘要（含 111/112/113 三档，正好卡在填充是否跨块的两侧）。
const std::vector<PatternCase> kPatternCases = {
    {0, "cf83e1357eefb8bdf1542850d66d8007d620e4050b5715dc83f4a921d36ce9ce47d0d13c5d85f2b0ff8318d2877eec2f63b931bd47417a81a538327af927da3e"},
    {1, "365d11a1dfe610b60efa996136d37ab8afd2715b8c6bc2850dc5e6005b702bb9f59b0f306ecb2c43ee44c429967d45843524eb2f7c16aab9bde142ee268b51c6"},
    {63, "b16f76c30db64b5ee1ef166d2d37e13ff6cee9fd88bae9ba283cd58e0a2133b220a76db56279406461f84ce2cffd1d116d38fd9f38fc5df18770a987ff695499"},
    {64, "4c7aba3659929c4fd87604c532a3b5f174d0626b2d661dbbbfac76c97a49a5a7789d2c68324c754f66bf629fa72054f334feaad8b1cf4c885ae03a1e634afc18"},
    {65, "31ad8ce60482e91ec7f83455c280f2dbb4940a400795ae90815bc86891210ebe07b51995eb2d123d6a55a79a998e20cc07716aea7848f6c955b4a4bf14ad0b0a"},
    {111, "da780d8338a8a920ceb6892cb4ecbb0cc0c66956269aadd5dd0f48790a00857bd975890f3b2955a317738cc7a770820c29f922ffbc22020f1909d594cc987d1b"},
    {112, "053182f7fa4e59f8636e415a77ed4fdc650f0a43834c9d35adf899599c3ab9c4153f02ff50bd01888060cd36a6fa12d9db242fc35164c80135613514186d5843"},
    {113, "766fea2f90094ecec1166ea4d6e9ddc6ae6fbe4a060e049300ecbe631a7d6547409b6ac39865409e6dd5dada112955fddf32698feb98806c1910f446ac5af7e3"},
    {127, "a7a75593826fd37d4e60f6101eabb9f8ab1cf4d5319ebc805266d5da8deb5097de1a235fc5d9d3d73c50ac100ffc75089fb454674ab61232091bd19cbdc67396"},
    {128, "df007a08f3aaae47e0c92ef840ecd43645ae6098c819f2a4a66174ef1cd49e5c6dfccf0616895e570b7564af641de5863dff9f89c752913d30cf0ecf678e1635"},
    {129, "a10ea769b79831bca33e9efb29fc501ded6e9c88885d079acb76eecaa8ac58d68bdc7e00103053e1519352c0d064c87accc3d553a6039decc2c4f1e7667eef79"},
    {255, "ac1ecd53106f3dfba66b7b3fcac37652aad2aad2a291c354eaca03928e74853d53c0e8c7f2fa05025efdb262fd4b51103747d3dafd53e1feefc590bf2617b30a"},
    {256, "7629794792236644c8c5792257d9a64320b887aae34806f9bc3713c494ea7f17602e0a9a9009b1e69b31d189d89a4f599dd30891fa04a1668ff31e30d0719df4"},
    {257, "fa398228112256bf360b7f6693efec0aecd70147173ab48853f8b99f5e30861868b9ce341bde0e47baa31ecb3a9e773d6fa8996b112e108b31e6522bc8de8ab4"},
    {1000, "b41d42e106eca6bf57123566b7ed1550c37d33af23afbfa8e302dfd44c988b3003a26b4140ef42f535e66ea424e7c4a31616307269e6d520a6508f726da23d0a"},
    {4095, "d4da3d5a8c27b3bcf290605a6913570950fe766ddd0df283c2ef0fbe99d1c26ac2f8bf266beb6759b04d0b1f8386098588b9782f505ca5a903283ac04dd36644"},
    {4096, "83d4a8da077efa9a0ce3c713c4e5703ddf29472d246ebb845dd003d03caf8aabdb1e8702dfcef6a7e5134fefd104bcf61dbdcd3db385ae48343367200a65b368"},
    {4097, "85cec90d56270665f26f3291f6902a336646bfcfda109194308ecd3b46f7097044ecfa159a839071c5cd5f4d57dd92d4aa622849902ecc46741eb4736fb20dd0"},
    {33333, "5680fdceb5cc1663a51b61209e6454550eb31a4d77d5f957014d631f752f5f9533bd992d90346c189b40308d6cca06bfe4c61ebd1bb35b263c90fe4bf2d493c7"},
};

// 流式接口必须与一次性接口在同一输入上逐位相同；分块宽度覆盖 1 与整块、跨块两种。
void check_streaming(std::size_t len) {
    const std::vector<std::byte> data = pattern(len);
    std::array<std::byte, kSha512DigestSize> one_shot = fns::crypto::sha512(std::span<const std::byte>(data));
    for (const std::size_t chunk : {std::size_t{1}, std::size_t{7}, std::size_t{64}, std::size_t{127},
                                    std::size_t{128}, std::size_t{129}, std::size_t{1000}}) {
        Sha512 hasher;
        for (std::size_t off = 0; off < len; off += chunk) {
            const std::size_t take = std::min(chunk, len - off);
            hasher.update(std::span<const std::byte>(data.data() + off, take));
        }
        // 空 update 不得改变状态（下载路径每轮都可能喂进零长度片段）。
        hasher.update(std::span<const std::byte>{});
        const std::array<std::byte, kSha512DigestSize> streamed = hasher.finish();
        if (streamed != one_shot) {
            std::fprintf(stderr, "FAIL sha512 流式分块 len=%zu chunk=%zu\n", len, chunk);
            ++g_failures;
        }
    }
}

}  // namespace

int main() {
    // ---------- 规范已知答案向量 ----------
    check_hex("empty", fns::crypto::sha512(bytes_of("")), "cf83e1357eefb8bdf1542850d66d8007d620e4050b5715dc83f4a921d36ce9ce"
              "47d0d13c5d85f2b0ff8318d2877eec2f63b931bd47417a81a538327af927da3e");
    check_hex("abc", fns::crypto::sha512(bytes_of("abc")), "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
              "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f");
    check_hex("56-byte",
              fns::crypto::sha512(bytes_of("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")),
              "204a8fc6dda82f0a0ced7beb8e08a41657c16ef468b228a8279be331a703c335"
              "96fd15c13b1b07f9aa1d3bea57789ca031ad85c7a71dd70354ec631238ca3445");
    check_hex("1000xa", fns::crypto::sha512(bytes_of(std::string(1000, 'a'))), "67ba5535a46e3f86dbfbed8cbbaf0125c76ed549ff8b0b9e03e0c88cf90fa634"
              "fa7b12b47d77b694de488ace8d9a65967dc96df599727d3292a8d9d447709c97");

    // ---------- 长度矩阵：一次性路径 ----------
    for (const auto& c : kPatternCases) {
        check_hex("pattern-len-" + std::to_string(c.len),
                  fns::crypto::sha512(std::span<const std::byte>(pattern(c.len))), c.want);
    }

    // ---------- 长度矩阵：流式路径分块等价 ----------
    for (const auto& c : kPatternCases) {
        check_streaming(c.len);
    }

    std::printf("sha512_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
