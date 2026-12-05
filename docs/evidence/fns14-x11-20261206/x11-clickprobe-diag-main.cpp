// xiaotu.online 静态站点的 Fenestra 桌面外壳。
// 站点文件由 fns embed 内嵌，运行时通过 app:// 直接加载，不做任何 URL/HTML 改写。
// --selftest 依次验证目录式 URL、CSP 外链白名单、404 回退与外链导航策略。
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "fns/kernel/asset.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"
#include "fns/kernel/url_policy.h"

namespace fns::gen {
std::unique_ptr<fns::kernel::AssetProvider> make_embedded_assets();
}

namespace {

// —— 消息鉴别契约（fenestra issue #14）——
// 内核的 on_message 是无鉴别力的裸字符串通道：任何来源、任何页面迟到的回执都会进来。
// 宿主必须自带命名空间与序号守卫（框架侧口径＝鉴别是宿主责任，参照 mote 的
// `mote:<generation>:<payload>` 模式）。本外壳采用 `fns-probe:<seq>:<payload>`，
// seq＝该阶段预期序号；前缀不符或序号不连续＝不推进状态机，只记一条 rejected 供取证。
constexpr std::string_view kProbeNamespace = "fns-probe:";

std::optional<std::string> probe_message(std::string_view text, int expected_seq) {
    if (!text.starts_with(kProbeNamespace)) {
        return std::nullopt;
    }
    const std::string_view rest = text.substr(kProbeNamespace.size());
    const std::size_t colon = rest.find(':');
    // 序号位数上限＝防不可信页面用超长数字串造成整型溢出（本页输入一律按攻击面处理）。
    if (colon == std::string_view::npos || colon == 0 || colon > 9) {
        return std::nullopt;
    }
    int seq = 0;
    for (std::size_t i = 0; i < colon; ++i) {
        if (rest[i] < '0' || rest[i] > '9') {
            return std::nullopt;
        }
        seq = seq * 10 + (rest[i] - '0');
    }
    if (seq != expected_seq) {
        return std::nullopt;
    }
    return std::string(rest.substr(colon + 1));
}

// 一次性可停止定时器：到点把任务投递回平台线程；析构＝cancel＋join。
// 判例＝旧写法 `std::thread([&runtime]…).detach()` 在 final→quit 之后仍可能引用已析构的
// runtime，且 detach 使超时无法取消（两条退出路径互相竞争）。
class Deadline {
public:
    Deadline(std::function<void()> task, std::chrono::milliseconds delay)
        : task_(std::move(task)), delay_(delay), worker_([this] { run(); }) {}
    Deadline(const Deadline&) = delete;
    Deadline& operator=(const Deadline&) = delete;
    ~Deadline() {
        cancel();
        if (worker_.joinable()) {
            worker_.join();
        }
    }

    void cancel() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            cancelled_ = true;
        }
        cv_.notify_all();
    }

private:
    void run() {
        std::unique_lock<std::mutex> lock(mutex_);
        if (cv_.wait_for(lock, delay_, [this] { return cancelled_; })) {
            return;
        }
        if (cancelled_) {
            return;
        }
        lock.unlock();
        task_();
    }

    std::function<void()> task_;
    std::chrono::milliseconds delay_;
    std::mutex mutex_;
    std::condition_variable cv_;
    bool cancelled_ = false;
    std::thread worker_;
};

// MSVC 下 getenv 触发 C4996（fenestra 33e811a 同判例）＝两侧统一走本封装。
std::string env_text(const char* name) {
#if defined(_MSC_VER)
    char* raw = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&raw, &length, name) == 0 && raw != nullptr) {
        std::string value(raw);
        std::free(raw);
        return value;
    }
    return {};
#else
    const char* raw = std::getenv(name);
    return raw != nullptr ? std::string(raw) : std::string();
#endif
}

// FNS_PROBE_TIMEOUT_MS＝复验时缩短看门狗用（拔回执类判据不必真等满）；缺省回落到调用点值。
std::chrono::milliseconds probe_timeout(std::chrono::milliseconds fallback) {
    const std::string raw = env_text("FNS_PROBE_TIMEOUT_MS");
    long long ms = 0;
    std::size_t i = 0;
    while (i < raw.size() && raw[i] >= '0' && raw[i] <= '9') {
        ms = ms * 10 + (raw[i] - '0');
        ++i;
    }
    if (i == raw.size() && ms > 0) {
        return std::chrono::milliseconds(ms);
    }
    return fallback;
}

