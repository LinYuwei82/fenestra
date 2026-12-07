#include "updater_test_support.h"

namespace updater_test {

namespace {

UpdateInfo test_info() {
    UpdateInfo info;
    info.version = Version{1, 4, 2};
    info.release_seq = 42;
    info.url = "https://example.com/setup.exe";
    info.sha256_hex = kTestSha256;
    info.size = 4;
    info.notes = "test build";
    return info;
}

}  // namespace

// ---------- 同步下载校验与状态持久化 ----------

void test_download() {
    const auto dest = g_temp / "package.exe";
    const auto config = make_config("state_download.json", Version{1, 0, 0});

    // 大小与哈希都正确 → 写入文件。
    auto fixture = make_fixture(config);
    fixture.fake->response = ok_response("test");
    auto path = fixture.updater.download_now(test_info(), dest);
    CHECK(path.has_value());
    CHECK(read_file(dest) == "test");

    // 大小不符。
    auto size_fixture = make_fixture(config);
    size_fixture.fake->response = ok_response("test!");
    auto size_result = size_fixture.updater.download_now(test_info(), dest);
    CHECK(!size_result.has_value());
    CHECK(size_result.error() == UpdateError::SizeMismatch);

    // 大小相同但内容被篡改。
    auto hash_fixture = make_fixture(config);
    hash_fixture.fake->response = ok_response("tess");
    auto hash_result = hash_fixture.updater.download_now(test_info(), dest);
    CHECK(!hash_result.has_value());
    CHECK(hash_result.error() == UpdateError::HashMismatch);

    // HTTP 状态非 200。
    auto status_fixture = make_fixture(config);
    status_fixture.fake->response = HttpResponse{404, "not found"};
    auto status_result = status_fixture.updater.download_now(test_info(), dest);
    CHECK(!status_result.has_value());
    CHECK(status_result.error() == UpdateError::HttpStatus);
}

void test_state_persistence() {
    const auto path = g_temp / "nested" / "state.json";

    auto missing = load_state(path);
    CHECK(missing.has_value());
    if (missing) {
        CHECK(missing->last_seq == 0u);
        CHECK(missing->last_version.empty());
    }

    auto saved = save_state(path, UpdateState{7, "2.3.4"});
    CHECK(saved.has_value());
    auto loaded = load_state(path);
    CHECK(loaded.has_value());
    if (loaded) {
        CHECK(loaded->last_seq == 7u);
        CHECK(loaded->last_version == "2.3.4");
    }

    // 覆盖写入应原子替换旧内容。
    auto overwritten = save_state(path, UpdateState{8, "2.3.5"});
    CHECK(overwritten.has_value());
    auto loaded_again = load_state(path);
    CHECK(loaded_again && loaded_again->last_seq == 8u && loaded_again->last_version == "2.3.5");
    fs::path temp_path = path;
    temp_path += ".tmp";
    CHECK(!fs::exists(temp_path));

    // 损坏的状态文件应返回错误而不是静默接受。
    std::ofstream(path, std::ios::trunc) << "not json";
    auto corrupted = load_state(path);
    CHECK(!corrupted.has_value());
}

void test_download_size_zero() {
    const auto dest = g_temp / "package_size_zero.bin";
    const auto config = make_config("state_size_zero.json", Version{1, 0, 0});
    auto info = test_info();
    info.size = 0;

    auto fixture = make_fixture(config);
    fixture.fake->response = ok_response("test");
    auto path = fixture.updater.download_now(info, dest);
    CHECK(path.has_value());
    CHECK(read_file(dest) == "test");

    // 大小未知不代表哈希可跳过：内容被篡改仍须拒绝。
    auto tampered = make_fixture(config);
    tampered.fake->response = ok_response("tess");
    auto tampered_result = tampered.updater.download_now(info, dest);
    CHECK(!tampered_result.has_value());
    CHECK(tampered_result.error() == UpdateError::HashMismatch);
}

// ---------- 异步下载：进度、取消、失败与重试 ----------

void test_async_download_progress() {
    const auto config = make_config("state_async_progress.json", Version{1, 0, 0});
    auto client =
        std::make_unique<StreamingHttpClient>(std::vector<std::string>{"te", "s", "t"}, 1);
    StreamingHttpClient* stream_client = client.get();
    Updater updater(config, std::move(client));

    std::mutex events_mutex;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> events;
    std::vector<std::string> order;
    std::promise<void> first_progress;
    auto first = first_progress.get_future();
    DownloadOptions options;
    options.on_progress = [&](std::uint64_t downloaded, std::uint64_t total) {
        std::lock_guard<std::mutex> lock(events_mutex);
        events.emplace_back(downloaded, total);
        order.push_back("progress");
        if (events.size() == 1) {
            first_progress.set_value();
        }
    };
    options.on_complete = [&](const DownloadResult& result) {
        std::lock_guard<std::mutex> lock(events_mutex);
        order.push_back(result ? "complete:ok" : "complete:fail");
    };

    const auto dest = g_temp / "async_progress.bin";
    auto task = updater.download_async(test_info(), dest, std::move(options));

    // 首块进度（2/4）应在流被阻塞期间到达，证明它不是完成时才补发。
    CHECK(first.wait_for(std::chrono::seconds(2)) == std::future_status::ready);
    stream_client->wait_paused();
    CHECK(task.future.wait_for(std::chrono::milliseconds(0)) == std::future_status::timeout);

    stream_client->release();
    auto result = task.wait();
    CHECK(result.has_value());
    CHECK(read_file(dest) == "test");

    std::lock_guard<std::mutex> lock(events_mutex);
    CHECK(events.size() == 3u);
    if (events.size() == 3u) {
        CHECK(events[0] == std::make_pair(std::uint64_t{2}, std::uint64_t{4}));
        CHECK(events[1] == std::make_pair(std::uint64_t{3}, std::uint64_t{4}));
        CHECK(events[2] == std::make_pair(std::uint64_t{4}, std::uint64_t{4}));
    }
    // 完成事件在最后一次进度之后。
    CHECK(order.size() == 4u);
    if (order.size() == 4u) {
        CHECK(order[3] == "complete:ok");
    }
}

void test_async_download_cancel() {
    const auto config = make_config("state_async_cancel.json", Version{1, 0, 0});
    auto client = std::make_unique<StreamingHttpClient>(std::vector<std::string>{"te", "st"}, 1);
    StreamingHttpClient* stream_client = client.get();
    Updater updater(config, std::move(client));

    std::mutex events_mutex;
    int progress_count = 0;
    int complete_count = 0;
    UpdateError complete_error = UpdateError::None;
    DownloadOptions options;
    options.on_progress = [&](std::uint64_t, std::uint64_t) {
        std::lock_guard<std::mutex> lock(events_mutex);
        ++progress_count;
    };
    options.on_complete = [&](const DownloadResult& result) {
        std::lock_guard<std::mutex> lock(events_mutex);
        ++complete_count;
        complete_error = result ? UpdateError::None : result.error();
    };

    const auto dest = g_temp / "async_cancel.bin";
    auto task = updater.download_async(test_info(), dest, std::move(options));
    stream_client->wait_paused();

    task.cancel();
    stream_client->release();
    auto result = task.wait();
    CHECK(!result.has_value());
    CHECK(result.error() == UpdateError::Cancelled);

    std::lock_guard<std::mutex> lock(events_mutex);
    CHECK(progress_count == 1);  // 仅取消前的首块
    CHECK(complete_count == 1);
    CHECK(complete_error == UpdateError::Cancelled);
    CHECK(!fs::exists(dest));
}

void test_async_download_cancel_before_callback() {
    const auto config = make_config("state_async_cancel_early.json", Version{1, 0, 0});
    auto client = std::make_unique<StreamingHttpClient>(std::vector<std::string>{"test"}, 0);
    StreamingHttpClient* stream_client = client.get();
    Updater updater(config, std::move(client));

    std::mutex events_mutex;
    int progress_count = 0;
    DownloadOptions options;
    options.on_progress = [&](std::uint64_t, std::uint64_t) {
        std::lock_guard<std::mutex> lock(events_mutex);
        ++progress_count;
    };

    const auto dest = g_temp / "async_cancel_early.bin";
    auto task = updater.download_async(test_info(), dest, std::move(options));
    stream_client->wait_paused();
    task.cancel();
    stream_client->release();

    auto result = task.wait();
    CHECK(!result.has_value());
    CHECK(result.error() == UpdateError::Cancelled);

    std::lock_guard<std::mutex> lock(events_mutex);
    CHECK(progress_count == 0);  // 取消后不触发任何进度回调
    CHECK(!fs::exists(dest));
}

void test_async_download_no_full_progress_on_failure() {
    const auto config = make_config("state_async_failure.json", Version{1, 0, 0});
    auto client = std::make_unique<StreamingHttpClient>(std::vector<std::string>{"te", "ss"});
    Updater updater(config, std::move(client));

    std::mutex events_mutex;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> events;
    int complete_count = 0;
    UpdateError complete_error = UpdateError::None;
    DownloadOptions options;
    options.on_progress = [&](std::uint64_t downloaded, std::uint64_t total) {
        std::lock_guard<std::mutex> lock(events_mutex);
        events.emplace_back(downloaded, total);
    };
    options.on_complete = [&](const DownloadResult& result) {
        std::lock_guard<std::mutex> lock(events_mutex);
        ++complete_count;
        complete_error = result ? UpdateError::None : result.error();
    };

    const auto dest = g_temp / "async_failure.bin";
    // "tess" 的 SHA-256 与清单中的 "test" 不一致。
    auto result = updater.download_async(test_info(), dest, std::move(options)).wait();
    CHECK(!result.has_value());
    CHECK(result.error() == UpdateError::HashMismatch);

    std::lock_guard<std::mutex> lock(events_mutex);
    CHECK(events.size() == 1u);  // 只有首块 2/4；满 4 的进度被延后并因失败未触发
    if (!events.empty()) {
        CHECK(events.back() == std::make_pair(std::uint64_t{2}, std::uint64_t{4}));
    }
    CHECK(complete_count == 1);
    CHECK(complete_error == UpdateError::HashMismatch);
    CHECK(!fs::exists(dest));
}

void test_async_download_retry() {
    const auto config = make_config("state_async_retry.json", Version{1, 0, 0});
    auto client = std::make_unique<SequenceHttpClient>("test", 1);
    SequenceHttpClient* sequence = client.get();
    Updater updater(config, std::move(client));

    std::mutex events_mutex;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> events;
    int complete_count = 0;
    DownloadOptions options;
    options.max_attempts = 3;
    options.on_progress = [&](std::uint64_t downloaded, std::uint64_t total) {
        std::lock_guard<std::mutex> lock(events_mutex);
        events.emplace_back(downloaded, total);
    };
    options.on_complete = [&](const DownloadResult&) {
        std::lock_guard<std::mutex> lock(events_mutex);
        ++complete_count;
    };

    const auto dest = g_temp / "async_retry.bin";
    auto result = updater.download_async(test_info(), dest, std::move(options)).wait();
    CHECK(result.has_value());
    CHECK(sequence->calls() == 2);
    CHECK(read_file(dest) == "test");

    std::lock_guard<std::mutex> lock(events_mutex);
    CHECK(events.size() == 1u);  // 成功尝试的最终进度
    if (!events.empty()) {
        CHECK(events.back() == std::make_pair(std::uint64_t{4}, std::uint64_t{4}));
    }
    CHECK(complete_count == 1);  // 重试中间失败不触发完成事件
}

void test_async_download_retry_exhausted() {
    const auto config = make_config("state_async_exhausted.json", Version{1, 0, 0});
    auto client = std::make_unique<SequenceHttpClient>("test", 99);
    SequenceHttpClient* sequence = client.get();
    Updater updater(config, std::move(client));

    std::mutex events_mutex;
    int complete_count = 0;
    DownloadOptions options;
    options.max_attempts = 2;
    options.on_complete = [&](const DownloadResult&) {
        std::lock_guard<std::mutex> lock(events_mutex);
        ++complete_count;
    };
    const auto dest = g_temp / "async_exhausted.bin";
    auto result = updater.download_async(test_info(), dest, std::move(options)).wait();
    CHECK(!result.has_value());
    CHECK(result.error() == UpdateError::Network);
    CHECK(sequence->calls() == 2);
    CHECK(!fs::exists(dest));

    std::lock_guard<std::mutex> lock(events_mutex);
    CHECK(complete_count == 1);
}

void test_async_download_size_zero() {
    const auto config = make_config("state_async_size_zero.json", Version{1, 0, 0});
    auto client = std::make_unique<StreamingHttpClient>(std::vector<std::string>{"te", "st"});
    Updater updater(config, std::move(client));

    std::mutex events_mutex;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> events;
    int complete_count = 0;
    UpdateError complete_error = UpdateError::Network;
    DownloadOptions options;
    options.on_progress = [&](std::uint64_t downloaded, std::uint64_t total) {
        std::lock_guard<std::mutex> lock(events_mutex);
        events.emplace_back(downloaded, total);
    };
    options.on_complete = [&](const DownloadResult& result) {
        std::lock_guard<std::mutex> lock(events_mutex);
        ++complete_count;
        complete_error = result ? UpdateError::None : result.error();
    };

    auto info = test_info();
    info.size = 0;
    const auto dest = g_temp / "async_size_zero.bin";
    auto result = updater.download_async(info, dest, std::move(options)).wait();
    CHECK(result.has_value());
    CHECK(read_file(dest) == "test");

    std::lock_guard<std::mutex> lock(events_mutex);
    CHECK(events.size() == 2u);
    for (const auto& event : events) {
        CHECK(event.second == 0u);  // total 未知恒为 0
    }
    if (events.size() == 2u) {
        CHECK(events[0].first == 2u);
        CHECK(events[1].first == 4u);
    }
    CHECK(complete_count == 1);
    CHECK(complete_error == UpdateError::None);
}

}  // namespace updater_test
