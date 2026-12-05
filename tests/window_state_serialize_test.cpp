// 窗口状态持久化（WP3）纯函数契约测试（从 window_state_test.cpp 拆出以控制
// 单文件行数，模式同 runtime_window_state.cpp 的拆分）：
// 1. clamp 表驱动（三端共用一段）：交集恰 64px 边界、完全离屏、跨屏负坐标、
//    maximized 态、work area 语义、空列表透传。
// 2. serialize/parse 往返与非法形态拒绝。
// 快照时序／损坏容错／命令面在 window_state_test.cpp。
#include <cstdio>
#include <string>
#include <vector>

#include "fns/kernel/status.h"
#include "fns/kernel/system.h"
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
using fns::kernel::MonitorInfo;
using fns::kernel::WindowState;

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

// -------------------------------------------------------------- clamp 表驱动

MonitorInfo make_monitor(int x, int y, int w, int h, bool primary, int wx, int wy, int ww,
                         int wh) {
    MonitorInfo m;
    m.x = x;
    m.y = y;
    m.width = w;
    m.height = h;
    m.primary = primary;
    m.work_x = wx;
    m.work_y = wy;
    m.work_width = ww;
    m.work_height = wh;
    return m;
}

void test_clamp_table() {
    // 主屏 1920x1080（work 高 1040＝底部 40px 任务栏）＋副屏 -1920 侧
    // （work 未填充＝回落全屏几何）。
    std::vector<MonitorInfo> monitors;
    monitors.push_back(make_monitor(0, 0, 1920, 1080, true, 0, 0, 1920, 1040));
    monitors.push_back(make_monitor(-1920, 0, 1920, 1080, false, 0, 0, 0, 0));

    struct Case {
        const char* name;
        WindowState in;
        bool expect_clamped;
        int expect_x;
        int expect_y;
    };
    const Case cases[] = {
        // 交集恰 64px＝可抓下界：保留（y=-236 → 底边 64，与 work 顶 0 交集 64）。
        {"exact_64px_overlap", make_state(100, -236, 800, 300), false, 100, -236},
        // 交集 63px＝低于阈值：平移主屏 work 中央（(1920-800)/2=560，(1040-300)/2=370）。
        {"overlap_63px", make_state(100, -237, 800, 300), true, 560, 370},
        // 完全离屏（右侧虚拟桌面外）/（下方）：中央化。
        {"fully_offscreen_right", make_state(3000, 0, 800, 600), true, 560, 220},
        {"fully_offscreen_below", make_state(100, 5000, 800, 600), true, 560, 220},
        // 跨屏负坐标：副屏 work 缺省回落全屏几何、可抓 → 保留（主屏原点锚定
        // 口径下不做副屏 id 匹配也应保留）。
        {"secondary_negative_x", make_state(-1800, 100, 800, 600), false, -1800, 100},
        // maximized 态离屏：平移中央且保留 maximized 标志。
        {"maximized_offscreen", make_state(3000, 5000, 1280, 800, true), true, 320, 120},
    };
    for (const Case& c : cases) {
        const ClampResult r = fns::kernel::clamp_window_state(c.in, monitors);
        if (r.clamped != c.expect_clamped || r.state.x != c.expect_x || r.state.y != c.expect_y ||
            r.state.maximized != c.in.maximized) {
            std::fprintf(stderr, "FAIL clamp case %s: got (%d,%d clamped=%d max=%d)\n", c.name,
                         r.state.x, r.state.y, r.clamped ? 1 : 0, r.state.maximized ? 1 : 0);
            ++g_failures;
        }
    }

    // work area 语义锚：单屏 1000x1000、work 高 100。work 内可抓 → 保留；
    // 贴 work 下方（交集 30<64）→ 以 work（非全屏）为居中基准。
    std::vector<MonitorInfo> small_work;
    small_work.push_back(make_monitor(0, 0, 1000, 1000, true, 0, 0, 1000, 100));
    CHECK(!fns::kernel::clamp_window_state(make_state(10, 0, 100, 300), small_work).clamped);
    const ClampResult below =
        fns::kernel::clamp_window_state(make_state(10, 60, 100, 30), small_work);
    CHECK(below.clamped && below.state.x == 450 && below.state.y == 35);

    // 主屏 work 带原点偏移：居中跟随 work 原点。
    std::vector<MonitorInfo> offset;
    offset.push_back(make_monitor(100, 50, 800, 600, true, 100, 50, 800, 540));
    const ClampResult off =
        fns::kernel::clamp_window_state(make_state(5000, 5000, 400, 200), offset);
    CHECK(off.clamped && off.state.x == 300 && off.state.y == 220);

    // 空显示器列表（平台答不上）：原样透传，不硬造判据。
    const ClampResult pass =
        fns::kernel::clamp_window_state(make_state(3000, 3000, 100, 100), {});
    CHECK(!pass.clamped && pass.state.x == 3000 && pass.state.y == 3000);
}

// --------------------------------------------------------- serialize/parse
// MSVC C2017 坑：含 \" 的字面量先具名再进 CHECK。
const char kBadVersion[] =
    R"({"x":1,"y":2,"width":3,"height":4,"maximized":false,"version":99})";
const char kMissingField[] = R"({"x":1,"y":2,"width":3,"height":4,"version":1})";
const char kStringCoord[] =
    R"({"x":"1","y":2,"width":3,"height":4,"maximized":false,"version":1})";
const char kLooseBool[] =
    R"({"x":1,"y":2,"width":3,"height":4,"maximized":1,"version":1})";
const char kGoodRound[] =
    R"({"x":-1800,"y":100,"width":800,"height":600,"maximized":true,"version":1})";

void test_serialize_parse() {
    const WindowState st = make_state(-1800, 100, 800, 600, true);
    WindowState back;
    CHECK(fns::kernel::parse_window_state(fns::kernel::serialize_window_state(st), back));
    CHECK(same_state(st, back));

    WindowState parsed;
    CHECK(fns::kernel::parse_window_state(kGoodRound, parsed));
    CHECK(parsed.x == -1800 && parsed.maximized);
    CHECK(!fns::kernel::parse_window_state(kBadVersion, parsed));
    CHECK(!fns::kernel::parse_window_state(kMissingField, parsed));
    CHECK(!fns::kernel::parse_window_state(kStringCoord, parsed));
    CHECK(!fns::kernel::parse_window_state(kLooseBool, parsed));
    CHECK(!fns::kernel::parse_window_state("not json", parsed));
}

}  // namespace

int main() {
    test_clamp_table();
    test_serialize_parse();

    std::printf("window_state_serialize_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