// 各阶段共用一套页面内探测：路径解析、CSP、内联脚本、跨源请求与 404 回退。
constexpr std::string_view kDiagnosticsTemplate = R"JS(
(async function () {
  var report = {
    phase: __PHASE__,
    href: location.href,
    origin: location.origin,
    title: document.title,
    csp: (document.querySelector('meta[http-equiv="Content-Security-Policy"]') || {}).content || null
  };
  var violations = [];
  document.addEventListener('securitypolicyviolation', function (event) {
    violations.push(event.violatedDirective + ' blocked ' + event.blockedURI);
  });
  var images = Array.prototype.slice.call(document.images);
  report.jsClassApplied = document.documentElement.classList.contains('js');
  report.secureContext = window.isSecureContext;
  report.cssRuleCount = (document.styleSheets[0] && document.styleSheets[0].cssRules.length) || 0;
  report.imageCount = images.length;
  report.imagesLoaded = images.filter(function (img) {
    return img.complete && img.naturalWidth > 0;
  }).length;
  report.scripts = Array.prototype.slice.call(document.scripts).map(function (s) {
    return s.src || '(inline)';
  });
  report.navHrefs = Array.prototype.slice.call(document.querySelectorAll('#site-nav a'))
    .map(function (a) { return a.getAttribute('href'); });

  var probe = async function (url) {
    try {
      var response = await fetch(url, { cache: 'no-store' });
      return response.status + ' ' + (response.headers.get('content-type') || '');
    } catch (error) {
      return 'error: ' + error.message;
    }
  };
  report.fetch = {};
  var urls = [
    '/assets/css/site.css',
    'assets/css/site.css',
    '../assets/css/site.css',
    '/assets/js/site.js?v=20261201',
    '/assets/img/favicon.png?v=20261119b',
    '/',
    '/xiaotu/',
    '/xiaotu/index.html',
    '/download/#xiaotu'
  ];
  for (var i = 0; i < urls.length; ++i) {
    report.fetch[urls[i]] = await probe(urls[i]);
  }

  // 资源未命中应回退到站点 404.html（状态 404 + HTML 正文）。
  try {
    var missing = await fetch('/no-such-page', { cache: 'no-store' });
    report.notFoundStatus = missing.status;
    report.notFoundContentType = missing.headers.get('content-type');
    var body = await missing.text();
    report.notFoundUsesSitePage = body.indexOf('这个页面不存在') !== -1;
  } catch (error) {
    report.notFoundStatus = 'error: ' + error.message;
  }

  // 页面里的真实脚本都是外链；动态插一段内联脚本，验证 CSP 是否拦截。
  await new Promise(function (resolve) {
    var script = document.createElement('script');
    script.textContent = 'window.__inlineRan = true;';
    document.head.appendChild(script);
    setTimeout(resolve, 120);
  });
  report.inlineScriptExecuted = window.__inlineRan === true;

  // 站点脚本会从 dl.xiaotu.online 拉更新清单；验证 connect-src 白名单是否放行。
  var manifestUrl = 'https://dl.xiaotu.online/mote/updates/stable/manifest.json';
  try {
    var manifest = await fetch(manifestUrl, { mode: 'cors' });
    report.externalFetch = 'status ' + manifest.status;
  } catch (error) {
    report.externalFetch = 'error: ' + error.message;
  }
  // no-cors 只受 CSP 约束，不受对端 CORS 头影响；能拿到 opaque 说明请求已放行。
  try {
    var opaque = await fetch(manifestUrl, { mode: 'no-cors' });
    report.externalFetchNoCors = opaque.type;
  } catch (error) {
    report.externalFetchNoCors = 'error: ' + error.message;
  }

  await new Promise(function (resolve) { setTimeout(resolve, 1200); });
  report.manifestRows = Array.prototype.slice.call(document.querySelectorAll('[data-manifest]'))
    .map(function (node) { return node.getAttribute('data-synced') || 'pending'; });
  report.violations = violations;

  // 回执通道按平台分支：Win32＝chrome.webview（WebView2 宿主对象），
  // macOS/Linux＝webkit.messageHandlers.fns（WKWebView scriptMessageHandler，
  // 见 fenestra src/platform/macos/cocoa_delegates.h:70）。判例＝只写 chrome.webview
  // 时，cocoa 分支一条回执都发不出＝selftest 空转到看门狗、看着像"页面没跑"。
  var send = function (text) {
    if (window.chrome && window.chrome.webview && window.chrome.webview.postMessage) {
      window.chrome.webview.postMessage(text);
    } else if (window.webkit && window.webkit.messageHandlers &&
               window.webkit.messageHandlers.fns) {
      window.webkit.messageHandlers.fns.postMessage(text);
    }
  };
  send('fns-probe:' + __PHASE__ + ':' + JSON.stringify(report));
})();
)JS";

