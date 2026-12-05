// 窗口状态持久化（WP3）契约测试（clamp 纯函数表驱动与 serialize/parse 已拆至
// window_state_serialize_test.cpp）：
// 1. FakePlatform 矩形回读：装配期 restore 时序（initialize 内即 apply）、
//    退出快照（run 尾）与关窗快照（close_window）写盘、window.state_restored
//    事件形状、内置命令 window.get_state / window.apply_state。
// 2. 损坏容错：version 不符 / 混合条目 / 文件整体非法＝整体回落（一条都不
//    应用）。tmp 文件自建自删，零触碰真实用户目录。
#include <cstddef>
#include <cstdio>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fns/kernel/command.h"
#include "fns/kernel/event.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"
#include "fns/kernel/status.h"
#include "fns/kernel/system.h"
#include "fns/kernel/window.h"
#include "fns/kernel/window_state.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

using fns::kernel::ClampResult;
using fns::kernel::ExecOn;
using fns::kernel::Extent;
using fns::kernel::Platform;
using fns::kernel::PlatformInfo;
using fns::kernel::Result;
using fns::kernel::Runtime;
using fns::kernel::RuntimeConfig;
using fns::kernel::Status;
using fns::kernel::SubscriptionId;
using fns::kernel::WebView;
using fns::kernel::Window;
using fns::kernel::WindowOptions;
using fns::kernel::WindowState;

std::vector<WindowState> g_applied;   // FakeWindow 收到的 raw 应用矩形
std::vector<std::string> g_events;    // window.state_restored payload 账本

bool same_state(const WindowState& a, const WindowState& b) {
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height &&
           a.maximized == b.maximized && a.version == b.version;
}

WindowState make_state(int x, int y, int w, int h, bool maximized = false) {
    WindowState st;
    st.x = x;
    st.y = y;
    st.width = w;
    st.height = h;
    st.maximized = maximized;
    return st;
}

// MSVC C2017 坑：含 \" 的字面量先具名再进 CHECK。serialize/parse 往返在
// window_state_serialize_test.cpp；这里只用 version 不符形态验命令面拒绝。
const char kBadVersion[] =
    R"({"x":1,"y":2,"width":3,"height":4,"maximized":false,"version":99})";

// ------------------------------------------------------------------ Fake 后端

class FakeWindow final : public Window {
   public:
    explicit FakeWindow(const WindowOptions& options) {
        state_.width = options.width;
        state_.height = options.height;
    }
    void show() override { open_ = true; }
    void hide() override { open_ = false; }
    void close() override { open_ = false; }
    bool is_open() const override { return open_; }
    void set_title(std::string_view) override {}
    Extent client_size() const override { return Extent{state_.width, state_.height}; }
    WindowState get_state() const override { return state_; }
    void set_state(const WindowState& st) { state_ = st; }

   protected:
    bool apply_state_raw(const WindowState& st) override {
        g_applied.push_back(st);
        state_ = st;
        return true;
    }

   private:
    WindowState state_;
    bool open_ = false;
};

