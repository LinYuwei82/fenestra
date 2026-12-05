# Frontend IPC Client and npm Package

> Source locations: `include/fns/frontend/ipc_client.h` (the JS client injected into pages), `packages/fenestra-client/` (npm package). Protocol details in [03 IPC frame protocol](03-ipc-protocol.md).

## 1. The `window.__fns` injection script (`include/fns/frontend/ipc_client.h`)

A **self-contained JS string constant** (`kIpcClientJs`) maintained inside a C++ header, keeping the frontend and backend frame protocols evolving in lockstep within one repo.

### 1.1 Public API (:217-258)

| API | Behavior | Line |
| ---- | ---- | ---- |
| `invoke(method, payload, { signal }) → Promise<string>` | auto-increments an `id`, registers into the pending table, builds and sends an Invoke frame; non-string payloads are `JSON.stringify`'d (`undefined→null`); **returns the raw result text** | :220-251 (`nextId=1` :119) |
| `onEvent(handler)` | appends an event listener; Event frames (type=3) broadcast `(method, payload)` | :252-254 (dispatch :199-203) |
| `_receive(raw)` | native injection entry: WKWebView/WebKitGTK hosts eval `window.__fns._receive('...')` which calls it | :256 → `dispatch` :173-204 |

### 1.2 AbortSignal cancellation

- A signal that is already aborted: rejects directly (:229).
- On abort: remove the pending entry → send the host a `Cancel` frame (type=5, empty payload) → reject with `AbortError` (:229-248).

### 1.3 Error mapping `errorFor` (:148-171)

Parses the Error frame payload's `{"code","detail"}` envelope (legacy bare strings also accepted):

- `cancelled` → `DOMException AbortError`
- `timed_out` → `DOMException TimeoutError`
- everything else (`invalid_argument` / `not_found` / `forbidden` / `not_supported` / `wrong_thread` / `conflict` / `failed` / `bad_request`) → a plain `Error` with a `code` property attached (comment :142-147)

### 1.4 Frame building and transport adapters

- `buildFrame` (:81-96): 20-byte little-endian header aligned field by field with the `include/fns/ipc/frame.h` layout (magic `0x31534e46`, version=1, flags always 0); `utf8Encode` (:52-79).
- `toBase64` / `fromBase64` (:17-50): same alphabet as the C++ `src/ipc/base64.cpp`, with `=` padding.
- `nativePost` (:207-215): `chrome.webview` present → `postMessage(text)` (WebView2); otherwise `window.webkit.messageHandlers.fns.postMessage(text)` (WKWebView / WebKitGTK).
- Inbound-frame listener: under WebView2, `chrome.webview.addEventListener("message", dispatch)` (:260-264); on mac/linux the host evals `_receive` to deliver.

### 1.5 Diagnostic events

Besides kernel/plugin events, the page also receives diagnostic Event frames: `navigation.intercepted` / `csp.violated` / `asset.miss`, payload `{"url","reason","hint"?}` (header comment :9-11; host-side production points `src/kernel/ipc_bridge.cpp:78-88`).

### 1.6 Injection method and known limitations

- The script is **not auto-injected into business pages**: `fns init` writes it as the app project's `frontend/fns-ipc.js`, imported by the app entry (`tools/cli/src/templates.cpp:7`, `docs/getting-started.md:152`); the framework's built-in about page inlines it directly (`src/kernel/about_page.cpp:361`, `src/kernel/about.cpp:8`).
- Known limitation: no message replay — during cold start, before the page registers its listener, events such as `deep_link.opened` / `instance.forwarded` are silently dropped (`docs/external-events.md:34`).
- `invoke` itself passes raw text through; the TS bindings from `fns gen bindings` auto-`JSON.parse` non-string return values (see [05 cmdgen](05-cmdgen.md)).

## 2. npm package `@fenestra-js/client` (`packages/fenestra-client/`)

The official frontend package in pure JS + TypeScript declarations with **no native bindings** (`package.json`: type=module, sideEffects=false, current version 0.1.1); it is the runtime dependency of `fns gen bindings` output. Layout: `index.js` (implementation) + `index.d.ts` (types only) + `README.md`.

Exports (`index.js:26-201`):

- `invoke<T = string>(method, payload?, { signal }?)`: a Promise wrapper over `window.__fns.invoke`. **Always resolves with the raw response text, doing no runtime validation/conversion** — generated bindings already auto-`JSON.parse` non-string returns; bypassing the bindings and using this function directly means converting yourself (explicit in the `index.d.ts:33-47` comments). Rejects `FenestraError`: `cancelled→AbortError`, `timed_out→TimeoutError`, others an Error carrying `code`; when the error envelope's `detail` is non-empty it is used as `message`.
- `onEvent(handler)`: subscribes to kernel events and **returns an unsubscribe function** (one step more than `window.__fns.onEvent`).
- `client()`: returns the raw host-bridge `FnsBridge` object.
- `messageBox / confirm / ask`: dialog conveniences built on the built-in commands.

Type surface (`index.d.ts`): `FenestraErrorCode` enumerates all standard wire-format error codes (`bad_request / invalid_argument / not_found / forbidden / not_supported / wrong_thread / conflict / failed / cancelled / timed_out`, a one-to-one match with `status_name()` + executor extension codes, see [02 Kernel §6](02-kernel.md)).

## 3. End-to-end invocation sequence (page ↔ C++ command)

```
page greet("x") ──TS binding JSON.stringify──▶ window.__fns.invoke
  │  buildFrame(Invoke, id, "greet", payload) → Base64
  ▼
nativePost → WebView text channel
  ▼
KernelIpcBridge::handle (src/kernel/ipc_bridge.cpp:124)
  base64_decode → ipc::decode → capability check (CapabilityPolicy) → CommandRegistry
  ▼
CommandExecutor: sync_ok commands stay on the IPC/UI thread; default = submit to the worker pool
  ▼ (Pending → Running → Responded/Failed/Cancelled/TimedOut state machine)
Response/Error frame → send_frame(:276-291) → encode → Base64 → post_text
  ▼
page pending[id] settles (resolve text / reject errorFor(code))
```
