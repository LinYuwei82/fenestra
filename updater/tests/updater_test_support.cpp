#include "updater_test_support.h"

namespace updater_test {

int g_failures = 0;
fs::path g_temp;

std::vector<std::byte> bytes_of(std::string_view text) {
    std::vector<std::byte> out(text.size());
    if (!text.empty()) {
        std::memcpy(out.data(), text.data(), text.size());
    }
    return out;
}

std::span<const std::byte> span_of(const std::vector<std::byte>& bytes) {
    return {bytes.data(), bytes.size()};
}

std::string sign_envelope_for(std::string_view payload, std::string& public_key_hex) {
    const auto secret = decode_hex(kSigningSecretHex);
    if (!secret) {
        return {};
    }
    const auto signature =
        sign_ed25519({reinterpret_cast<const std::byte*>(payload.data()), payload.size()},
                     std::span<const std::byte>(*secret));
    if (!signature) {
        return {};
    }
    public_key_hex = encode_hex(std::span<const std::byte>(*secret).subspan(32));
    return R"({"payload":")" + base64_encode(span_of(bytes_of(payload))) + R"(","signature":")" +
           base64_encode(span_of(*signature)) + R"("})";
}

std::string tamper_envelope(std::string_view body) {
    auto envelope = parse_envelope(body);
    if (!envelope) {
        return {};
    }
    auto signature = base64_decode(envelope->signature_b64);
    if (!signature || signature->empty()) {
        return {};
    }
    (*signature)[0] = static_cast<std::byte>(static_cast<std::uint8_t>((*signature)[0]) ^ 0x01u);
    return R"({"payload":")" + envelope->payload_b64 + R"(","signature":")" +
           base64_encode(span_of(*signature)) + R"("})";
}

Fixture make_fixture(const UpdateConfig& config) {
    auto client = std::make_unique<FakeHttpClient>();
    FakeHttpClient* raw = client.get();
    return Fixture{raw, Updater(config, std::move(client))};
}

UpdateConfig make_config(const std::string& state_name, const Version& current) {
    return UpdateConfig{"https://example.com/manifest.json", std::string(kPublicKeyHex), current,
                        g_temp / state_name};
}

UpdateConfig make_config_with_key(const std::string& state_name, const std::string& public_key,
                                  const Version& current) {
    return UpdateConfig{"https://example.com/manifest.json", public_key, current,
                        g_temp / state_name};
}

std::string envelope_body(std::string_view signature) {
    std::string body = R"({"payload":")";
    body += kPayloadB64;
    body += R"(","signature":")";
    body += signature;
    body += R"("})";
    return body;
}

std::string envelope_body_with_key_id(std::string_view key_id) {
    std::string body = R"({"payload":")";
    body += kPayloadB64;
    body += R"(","signature":")";
    body += kSignatureB64;
    body += R"(","key_id":")";
    body += key_id;
    body += R"("})";
    return body;
}

HttpResponse ok_response(std::string body) { return HttpResponse{200, std::move(body)}; }

std::string read_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

}  // namespace updater_test