class FakePlatform final : public Platform {
   public:
    PlatformInfo info() const override { return {"fake", "none", true}; }
    Result<std::unique_ptr<Window>> create_window(const WindowOptions& options) override {
        last = new FakeWindow(options);
        return std::unique_ptr<Window>(last);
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
    static FakeWindow* last;
};

FakeWindow* FakePlatform::last = nullptr;

// 与产品代码同一口径的期望值（真实 list_monitors 参与 clamp；无枚举环境
// 退化为透传，断言同样成立）。
ClampResult expected_clamp(const WindowState& st) {
    return fns::kernel::clamp_window_state(st, fns::kernel::list_monitors());
}

std::filesystem::path temp_state_file(const char* tag) {
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    return std::filesystem::temp_directory_path() /
           ("fns_window_state_test_" + std::string(tag) + "_" + std::to_string(now) + ".json");
}

std::string read_file(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void write_file(const std::filesystem::path& p, std::string_view content) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out << content;
}

std::string json_escape(std::string_view text) {
    std::string out;
    for (const char c : text) {
        if (c == '"') {
            out += "\\\"";
        } else if (c == '\\') {
            out += "\\\\";
        } else {
            out.push_back(c);
        }
    }
    return out;
}

// 手工拼框架私有文件形状（StateStore 只存字符串值）。
std::string state_file(std::string_view key, std::string_view entry_json) {
    return "{\"" + std::string(key) + "\":\"" + json_escape(entry_json) + "\"}";
}

std::string state_file_two(std::string_view key0, std::string_view json0, std::string_view key1,
                           std::string_view json1) {
    const std::string first = state_file(key0, json0);
    return first.substr(0, first.size() - 1) + ",\"" + std::string(key1) + "\":\"" +
           json_escape(json1) + "\"}";
}

RuntimeConfig make_config(const std::filesystem::path& file) {
    RuntimeConfig config;
    config.window.title = "window_state_test";
    config.window.width = 900;
    config.window.height = 600;
    config.start_url = "about:blank";
    config.window_state_file = file;
    return config;
}

SubscriptionId watch_restored(Runtime& app) {
    return app.events().subscribe(
        "window.state_restored",
        [](std::string_view payload) { g_events.emplace_back(payload); });
}

// ----------------------------------------------- 快照写盘与装配期恢复时序

void test_exit_snapshot_and_restore() {
    const std::filesystem::path file = temp_state_file("exit");
    std::filesystem::remove(file);
    {
        g_applied.clear();
        g_events.clear();
        Runtime app(make_config(file), std::make_unique<FakePlatform>());
        CHECK(app.initialize());
        // restore 时序锚：无持久文件 → initialize 内不得有 apply。
        CHECK(g_applied.empty());
        FakePlatform::last->set_state(make_state(500, 400, 900, 600));
        CHECK(app.run() == 0);  // 退出快照（run 尾写盘）
    }
    const std::string content = read_file(file);
    CHECK(content.find("window.0") != std::string::npos);
    CHECK(content.find("\\\"x\\\":500") != std::string::npos);

    {
        g_applied.clear();
        g_events.clear();
        Runtime app(make_config(file), std::make_unique<FakePlatform>());
        const SubscriptionId sub = watch_restored(app);
        CHECK(app.initialize());
        // 装配期恢复：initialize 返回前已 apply（restore 早于前端就绪＝如实）。
        CHECK(g_applied.size() == 1);
        const ClampResult expected = expected_clamp(make_state(500, 400, 900, 600));
        if (!g_applied.empty()) {
            CHECK(same_state(g_applied[0], expected.state));
        }
        const std::string expected_event = std::string("{\"index\":0,\"clamped\":") +
                                           (expected.clamped ? "true" : "false") + "}";
        CHECK(g_events.size() == 1 && g_events[0] == expected_event);
        app.events().unsubscribe(sub);
        // 第 2 窗（create_window）无持久记录 → 不重复 apply。
        g_applied.clear();
        CHECK(app.create_window(WindowOptions{}) != nullptr);
        CHECK(g_applied.empty());
    }
    std::filesystem::remove(file);
}

void test_close_window_snapshot() {
    const std::filesystem::path file = temp_state_file("close");
    std::filesystem::remove(file);
    const WindowState stored = make_state(321, 123, 1000, 700, true);
    {
        g_applied.clear();
        Runtime app(make_config(file), std::make_unique<FakePlatform>());
        CHECK(app.initialize());
        FakePlatform::last->set_state(stored);
        // 关窗快照：close_window 先记录几何再销毁原生窗。
        CHECK(app.close_window(0));
    }
    CHECK(read_file(file).find("window.0") != std::string::npos);
    {
        g_applied.clear();
        Runtime app(make_config(file), std::make_unique<FakePlatform>());
        CHECK(app.initialize());
        CHECK(g_applied.size() == 1);
        if (!g_applied.empty()) {
            CHECK(same_state(g_applied[0], expected_clamp(stored).state));
        }
    }
    std::filesystem::remove(file);
}

// -------------------------------------------------- 损坏容错（整体回落锚点）

void test_corrupted_falls_back_wholly() {
    // version 不符：一条都不应用、不发事件（变异锚：回落改半应用在此翻红）。
    {
        const std::filesystem::path file = temp_state_file("ver");
        write_file(file, state_file("window.0",
                                    "{\"x\":99999,\"y\":50,\"width\":800,\"height\":600,"
                                    "\"maximized\":false,\"version\":99}"));
        g_applied.clear();
        g_events.clear();
        Runtime app(make_config(file), std::make_unique<FakePlatform>());
        const SubscriptionId sub = watch_restored(app);
        CHECK(app.initialize());
        CHECK(g_applied.empty());
        CHECK(g_events.empty());
        app.events().unsubscribe(sub);
        std::filesystem::remove(file);
    }
    // 有效 window.0 + 损坏 window.1＝整体回落（把 clear 改 continue 的变异在
    // 此翻红）；连第 2 窗也不得半应用。
    {
        const std::filesystem::path file = temp_state_file("mix");
        const std::string good =
            fns::kernel::serialize_window_state(make_state(50, 50, 800, 600));
        write_file(file, state_file_two("window.0", good, "window.1", "not-json"));
        g_applied.clear();
        Runtime app(make_config(file), std::make_unique<FakePlatform>());
        CHECK(app.initialize());
        CHECK(g_applied.empty());
        CHECK(app.create_window(WindowOptions{}) != nullptr);
        CHECK(g_applied.empty());
        std::filesystem::remove(file);
    }
    // 文件整体非法（非 JSON）：同样整体回落。
    {
        const std::filesystem::path file = temp_state_file("garbage");
        write_file(file, "this is not json at all {{{");
        g_applied.clear();
        Runtime app(make_config(file), std::make_unique<FakePlatform>());
        CHECK(app.initialize());
        CHECK(g_applied.empty());
        std::filesystem::remove(file);
    }
}

// ------------------------------------------------- 配置开关、命令面与零破坏

void test_switches_and_commands() {
    // restore_on_start=false：不恢复（快照侧仍由 window_state_file 控制）。
    {
        const std::filesystem::path file = temp_state_file("norestore");
        write_file(file,
                   state_file("window.0",
                              fns::kernel::serialize_window_state(make_state(50, 60, 700, 500))));
        g_applied.clear();
        RuntimeConfig config = make_config(file);
        config.restore_on_start = false;
        Runtime app(config, std::make_unique<FakePlatform>());
        CHECK(app.initialize());
        CHECK(g_applied.empty());
        std::filesystem::remove(file);
    }
    // window_state_file 空＝关闭特性：不读不写，原文件分毫不动。
    {
        const std::filesystem::path file = temp_state_file("off");
        const std::string original =
            state_file("window.0",
                       fns::kernel::serialize_window_state(make_state(50, 60, 700, 500)));
        write_file(file, original);
        g_applied.clear();
        Runtime app(make_config(std::filesystem::path{}), std::make_unique<FakePlatform>());
        CHECK(app.initialize());
        CHECK(app.run() == 0);
        CHECK(g_applied.empty());
        CHECK(read_file(file) == original);
        std::filesystem::remove(file);
    }
    // 内置命令面：descriptor 形状＋get/apply 回读＋离屏 clamp＋非法 payload。
    {
        const std::filesystem::path file = temp_state_file("cmds");
        std::filesystem::remove(file);
        g_applied.clear();
        Runtime app(make_config(file), std::make_unique<FakePlatform>());
        CHECK(app.initialize());

        const auto* get_descriptor = app.commands().find("window.get_state");
        CHECK(get_descriptor != nullptr);
        if (get_descriptor != nullptr) {
            CHECK(get_descriptor->exec_on == ExecOn::Main);
            CHECK(get_descriptor->capability == "window.get_state");
        }
        const auto* apply_descriptor = app.commands().find("window.apply_state");
        CHECK(apply_descriptor != nullptr);
        if (apply_descriptor != nullptr) {
            CHECK(apply_descriptor->exec_on == ExecOn::Main);
            CHECK(apply_descriptor->capability == "window.apply_state");
        }

        const auto got = app.commands().invoke("window.get_state", "{}");
        CHECK(got.has_value());
        if (got.has_value()) {
            WindowState st;
            CHECK(fns::kernel::parse_window_state(*got, st));
            CHECK(st.width == 900 && st.height == 600);
        }

        // 离屏矩形：命令入口必须先 clamp（摘掉 clamp 的变异在本断言翻红——
        // 有显示器枚举的机器上 applied != 原矩形且 clamped=true）。
        const WindowState offscreen = make_state(99999, 50, 800, 600);
        g_applied.clear();
        const auto applied =
            app.commands().invoke("window.apply_state", fns::kernel::serialize_window_state(
                                                            offscreen));
        CHECK(applied.has_value());
        CHECK(g_applied.size() == 1);
        const ClampResult expected = expected_clamp(offscreen);
        if (!g_applied.empty()) {
            CHECK(same_state(g_applied[0], expected.state));
        }
        if (!fns::kernel::list_monitors().empty()) {
            CHECK(expected.clamped);
            CHECK(applied.has_value() &&
                  applied->find("\"clamped\":true") != std::string::npos);
        }

        const auto bad_version = app.commands().invoke("window.apply_state", kBadVersion);
        CHECK(!bad_version.has_value());
        if (!bad_version.has_value()) {
            CHECK(bad_version.error().code == Status::InvalidArgument);
        }
        const auto out_of_range = app.commands().invoke("window.get_state", "{\"index\":7}");
        CHECK(!out_of_range.has_value());
        if (!out_of_range.has_value()) {
            CHECK(out_of_range.error().code == Status::NotFound);
        }
        CHECK(app.run() == 0);  // 命令改动随退出快照入盘
        CHECK(read_file(file).find("window.0") != std::string::npos);
        std::filesystem::remove(file);
    }
    // null 后端零破坏：get_state 默认口径、apply 不支持、无恢复事件。
    {
        const std::filesystem::path file = temp_state_file("null");
        write_file(file,
                   state_file("window.0",
                              fns::kernel::serialize_window_state(make_state(50, 60, 700, 500))));
        g_events.clear();
        Runtime app(make_config(file), fns::kernel::make_null_platform());
        const SubscriptionId sub = watch_restored(app);
        CHECK(app.initialize());
        CHECK(g_events.empty());  // 无头后端 raw apply 不生效 → 不发恢复事件
        const auto got = app.commands().invoke("window.get_state", "{}");
        CHECK(got.has_value());
        if (got.has_value()) {
            WindowState st;
            CHECK(fns::kernel::parse_window_state(*got, st));
            CHECK(st.width == 900 && st.height == 600);  // client_size 默认派生
        }
        const auto applied = app.commands().invoke(
            "window.apply_state", "{\"x\":10,\"y\":10,\"width\":100,\"height\":100,"
                                  "\"maximized\":false,\"version\":1}");
        CHECK(applied.has_value() &&
              applied->find("\"applied\":false") != std::string::npos);
        app.events().unsubscribe(sub);
        std::filesystem::remove(file);
    }
}

}  // namespace

int main() {
    test_exit_snapshot_and_restore();
    test_close_window_snapshot();
    test_corrupted_falls_back_wholly();
    test_switches_and_commands();

    std::printf("window_state_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
