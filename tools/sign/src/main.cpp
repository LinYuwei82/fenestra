// fns-sign：为自动更新清单生成/校验 Ed25519 签名信封。
// 信封格式与 updater 模块一致：{"payload":"<base64>","signature":"<base64>"}。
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
#include "fns/updater_back/error.h"
#include "fns/updater_back/manifest.h"
#include "fns/crypto/signature.h"

namespace {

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

int fail(std::string_view message, fns::updater_back::UpdateError code) {
    std::cerr << "fns-sign: " << message << " (" << fns::updater_back::to_string(code) << ")\n";
    return 1;
}

int fail(std::string_view message, fns::crypto::CryptoError code) {
    return fail(message, fns::updater_back::from_crypto_error(code));
}

int command_sign(const std::string& manifest_path, const std::string& key_path,
                 const std::string& out_path) {
    const auto payload = read_file(manifest_path);
    if (!payload) {
        std::cerr << "fns-sign: cannot read " << manifest_path << "\n";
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
    const auto signature = fns::crypto::sign_ed25519(as_bytes(*payload), *key);
    if (!signature) {
        return fail("signing failed", signature.error());
    }

    const auto payload_b64 =
        fns::updater_back::base64_encode(std::span<const std::byte>(as_bytes(*payload)));
    const auto signature_b64 =
        fns::updater_back::base64_encode(std::span<const std::byte>(*signature));
    const std::string envelope = "{\"payload\":\"" + payload_b64 + "\",\"signature\":\"" +
                                 signature_b64 + "\"}\n";
    if (!write_file(out_path, envelope)) {
        std::cerr << "fns-sign: cannot write " << out_path << "\n";
        return 1;
    }
    std::cout << "fns-sign: signed " << manifest_path << " -> " << out_path << "\n";
    return 0;
}

int command_verify(const std::string& manifest_path, const std::string& envelope_path,
                   const std::string& key_path) {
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
    const auto envelope = fns::updater_back::parse_envelope(*envelope_text);
    if (!envelope) {
        return fail("envelope is invalid", envelope.error());
    }
    const auto signature = fns::updater_back::base64_decode(envelope->signature_b64);
    if (!signature) {
        return fail("signature is not base64", signature.error());
    }
    const auto ok = fns::crypto::verify_ed25519(as_bytes(*payload),
                                                 std::span<const std::byte>(*signature), *key);
    if (!ok) {
        return fail("verification error", ok.error());
    }
    if (!*ok) {
        std::cerr << "fns-sign: signature does not match manifest\n";
        return 1;
    }
    std::cout << "fns-sign: signature verified\n";
    return 0;
}

void print_usage() {
    std::cout << "usage: fns-sign <command> [options]\n"
                 "  fns-sign sign --manifest <payload.json> --key <secret-key.hex>"
                 " --out <envelope.json>\n"
                 "  fns-sign verify --manifest <payload.json> --envelope <envelope.json>"
                 " --key <public-key.hex>\n";
}

struct Options {
    std::string manifest;
    std::string key;
    std::string out;
    std::string envelope;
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
        } else {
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
        return command_sign(options.manifest, options.key, options.out);
    }
    if (command == "verify") {
        if (options.envelope.empty()) {
            print_usage();
            return 2;
        }
        return command_verify(options.manifest, options.envelope, options.key);
    }

    print_usage();
    return 2;
}
