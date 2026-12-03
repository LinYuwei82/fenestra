// 文件对话框：选项校验矩阵、Runtime 转发与 null 平台的"不支持"回退。
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "fns/kernel/dialog.h"
#include "fns/kernel/fs_commands.h"
#include "fns/kernel/log.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

using fns::kernel::FileDialogCallback;
using fns::kernel::FileDialogFilter;
using fns::kernel::FileDialogOptions;
using fns::kernel::FileDialogResult;
using fns::kernel::Platform;
using fns::kernel::PlatformInfo;
using fns::kernel::Result;
using fns::kernel::Status;
using fns::kernel::WebView;
using fns::kernel::Window;
using fns::kernel::WindowOptions;

void check_validation() {
    FileDialogOptions options;
    CHECK(fns::kernel::valid_file_dialog_options(options));

    options.title = "Open File";
    options.default_path = std::filesystem::path("/tmp/demo.png");
    options.filters.push_back({"Images", {"*.png", "*.jpg"}});
    CHECK(fns::kernel::valid_file_dialog_options(options));

    // 保存与选择目录互斥；仅保存（带过滤器）合法。
    options.save = true;
    CHECK(fns::kernel::valid_file_dialog_options(options));
    options.directory = true;
    CHECK(!fns::kernel::valid_file_dialog_options(options));
    options.save = false;
    options.filters.clear();
    CHECK(fns::kernel::valid_file_dialog_options(options));
    options.filters.push_back({"Images", {"*.png", "*.jpg"}});
    CHECK(!fns::kernel::valid_file_dialog_options(options));
    options.directory = false;
    CHECK(fns::kernel::valid_file_dialog_options(options));

    // 多选仅对打开文件有意义。
    options.multi_select = true;
    CHECK(fns::kernel::valid_file_dialog_options(options));
    options.save = true;
    CHECK(!fns::kernel::valid_file_dialog_options(options));
    options.save = false;
    options.multi_select = false;

    // 过滤器条目必须名与模式俱全。
    options.filters.push_back({"", {"*.png"}});
    CHECK(!fns::kernel::valid_file_dialog_options(options));
    options.filters.back() = {"Images", {}};
    CHECK(!fns::kernel::valid_file_dialog_options(options));
    options.filters.back() = {"Images", {"*.png"}};

    // 控制字符一律拒绝；title 允许为空。
    CHECK(fns::kernel::valid_file_dialog_options(FileDialogOptions{}));
    FileDialogOptions bad_title;
    bad_title.title = "Op\ren";
    CHECK(!fns::kernel::valid_file_dialog_options(bad_title));

    // 非 ASCII 文本（UTF-8 多字节）不得被当成控制字符。
    FileDialogOptions unicode_title;
    unicode_title.title = "保存文件";
    CHECK(fns::kernel::valid_file_dialog_options(unicode_title));

    // 默认扩展名不含点；带点或含控制字符一律拒绝。
    FileDialogOptions extension;
    extension.save = true;
    extension.default_extension = "png";
    CHECK(fns::kernel::valid_file_dialog_options(extension));
    extension.default_extension = ".png";
    CHECK(!fns::kernel::valid_file_dialog_options(extension));
    extension.default_extension = "p\ng";
    CHECK(!fns::kernel::valid_file_dialog_options(extension));
}

// 记录调用的假平台：验证 Runtime → 平台的转发与回调触发。
class FakePlatform final : public Platform {
   public:
    PlatformInfo info() const override { return {"fake", "none", true}; }

    class FakeWindow final : public Window {
       public:
        void show() override { open_ = true; }
        void hide() override { open_ = false; }
        void close() override { open_ = false; }
        bool is_open() const override { return open_; }
        void set_title(std::string_view) override {}

       private:
        bool open_ = false;
    };

    Result<std::unique_ptr<Window>> create_window(const WindowOptions&) override {
        if (!windows) {
            return std::unexpected(Status::NotSupported);
        }
        return std::make_unique<FakeWindow>();
    }
    Result<std::unique_ptr<WebView>> create_webview(Window&) override {
        return std::unexpected(Status::NotSupported);
    }
    int run() override { return 0; }
    void quit() override {}
    void post(std::function<void()> task) override {
        if (task) {
            task();
        }
    }

    bool dialog_supported() const override { return true; }
    bool show_file_dialog(Window&, const FileDialogOptions& value,
                          FileDialogCallback callback) override {
        last_options = value;
        ++accepted;
        if (simulate_result) {
            callback(*simulate_result);
        }
        return true;
    }