std::string diagnostics_for(int phase) {
    std::string script(kDiagnosticsTemplate);
    // 模板里 __PHASE__ 出现两处（报告字段＋回执前缀序号），必须全替；只替第一处＝页内 ReferenceError。
    const std::string token = "__PHASE__";
    for (std::size_t at = script.find(token); at != std::string::npos;
         at = script.find(token, at + std::to_string(phase).size())) {
        script.replace(at, token.size(), std::to_string(phase));
    }
    return script;
}

// 在页面左上角注入一个 target="_blank" 外链探针；外部用真实鼠标点击它。
// 平台层只拦截“用户触发”的外链导航，脚本模拟的跳转不算。
constexpr std::string_view kClickProbeScript = R"JS(
(function () {
  var post = function (text) {
    if (window.chrome && window.chrome.webview && window.chrome.webview.postMessage) {
      window.chrome.webview.postMessage(text);
    } else if (window.webkit && window.webkit.messageHandlers &&
               window.webkit.messageHandlers.fns) {
      window.webkit.messageHandlers.fns.postMessage(text);
    }
  };
  var link = document.createElement('a');
  link.id = 'fns-ext-probe';
  link.textContent = 'EXTERNAL PROBE';
  link.href = 'https://example.com/';
  link.target = '_blank';
  link.style.cssText = 'position:fixed;left:20px;top:20px;width:260px;height:120px;' +
    'display:flex;align-items:center;justify-content:center;background:#fff;color:#c00;' +
    'border:3px solid #c00;z-index:2147483647;font:700 18px sans-serif;text-decoration:none';
  link.addEventListener('click', function (ev) {
    if (ev.isTrusted) { post('fns-probe:7:' + JSON.stringify({ probe: 'noise', type: 'trusted-click' })); }
  });
  link.addEventListener('pointerdown', function (ev) {
    if (!ev.isTrusted) return;
    window.__fnsPtr = (window.__fnsPtr || 0) + 1;
    post('fns-probe:1:' + JSON.stringify({ probe: 'clicked', via: 'pointerdown', buttons: ev.buttons, detail: ev.detail }));
  });
  link.addEventListener('mouseover', function () {
    post('fns-probe:8:' + JSON.stringify({ probe: 'noise', type: 'mouseover' }));
  });
  setTimeout(function () {
    link.click();
    post('fns-probe:6:' + JSON.stringify({ probe: 'noise', type: 'self-click-sent', ptr: window.__fnsPtr || 0 }));
  }, 24000);
  document.body.appendChild(link);
  var rect = link.getBoundingClientRect();
  post('fns-probe:0:' + JSON.stringify({
    probe: 'ready',
    x: rect.left + rect.width / 2,
    y: rect.top + rect.height / 2,
    width: rect.width,
    height: rect.height,
    dpr: window.devicePixelRatio || 1,
    href: location.href,
    hasFocus: document.hasFocus(),
    bodyFocus: (document.activeElement || {}).nodeName,
    innerWidth: window.innerWidth,
    innerHeight: window.innerHeight,
    elemAt: (document.elementFromPoint(rect.left + rect.width / 2, rect.top + rect.height / 2) || {}).id || null,
    winX: window.screenX, winY: window.screenY
  }));
})();
)JS";

// 回执序号与宿主守卫一一对应：0=ready、1=clicked、2=final（乱序或裸消息一律不推进）。
constexpr std::string_view kFinalHrefScript =
    "(function(){var t='fns-probe:2:'+JSON.stringify({ probe: 'final', href: location.href });"
    "if(window.chrome&&window.chrome.webview&&window.chrome.webview.postMessage){"
    "window.chrome.webview.postMessage(t);}else if(window.webkit&&window.webkit.messageHandlers&&"
    "window.webkit.messageHandlers.fns){window.webkit.messageHandlers.fns.postMessage(t);}})();";

const char* bool_text(bool value) { return value ? "true" : "false"; }

}  // namespace

