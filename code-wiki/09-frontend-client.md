# 前端 IPC 客户端与 npm 包

> 源码位置：`include/fns/frontend/ipc_client.h`（注入页面的 JS 客户端）、`packages/fenestra-client/`（npm 包）。协议细节见 [03 IPC 帧协议](03-ipc-protocol.md)。

## 1. `window.__fns` 注入脚本（`include/fns/frontend/ipc_client.h`）

一段**自包含 JS 字符串常量**（`kIpcClientJs`），在 C++ 头文件内维护，保证前后端帧协议同仓同步演进。

### 1.1 公开 API（:217-258）

| API | 行为 | 行 |
| ---- | ---- | ---- |
| `invoke(method, payload, { signal }) → Promise<string>` | 自增 `id` 登记 pending 表，构造 Invoke 帧发送；payload 非字符串时 `JSON.stringify`（`undefined→null`）；**返回原始 result 文本** | :220-251（`nextId=1` :119） |
| `onEvent(handler)` | 追加事件监听；Event 帧（type=3）广播 `(method, payload)` | :252-254（分发 :199-203） |
| `_receive(raw)` | 原生注入入口：WKWebView/WebKitGTK 宿主 eval `window.__fns._receive('...')` 即调它 | :256 → `dispatch` :173-204 |

### 1.2 AbortSignal 取消

- 传入已 aborted 的 signal：直接 reject（:229）。
- abort 时：删除 pending 条目 → 向宿主发 `Cancel` 帧（type=5，空 payload）→ reject `AbortError`（:229-248）。

### 1.3 错误映射 `errorFor`（:148-171）

解析 Error 帧载荷的 `{"code","detail"}` 信封（兼容旧版裸字符串）：

- `cancelled` → `DOMException AbortError`
- `timed_out` → `DOMException TimeoutError`
- 其余（`invalid_argument` / `not_found` / `forbidden` / `not_supported` / `wrong_thread` / `conflict` / `failed` / `bad_request`）→ 普通 `Error` 并挂 `code` 属性（注释 :142-147）

### 1.4 帧构造与传输适配

- `buildFrame`（:81-96）：20 字节小端头，与 `include/fns/ipc/frame.h` 布局逐字段对齐（magic `0x31534e46`、version=1、flags 恒 0）；`utf8Encode`（:52-79）。
- `toBase64` / `fromBase64`（:17-50）：与 C++ `src/ipc/base64.cpp` 同一字母表、含 `=` 填充。
- `nativePost`（:207-215）：有 `chrome.webview` → `postMessage(text)`（WebView2）；否则 `window.webkit.messageHandlers.fns.postMessage(text)`（WKWebView / WebKitGTK）。
- 入帧监听：WebView2 下 `chrome.webview.addEventListener("message", dispatch)`（:260-264）；mac/linux 由宿主 eval `_receive` 投递。

### 1.5 诊断事件

除内核/插件事件外，页面还收到诊断 Event 帧：`navigation.intercepted` / `csp.violated` / `asset.miss`，payload 为 `{"url","reason","hint"?}`（头注释 :9-11；宿主侧产出点 `src/kernel/ipc_bridge.cpp:78-88`）。

### 1.6 注入方式与已知限制

- 脚本**不自动注入业务页面**：`fns init` 把它写为应用工程的 `frontend/fns-ipc.js`，由应用入口 import（`tools/cli/src/templates.cpp:7`、`docs/getting-started.md:152`）；框架内嵌 about 页直接内联使用（`src/kernel/about_page.cpp:361`、`src/kernel/about.cpp:8`）。
- 已知限制：无消息重放——冷启动期间页面尚未注册监听时，`deep_link.opened` / `instance.forwarded` 等事件会静默丢失（`docs/external-events.md:34`）。
- `invoke` 本身透传原始文本；`fns gen bindings` 生成的 TS 绑定对非 string 返回值自动 `JSON.parse`（见 [05 cmdgen](05-cmdgen.md)）。

## 2. npm 包 `@fenestra-js/client`（`packages/fenestra-client/`）

纯 JS + TypeScript 类型声明、**无原生绑定**的官方前端包（`package.json`：type=module、sideEffects=false、当前版本 0.1.1），是 `fns gen bindings` 生成物的运行时依赖。布局：`index.js`（实现）+ `index.d.ts`（纯类型）+ `README.md`。

导出（`index.js:26-201`）：

- `invoke<T = string>(method, payload?, { signal }?)`：对 `window.__fns.invoke` 的 Promise 化封装。**始终 resolve 原始响应文本，不做运行时校验/转换**——生成绑定已对非 string 返回值自动 `JSON.parse`，绕过绑定直接用本函数仍需自行转换（`index.d.ts:33-47` 注释明确）。reject `FenestraError`：`cancelled→AbortError`、`timed_out→TimeoutError`、其余为带 `code` 的 Error，错误信封 `detail` 非空时用作 `message`。
- `onEvent(handler)`：订阅内核事件，**返回取消订阅函数**（比 `window.__fns.onEvent` 多一步退订）。
- `client()`：返回宿主桥 `FnsBridge` 原始对象。
- `messageBox / confirm / ask`：基于内置命令的对话框便捷封装。

类型面（`index.d.ts`）：`FenestraErrorCode` 枚举了线格式全部标准错误码（`bad_request / invalid_argument / not_found / forbidden / not_supported / wrong_thread / conflict / failed / cancelled / timed_out`，与 `status_name()` + 执行器扩展码一一对应，见 [02 内核 §6](02-kernel.md)）。

## 3. 端到端调用时序（页面 ↔ C++ 命令）

```
页面 greet("x") ──TS 绑定 JSON.stringify──▶ window.__fns.invoke
  │  buildFrame(Invoke, id, "greet", payload) → Base64
  ▼
nativePost → WebView 文本通道
  ▼
KernelIpcBridge::handle (src/kernel/ipc_bridge.cpp:124)
  base64_decode → ipc::decode → 能力检查(CapabilityPolicy) → CommandRegistry
  ▼
CommandExecutor：sync_ok 命令留在 IPC/UI 线程；默认投递 worker 线程池
  ▼（Pending → Running → Responded/Failed/Cancelled/TimedOut 状态机）
Response/Error 帧 → send_frame(:276-291) → encode → Base64 → post_text
  ▼
页面 pending[id] 结算（resolve 文本 / reject errorFor(code)）
```
