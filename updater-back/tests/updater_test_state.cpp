#include "updater_test_support.h"

namespace updater_test {

namespace {

class MemoryStateStore final : public ReleaseStateStore {
   public:
    std::expected<ReleaseCursor, UpdateError> last_seen_seq(std::string_view product,
                                                            ReleaseChannel channel) const override {
        last_product = std::string(product);
        last_channel = channel;
        ++reads;
        if (read_error != UpdateError::None) {
            return std::unexpected(read_error);
        }
        return cursor;
    }

    std::expected<void, UpdateError> commit_seq(std::string_view product, ReleaseChannel channel,
                                                const ReleaseCursor& value) override {
        last_product = std::string(product);
        last_channel = channel;
        ++commits;
        if (commit_error != UpdateError::None) {
            return std::unexpected(commit_error);
        }
        cursor = value;
        return {};
    }

    mutable ReleaseCursor cursor{};
    mutable std::string last_product;
    mutable ReleaseChannel last_channel = ReleaseChannel::Stable;
    mutable int reads = 0;
    int commits = 0;
    UpdateError read_error = UpdateError::None;
    UpdateError commit_error = UpdateError::None;
};

struct CheckOutcome {
    bool accepted = false;
    UpdateError error = UpdateError::None;
    std::string_view detail;
};

CheckOutcome outcome_of(const std::expected<UpdateInfo, UpdateError>& result) {
    return result ? CheckOutcome{true, UpdateError::None, {}}
                  : CheckOutcome{false, result.error(), error_detail(result.error())};
}

}  // namespace

// ReleaseStateStore：默认文件实现与内存实现跑同一条有序发布序列。
void test_state_store_equivalence() {
    struct Step {
        std::uint64_t seq;
        std::string version;
        bool accepted;
        UpdateError error;
        ReleaseCursor expected_cursor;
        int expected_commits;
    };

    // 每一步都沿用上一步的状态，而不是各自从预置游标重新开始。
    const std::vector<Step> steps = {
        {42, "1.4.2", true, UpdateError::None, {42, "1.4.2"}, 1},
        {42, "1.4.2", true, UpdateError::None, {42, "1.4.2"}, 1},
        {42, "1.0.1", false, UpdateError::ReplayDetected, {42, "1.4.2"}, 1},
        {41, "1.4.2", false, UpdateError::ReplayDetected, {42, "1.4.2"}, 1},
        {43, "0.9.0", false, UpdateError::DowngradeRejected, {42, "1.4.2"}, 1},
        {43, "1.4.3", true, UpdateError::None, {43, "1.4.3"}, 2},
        {42, "1.4.3", false, UpdateError::ReplayDetected, {43, "1.4.3"}, 2},
        {43, "1.4.2", false, UpdateError::ReplayDetected, {43, "1.4.3"}, 2},
    };

    std::string public_key;
    std::vector<std::string> bodies;
    for (const auto& step : steps) {
        const std::string payload = R"({"schema":1,"version":")" + step.version +
                                    R"(","release_seq":)" + std::to_string(step.seq) +
                                    R"(,"url":"https://example.com/setup.exe","sha256":")" +
                                    std::string(kTestSha256) + R"(","size":4})";
        bodies.push_back(sign_envelope_for(payload, public_key));
        CHECK(!bodies.back().empty());
    }

    const auto base_config =
        make_config_with_key("state_store_sequence.json", public_key, Version{1, 0, 0});
    auto memory_config = base_config;
    auto memory_store = std::make_shared<MemoryStateStore>();
    memory_config.state_store = memory_store;

    for (std::size_t i = 0; i < steps.size(); ++i) {
        const auto& step = steps[i];

        // 每次新建 Updater，并从同一文件重新读取，证明默认实现确实持久化了序列状态。
        auto file_fixture = make_fixture(base_config);
        file_fixture.fake->response = ok_response(bodies[i]);
        const auto file_outcome = outcome_of(file_fixture.updater.check_now());

        auto memory_fixture = make_fixture(memory_config);
        memory_fixture.fake->response = ok_response(bodies[i]);
        const auto memory_outcome = outcome_of(memory_fixture.updater.check_now());

        CHECK(file_outcome.accepted == step.accepted);
        CHECK(file_outcome.error == step.error);
        CHECK(memory_outcome.accepted == step.accepted);
        CHECK(memory_outcome.error == step.error);
        CHECK(file_outcome.accepted == memory_outcome.accepted);
        CHECK(file_outcome.error == memory_outcome.error);
        CHECK(file_outcome.detail == memory_outcome.detail);
        CHECK(memory_store->commits == step.expected_commits);
        CHECK(memory_store->cursor.seq == step.expected_cursor.seq);
        CHECK(memory_store->cursor.version == step.expected_cursor.version);

        auto file_state = load_state(base_config.state_file);
        CHECK(file_state.has_value());
        if (file_state) {
            CHECK(file_state->last_seq == step.expected_cursor.seq);
            CHECK(file_state->last_version == step.expected_cursor.version);
        }
    }

    // 真实旧状态文件可以完全没有 last_version 字段；等价于空 version 游标。
    const auto missing_field_config =
        make_config("state_store_missing_version_field.json", Version{1, 0, 0});
    {
        std::ofstream out(missing_field_config.state_file, std::ios::binary | std::ios::trunc);
        out << R"({"last_seq":42})" << '\n';
        CHECK(out.good());
    }
    auto missing_field_fixture = make_fixture(missing_field_config);
    missing_field_fixture.fake->response = ok_response(envelope_body());
    const auto missing_field_result = missing_field_fixture.updater.check_now();
    CHECK(!missing_field_result.has_value());
    CHECK(missing_field_result.error() == UpdateError::CursorVersionMissing);
    CHECK(error_detail(missing_field_result.error()).find("需持久化 cursor.version") !=
          std::string_view::npos);
}

