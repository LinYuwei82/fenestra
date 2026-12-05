# IPC Frame Protocol and Channels

> Source locations: `include/fns/ipc/` (protocol definitions), `src/ipc/` (codec implementation), `src/kernel/ipc_bridge.cpp` (WebView bridge), `include/fns/frontend/ipc_client.h` (the JS-side counterpart).

Fenestra's frontend-backend communication is based on its own **compact binary frame protocol** ("FNS1"). Binary frames are carried as Base64 text over the system WebView's message channel; the same frame protocol is also reused by the plugin-host inter-process protocol.

## 1. Frame byte layout

20-byte fixed header + variable-length method + variable-length payload, all fields little-endian (`include/fns/ipc/frame.h:30-39`). The codec reads/writes field by field and **does not depend on the struct's memory layout**; `FrameHeader` is only a mirror description of the layout.

| Offset | Length | Field | Description | Write site |
| ---- | ---- | ---- | ---- | ---- |
| 0 | 4 | magic | `kMagic = 0x31534E46`, in-memory bytes are `"FNS1"` | `src/ipc/frame_codec.cpp:72` |
| 4 | 1 | version | protocol major version, currently `kVersion = 1` | `:73` |
| 5 | 1 | type | `FrameType` enum value | `:74` |
| 6 | 2 | flags | reserved bits (see below) | `:75` |
| 8 | 4 | id | request correlation id; 0 for Event frames | `:76` |
| 12 | 4 | method_len | UTF-8 byte count of method name/event topic | `:77` |
| 16 | 4 | payload_len | payload byte count | `:78` |
| 20 | var | method | method name / event topic | `:80-82` |
| 20+n | var | payload | JSON or binary | `:83-85` |

Key constants (`include/fns/ipc/frame.h:9-12`):

- `kMagic = 0x31534E46u`, `kVersion = 1`
- `kMaxFrame = 64 MiB` — per-frame cap
- `kHeaderSize = 20`

## 2. Enums

### FrameType (`frame.h:14-21`)

| Value | Name | Purpose |
| ---- | ---- | ---- |
| 1 | `Invoke` | frontend → host: invoke a command |
| 2 | `Response` | host → frontend: successful command reply |
| 3 | `Event` | host → frontend: kernel/plugin events, diagnostic events |
| 4 | `Error` | host → frontend: structured error |
| 5 | `Cancel` | frontend → host: cancel an in-flight request by id |
| 6 | `Hello` | plugin-host process readiness handshake (not over the WebView channel) |

`valid_type` requires the value to be in `[1,6]` (`src/ipc/frame_codec.cpp:39-42`).

### FrameFlags (`frame.h:23-28`)

`kCompressed=1<<0`, `kBinary=1<<1`, `kOneWay=1<<2`, `kChunked=1<<3`. All are currently **reserved bits**: the codec only passes them through, compression/chunking semantics are unimplemented; the JS side always writes `flags=0`.

## 3. Codec API (`include/fns/ipc/frame_codec.h`)

```cpp
struct FrameView {            // zero-copy view into the input buffer :15-21
    FrameType type; std::uint16_t flags; std::uint32_t id;
    std::string_view method; std::span<const std::byte> payload;
};
std::size_t encoded_size(const FrameView&) noexcept;                            // :23
std::expected<std::size_t, Error> encode(std::span<std::byte>, const FrameView&); // :26
std::expected<FrameView, Error>   decode(std::span<const std::byte>);             // :29
```

Rejection paths (an error means recovery; hot paths avoid exceptions):

- `encode` (`src/ipc/frame_codec.cpp:55-69`): a single field or total length > `kMaxFrame` → `FrameTooLarge`; beyond u32 expressible range → `FrameTooLarge("length overflow")`; output buffer too small → `BufferTooSmall`.
- `decode` (`:90-125`), checked in order: fewer than 20 bytes → `Truncated`; magic mismatch → `BadMagic`; version ≠ 1 → `UnsupportedVersion`; out-of-range type → `InvalidType`; declared length over 64 MiB → `FrameTooLarge`; declared length beyond the actual buffer → `Truncated`.

