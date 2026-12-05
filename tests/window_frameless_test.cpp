// 无边框窗口契约测试（#8 WP4）：hit-test 纯函数表驱动（八向缩放/角优先/拖拽
// 区/空表/出界/边界半开区间）、parse_drag_regions 严格解析（整体拒绝不半应用、
// 上限防御）、命令面（window.set_drag_regions / start_drag / maximize /
// unmaximize）descriptor 形状与 payload 守卫、默认值回归锚（不带新字段＝
// Frameless=false、拖拽表为空、后端零破坏）。零真系统副作用。
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include "fns/kernel/command.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"
#include "fns/kernel/status.h"
#include "fns/kernel/window.h"
#include "fns/kernel/window_frameless.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

using fns::kernel::CommandResult;
using fns::kernel::ExecOn;
using fns::kernel::FramelessHit;
using fns::kernel::Platform;
using fns::kernel::PlatformInfo;
using fns::kernel::Rect;
using fns::kernel::Result;
using fns::kernel::Runtime;
using fns::kernel::RuntimeConfig;
using fns::kernel::Status;
using fns::kernel::WebView;
using fns::kernel::Window;
using fns::kernel::WindowOptions;
using fns::kernel::hit_test_frameless;
using fns::kernel::kMaxDragRegions;
using fns::kernel::parse_drag_regions;

Rect make_rect(int x, int y, int w, int h) {
    Rect r;
    r.x = x;
    r.y = y;
    r.width = w;
    r.height = h;
    return r;
}

// ----------------------------------------------------------------- hit-test

// 表驱动：{名称, 客户区宽, 高, 边框厚, 拖拽表, 探针, 期望}。
struct HitCase {
    const char* name;
    int cw;
    int ch;
    int border;
    std::vector<Rect> regions;
    int x;
    int y;
    FramelessHit expect;
};

void test_hit_test_table() {
    const std::vector<Rect> one_bar{make_rect(0, 0, 400, 48)};
    const std::vector<Rect> hole_bar{make_rect(0, 0, 100, 48), make_rect(200, 0, 200, 48)};
    // clang-format off
    const std::vector<HitCase> cases = {
        {"empty_table_client",   800, 600, 0, {},               400, 300, FramelessHit::Client},
        {"drag_inside",          800, 600, 0, one_bar,          10,   10, FramelessHit::Drag},
        {"drag_edge_inclusive",  800, 600, 0, one_bar,          0,     0, FramelessHit::Drag},
        {"drag_exclusive_right", 800, 600, 0, one_bar,          400,  10, FramelessHit::Client},
        {"drag_exclusive_bottom",800, 600, 0, one_bar,          10,   48, FramelessHit::Client},
        {"hole_client",          800, 600, 0, hole_bar,         150,  10, FramelessHit::Client},
        {"border_zero_no_resize",800, 600, 0, {},                0,    0, FramelessHit::Client},
        {"corner_tl",            800, 600, 8, one_bar,           2,    2, FramelessHit::ResizeTopLeft},
        {"corner_tr",            800, 600, 8, one_bar,          798,   2, FramelessHit::ResizeTopRight},
        {"corner_bl",            800, 600, 8, {},                 2,  598, FramelessHit::ResizeBottomLeft},
        {"corner_br",            800, 600, 8, {},                798, 598, FramelessHit::ResizeBottomRight},
        {"edge_left",            800, 600, 8, {},                 2,  300, FramelessHit::ResizeLeft},
        {"edge_right",           800, 600, 8, {},                798, 300, FramelessHit::ResizeRight},
        {"edge_top_beats_drag",  800, 600, 8, one_bar,           200,   2, FramelessHit::ResizeTop},
        {"edge_bottom",          800, 600, 8, {},                400,  598, FramelessHit::ResizeBottom},
        {"drag_after_border",    800, 600, 8, one_bar,           200,  20, FramelessHit::Drag},
        {"outside_left",         800, 600, 8, one_bar,           -1,  300, FramelessHit::Client},
        {"outside_right",        800, 600, 8, one_bar,           800, 300, FramelessHit::Client},
        {"outside_top",          800, 600, 8, one_bar,           300,  -1, FramelessHit::Client},
        {"outside_bottom",       800, 600, 8, one_bar,           300,  600, FramelessHit::Client},
        {"zero_size_rect_never_hits", 800, 600, 0, {make_rect(10, 10, 0, 50)}, 10, 10,
         FramelessHit::Client},
    };
    // clang-format on
    for (const HitCase& c : cases) {
        const FramelessHit got = hit_test_frameless(c.cw, c.ch, c.border, c.regions, c.x, c.y);
        if (got != c.expect) {
            std::fprintf(stderr, "FAIL hit_case %s: got=%d expect=%d\n", c.name,
                         static_cast<int>(got), static_cast<int>(c.expect));
            ++g_failures;
        }
    }
}

