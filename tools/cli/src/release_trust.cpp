// 清单签名与核验阶段（#10 WP-D 拆出的 TU，docs/catchup-release-chain.md §4/§5.2）。
// 拆文件而非放宽 500 行闸门：本 TU 只管「清单可信吗」这一格——有密钥＝签＋验，
// keyless（trust_tier=simple 且未配私钥）＝不产出信封，改核裸清单的三件可核事实。
#include "release_stages.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <system_error>
#include <vector>

#include "cli_common.h"
#include "proc.h"
#include "release_secret.h"

namespace fns::cli {
namespace fs = std::filesystem;

namespace {

// 裸清单里的产物地址是否全为 https：Simple 客户端对清单与产物地址无条件要求 TLS，
// 发布侧若产出 http 地址，链是绿的、客户端必红，故在此提前停手。取值＝"url" 之后第一个引号串。
bool urls_all_https(const std::string& text, std::string& first_bad) {
    std::size_t at = 0;
    bool found = false;
    while ((at = text.find("\"url\"", at)) != std::string::npos) {
        const std::size_t colon = text.find(':', at + 5);
        if (colon == std::string::npos) {
            first_bad = "url 键后无 ':'";
            return false;
        }
        const std::size_t open = text.find('"', colon + 1);
        if (open == std::string::npos) {
            first_bad = "url 值不是字符串";
            return false;
        }
        const std::size_t close = text.find('"', open + 1);
        if (close == std::string::npos) {
            first_bad = "url 值未闭合";
            return false;
        }
        const std::string url = text.substr(open + 1, close - open - 1);
        at = close;
        found = true;
        if (url.rfind("https://", 0) != 0) {
            first_bad = url;
            return false;
        }
    }
    if (!found) {
        first_bad = "清单里没有 url 格（files[] 为空？）";
        return false;
    }
    return true;
}

// keyless 的核验格：payload 存在、无残留信封、version 与 tag 一致（Q2）、产物地址全 https。
// 结论如实记黄：裸清单没有作者性证据，这三件都不是「签名」。
bool verify_keyless(ReleaseCtx& ctx) {
    const std::vector<fs::path> payloads = manifest_payloads_of(ctx.manifests);
    if (payloads.empty()) {
        fail("verify: keyless 通道却无 payload＝manifest 阶段没产出，上传阶段不可达");
        return false;
    }
    if (!manifest_envelopes_of(ctx.manifests).empty()) {
        fail("verify: keyless 通道却有 manifest-*.json 信封残留＝状态表与产物不一致（上一轮签过名？"
             "清 .fns-release/<version>/manifests 后续跑），停手");
        return false;
    }
    bool ok = true;
    for (const fs::path& payload : payloads) {
        const std::string text = read_file_text(payload);
        const std::string manifest_version = json_string_field(text, "version");
        if (manifest_version != ctx.cfg.version) {
            fail("verify: 清单 version=" + (manifest_version.empty() ? "未读出" : manifest_version) +
                 " 与 tag version=" + ctx.cfg.version + " 不一致（红，Q2）");
            ok = false;
            continue;
        }
        std::string bad_url;
        if (!urls_all_https(text, bad_url)) {
            fail("verify: 清单产物地址不是 https（客户端 Simple 档硬门）: " + bad_url);
            ok = false;
            continue;
        }
        std::cout << "fns: verify: " << payload.filename().string() << " 裸清单核过三件（version 一致"
                  "＋地址全 https＋payload 非空），seq="
                  << ctx.st.seq
                  << "（黄列：本通道无清单签名＝无作者性证据，产物证据仍为摘要＋包体签名）\n";
    }
    return ok;
}

}  // namespace

std::vector<fs::path> manifest_payloads_of(const fs::path& dir) {
    std::vector<fs::path> out;
    for (const fs::path& file : list_asset_files(dir)) {
        const std::string name = file.filename().string();
        if (name.rfind("manifest-", 0) == 0 && name.ends_with(".payload.json")) {
            out.push_back(file);
        }
    }
    return out;
}

std::vector<fs::path> manifest_envelopes_of(const fs::path& dir) {
    std::vector<fs::path> out;
    for (const fs::path& file : list_asset_files(dir)) {
        const std::string name = file.filename().string();
        if (name.rfind("manifest-", 0) == 0 && name.ends_with(".json") &&
            !name.ends_with(".payload.json")) {
            out.push_back(file);
        }
    }
    return out;
}

std::string manifest_envelope_for(const fs::path& name) {
    // manifest-<p>.payload.json <-> manifest-<p>.json（CI 真实产物名约定，勿改口径）。
    const std::string filename = name.filename().string();
    if (filename.ends_with(".payload.json")) {
        return filename.substr(0, filename.size() - std::string(".payload.json").size()) + ".json";
    }
    return filename.substr(0, filename.size() - std::string(".json").size()) + ".payload.json";
}

// —— sign(manifest)：§5.2 物化→fns-sign sign→即时删除。有密钥即此路不可降级；
//     keyless（simple 且无 secret_key_ref）＝本阶段按设计不产出信封，如实打黄列后放行。——
bool stage_sign_manifest(ReleaseCtx& ctx) {
    if (ctx.cfg.keyless()) {
        if (ctx.signer.empty()) {
            std::cout << "fns: sign(manifest): 跳过（keyless 通道＝无 fns-sign 且无密钥引用）\n";
        } else {
            std::cout << "fns: sign(manifest): 跳过（trust_tier=simple 且未配 secret_key_ref；"
                         "配了引用即回到签名通道）\n";
        }
        return true;
    }
    SecretKeyFile key;
    std::string error;
    if (!key.prepare(ctx.cfg, ctx.project, error)) {
        fail("sign(manifest): " + error);
        return false;
    }
    bool ok = true;
    for (const fs::path& payload : manifest_payloads_of(ctx.manifests)) {
        const fs::path envelope = ctx.manifests / manifest_envelope_for(payload);
        const Captured out = run_capture(rel_quote(ctx.signer.string()) + " sign --manifest " +
                                             rel_quote(payload.string()) + " --key " +
                                             rel_quote(key.path().string()) + " --out " +
                                             rel_quote(envelope.string()) + " 2>&1",
                                         false);
        if (out.code != 0) {
            fail("sign(manifest): " + payload.filename().string() +
                 " 签名失败: " + rel_first_line(out.output));
            ok = false;
        } else {
            std::cout << "fns: sign(manifest): " << envelope.filename().string() << " 已生成\n";
        }
    }
    key.drop();
    return ok;
}

// —— verify：有密钥＝未签禁传的硬断言（§4）＋本地公钥重验签＋Q2 版本一致性；
//     keyless＝改核裸清单三件（见 verify_keyless），且**残留信封仍红**＝两档不互串。——
bool stage_verify(ReleaseCtx& ctx) {
    if (ctx.cfg.keyless()) {
        return verify_keyless(ctx);
    }
    const std::vector<fs::path> envelopes = manifest_envelopes_of(ctx.manifests);
    if (envelopes.empty()) {
        fail("verify: 零信封＝未签禁传（§4 硬断言），上传阶段不可达");
        return false;
    }
    std::error_code ec;
    const fs::path pub = ctx.root / "public.hex";
    {
        std::ofstream out(pub, std::ios::binary);
        out << ctx.cfg.public_key << "\n";
    }
    bool ok = true;
    for (const fs::path& envelope : envelopes) {
        const fs::path payload = ctx.manifests / manifest_envelope_for(envelope);
        const Captured out = run_capture(rel_quote(ctx.signer.string()) + " verify --manifest " +
                                             rel_quote(payload.string()) + " --envelope " +
                                             rel_quote(envelope.string()) + " --key " +
                                             rel_quote(pub.string()) + " 2>&1",
                                         false);
        if (out.code != 0) {
            fail("verify: " + envelope.filename().string() +
                 " 公钥重验签不通过（红，不上传）: " + rel_first_line(out.output));
            ok = false;
            continue;
        }
        const std::string manifest_version = json_string_field(read_file_text(payload), "version");
        if (manifest_version != ctx.cfg.version) {
            fail("verify: 清单 version=" + (manifest_version.empty() ? "未读出" : manifest_version) +
                 " 与 tag version=" + ctx.cfg.version + " 不一致（红，Q2）");
            ok = false;
            continue;
        }
        std::cout << "fns: verify: " << envelope.filename().string()
                  << " 验签通过＋version 一致（seq=" << ctx.st.seq << "）\n";
    }
    fs::remove(pub, ec);
    return ok;
}

}  // namespace fns::cli