int main(int argc, char** argv) {
    const bool selftest = argc > 1 && std::string_view(argv[1]) == "--selftest";

    fns::kernel::RuntimeConfig config;
    config.window.title = "小兔在线 · Fenestra 桌面外壳";
    config.window.width = 1280;
    config.window.height = 800;
    config.asset_provider = fns::gen::make_embedded_assets();
    // 站点从 OSS 读取版本清单；只把这一个精确 origin 追加到 connect-src。
    config.allowed_connect_origins = {"https://dl.xiaotu.online"};
    config.start_url = "app://localhost/index.html";

#if defined(_WIN32)
    auto platform = fns::kernel::make_win32_platform();
#elif defined(__APPLE__)
    auto platform = fns::kernel::make_cocoa_platform();
#else
    auto platform = fns::kernel::make_x11_platform();
#endif

    fns::kernel::Runtime runtime(std::move(config), std::move(platform));
    if (!runtime.initialize()) {
        std::fprintf(stderr, "xiaotu-site: initialize failed\n");
        return 1;
    }

    if (!selftest) {
        const bool click_probe =
            argc > 1 && std::string_view(argv[1]) == "--click-probe";
        if (!click_probe) {
            return runtime.run();
        }

        // 等外部脚本用真实鼠标点击探针，再按页面最终 URL 判断是否被拦截。
        // target="_blank" 走 NewWindowRequested：主 WebView 不会二次导航，
        // 因此点击后主动读一次 location.href，确认仍停留在应用内页面。
        bool probe_ready = false;
        bool clicked = false;
        bool second_navigation = false;
        std::atomic<bool> timed_out{false};
        std::string final_href;
        int expected_seq = 0;
        int rejected = 0;
        // 定时器容器声明在 runtime 之后＝析构早于 runtime，Deadline 析构 join＝线程不跨越其生命周期。
        std::vector<std::unique_ptr<Deadline>> timers;
        runtime.webview()->on_navigation_completed([&](bool) {
            if (!probe_ready) {
                probe_ready = true;
                runtime.webview()->eval(kClickProbeScript);
                return;
            }
            second_navigation = true;
            runtime.webview()->eval(kFinalHrefScript);
        });
        runtime.webview()->on_message([&](std::string_view text) {
            const std::optional<std::string> guarded = probe_message(text, expected_seq);
            if (!guarded) {
                ++rejected;  // 非本协议或序号不符＝记账不推进
                return;
            }
            const std::string message(*guarded);
            if (message.find("\"probe\":\"ready\"") != std::string::npos) {
                ++expected_seq;
                std::ofstream probe("click-probe.json", std::ios::binary);
                probe << message;
                probe.close();
            } else if (message.find("\"probe\":\"clicked\"") != std::string::npos) {
                ++expected_seq;
                clicked = true;
                // 给平台层处理 NewWindowRequested 留出时间，再读取最终地址；4.5s 兜底退出。
                timers.push_back(std::make_unique<Deadline>(
                    [&runtime] {
                        runtime.platform().post([&runtime] {
                            runtime.webview()->eval(kFinalHrefScript);
                        });
                    },
                    std::chrono::milliseconds(1500)));
                timers.push_back(std::make_unique<Deadline>(
                    [&runtime] { runtime.platform().post([&runtime] { runtime.quit(); }); },
                    std::chrono::milliseconds(4500)));
            } else if (message.find("\"probe\":\"final\"") != std::string::npos) {
                ++expected_seq;
                final_href = message;
                for (const std::unique_ptr<Deadline>& timer : timers) {
                    timer->cancel();
                }
                runtime.quit();
            }
        });
        // 看门狗：任一回执缺席都必须超时退出（旧写法无超时＝状态机停摆、run() 永久阻塞、报告不落盘）。
        Deadline watchdog(
            [&runtime, &timed_out] {
                timed_out.store(true);
                runtime.platform().post([&runtime] { runtime.quit(); });
            },
            probe_timeout(std::chrono::seconds(30)));

        const int probe_code = runtime.run();
        watchdog.cancel();
        for (const std::unique_ptr<Deadline>& timer : timers) {
            timer->cancel();
        }
        const bool final_on_app = final_href.find("app://") != std::string::npos;
        const bool stayed_on_app = final_on_app;
        const bool conclusive = clicked && !final_href.empty();
        std::ofstream result("click-report.json", std::ios::binary);
        result << "{\"probeReady\":" << bool_text(probe_ready)
               << ",\"probeTarget\":\"_blank\""
               << ",\"clicked\":" << bool_text(clicked)
               << ",\"secondNavigation\":" << bool_text(second_navigation)
               << ",\"stayedOnApp\":" << bool_text(stayed_on_app)
               << ",\"conclusive\":" << bool_text(conclusive)
               << ",\"timedOut\":" << bool_text(timed_out.load())
               << ",\"rejected\":" << rejected
               << ",\"final\":" << (final_href.empty() ? "null" : final_href) << "}\n";
        result.close();
        std::printf("xiaotu-site: click-probe ready=%d clicked=%d second_nav=%d stayed_on_app=%d "
                    "timed_out=%d rejected=%d conclusive=%d\n",
                    probe_ready ? 1 : 0, clicked ? 1 : 0, second_navigation ? 1 : 0,
                    stayed_on_app ? 1 : 0, timed_out.load() ? 1 : 0, rejected, conclusive ? 1 : 0);
        // 退出码纪律＝只有「真点击＋拿到最终地址且未超时」才 0；不确定态一律 2，杜绝假绿。
        return (probe_code != 0 || timed_out.load() || !conclusive) ? 2 : 0;
    }

    std::string output;
    int phase = 0;
    int rejected = 0;
    std::atomic<bool> timed_out{false};
    bool unexpected_failure = false;
    bool not_found_nav_failed = false;
    // 首页 → 目录式 URL → 下载页（外链清单）→ 不存在的路径（404 回退）。
    const std::string not_found_url = "app://localhost/no-such-page";
    const std::string targets[] = {"app://localhost/xiaotu/",
                                   "app://localhost/download/index.html", not_found_url};
    std::size_t next_target = 0;
    std::string current;
    auto advance = [&]() {
        if (next_target < std::size(targets)) {
            current = targets[next_target++];
            runtime.webview()->load_url(current);
        } else {
            runtime.quit();
        }
    };

    runtime.webview()->on_navigation_completed([&](bool ok) {
        if (!ok) {
            // 部分引擎会把 404 状态视为导航失败；404 页仍可渲染，继续采集。
            output += "{\"navFailed\":\"" + current + "\"}\n";
            if (current == not_found_url) {
                not_found_nav_failed = true;
            } else {
                unexpected_failure = true;
                advance();
                return;
            }
        }
        runtime.webview()->eval(diagnostics_for(phase));
    });
    runtime.webview()->on_message([&](std::string_view text) {
        const std::optional<std::string> guarded = probe_message(text, phase);
        if (!guarded) {
            ++rejected;  // 旧页面迟到回执/外来消息不得推进状态机（#14 判据）
            return;
        }
        output.append(*guarded);
        output.push_back('\n');
        ++phase;
        advance();
    });
    // 看门狗：某阶段脚本未回执时也必须退出，让报告照常落盘（旧写法＝run() 永久阻塞＝零证据）。
    Deadline watchdog(
        [&runtime, &timed_out] {
            timed_out.store(true);
            runtime.platform().post([&runtime] { runtime.quit(); });
        },
        probe_timeout(std::chrono::seconds(90)));

    const int code = runtime.run();
    watchdog.cancel();

    // 外链导航策略按 URL 分类（与平台层 NavigationStarting 使用同一判定）。
    struct PolicyCase {
        const char* url;
    };
    const PolicyCase cases[] = {
        {"https://gitee.com/lin-yuwei168/site"},
        {"https://dl.xiaotu.online/xiaotu/manual.pdf"},
        {"https://beian.miit.gov.cn/"},
        {"mailto:458499311@qq.com"},
        {"app://localhost/index.html"},
        {"http://127.0.0.1:5173/"},
        {"about:blank"},
    };
    output += "{\"urlPolicy\":{";
    bool first = true;
    for (const PolicyCase& item : cases) {
        const bool external = fns::kernel::should_open_in_system_browser(item.url);
        if (!first) {
            output.push_back(',');
        }
        first = false;
        output += "\"" + std::string(item.url) + "\":" + bool_text(external);
    }
    output += "}}\n";
    // 收尾摘要＝复验判据的可机读面（拒收条数与超时必须留痕，否则「无回执」与「回执被拒」同形）。
    output += "{\"summary\":{\"phases\":" + std::to_string(phase) + ",\"rejected\":" +
              std::to_string(rejected) + ",\"timedOut\":" + bool_text(timed_out.load()) +
              ",\"unexpectedFailure\":" + bool_text(unexpected_failure) +
              ",\"notFoundNavFailed\":" + bool_text(not_found_nav_failed) + "}}\n";

    std::ofstream report("selftest-report.json", std::ios::binary);
    report << output;
    report.close();
    std::printf("xiaotu-site: selftest phases=%d rejected=%d timed_out=%d unexpected_failure=%d "
                "not_found_nav_failed=%d report_bytes=%zu\n",
                phase, rejected, timed_out.load() ? 1 : 0, unexpected_failure ? 1 : 0,
                not_found_nav_failed ? 1 : 0, output.size());
    return (code == 0 && phase >= 4 && !unexpected_failure && !timed_out.load()) ? 0 : 2;
}
