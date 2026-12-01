#pragma once

// 验收页：真实 WebView 内验证无障碍注入与异步 IPC 的前端表现。
// client_js 为 fns::frontend::kIpcClientJs；页面随后等待无障碍注入完成，
// 依次执行同步快路径、工作线程、超时与取消，最后把结果回传给宿主进程。
#include <string>
#include <string_view>

namespace fns::examples::acceptance {

inline std::string acceptance_page(std::string_view client_js) {
    std::string html;
    html.reserve(client_js.size() + 4096);
    html +=
        "<!doctype html><html lang=\"zh-CN\"><head><meta charset=\"utf-8\">"
        "<title>Fenestra Acceptance</title></head><body>"
        "<h1 id=\"title\">Fenestra Acceptance</h1><script>";
    html += client_js;
    html += R"JS(</script><script>
(function () {
  "use strict";
  function errorText(error) {
    if (!error) { return "none"; }
    return String(error.name || "Error") + ":" + String(error.code || "");
  }
  function ready() {
    var root = document.documentElement;
    return !!window.__fnsAccessibility && !!root && !!root.getAttribute("aria-label");
  }
  // 无障碍脚本与导航完成回调异步到达；用事件与属性变更观察，避免后台定时器节流。
  function waitAccessibility() {
    return new Promise(function (resolve) {
      var finished = false;
      function finish() {
        if (!finished) { finished = true; resolve(); }
      }
      function check() {
        if (ready()) { finish(); }
      }
      window.addEventListener("fns:accessibility", check);
      if (typeof MutationObserver === "function") {
        try {
          var observer = new MutationObserver(check);
          observer.observe(document.documentElement, {
            attributes: true,
            attributeFilter: ["aria-label", "data-fns-high-contrast"]
          });
        } catch (error) {
          void error;
        }
      }
      check();
      // 兜底：名称缺失时也继续，由宿主进程把缺失项判为失败而不是整体超时。
      setTimeout(finish, 3000);
    });
  }
  function invoke(method, payload, options) {
    return window.__fns.invoke(method, payload, options);
  }
  waitAccessibility().then(function () {
    var out = {};
    var injected = window.__fnsAccessibility || {};
    var root = document.documentElement;
    out.name = String(injected.name || "");
    out.role = String(injected.role || "");
    out.highContrast = String(injected.highContrast === true);
    out.dataHC = String(root.getAttribute("data-fns-high-contrast") || "false");
    out.ariaLabel = String(root.getAttribute("aria-label") || "");
    out.title = String(document.title || "");
    return invoke("acc.sync_thread", "").then(
      function (value) { out.sync = String(value); },
      function (error) { out.sync = errorText(error); }
    ).then(function () {
      return invoke("acc.worker_thread", "").then(
        function (value) { out.worker = String(value); },
        function (error) { out.worker = errorText(error); }
      );
    }).then(function () {
      return invoke("acc.timeout", "").then(
        function () { out.timeout = "resolved"; },
        function (error) { out.timeout = errorText(error); }
      );
    }).then(function () {
      var controller = new AbortController();
      var pending = invoke("acc.cancel", "", { signal: controller.signal });
      setTimeout(function () { controller.abort(); }, 80);
      return pending.then(
        function () { out.cancel = "resolved"; },
        function (error) { out.cancel = errorText(error); }
      );
    }).then(function () {
      var fields = [];
      for (var key in out) {
        if (Object.prototype.hasOwnProperty.call(out, key)) {
          fields.push(key + "=" + out[key]);
        }
      }
      return invoke("acc.report", fields.join(";"));
    });
  }).catch(function (error) {
    invoke("acc.report", "error=" + errorText(error));
  });
})();
)JS";
    html += "</script></body></html>";
    return html;
}

}  // namespace fns::examples::acceptance