void test_state_store_orchestration_boundaries() {
    auto config = make_config("state_store_boundaries.json", Version{1, 0, 0});
    auto store = std::make_shared<MemoryStateStore>();
    config.state_store = store;

    // mock 返回更大的 last_seen：编排层仍按 seq 比较拒绝，证明 store 没有偷走判重。
    store->cursor = {100, ""};
    auto high = make_fixture(config);
    high.fake->response = ok_response(envelope_body());
    auto high_result = high.updater.check_now();
    CHECK(!high_result.has_value());
    CHECK(high_result.error() == UpdateError::ReplayDetected);
    CHECK(store->commits == 0);

    // mock store 只返回 seq、不返回 version：这是 store 未完成持久化约定，
    // 不是检测到同序号不同版本的重放；仍 fail-closed，且不得推进游标。
    store->cursor = {42, ""};
    store->commits = 0;
    auto no_version = make_fixture(config);
    no_version.fake->response = ok_response(envelope_body());
    auto no_version_result = no_version.updater.check_now();
    CHECK(!no_version_result.has_value());
    CHECK(no_version_result.error() == UpdateError::CursorVersionMissing);
    const auto missing_detail = error_detail(no_version_result.error());
    CHECK(missing_detail.find("需持久化 cursor.version") != std::string_view::npos);
    CHECK(missing_detail.find("commit_seq") != std::string_view::npos);
    CHECK(error_detail(UpdateError::ReplayDetected).empty());
    CHECK(store->commits == 0);

    // 同序号且 store 给出了 version，但与清单不一致：这才是重放证据冲突。
    store->cursor = {42, "1.0.0"};
    auto version_mismatch = make_fixture(config);
    version_mismatch.fake->response = ok_response(envelope_body());
    auto mismatch_result = version_mismatch.updater.check_now();
    CHECK(!mismatch_result.has_value());
    CHECK(mismatch_result.error() == UpdateError::ReplayDetected);
    CHECK(error_detail(mismatch_result.error()) != error_detail(UpdateError::CursorVersionMissing));

    // commit 失败必须原样上抛，不能被当成判重通过。
    store->cursor = {0, ""};
    store->commit_error = UpdateError::IoError;
    auto failed_commit = make_fixture(config);
    failed_commit.fake->response = ok_response(envelope_body());
    auto failed_result = failed_commit.updater.check_now();
    CHECK(!failed_result.has_value());
    CHECK(failed_result.error() == UpdateError::IoError);
    CHECK(store->commits == 1);
    CHECK(store->cursor.seq == 0u);  // 未推进

    // last_seen 读取失败同样上抛。
    store->commit_error = UpdateError::None;
    store->read_error = UpdateError::IoError;
    auto failed_read = make_fixture(config);
    failed_read.fake->response = ok_response(envelope_body());
    auto read_result = failed_read.updater.check_now();
    CHECK(!read_result.has_value());
    CHECK(read_result.error() == UpdateError::IoError);

    // 正常路径：编排层提交游标，并传入通用身份（v1 product 为空，channel 为 stable）。
    store->read_error = UpdateError::None;
    store->commits = 0;
    auto accepted = make_fixture(config);
    accepted.fake->response = ok_response(envelope_body());
    auto accepted_result = accepted.updater.check_now();
    CHECK(accepted_result.has_value());
    CHECK(store->commits == 1);
    CHECK(store->cursor.seq == 42u);
    CHECK(store->cursor.version == "1.4.2");
    CHECK(store->last_product.empty());
    CHECK(store->last_channel == ReleaseChannel::Stable);

    // 默认文件 store 的提交失败也不能被当成检查通过。
    // state_file 的父路径是一个普通文件：读取视为无状态，原子创建临时文件必然失败。
    const auto blocker = g_temp / "state_not_a_directory";
    {
        std::ofstream out(blocker, std::ios::binary | std::ios::trunc);
        out << "block parent directory";
    }
    auto file_failure_config = make_config("state_not_a_directory/state.json", Version{1, 0, 0});
    auto file_failure = make_fixture(file_failure_config);
    file_failure.fake->response = ok_response(envelope_body());
    auto file_failure_result = file_failure.updater.check_now();
    CHECK(!file_failure_result.has_value());
    CHECK(file_failure_result.error() == UpdateError::IoError);
}

}  // namespace updater_test
