#pragma once
// showcase_clipboard 前端（fenestra#11 WP-B）：内嵌单文件页面（raw string，
// 独立成文件守 500 行闸）。零构建链——kIpcClientJs 内联即用（同 ipc_smoke 惯例）；
// vite 迁移路径见 README。渲染一律 textContent，不拼 innerHTML（防注入）。

#include <string>

#include "fns/frontend/ipc_client.h"

namespace fns::showcase_clipboard {

inline const std::string kAppHtml = std::string(
    "<!doctype html><html><head><meta charset=\"utf-8\">"
    "<title>Fenestra Clipboard</title><style>"
    "html,body{margin:0;height:100%;background:#1e2430;color:#e8ecf3;"
    "font:15px/1.5 system-ui,sans-serif;}"
    ".wrap{display:flex;flex-direction:column;height:100%;box-sizing:border-box;padding:14px;}"
    ".bar{display:flex;align-items:center;gap:10px;margin-bottom:10px;}"
    ".bar b{font-size:17px;}"
    ".bar span{flex:1;}"
    "button{background:#31405a;color:#e8ecf3;border:1px solid #4a5c7d;border-radius:8px;"
    "padding:6px 14px;cursor:pointer;}"
    "button:hover{background:#3c4f6e;}"
    "#list{flex:1;overflow:auto;border-radius:10px;background:#242c3b;}"
    ".row{padding:9px 12px;border-bottom:1px solid #313b4f;cursor:pointer;"
    "white-space:pre-wrap;word-break:break-all;}"
    ".row:hover{background:#2d3850;}"
    ".meta{color:#8b98ad;font-size:12px;margin-right:8px;}"
    "#empty{padding:18px;color:#8b98ad;}"
    ".foot{margin-top:8px;color:#8b98ad;font-size:12px;}"
    "</style></head><body><div class=\"wrap\">"
    "<div class=\"bar\"><b>Clipboard</b><span></span><button id=\"clear\">清空</button></div>"
    "<div id=\"list\"><div id=\"empty\">还没有捕获内容——复制点什么试试。</div></div>"
    "<div class=\"foot\">变更检测＝框架轮询（默认 ≤300ms），非系统剪贴板事件；"
    "点击条目即写回剪贴板。窗口位置与最近一条历史自动落盘。</div>"
    "</div><script>") +
    std::string(fns::frontend::kIpcClientJs) + R"JS(
var listEl = document.getElementById('list');
var emptyEl = document.getElementById('empty');
function render(entries) {
  listEl.textContent = '';
  if (!entries.length) { listEl.appendChild(emptyEl); return; }
  entries.forEach(function (e) {
    var row = document.createElement('div');
    row.className = 'row';
    var meta = document.createElement('span');
    meta.className = 'meta';
    meta.textContent = e.time;
    row.appendChild(meta);
    row.appendChild(document.createTextNode(e.text));
    row.onclick = function () {
      window.__fns.invoke('clipboard.copy', { index: e.index });
    };
    listEl.appendChild(row);
  });
}
function refresh() {
  window.__fns.invoke('clipboard.list').then(function (raw) {
    render(JSON.parse(raw).entries);
  });
}
window.__fns.onEvent(function (topic) {
  if (topic === 'clipboard.captured') { refresh(); }
});
document.getElementById('clear').onclick = function () {
  window.__fns.invoke('clipboard.clear').then(refresh);
};
refresh();
</script></body></html>)JS";

// --e2e 剧本：结构定序（事件/回包推进，零固定 sleep），断言链
// 捕获→队首→move-to-top→清空复位基线→再捕获；结论经 app.e2e_finish 回传。
inline const std::string kE2eScript = R"JS(
(async function () {
  function fail(step) {
    window.__fns.invoke('app.e2e_finish', 'fail:' + step).catch(function () {});
  }
  var events = [];
  var waiters = [];
  window.__fns.onEvent(function (topic, payload) {
    if (topic === 'clipboard.captured') {
      events.push(payload);
      var w = waiters.shift();
      if (w) { w(); }
    }
  });
  function waitForCount(n) {
    return new Promise(function (r) {
      if (events.length >= n) { r(); return; }
      waiters.push(function () { if (events.length >= n) r(); });
    });
  }
  function top(n) { return events[n - 1]; }
  async function list() {
    return JSON.parse(await window.__fns.invoke('clipboard.list')).entries;
  }
  try {
    var uid = 'fns-clip-e2e-' + Date.now();
    var s1 = uid + '-1', s2 = uid + '-2', s3 = uid + '-3';
    await window.__fns.invoke('app.e2e_seed', s1);
    await waitForCount(1);
    if (top(1) !== s1) { fail('capture-1'); return; }
    var e = await list();
    if (!e.length || e[0].text !== s1) { fail('list-1'); return; }
    await window.__fns.invoke('app.e2e_seed', s2);
    await waitForCount(2);
    if (top(2) !== s2) { fail('capture-2'); return; }
    e = await list();
    if (e.length < 2 || e[0].text !== s2 || e[1].text !== s1) { fail('list-2'); return; }
    await window.__fns.invoke('clipboard.copy', { index: 1 });
    await waitForCount(3);
    if (top(3) !== s1) { fail('copy-event'); return; }
    e = await list();
    // 长度断言是防「不去重也过」的变异锚：move-to-top 必须移除旧条目。
    if (e.length !== 2 || e[0].text !== s1 || e[1].text !== s2) { fail('move-to-top'); return; }
    await window.__fns.invoke('clipboard.clear');
    e = await list();
    if (e.length !== 0) { fail('clear'); return; }
    await window.__fns.invoke('app.e2e_seed', s3);
    await waitForCount(4);
    if (top(4) !== s3) { fail('capture-after-clear'); return; }
    await window.__fns.invoke('app.e2e_finish', 'ok');
  } catch (err) {
    fail('exception:' + String(err && err.message ? err.message : err));
  }
})();
)JS";

// e2e 模式＝同一份 UI 追加剧本（页面形态与人工使用完全一致）。
inline std::string build_html(bool e2e_mode) {
    if (!e2e_mode) {
        return kAppHtml;
    }
    return kAppHtml.substr(0, kAppHtml.size() - std::string("</script></body></html>").size()) +
           kE2eScript + "</script></body></html>";
}

}  // namespace fns::showcase_clipboard