    int accepted = 0;
    // 置为 false 时不创建窗口，模拟无窗口拒绝路径。
    bool windows = true;
    FileDialogOptions last_options;
    // 置空时不触发回调，模拟"平台受理但结果尚未到达"。
    std::unique_ptr<FileDialogResult> simulate_result;
};

void check_null_platform() {
    const auto null_platform = fns::kernel::make_null_platform();
    CHECK(!null_platform->dialog_supported());
    FileDialogOptions options;
    options.filters.push_back({"All", {"*"}});
    FakePlatform::FakeWindow window;
    bool called = false;
    CHECK(!null_platform->show_file_dialog(window, options,
                                           [&called](const FileDialogResult&) {
                                               called = true;
                                           }));
    CHECK(!called);
}

void check_runtime_forwarding() {
    FileDialogOptions valid;
    valid.filters.push_back({"Images", {"*.png"}});

    // 无窗口 / 非法选项时拒绝且不转发、不回调。
    {
        auto platform = std::make_unique<FakePlatform>();
        platform->windows = false;
        fns::kernel::RuntimeConfig config;
        config.start_url = "about:blank";
        fns::kernel::Runtime runtime(std::move(config), std::move(platform));
        (void)runtime.initialize();
        CHECK(runtime.dialog_supported());

        bool called = false;
        CHECK(!runtime.show_file_dialog(valid, [&called](const FileDialogResult&) {
            called = true;
        }));
        CHECK(!called);
        // 无窗口：NotFound + 指明 index 的 detail。
        const auto no_window = runtime.request_file_dialog(valid, [](const FileDialogResult&) {});
        CHECK(!no_window && no_window.error().code == Status::NotFound &&
              no_window.error().detail.find("index 0") != std::string::npos);
    }

    // 有窗口时转发到平台；index 越界拒绝；非法选项拒绝。
    {
        auto platform = std::make_unique<FakePlatform>();
        FakePlatform* raw = platform.get();
        fns::kernel::RuntimeConfig config;
        config.start_url = "about:blank";
        fns::kernel::Runtime runtime(std::move(config), std::move(platform));
        CHECK(runtime.initialize());

        FileDialogOptions invalid;
        invalid.save = true;
        invalid.directory = true;
        bool called = false;
        CHECK(!runtime.show_file_dialog(invalid, [&called](const FileDialogResult&) {
            called = true;
        }));
        CHECK(raw->accepted == 0);
        const auto invalid_checked = runtime.request_file_dialog(invalid, [](const FileDialogResult&) {});
        CHECK(!invalid_checked && invalid_checked.error().code == Status::InvalidArgument);
        const auto no_callback = runtime.request_file_dialog(valid, FileDialogCallback{});
        CHECK(!no_callback && no_callback.error().code == Status::InvalidArgument);

        // 平台受理后立即回传"确认并选中路径"。
        raw->simulate_result = std::make_unique<FileDialogResult>();
        raw->simulate_result->confirmed = true;
        raw->simulate_result->paths.emplace_back("/tmp/selected.png");
        const bool accepted =
            runtime.show_file_dialog(valid, [&called](const FileDialogResult& result) {
                called = result.confirmed;
            }, 0);
        CHECK(accepted && raw->accepted == 1);
        CHECK(called);
        CHECK(raw->last_options.filters.size() == 1 &&
              raw->last_options.filters[0].patterns[0] == "*.png");

        CHECK(!runtime.show_file_dialog(valid, [](const FileDialogResult&) {}, 9));
        CHECK(raw->accepted == 1);
        const auto bad_index = runtime.request_file_dialog(valid, [](const FileDialogResult&) {}, 9);
        CHECK(!bad_index && bad_index.error().code == Status::NotFound &&
              bad_index.error().detail.find("index 9") != std::string::npos);
    }
}