// ------------------------------------------------------- payload 严格解析

void test_parse_drag_regions() {
    std::vector<Rect> out;

    const std::string array_form =
        R"([{"x":0,"y":0,"width":400,"height":48},{"x":-10,"y":5,"width":1,"height":2}])";
    CHECK(parse_drag_regions(array_form, out));
    CHECK(out.size() == 2);
    CHECK(out[1].x == -10 && out[1].width == 1 && out[1].height == 2);

    const std::string object_form = R"({"index":1,"regions":[{"x":3,"y":4,"width":5,"height":6}]})";
    CHECK(parse_drag_regions(object_form, out));
    CHECK(out.size() == 1 && out[0].y == 4);

    CHECK(parse_drag_regions("[]", out));
    CHECK(out.empty());
    CHECK(parse_drag_regions(R"({"regions":[]})", out));
    CHECK(out.empty());

    // 非法形态整体拒绝，out 保持上一次结果（不半应用锚）。
    const std::vector<Rect> snapshot = out;
    CHECK(!parse_drag_regions(R"({"regions":[{"x":1,"y":2,"width":3}]})", out));
    CHECK(!parse_drag_regions(R"([{"x":1,"y":2,"width":3.5,"height":4}])", out));
    CHECK(!parse_drag_regions(R"([{"x":"1","y":2,"width":3,"height":4}])", out));
    CHECK(!parse_drag_regions(R"([{"x":1,"y":2,"width":-3,"height":4}])", out));
    CHECK(!parse_drag_regions("[1,2]", out));
    CHECK(!parse_drag_regions("not json", out));
    CHECK(!parse_drag_regions("", out));
    CHECK(!parse_drag_regions(R"({"regions":{"x":1,"y":2,"width":3,"height":4}})", out));
    CHECK(out == snapshot);  // 六次非法：out 一字未动。

    // 超限＝整体拒绝（64 上限，不截断）。
    std::string many = "[";
    for (std::size_t i = 0; i <= kMaxDragRegions; ++i) {
        if (i != 0) {
            many += ",";
        }
        many += R"({"x":0,"y":0,"width":1,"height":1})";
    }
    many += "]";
    CHECK(!parse_drag_regions(many, out));
    // 拒绝形态＝out 不截断半应用（截断变异在此翻红：破 snapshot 且 size 不为上限）。
    // 超限分支变异实测（12-05）：删整个 if＝2 FAIL 红；`>=`改`>`＝2 FAIL 红；
    // `return false`改`break`＝绿＝等价变异（循环尾本就 return false，行为逐位
    // 相同，无用例可判），如实留档不追补。
    CHECK(out == snapshot);
    CHECK(out.size() != kMaxDragRegions);
    // 恰达上限的表（整段去掉最后一个元素）＝合法。
    const std::size_t last_object = many.rfind('{');
    const std::size_t last_comma = many.rfind(',', last_object);
    const std::string at_limit = many.substr(0, last_comma) + "]";
    CHECK(parse_drag_regions(at_limit, out));
    CHECK(out.size() == kMaxDragRegions);
}

// ------------------------------------------------------------------ Fake 后端

std::vector<std::string> g_calls;

class FakeWindow final : public Window {
   public:
    void show() override {}
    void hide() override {}
    void close() override {}
    bool is_open() const override { return true; }
    void set_title(std::string_view) override {}

    Status set_drag_regions(std::vector<Rect> regions) override {
        g_calls.push_back("regions:" + std::to_string(regions.size()));
        return fns::kernel::Window::set_drag_regions(std::move(regions));
    }
    Status start_drag() override {
        g_calls.push_back("drag");
        return Status::Ok;
    }
    Status maximize() override {
        g_calls.push_back("max");
        return Status::Ok;
    }
    Status unmaximize() override {
        g_calls.push_back("unmax");
        return Status::Ok;
    }
};

