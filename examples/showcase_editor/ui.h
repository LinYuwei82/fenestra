#pragma once
// showcase_editor 前端（fenestra#11 WP-C）：内嵌单文件页面（raw string，
// 独立成文件守 500 行闸，同 showcase_clipboard 判例）。零构建链——
// kIpcClientJs 内联即用；vite 迁移路径见 README。
// 页面数据流：file.opened 事件（或 document.boot 补齐）→ 内置 fs.read 渲染；
// 编辑 input → document.change 镜像＋脏点；保存 → document.save（应用同步落盘，
// 与 quit_guard.save 同函数体）；另存为 → document.save_as（对话框同形放行＋写）。

#include <string>

#include "fns/frontend/ipc_client.h"

namespace fns::showcase_editor {

inline const std::string kAppHtml = std::string(
    "<!doctype html><html><head><meta charset=\"utf-8\">"
    "<title>Fenestra Editor</title><style>"
    "html,body{margin:0;height:100%;background:#1e2430;color:#e8ecf3;"
    "font:15px/1.5 system-ui,sans-serif;}"
    ".wrap{display:flex;flex-direction:column;height:100%;box-sizing:border-box;padding:14px;}"
    ".bar{display:flex;align-items:center;gap:10px;margin-bottom:10px;}"
    ".bar b{font-size:16px;}"
    ".bar span.sp{flex:1;}"
    ".dot{width:10px;height:10px;border-radius:50%;background:#3c4f6e;}"
    ".dot.on{background:#e0a63c;}"
    "button{background:#31405a;color:#e8ecf3;border:1px solid #4a5c7d;border-radius:8px;"
    "padding:6px 14px;cursor:pointer;}"
    "button:hover{background:#3c4f6e;}"
    "#text{flex:1;resize:none;border:1px solid #3a4763;border-radius:10px;"
    "background:#242c3b;color:#e8ecf3;padding:12px;font:14px/1.6 ui-monospace,monospace;}"
    ".foot{margin-top:8px;color:#8b98ad;font-size:12px;}"
    "</style></head><body><div class=\"wrap\">"
    "<div class=\"bar\"><span id=\"dot\" class=\"dot\"></span><b id=\"docname\">（未打开）</b>"
    "<span class=\"sp\"></span><button id=\"save\">保存</button>"
    "<button id=\"saveas\">另存为…</button></div>"
    "<textarea id=\"text\" spellcheck=\"false\"></textarea>"
    "<div class=\"foot\">fs 访问限定在 scratch/doc 根内；另存为演示「对话框逐文件临时放行」"
    "（精确路径、仅本进程）。未保存退出会被框架退出拦截确认——确认框为原生面板，"
    "真机档验证；自动化 e2e 走同一保存回调的 headless 分支。</div>"
    "</div><script>") +
    std::string(fns::frontend::kIpcClientJs) + R"JS(
var textEl = document.getElementById('text');
var nameEl = document.getElementById('docname');
var dotEl = document.getElementById('dot');
var DIR = '';
// loadedPaths/waiters 同时服务页面展示与 --e2e 剧本（同一脚本作用域）。
var loadedPaths = [];
var waiters = [];
function setDot(on) { dotEl.className = on ? 'dot on' : 'dot'; }
function baseName(p) { var k = p.lastIndexOf('/'); return k < 0 ? p : p.slice(k + 1); }
function settleLoad(p) {
  loadedPaths.push(p);
  var w = waiters.shift();
  if (w) { w(); }
}
function loadPath(p) {
  nameEl.textContent = baseName(p);
  // loadedPaths 在正文渲染完成后才计入：剧本 waitForLoads 返回即断言正文，
  // 不靠「事件帧先于回包」的时序假设（结构定序，同 #25 判例）。
  window.__fns.invoke('fs.read', { path: p }).then(function (raw) {
    textEl.value = JSON.parse(raw).content;
    setDot(false);
    settleLoad(p);
  }).catch(function (err) {
    textEl.value = '';
    nameEl.textContent = '打开失败: ' + (err.message || err);
    settleLoad(p);  // 失败也计数，防剧本永等；断言会抓到内容不符
  });
}
window.__fns.onEvent(function (t, p) {
  if (t !== 'file.opened') { return; }
  try {
    var a = JSON.parse(p);
    if (a.length) { loadPath(a[0]); }
  } catch (e) {}
});
textEl.addEventListener('input', function () { markDirty(); });
function markDirty() {
  setDot(true);
  return window.__fns.invoke('document.change', textEl.value).catch(function () {});
}
async function saveNow() {
  await markDirty();
  var r = JSON.parse(await window.__fns.invoke('document.save'));
  setDot(false);  // 保存回包即清点：e2e 与按钮共用同一段页面逻辑
  return r;
}
document.getElementById('save').onclick = function () {
  saveNow().catch(function (err) {
    nameEl.textContent = '保存失败: ' + (err.message || err);
  });
};
// 演示口径：另存目标固定在 scratch/escape 下（roots 之外）。真实应用此步先弹
// request_file_dialog，选中路径由内核自动登记进临时放行表——机制同一行代码。
document.getElementById('saveas').onclick = function () {
  markDirty().then(function () {
    return window.__fns.invoke('document.save_as', { path: DIR + '/escape/untitled.txt' });
  }).then(function (raw) {
    nameEl.textContent = baseName(JSON.parse(raw).path);
    setDot(false);
  }).catch(function (err) {
    nameEl.textContent = '另存失败: ' + (err.message || err);
  });
};
// 启动握手全页唯一（--e2e 剧本复用同一 promise，不再重复 invoke——
// document.boot 的 pending 队列取数是一次性的，双取会让启动期断言在
// Linux 面静默失效）。
var bootPromise = window.__fns.invoke('document.boot').then(function (raw) {
  var b = JSON.parse(raw);
  DIR = b.dir;
  return b;
}).catch(function () { return { dir: '', startup: [] }; });
</script></body></html>)JS";

