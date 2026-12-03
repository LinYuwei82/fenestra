#include "updater_test_support.h"

namespace updater_test {

// ---------- check_now：成功、防降级、防重放、验签与 keyring ----------

void test_check_success() {
    const auto config = make_config("state_success.json", Version{1, 0, 0});
    auto fixture = make_fixture(config);
    fixture.fake->response = ok_response(envelope_body());

    auto info = fixture.updater.check_now();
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
    CHECK(fixture.fake->requested_url == "https://example.com/manifest.json");

    auto state = load_state(config.state_file);
    CHECK(state.has_value());
    if (state) {
        CHECK(state->last_seq == 42u);
        CHECK(state->last_version == "1.4.2");
    }

    // 相同 release_seq 的重复检查应幂等通过，且状态不变。
    auto second = fixture.updater.check_now();
    CHECK(second.has_value());
    auto state_again = load_state(config.state_file);
    CHECK(state_again && state_again->last_seq == 42u && state_again->last_version == "1.4.2");
}

void test_downgrade_rejected() {
    const auto config = make_config("state_downgrade.json", Version{2, 0, 0});
    auto fixture = make_fixture(config);
    fixture.fake->response = ok_response(envelope_body());

    auto info = fixture.updater.check_now();
    CHECK(!info.has_value());
    CHECK(info.error() == UpdateError::DowngradeRejected);

    // 被拒后不应持久化状态。
    auto state = load_state(config.state_file);
    CHECK(state && state->last_seq == 0u && state->last_version.empty());
}

void test_replay_rejected() {
    // 场景 A：release_seq 回退。
    const auto config_a = make_config("state_replay_a.json", Version{1, 0, 0});
    (void)save_state(config_a.state_file, UpdateState{43, "9.0.0"});
    auto fixture_a = make_fixture(config_a);
    fixture_a.fake->response = ok_response(envelope_body());
    auto info_a = fixture_a.updater.check_now();
    CHECK(!info_a.has_value());
    CHECK(info_a.error() == UpdateError::ReplayDetected);

    // 场景 B：同一 release_seq 但版本不同。
    const auto config_b = make_config("state_replay_b.json", Version{1, 0, 0});
    (void)save_state(config_b.state_file, UpdateState{42, "1.0.0"});
    auto fixture_b = make_fixture(config_b);
    fixture_b.fake->response = ok_response(envelope_body());
    auto info_b = fixture_b.updater.check_now();
    CHECK(!info_b.has_value());
    CHECK(info_b.error() == UpdateError::ReplayDetected);
}

void test_signature_invalid() {
    auto decoded = base64_decode(kSignatureB64);
    CHECK(decoded.has_value());
    std::string tampered_b64;
    if (decoded) {
        auto tampered = *decoded;
        tampered.back() =
            static_cast<std::byte>(static_cast<std::uint8_t>(tampered.back()) ^ 0x01u);
        tampered_b64 = base64_encode(span_of(tampered));
    }

    const auto config = make_config("state_signature.json", Version{1, 0, 0});
    auto fixture = make_fixture(config);
    fixture.fake->response = ok_response(envelope_body(tampered_b64));

    auto info = fixture.updater.check_now();
    CHECK(!info.has_value());
    CHECK(info.error() == UpdateError::SignatureInvalid);

    // 合法签名但公钥不匹配，同样拒绝。
    auto wrong_key_config = config;
    wrong_key_config.public_key_hex = std::string(64, '0');
    auto wrong_key_fixture = make_fixture(wrong_key_config);
    wrong_key_fixture.fake->response = ok_response(envelope_body());
    auto wrong_key_info = wrong_key_fixture.updater.check_now();
    CHECK(!wrong_key_info.has_value());
    CHECK(wrong_key_info.error() == UpdateError::SignatureInvalid);
}

void test_check_keyring() {
    auto config = make_config("state_keyring.json", Version{1, 0, 0});
    config.keyring.add(SigningKey{"manifest-1", KeyPurpose::Manifest, std::string(kPublicKeyHex)});
    // appcast 密钥存在不应影响清单选钥。
    config.keyring.add(SigningKey{"appcast-1", KeyPurpose::Appcast, std::string(64, '0')});

    // 信封无 key_id：Manifest 用途只有一把密钥，可唯一命中；public_key_hex 被忽略。
    auto no_id = make_fixture(config);
    no_id.fake->response = ok_response(envelope_body());
    CHECK(no_id.updater.check_now().has_value());

    // 信封带正确 key_id。
    auto with_id = make_fixture(config);
    with_id.fake->response = ok_response(envelope_body_with_key_id("manifest-1"));
    CHECK(with_id.updater.check_now().has_value());

    // key_id 属于 appcast 用途 → 清单验签 KeyNotFound。
    auto wrong_purpose = make_fixture(config);
    wrong_purpose.fake->response = ok_response(envelope_body_with_key_id("appcast-1"));
    auto wrong_result = wrong_purpose.updater.check_now();
    CHECK(!wrong_result.has_value());
    CHECK(wrong_result.error() == UpdateError::KeyNotFound);

    // 未知 key_id。
    auto unknown = make_fixture(config);
    unknown.fake->response = ok_response(envelope_body_with_key_id("missing"));
    auto unknown_result = unknown.updater.check_now();
    CHECK(!unknown_result.has_value());
    CHECK(unknown_result.error() == UpdateError::KeyNotFound);
}

}  // namespace updater_test