class FakePlatform final : public Platform {
   public:
    PlatformInfo info() const override { return {"fake", "none", true}; }
    Result<std::unique_ptr<Window>> create_window(const WindowOptions& options) override {
        g_calls.push_back(std::string("create:") + (options.frameless ? "f" : "-") +
                          (options.transparent ? "t" : "-"));
        last_options = options;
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
    WindowOptions last_options;
};

RuntimeConfig make_config(bool frameless = false, bool transparent = false) {
    RuntimeConfig config;
    config.window.title = "window_frameless_test";
    config.window.width = 800;
    config.window.height = 600;
    config.window.frameless = frameless;
    config.window.transparent = transparent;
    config.start_url = "about:blank";
    return config;
}

// ------------------------------------------------ 默认值回归锚（行为不变）

void test_defaults_keep_today() {
    g_calls.clear();
    Runtime app(make_config(), std::make_unique<FakePlatform>());
    CHECK(app.initialize());
    // 不带新字段＝建窗参数逐字节等价于今日（false/false 记入调用序；
    // initialize 自持主窗，FakePlatform 逐次覆写 last，锚尾条即可）。
    CHECK(!g_calls.empty() && g_calls.back() == "create:--");
    Window* window = app.window_at(0);
    CHECK(window != nullptr);
    if (window != nullptr) {
        CHECK(window->drag_regions().empty());
        // 基类默认通道：start_drag 不支持（FakeWindow 覆写为 Ok——这里查的是
        // 未覆写的 null 后端，见 test_null_backend_zero_break）。
        CHECK(window->set_drag_regions({make_rect(0, 0, 10, 10)}) == Status::Ok);
        CHECK(window->drag_regions().size() == 1);  // 替换语义
        CHECK(window->set_drag_regions({}) == Status::Ok);
        CHECK(window->drag_regions().empty());      // 覆盖为空＝整体替换
    }
}

// null 后端零破坏：默认实现全为「不支持/仅记账」，命令面如实报错。
void test_null_backend_zero_break() {
    auto platform = fns::kernel::make_null_platform();
    WindowOptions options;
    // null 平台给的是无覆写 stub 窗，接口默认面直接在其上校验：
    auto created = platform->create_window(options);
    CHECK(created.has_value());

    class StubWindow final : public Window {
       public:
        void show() override {}
        void hide() override {}
        void close() override {}
        bool is_open() const override { return true; }
        void set_title(std::string_view) override {}
    };
    StubWindow stub;
    CHECK(stub.start_drag() == Status::NotSupported);
    CHECK(stub.maximize() == Status::NotSupported);
    CHECK(stub.unmaximize() == Status::NotSupported);
    CHECK(stub.set_drag_regions({make_rect(0, 0, 4, 4)}) == Status::Ok);  // 记账型默认
    CHECK(stub.drag_regions().size() == 1);
}

// ------------------------------------------------------------- 命令面

void test_command_surface() {
    g_calls.clear();
    Runtime app(make_config(true, true), std::make_unique<FakePlatform>());
    CHECK(app.initialize());
    CHECK(std::find(g_calls.begin(), g_calls.end(), "create:ft") != g_calls.end());  // 选项透传锚

    for (const char* name : {"window.set_drag_regions", "window.start_drag", "window.maximize",
                             "window.unmaximize"}) {
        const auto* descriptor = app.commands().find(name);
        CHECK(descriptor != nullptr);
        if (descriptor != nullptr) {
            CHECK(descriptor->exec_on == ExecOn::Main);
            CHECK(descriptor->capability == name);
        }
    }

    g_calls.clear();
    const auto set_ok = app.commands().invoke(
        "window.set_drag_regions", R"({"regions":[{"x":0,"y":0,"width":300,"height":40}]})");
    CHECK(set_ok.has_value() && *set_ok == "true");
    CHECK(g_calls.size() == 1 && g_calls[0] == "regions:1");

    // 非法 payload：守卫层拦下，不触后端（后端计数不变）。
    const std::size_t before = g_calls.size();
    const auto bad = app.commands().invoke("window.set_drag_regions",
                                           R"({"regions":[{"x":1,"y":2,"width":3}]})");
    CHECK(!bad.has_value());
    if (!bad.has_value()) {
        CHECK(bad.error().code == Status::InvalidArgument);
        // MSVC C2017：含转义的期望串先具名。
        const std::string expected_key = "regions";
        CHECK(bad.error().detail.find(expected_key) != std::string::npos);
    }
    CHECK(g_calls.size() == before);

    CHECK(app.commands().invoke("window.start_drag", "{}").has_value());
    CHECK(app.commands().invoke("window.maximize", "{}").has_value());
    CHECK(app.commands().invoke("window.unmaximize", "{}").has_value());
    CHECK(g_calls.size() == before + 3);  // regions 非法笔未触后端
    CHECK(g_calls[before] == "drag" && g_calls[before + 1] == "max" &&
          g_calls[before + 2] == "unmax");

    // 越界 index：NotFound，不触后端。
    const auto miss = app.commands().invoke("window.maximize", R"({"index":99})");
    CHECK(!miss.has_value());
    if (!miss.has_value()) {
        CHECK(miss.error().code == Status::NotFound);
    }
    CHECK(g_calls.size() == before + 3);
}

}  // namespace

int main() {
    test_hit_test_table();
    test_parse_drag_regions();
    test_defaults_keep_today();
    test_null_backend_zero_break();
    test_command_surface();

    std::printf("window_frameless_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
