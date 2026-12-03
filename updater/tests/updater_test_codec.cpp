#include "updater_test_support.h"

namespace updater_test {

// ---------- 版本、摘要、编码与清单解析 ----------

void test_version() {
    auto version = parse_version("1.4.2");
    CHECK(version.has_value());
    if (version) {
        CHECK(version->major == 1u);
        CHECK(version->minor == 4u);
        CHECK(version->patch == 2u);
    }
    CHECK((format(Version{1, 4, 2}) == "1.4.2"));

    CHECK((Version{1, 4, 2} < Version{1, 10, 0}));
    CHECK((Version{2, 0, 0} > Version{1, 99, 99}));
    CHECK((Version{1, 4, 2} == Version{1, 4, 2}));

    CHECK(!parse_version("1.4").has_value());
    CHECK(!parse_version("1").has_value());
    CHECK(!parse_version("1.4.2.3").has_value());
    CHECK(!parse_version("1.x.2").has_value());
    CHECK(!parse_version("").has_value());
}

void test_sha256() {
    CHECK(sha256_hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(sha256_hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(sha256_hex("test") == kTestSha256);
}

void test_base64() {
    CHECK(base64_encode({}) == "");
    CHECK(base64_encode(span_of(bytes_of("test"))) == "dGVzdA==");
    CHECK(base64_encode(span_of(bytes_of("f"))) == "Zg==");
    CHECK(base64_encode(span_of(bytes_of("fo"))) == "Zm8=");

    std::vector<std::byte> all;
    for (int i = 0; i < 256; ++i) {
        all.push_back(static_cast<std::byte>(i));
    }
    for (const auto& sample : std::vector<std::vector<std::byte>>{
             {}, bytes_of("f"), bytes_of("fo"), bytes_of("hello world"), all}) {
        const std::string encoded = base64_encode(span_of(sample));
        auto decoded = base64_decode(encoded);
        CHECK(decoded.has_value());
        CHECK(decoded && *decoded == sample);
        CHECK(base64_encode(decoded ? span_of(*decoded) : span_of(sample)) == encoded);
    }

    CHECK(!base64_decode("!!!").has_value());
    CHECK(!base64_decode("Zg=").has_value());   // 长度不是 4 的倍数
    CHECK(!base64_decode("=Zg=").has_value());  // 填充位置非法
}

void test_manifest_parse() {
    auto manifest = parse_manifest(kPayloadJson);
    CHECK(manifest.has_value());
    if (manifest) {
        CHECK(manifest->schema == 1);
        CHECK((manifest->version == Version{1, 4, 2}));
        CHECK(manifest->release_seq == 42u);
        CHECK(manifest->url == "https://example.com/setup.exe");
        CHECK(manifest->sha256_hex == kTestSha256);
        CHECK(manifest->size == 4u);
        CHECK(manifest->notes == "test build");
    }

    // 未知字段应被忽略。
    auto extended = parse_manifest(
        R"({"schema":1,"version":"1.4.2","release_seq":42,"url":"u",)"
        R"("sha256":"9f86d081884c7d659a2feaa0c55ad015a3bf4f1b2b0b822cd15d6c15b0f00a08",)"
        R"("size":4,"future":true})");
    CHECK(extended.has_value());

    // size 可缺省：视为 0（未知），由下载层跳过大小校验。
    auto no_size = parse_manifest(
        R"({"schema":1,"version":"1.4.2","release_seq":42,"url":"u",)"
        R"("sha256":"9f86d081884c7d659a2feaa0c55ad015a3bf4f1b2b0b822cd15d6c15b0f00a08"})");
    CHECK(no_size.has_value());
    if (no_size) {
        CHECK(no_size->size == 0u);
    }
    // 显式 size 类型非法仍需拒绝。
    CHECK(!parse_manifest(
               R"({"schema":1,"version":"1.4.2","release_seq":42,"url":"u",)"
               R"("sha256":"9f86d081884c7d659a2feaa0c55ad015a3bf4f1b2b0b822cd15d6c15b0f00a08",)"
               R"("size":"4"})")
               .has_value());

    auto schema2 = parse_manifest(
        R"({"schema":2,"version":"1.0.0","release_seq":1,"url":"u",)"
        R"("sha256":"9f86d081884c7d659a2feaa0c55ad015a3bf4f1b2b0b822cd15d6c15b0f00a08","size":4})");
    CHECK(!schema2.has_value());
    CHECK(schema2.error() == UpdateError::UnsupportedSchema);

    CHECK(!parse_manifest("{}").has_value());
    CHECK(!parse_manifest("{bad json").has_value());
    CHECK(!parse_manifest(R"({"schema":1,"version":"1.0","release_seq":1,"url":"u",)"
                          R"("sha256":"abc","size":4})")
               .has_value());

    auto envelope = parse_envelope(envelope_body());
    CHECK(envelope.has_value());
    if (envelope) {
        CHECK(envelope->payload_b64 == kPayloadB64);
        CHECK(envelope->signature_b64 == kSignatureB64);
    }
    CHECK(!parse_envelope("{}").has_value());
    CHECK(parse_envelope("{}").error() == UpdateError::InvalidEnvelope);
    CHECK(!parse_envelope(R"({"payload":1,"signature":"x"})").has_value());
}

void test_schema_v1_profile() {
    auto profile = make_schema_v1_profile();
    CHECK(profile != nullptr);
    CHECK(profile->supports(1, ""));
    CHECK(profile->supports(1, "fenestra"));  // v1 不按 product 区分
    CHECK(!profile->supports(2, ""));

    auto info = profile->parse(kPayloadJson);
    CHECK(info.has_value());
    if (info) {
        CHECK((info->version == Version{1, 4, 2}));
        CHECK(info->release_seq == 42u);
        CHECK(info->url == "https://example.com/setup.exe");
        CHECK(info->sha256_hex == kTestSha256);
        CHECK(info->size == 4u);
        CHECK(info->notes == "test build");
        CHECK(info->channel == ReleaseChannel::Stable);
    }

    auto unsupported = profile->parse(
        R"({"schema":2,"version":"1.0.0","release_seq":1,"url":"u",)"
        R"("sha256":"9f86d081884c7d659a2feaa0c55ad015a3bf4f1b2b0b822cd15d6c15b0f00a08","size":4})");
    CHECK(!unsupported.has_value());
    CHECK(unsupported.error() == UpdateError::UnsupportedSchema);

    auto identity = parse_manifest_identity(kPayloadJson);
    CHECK(identity.has_value());
    if (identity) {
        CHECK(identity->schema == 1);
        CHECK(identity->product.empty());
    }
    auto with_product = parse_manifest_identity(R"({"schema":2,"product":"fenestra"})");
    CHECK(with_product.has_value());
    if (with_product) {
        CHECK(with_product->schema == 2);
        CHECK(with_product->product == "fenestra");
    }
    CHECK(!parse_manifest_identity("{}").has_value());
}

}  // namespace updater_test