## 4. Error model (`include/fns/ipc/error.h`)

```cpp
enum class Errc : std::uint8_t {   // :8-16
    None, BufferTooSmall, BadMagic, UnsupportedVersion,
    InvalidType, FrameTooLarge, Truncated,
};
struct Error { Errc code; std::string_view message; };  // :18-21
constexpr std::string_view to_string(Errc);              // :23-34, lowercase phrases
```

Business-layer errors (unregistered command, capability denial, etc.) do not use `Errc`; instead the Error frame carries a JSON envelope `{"code","detail"}` (`detail` follows the three-element rule "what happened + which exact value + which config field to change", uniformly produced by `Diagnostic`); legacy bare code strings are also accepted (`src/kernel/plugin_host_internal.h:37-59`).

## 5. Base64 transport (`include/fns/ipc/base64.h` + `src/ipc/base64.cpp`)

The WebView message channel is text, so binary frames are carried as **standard Base64 (with `=` padding)** text (`base64.h:12`).

- `std::string base64_encode(std::span<const std::byte>)` (`base64.cpp:34-66`)
- `std::optional<std::vector<std::byte>> base64_decode(std::string_view)` (`:68-106`): returns `nullopt` when the length is not a multiple of 4, a character is outside the alphabet, or `=` appears in a non-final group.

The JS-side `toBase64/fromBase64` uses the same alphabet and padding rules (`include/fns/frontend/ipc_client.h:17-50`).

## 6. Two major consumers

### 6.1 WebView kernel bridge (page ↔ host)

`KernelIpcBridge` in `src/kernel/ipc_bridge.cpp`:

- **Inbound** `handle()`: `base64_decode` first, then `decode`; only `Invoke` frames are accepted, `Cancel` frames route to `executor_->cancel(id)`, every other type is `reject()`ed with a `bad_request` envelope (`:124-147, 268-272`).
- **Outbound** `send_frame()`: `encode` → Base64 → `webview_.post_text()` (`:276-291`).
- Events (including diagnostic events `navigation.intercepted` / `csp.violated` / `asset.miss`) go out as Event frames uniformly through `emit_diagnostic` (`:67-110, 78-88`).

Full chain: page `invoke` → Base64 text → host decode → command registry + capability check → worker pool or synchronous execution → Response/Error frame → `post_text(Base64)` → page Promise settles. See [02 Kernel layer](02-kernel.md) and [09 Frontend client](09-frontend-client.md).

### 6.2 Plugin-host process protocol (socketpair binary stream)

Between the host and plugin child processes the protocol runs as **raw binary frames** (no Base64): `OwnedFrame` / `FrameReader` in `src/kernel/plugin_host_io.h` do incremental framing (`:23-30`); the `Hello` frame is only for the readiness handshake (`src/kernel/plugin_host_internal.h:134`). See [07 Plugin host](07-plugin-host.md).

## 7. Platform message-channel adaptation

Frame text is sent/received over different channels on the three WebView engines, but the bridge layer is transparent to that (`WebView::post_text` / on_message abstraction):

| Direction | Windows (WebView2) | macOS (WKWebView) | Linux (WebKitGTK) |
| ---- | ---- | ---- | ---- |
| page→host | `add_WebMessageReceived` (`src/platform/windows/webview2_csp.h:34-63`) | `addScriptMessageHandler name:@"fns"` (`src/platform/macos/cocoa_webview.mm:31`) | `register_script_message_handler("fns")` (`src/platform/linux/x11_webview.cpp:17-18`) |
| host→page | `PostWebMessageAsString` (`src/platform/windows/win32_webview.cpp:122-125`) | eval `window.__fns._receive('<literal>')` (`cocoa_webview.mm:126-129`) | same eval style (`x11_webview.cpp:78-80`) |
