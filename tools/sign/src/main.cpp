// fns-sign：为 v2 自动更新清单生成/校验 Ed25519 签名信封。
// 信封格式与 updater 模块一致：{"payload":"<base64>","signature":"<base64>"[,"key_id":".."]}。
// 信任根口径：签名对象是 payload 的**原始字节**，不是 base64 文本，也不是重新序列化后的 JSON。
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "base64.h"
#include "fns/updater/error.h"
#include "fns/updater/manifest.h"
#include "fns/crypto/signature.h"

namespace {

using fns::updater::base64_decode;
using fns::updater::base64_encode;

std::optional<std::string> read_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

bool write_file(const std::string& path, std::string_view content) {
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        return false;
    }
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    return static_cast<bool>(out);
}

std::string trim(std::string_view text) {
    std::size_t begin = 0;
    while (begin < text.size() && (text[begin] == ' ' || text[begin] == '\n' || text[begin] == '\r' ||
                                   text[begin] == '\t')) {
        ++begin;
    }
    std::size_t end = text.size();
    while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\n' ||
                           text[end - 1] == '\r' || text[end - 1] == '\t')) {
        --end;
    }
    return std::string(text.substr(begin, end - begin));
}

std::span<const std::byte> as_bytes(std::string_view text) {
    return {reinterpret_cast<const std::byte*>(text.data()), text.size()};
}

int fail(std::string_view message, fns::updater::UpdateError code) {
    std::cerr << "fns-sign: " << message << " (" << fns::updater::to_string(code) << ")\n";
    return 1;
}

int fail(std::string_view message, fns::crypto::CryptoError code) {
    return fail(message, fns::updater::from_crypto_error(code));
}

// JSON 字符串值转义：key_id 是发布方给的标签，允许空格与连字符，但引号／反斜杠必须转义，
// 否则一个写错的标签会破掉整个信封行（工具输出直接进发布资产，没有二次校验）。
std::string json_escape(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char ch : text) {
        if (ch == '"' || ch == '\\') {
            out.push_back('\\');
        } else if (static_cast<unsigned char>(ch) < 0x20) {
            char buffer[8];
            std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned>(ch));
            out.append(buffer);
            continue;
        }
        out.push_back(ch);
    }
    return out;
}

// 清单身份闸门：本工具只签 v2 清单。签一份客户端不会认领的 payload＝产出一个必被拒绝的
// 发布资产，错误要到客户端才暴露，故在此就地拒签（schema/format 由发布链与客户端同源）。
std::optional<fns::updater::ManifestIdentity> check_identity(std::string_view payload) {
    auto parsed = fns::updater::parse_manifest_identity(payload);
    if (!parsed) {
        fail("payload is not a readable manifest object", parsed.error());
        return std::nullopt;
    }
    const fns::updater::ManifestIdentity identity = *parsed;
    if (identity.schema != fns::updater::kManifestSchema ||
        identity.format != fns::updater::kManifestFormat) {
        std::cerr << "fns-sign: 清单身份不在认领范围：schema=" << identity.schema
                  << " format=" << (identity.format.empty() ? "<none>" : identity.format)
                  << "（本工具只签 schema " << fns::updater::kManifestSchema << " ＋ \""
                  << fns::updater::kManifestFormat << "\"）\n";
        return std::nullopt;
    }
    return identity;
}

int command_sign(const std::string& manifest_path, const std::string& key_path,
                 const std::string& out_path, const std::string& key_id) {
    const auto payload = read_file(manifest_path);
    if (!payload) {
        std::cerr << "fns-sign: cannot read " << manifest_path << "\n";
        return 1;
    }
    if (!check_identity(*payload)) {
        return 1;
    }
    const auto key_text = read_file(key_path);
    if (!key_text) {
        std::cerr << "fns-sign: cannot read " << key_path << "\n";
        return 1;
    }
    const auto key = fns::crypto::decode_hex(trim(*key_text));
    if (!key) {
        std::cerr << "fns-sign: key is not valid hex\n";
        return 1;
    }
    // 签名对象的字节必须与落盘的 payload 完全一致（含结尾换行）：客户端解出的 base64 再验签，
    // 任何一处不一致都是「签了另一份清单」。
    const auto signature = fns::crypto::sign_ed25519(as_bytes(*payload), *key);
    if (!signature) {
        return fail("signing failed", signature.error());
    }
    const auto payload_b64 = base64_encode(as_bytes(*payload));
    const auto signature_b64 = base64_encode(std::span<const std::byte>(*signature));
    std::string envelope = "{\"payload\":\"" + payload_b64 + "\",\"signature\":\"" + signature_b64 +
                           "\"";
    if (!key_id.empty()) {
        envelope += ",\"key_id\":\"" + json_escape(key_id) + "\"";
    }
    envelope += "}\n";
    if (!write_file(out_path, envelope)) {
        std::cerr << "fns-sign: cannot write " << out_path << "\n";
        return 1;
    }
    std::cout << "fns-sign: signed " << manifest_path << " -> " << out_path
              << (key_id.empty() ? "" : " key_id=" + key_id) << "\n";
    return 0;
}

