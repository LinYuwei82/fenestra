# IPC 帧协议与通道

> 源码位置：`include/fns/ipc/`（协议定义）、`src/ipc/`（编解码实现）、`src/kernel/ipc_bridge.cpp`（WebView 桥）、`include/fns/frontend/ipc_client.h`（JS 侧对端）。

Fenestra 的前后端通信基于一套自有的**紧凑二进制帧协议**（"FNS1"）。二进制帧经 Base64 文本承载于系统 WebView 的消息通道上；同一帧协议也被插件宿主进程间协议复用。

## 1. 帧字节布局

20 字节定长头 + 变长 method + 变长 payload，全部字段小端序（`include/fns/ipc/frame.h:30-39`）。编解码逐字段读写，**不依赖结构体内存布局**；`FrameHeader` 只是布局的镜像描述。

| 偏移 | 长度 | 字段 | 说明 | 写入点 |
| ---- | ---- | ---- | ---- | ---- |
| 0 | 4 | magic | `kMagic = 0x31534E46`，内存字节即 `"FNS1"` | `src/ipc/frame_codec.cpp:72` |
| 4 | 1 | version | 协议主版本，当前 `kVersion = 1` | `:73` |
| 5 | 1 | type | `FrameType` 枚举值 | `:74` |
| 6 | 2 | flags | 保留位（见下） | `:75` |
| 8 | 4 | id | 请求关联 id；Event 帧为 0 | `:76` |
| 12 | 4 | method_len | 方法名/事件主题 UTF-8 字节数 | `:77` |
| 16 | 4 | payload_len | 载荷字节数 | `:78` |
| 20 | 变长 | method | 方法名 / 事件主题 | `:80-82` |
| 20+n | 变长 | payload | JSON 或二进制 | `:83-85` |

关键常量（`include/fns/ipc/frame.h:9-12`）：

- `kMagic = 0x31534E46u`、`kVersion = 1`
- `kMaxFrame = 64 MiB` —— 单帧上限
- `kHeaderSize = 20`

## 2. 枚举

### FrameType（`frame.h:14-21`）

| 值 | 名称 | 用途 |
| ---- | ---- | ---- |
| 1 | `Invoke` | 前端 → 宿主：调用命令 |
| 2 | `Response` | 宿主 → 前端：命令成功应答 |
| 3 | `Event` | 宿主 → 前端：内核/插件事件、诊断事件 |
| 4 | `Error` | 宿主 → 前端：结构化错误 |
| 5 | `Cancel` | 前端 → 宿主：按 id 取消在途请求 |
| 6 | `Hello` | 插件宿主进程就绪握手（不走 WebView 通道） |

合法类型判定 `valid_type` 要求值在 `[1,6]`（`src/ipc/frame_codec.cpp:39-42`）。

### FrameFlags（`frame.h:23-28`）

`kCompressed=1<<0`、`kBinary=1<<1`、`kOneWay=1<<2`、`kChunked=1<<3`。当前均为**保留位**：编解码只透传，未实现压缩/分片语义；JS 侧恒写 `flags=0`。

## 3. 编解码 API（`include/fns/ipc/frame_codec.h`）

```cpp
struct FrameView {            // 零拷贝视图，指向输入缓冲 :15-21
    FrameType type; std::uint16_t flags; std::uint32_t id;
    std::string_view method; std::span<const std::byte> payload;
};
std::size_t encoded_size(const FrameView&) noexcept;                            // :23
std::expected<std::size_t, Error> encode(std::span<std::byte>, const FrameView&); // :26
std::expected<FrameView, Error>   decode(std::span<const std::byte>);             // :29
```

拒绝路径（错误即恢复，热路径不用异常）：

- `encode`（`src/ipc/frame_codec.cpp:55-69`）：单字段或总长 > `kMaxFrame` → `FrameTooLarge`；超过 u32 表达范围 → `FrameTooLarge("length overflow")`；输出缓冲不足 → `BufferTooSmall`。
- `decode`（`:90-125`），按顺序校验：不足 20 字节 → `Truncated`；magic 不符 → `BadMagic`；版本 ≠ 1 → `UnsupportedVersion`；type 越界 → `InvalidType`；声明长度超 64 MiB → `FrameTooLarge`；声明长度超出实际缓冲 → `Truncated`。

