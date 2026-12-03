#include "updater_test_support.h"

namespace updater_test {

namespace {

class StubProfile final : public ManifestProfile {
   public:
    StubProfile(int schema, UpdateInfo info, UpdateError parse_error = UpdateError::None)
        : schema_(schema), info_(std::move(info)), parse_error_(parse_error) {}

    bool supports(int schema, std::string_view product) const override {
        ++supports_calls;
        last_product = std::string(product);
        return schema == schema_;
    }

    std::expected<UpdateInfo, UpdateError> parse(std::string_view payload_json) const override {
        ++parse_calls;
        last_payload = std::string(payload_json);
        if (parse_error_ != UpdateError::None) {
            return std::unexpected(parse_error_);
        }
        return info_;
    }

    mutable int supports_calls = 0;
    mutable int parse_calls = 0;
    mutable std::string last_product;
    mutable std::string last_payload;

   private:
    int schema_;
    UpdateInfo info_;
    UpdateError parse_error_;
};

UpdateInfo custom_info(const Version& version = Version{2, 0, 0}) {
    UpdateInfo info;
    info.version = version;
    info.release_seq = 7;
    info.url = "https://example.com/custom.bin";
    info.sha256_hex = kTestSha256;
    info.size = 4;
    info.notes = "custom-profile";
    info.channel = ReleaseChannel::Stable;
    return info;
}

}  // namespace

// 自定义 profile：认领/解析，但不夺走验签与版本判定。
void test_custom_profile_injection() {
    const std::string payload =
        R"({"schema":2,"product":"fenestra","version":"2.0.0","release_seq":7})";
    std::string public_key;
    const std::string body = sign_envelope_for(payload, public_key);
    CHECK(!body.empty());

    auto config = make_config_with_key("state_profile_inject.json", public_key, Version{1, 0, 0});
    config.keyring.add(SigningKey{"v2-test", KeyPurpose::Manifest, public_key});
    config.public_key_hex.clear();  // 必须走 Keyring，而不是旧单公钥旁路。
    auto profile = std::make_shared<StubProfile>(2, custom_info());
    config.profile = profile;

    auto fixture = make_fixture(config);
    fixture.fake->response = ok_response(body);
    auto info = fixture.updater.check_now();
    // 编排层使用 profile 返回的完整 UpdateInfo，而不是 v1 字段结构。
    CHECK(info.has_value());
    if (info) {
        CHECK((info->version == Version{2, 0, 0}));
        CHECK(info->release_seq == 7u);
        CHECK(info->notes == "custom-profile");
        CHECK(info->url == "https://example.com/custom.bin");
        CHECK(info->sha256_hex == kTestSha256);
        CHECK(info->size == 4u);
        CHECK(info->channel == ReleaseChannel::Stable);
    }
    CHECK(profile->parse_calls == 1);
    CHECK(profile->last_product == "fenestra");
    CHECK(profile->last_payload == payload);  // 只拿到已验签 payload，拿不到签名信封。
    auto committed = load_state(config.state_file);
    CHECK(committed.has_value());
    if (committed) {
        CHECK(committed->last_seq == 7u);
        CHECK(committed->last_version == "2.0.0");
    }

    // 关键用例：profile 能解析，但签名不合法时编排层必须拒绝，且不调用 profile。
    auto tampered_config = config;
    tampered_config.state_file = g_temp / "state_profile_tampered.json";
    auto tampered_fixture = make_fixture(tampered_config);
    tampered_fixture.fake->response = ok_response(tamper_envelope(body));
    auto tampered_result = tampered_fixture.updater.check_now();
    CHECK(!tampered_result.has_value());
    CHECK(tampered_result.error() == UpdateError::SignatureInvalid);
    CHECK(profile->parse_calls == 1);  // 未被额外调用

    // 成功提交 seq=7 后，另一个 v2 profile 返回 seq=6：防重放仍在编排层执行。
    auto replay_info = custom_info();
    replay_info.release_seq = 6;
    auto replay_profile = std::make_shared<StubProfile>(2, replay_info);
    auto replay_config = config;  // 沿用同一状态文件，证明上面的成功检查已提交。
    replay_config.profile = replay_profile;
    auto replay_fixture = make_fixture(replay_config);
    replay_fixture.fake->response = ok_response(body);
    auto replay_result = replay_fixture.updater.check_now();
    CHECK(!replay_result.has_value());
    CHECK(replay_result.error() == UpdateError::ReplayDetected);
    CHECK(replay_profile->parse_calls == 1);
    auto after_replay = load_state(config.state_file);
    CHECK(after_replay.has_value());
    if (after_replay) {
        CHECK(after_replay->last_seq == 7u);
        CHECK(after_replay->last_version == "2.0.0");
    }

    // 版本判定仍由编排层读取 profile 返回的 version。
    auto downgrade_profile = std::make_shared<StubProfile>(2, custom_info(Version{0, 5, 0}));
    auto downgrade_config = config;
    downgrade_config.profile = downgrade_profile;
    downgrade_config.state_file = g_temp / "state_profile_downgrade.json";
    auto downgrade_fixture = make_fixture(downgrade_config);
    downgrade_fixture.fake->response = ok_response(body);
    auto downgrade_result = downgrade_fixture.updater.check_now();
    CHECK(!downgrade_result.has_value());
    CHECK(downgrade_result.error() == UpdateError::DowngradeRejected);
    CHECK(downgrade_profile->parse_calls == 1);

    // profile 返回不支持：编排层直接拒绝，不崩溃也不静默跳过。
    auto unsupported_profile =
        std::make_shared<StubProfile>(2, UpdateInfo{}, UpdateError::UnsupportedSchema);
    auto unsupported_config = config;
    unsupported_config.profile = unsupported_profile;
    unsupported_config.state_file = g_temp / "state_profile_unsupported.json";
    auto unsupported_fixture = make_fixture(unsupported_config);
    unsupported_fixture.fake->response = ok_response(body);
    auto unsupported_result = unsupported_fixture.updater.check_now();
    CHECK(!unsupported_result.has_value());
    CHECK(unsupported_result.error() == UpdateError::UnsupportedSchema);
    CHECK(unsupported_profile->parse_calls == 1);

    // supports() 不认领时不能调用 parse()；回退的 v1 也不认领 schema 2，明确拒绝。
    auto nonclaiming_profile = std::make_shared<StubProfile>(3, custom_info());
    auto nonclaiming_config = config;
    nonclaiming_config.profile = nonclaiming_profile;
    nonclaiming_config.state_file = g_temp / "state_profile_nonclaiming.json";
    auto nonclaiming_fixture = make_fixture(nonclaiming_config);
    nonclaiming_fixture.fake->response = ok_response(body);
    auto nonclaiming_result = nonclaiming_fixture.updater.check_now();
    CHECK(!nonclaiming_result.has_value());
    CHECK(nonclaiming_result.error() == UpdateError::UnsupportedSchema);
    CHECK(nonclaiming_profile->supports_calls == 1);
    CHECK(nonclaiming_profile->parse_calls == 0);

    // 没有 profile 认领 schema 2：内置 v1 也不认领，明确拒绝。
    auto no_profile_config =
        make_config_with_key("state_profile_none.json", public_key, Version{1, 0, 0});
    auto no_profile_fixture = make_fixture(no_profile_config);
    no_profile_fixture.fake->response = ok_response(body);
    auto no_profile_result = no_profile_fixture.updater.check_now();
    CHECK(!no_profile_result.has_value());
    CHECK(no_profile_result.error() == UpdateError::UnsupportedSchema);
}

}  // namespace updater_test