// Worker 线程调用必须显式拒绝并记录原因，而不是让平台后端静默返回 false。
void check_worker_thread_rejected() {
    auto platform = std::make_unique<FakePlatform>();
    FakePlatform* raw = platform.get();
    fns::kernel::RuntimeConfig config;
    config.start_url = "about:blank";
    fns::kernel::Runtime runtime(std::move(config), std::move(platform));
    CHECK(runtime.initialize());

    std::mutex mutex;
    std::vector<std::string> messages;
    fns::kernel::set_log_sink([&](const fns::kernel::LogRecord& record) {
        std::lock_guard<std::mutex> lock(mutex);
        messages.push_back(record.message);
    });

    bool called = false;
    bool accepted = true;
    bool checked_wrong_thread = false;
    std::string checked_detail;
    std::thread worker([&] {
        accepted = runtime.show_file_dialog(FileDialogOptions{}, [&called](const FileDialogResult&) {
            called = true;
        });
        // checked 版给出独立错误码与三要素 detail，不再只靠日志反查。
        const auto checked =
            runtime.request_file_dialog(FileDialogOptions{}, [](const FileDialogResult&) {});
        checked_wrong_thread = !checked && checked.error().code == fns::kernel::Status::WrongThread;
        if (!checked) {
            checked_detail = checked.error().detail;
        }
    });
    worker.join();
    fns::kernel::set_log_sink({});

    CHECK(!accepted);
    CHECK(!called);
    CHECK(raw->accepted == 0);
    CHECK(checked_wrong_thread);
    CHECK(checked_detail.find("UI thread") != std::string::npos &&
          checked_detail.find("thread = \"main\"") != std::string::npos);

    bool logged = false;
    {
        std::lock_guard<std::mutex> lock(mutex);
        for (const std::string& message : messages) {
            if (message == "dialog.wrong_thread") {
                logged = true;
                break;
            }
        }
    }
    CHECK(logged);
}

// 对话框确认后逐文件登记临时放行表（WP5 / #17）：确认登记、取消不登记，
// 且登记的进程级表接入同一 runtime 注册的 fs 命令集。
void check_dialog_scope_registration() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "fns_dialog_scope_test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    {
        std::ofstream out(dir / "chosen.txt", std::ios::binary);
        out << "picked";
    }

    auto platform = std::make_unique<FakePlatform>();
    FakePlatform* raw = platform.get();
    fns::kernel::RuntimeConfig config;
    config.start_url = "about:blank";
    fns::kernel::Runtime runtime(std::move(config), std::move(platform));
    CHECK(runtime.initialize());

    fns::kernel::FsOptions fs_options;
    fs_options.roots = {dir / "inside"};  // 选中文件在 roots 外
    fs_options.temporary_scope = runtime.fs_temporary_scope();
    (void)fns::kernel::register_fs_commands(runtime.commands(), fs_options);

    // Windows 临时路径含反斜杠，payload JSON 必须转义。
    std::string target;
    for (const char c : (dir / "chosen.txt").string()) {
        if (c == '\\') {
            target += "\\\\";
        } else {
            target.push_back(c);
        }
    }
    auto read_payload = [&target]() {
        return "{\"path\":\"" + target + "\"}";
    };
    CHECK(!runtime.commands().invoke("fs.read", read_payload()).has_value());  // 选中前拒绝

    // 取消：不登记。
    raw->simulate_result = std::make_unique<FileDialogResult>();
    raw->simulate_result->confirmed = false;
    FileDialogOptions valid;
    CHECK(runtime.show_file_dialog(valid, [](const FileDialogResult&) {}, 0));
    CHECK(runtime.fs_temporary_scope()->size() == 0);
    CHECK(!runtime.commands().invoke("fs.read", read_payload()).has_value());

    // 确认：登记后同一路径立即可读。
    raw->simulate_result = std::make_unique<FileDialogResult>();
    raw->simulate_result->confirmed = true;
    raw->simulate_result->paths = {dir / "chosen.txt"};
    bool callback_saw_confirmed = false;
    CHECK(runtime.show_file_dialog(valid, [&callback_saw_confirmed](const FileDialogResult& r) {
        callback_saw_confirmed = r.confirmed;
    }, 0));
    CHECK(callback_saw_confirmed);
    CHECK(runtime.fs_temporary_scope()->size() == 1);
    const auto read = runtime.commands().invoke("fs.read", read_payload());
    CHECK(read.has_value());
    if (read) {
        CHECK(read->find("\"content\":\"picked\"") != std::string::npos);
    }

    fs::remove_all(dir, ec);
}

}  // namespace

int main() {
    check_validation();
    check_null_platform();
    check_runtime_forwarding();
    check_worker_thread_rejected();
    check_dialog_scope_registration();

    if (g_failures != 0) {
        std::fprintf(stderr, "dialog_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("dialog_test: ALL PASS\n");
    return 0;
}