## 4. 错误模型（`include/fns/ipc/error.h`）

```cpp
enum class Errc : std::uint8_t {   // :8-16
    None, BufferTooSmall, BadMagic, UnsupportedVersion,
    InvalidType, FrameTooLarge, Truncated,
};
struct Error { Errc code; std::string_view message; };  // :18-21
constexpr std::string_view to_string(Errc);              // :23-34，小写短语
```

业务层错误（命令未注册、能力拒绝等）不用 `Errc`，而是 Error 帧携带 JSON 信封 `{"code","detail"}`（`detail` 遵循"发生了什么 + 具体哪个值 + 改哪个配置字段"三要素，由 `Diagnostic` 统一产出）；同时兼容旧版裸 code 字符串（`src/kernel/plugin_host_internal.h:37-59`）。

## 5. Base64 承载（`include/fns/ipc/base64.h` + `src/ipc/base64.cpp`）

WebView 消息通道是文本通道，二进制帧以**标准 Base64（含 `=` 填充）**文本承载（`base64.h:12`）。

- `std::string base64_encode(std::span<const std::byte>)`（`base64.cpp:34-66`）
- `std::optional<std::vector<std::byte>> base64_decode(std::string_view)`（`:68-106`）：长度非 4 的倍数、字符越表、非末组出现 `=` 均返回 `nullopt`。

JS 侧 `toBase64/fromBase64` 使用同一字母表与填充规则（`include/fns/frontend/ipc_client.h:17-50`）。

## 6. 两大消费者

### 6.1 WebView 内核桥（页面 ↔ 宿主）

`src/kernel/ipc_bridge.cpp` 中的 `KernelIpcBridge`：

- **入向** `handle()`：先 `base64_decode` 再 `decode`；只接受 `Invoke` 帧，`Cancel` 帧转 `executor_->cancel(id)`，其余类型一律 `reject()` 回 `bad_request` 信封（`:124-147, 268-272`）。
- **出向** `send_frame()`：`encode` → Base64 → `webview_.post_text()`（`:276-291`）。
- 事件（含诊断事件 `navigation.intercepted` / `csp.violated` / `asset.miss`）经 `emit_diagnostic` 统一走 Event 帧回传（`:67-110, 78-88`）。

完整链路：页面 `invoke` → Base64 文本 → 宿主解码 → 命令注册表 + 能力检查 → Worker 线程池或同步执行 → Response/Error 帧 → `post_text(Base64)` → 页面 Promise 结算。详见 [02 内核层](02-kernel.md) 与 [09 前端客户端](09-frontend-client.md)。

### 6.2 插件宿主进程协议（socketpair 二进制流）

宿主与插件子进程之间直接走**裸二进制帧**（无 Base64）：`src/kernel/plugin_host_io.h` 的 `OwnedFrame` / `FrameReader` 做增量分帧（`:23-30`）；`Hello` 帧仅用于就绪握手（`src/kernel/plugin_host_internal.h:134`）。详见 [07 插件宿主](07-plugin-host.md)。

## 7. 平台消息通道适配

帧文本在三种 WebView 引擎上的收发通道不同，但对桥层透明（`WebView::post_text` / on_message 抽象）：

| 方向 | Windows (WebView2) | macOS (WKWebView) | Linux (WebKitGTK) |
| ---- | ---- | ---- | ---- |
| 页面→宿主 | `add_WebMessageReceived`（`src/platform/windows/webview2_csp.h:34-63`） | `addScriptMessageHandler name:@"fns"`（`src/platform/macos/cocoa_webview.mm:31`） | `register_script_message_handler("fns")`（`src/platform/linux/x11_webview.cpp:17-18`） |
| 宿主→页面 | `PostWebMessageAsString`（`src/platform/windows/win32_webview.cpp:122-125`） | eval `window.__fns._receive('<literal>')`（`cocoa_webview.mm:126-129`） | 同款 eval（`x11_webview.cpp:78-80`） |