// --e2e 剧本：结构定序（事件/回包推进，零固定 sleep），断言链
// 启动期补齐（Linux 面）→ fs.write 基线 → document.open 镜像/渲染一致 →
// 编辑置脏 → document.save 大小/回读/清点 → 未登记 roots 外必拒 →
// save_as 精确放行后可写 → 兄弟文件仍拒（防「按目录放行」变异锚）→
// 过期 expect_mtime 必 conflict 且不改内容 → 收尾双字段回传。
inline const std::string kE2eScript = R"JS(
(async function () {
  function fail(step) {
    window.__fns.invoke('app.e2e_finish', JSON.stringify({ verdict: 'fail:' + step })).catch(function () {});
  }
  function waitForLoads(n) {
    return new Promise(function (r) {
      if (loadedPaths.length >= n) { r(); return; }
      waiters.push(function () { if (loadedPaths.length >= n) { r(); } });
    });
  }
  try {
    var boot = await bootPromise;
    var loads = 0;
    if (boot.startup && boot.startup.length) {
      // 冷启动 pending 队列补齐面（Linux/Windows 由 startup_args 命中；
      // macOS 冷启动走 odoc 原生链路＝真机档）。
      await waitForLoads(1);
      loads = 1;
      if (loadedPaths[0] !== boot.startup[0]) { fail('startup-path'); return; }
      if (textEl.value.indexOf('STARTUP') < 0) { fail('startup-content'); return; }
    }
    var docA = DIR + '/doc/a.md';
    await window.__fns.invoke('fs.write', { path: docA, content: 'AAA-e2e-baseline' });
    await window.__fns.invoke('document.open', { path: docA });
    await waitForLoads(loads + 1);
    loads += 1;
    if (textEl.value !== 'AAA-e2e-baseline') { fail('open-content'); return; }
    var edited = 'E2E-EDITED-' + Date.now();
    textEl.value = edited;
    await markDirty();
    if (!dotEl.classList.contains('on')) { fail('dirty-dot'); return; }
    var sv = await saveNow();
    if (!sv.ok || sv.size !== new TextEncoder().encode(edited).length) { fail('save-size'); return; }
    var back = JSON.parse(await window.__fns.invoke('fs.read', { path: docA }));
    if (back.content !== edited) { fail('disk-roundtrip'); return; }
    if (dotEl.classList.contains('on')) { fail('clean-dot'); return; }
    var out = DIR + '/escape/outside.txt';
    var body = 'TEMP-' + Date.now();
    try {
      await window.__fns.invoke('fs.write_atomic', { path: out, content: body });
      fail('ungranted-write'); return;
    } catch (err) {
      if (err.code !== 'forbidden') { fail('ungranted-code:' + String(err.code)); return; }
    }
    await window.__fns.invoke('document.save_as', { path: out });
    var w = JSON.parse(await window.__fns.invoke('fs.write_atomic', { path: out, content: body }));
    if (!w.path) { fail('granted-write'); return; }
    try {
      await window.__fns.invoke('fs.write_atomic', { path: DIR + '/escape/blocked.txt', content: 'X' });
      fail('sibling-allowed'); return;
    } catch (err2) {
      if (err2.code !== 'forbidden') { fail('sibling-code:' + String(err2.code)); return; }
    }
    try {
      await window.__fns.invoke('fs.write_atomic', { path: out, content: 'ZOMBIE', expect_mtime: 1 });
      fail('guard-passed'); return;
    } catch (err3) {
      if (err3.code !== 'conflict') { fail('guard-code:' + String(err3.code)); return; }
    }
    var rb = JSON.parse(await window.__fns.invoke('fs.read', { path: out }));
    if (rb.content !== body) { fail('guard-overwrote'); return; }
    await window.__fns.invoke('app.e2e_finish', JSON.stringify({ verdict: 'ok', temp: body }));
  } catch (e) {
    fail('exception:' + String(e && e.message ? e.message : e));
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

}  // namespace fns::showcase_editor
