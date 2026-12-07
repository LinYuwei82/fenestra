#include <cstdio>
#include <system_error>

#include "updater_test_support.h"

int main() {
    using namespace updater_test;

    g_temp = fs::temp_directory_path() / "fns_updater_back_test";
    std::error_code ec;
    fs::remove_all(g_temp, ec);
    fs::create_directories(g_temp, ec);

    test_version();
    test_sha256();
    test_base64();
    test_manifest_parse();
    test_check_success();
    test_downgrade_rejected();
    test_replay_rejected();
    test_signature_invalid();
    test_download();
    test_state_persistence();
    test_download_size_zero();
    test_async_download_progress();
    test_async_download_cancel();
    test_async_download_cancel_before_callback();
    test_async_download_no_full_progress_on_failure();
    test_async_download_retry();
    test_async_download_retry_exhausted();
    test_async_download_size_zero();
    test_check_keyring();
    test_schema_v1_profile();
    test_custom_profile_injection();
    test_state_store_equivalence();
    test_state_store_orchestration_boundaries();

    fs::remove_all(g_temp, ec);

    if (g_failures == 0) {
        std::printf("updater_test: ALL PASS\n");
        return 0;
    }
    std::fprintf(stderr, "updater_test: %d failure(s)\n", g_failures);
    return 1;
}