int command_verify(const std::string& manifest_path, const std::string& envelope_path,
                   const std::string& key_path, const std::string& want_key_id) {
    const auto payload = read_file(manifest_path);
    const auto envelope_text = read_file(envelope_path);
    const auto key_text = read_file(key_path);
    if (!payload || !envelope_text || !key_text) {
        std::cerr << "fns-sign: cannot read input files\n";
        return 1;
    }
    const auto key = fns::crypto::decode_hex(trim(*key_text));
    if (!key) {
        std::cerr << "fns-sign: key is not valid hex\n";
        return 1;
    }
    // 走客户端同一条解码通道：外层结构＋严格 base64，两步任何一处不合法都在此报出。
    const auto decoded = fns::updater::decode_envelope(*envelope_text);
    if (!decoded) {
        return fail("envelope is invalid", decoded.error());
    }
    if (decoded->payload_text != *payload) {
        std::cerr << "fns-sign: envelope payload does not match manifest file\n";
        return 1;
    }
    if (!want_key_id.empty() && decoded->key_id != want_key_id) {
        std::cerr << "fns-sign: envelope key_id=" << (decoded->key_id.empty() ? "<none>"
                                                                              : decoded->key_id)
                  << " does not match --key-id=" << want_key_id << "\n";
        return 1;
    }
    const auto ok = fns::crypto::verify_ed25519(as_bytes(decoded->payload_text),
                                                std::span<const std::byte>(decoded->signature),
                                                *key);
    if (!ok) {
        return fail("verification error", ok.error());
    }
    if (!*ok) {
        std::cerr << "fns-sign: signature does not match manifest\n";
        return 1;
    }
    std::cout << "fns-sign: signature verified"
              << (decoded->key_id.empty() ? "" : " key_id=" + decoded->key_id) << "\n";
    return 0;
}

void print_usage() {
    std::cout << "usage: fns-sign <command> [options]\n"
                 "  fns-sign sign --manifest <payload.json> --key <secret-key.hex>"
                 " --out <envelope.json> [--key-id <label>]\n"
                 "  fns-sign verify --manifest <payload.json> --envelope <envelope.json>"
                 " --key <public-key.hex> [--key-id <label>]\n"
                 "  sign 只接受 schema 2 ＋ format \"fns-v2\" 的 payload\n";
}

struct Options {
    std::string manifest;
    std::string key;
    std::string out;
    std::string envelope;
    std::string key_id;
};

bool parse_options(int argc, char** argv, Options& options) {
    for (int i = 2; i + 1 < argc; ++i) {
        const std::string_view flag = argv[i];
        const std::string value = argv[++i];
        if (flag == "--manifest") {
            options.manifest = value;
        } else if (flag == "--key") {
            options.key = value;
        } else if (flag == "--out") {
            options.out = value;
        } else if (flag == "--envelope") {
            options.envelope = value;
        } else if (flag == "--key-id") {
            options.key_id = value;
        } else {
            std::cerr << "fns-sign: unknown option " << flag << "\n";
            return false;
        }
    }
    return !options.manifest.empty() && !options.key.empty();
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        print_usage();
        return 2;
    }

    const std::string command = argv[1];
    Options options;
    if (!parse_options(argc, argv, options)) {
        print_usage();
        return 2;
    }

    if (command == "sign") {
        if (options.out.empty()) {
            print_usage();
            return 2;
        }
        return command_sign(options.manifest, options.key, options.out, options.key_id);
    }
    if (command == "verify") {
        if (options.envelope.empty()) {
            print_usage();
            return 2;
        }
        return command_verify(options.manifest, options.envelope, options.key, options.key_id);
    }

    print_usage();
    return 2;
}
