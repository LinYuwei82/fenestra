# Fenestra 上手教程

本教程从零开始，带你构建 Fenestra CLI、创建第一个应用、写一个 C++ 命令、在前端调用它，最后完成开发态热更新与生产构建。全程约半小时。

完成后你会得到一个窗口应用：页面上的按钮调用 C++ 命令并显示返回值，前端改动可热更新，前端资源默认内嵌进可执行文件。Windows 分发时还需带上构建后复制到同目录的 `WebView2Loader.dll`，并确保系统装有 WebView2 Runtime。

## 1. 环境准备

通用要求：

| 工具 | 版本 | 用途 |
| ---- | ---- | ---- |
| CMake | ≥ 3.28 | 构建框架与应用 |
| C++ 编译器 | 支持 C++23（MSVC 2022 / Clang 16+ / GCC 13+） | 编译内核 |
| Node.js + npm | ≥ 20 | Vue / React 模板与内置 Vite HMR |
| Git | 任意较新版本 | 获取仓库 |

平台额外依赖：

- **Windows**：安装 Visual Studio 2022，并勾选「使用 C++ 的桌面开发」；系统需具备 WebView2 Runtime（Windows 11 自带，Windows 10 可装 Evergreen Runtime）。
- **macOS**：`xcode-select --install` 安装命令行工具。
- **Linux（Debian/Ubuntu）**：

  ```bash
  sudo apt-get install -y build-essential cmake pkg-config \
    libgtk-3-dev libwebkit2gtk-4.1-dev libsecret-1-dev libzstd-dev
  ```

`plain` 模板不依赖 Node.js；Vue / React 模板与 `fns dev` 的 Vite 热更新需要 Node.js。

## 2. 构建框架，拿到 fns CLI

```powershell
git clone https://github.com/LinYuwei82/fenestra.git
cd fenestra

cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel

# 把 CLI 加入当前终端 PATH
$env:Path += ";$PWD\build\Release"
fns
```

macOS / Linux：

```bash
git clone https://github.com/LinYuwei82/fenestra.git
cd fenestra

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel

export PATH="$PWD/build:$PATH"
fns
```

`fns` 不带参数会打印用法：`init / embed / gen bindings / build / dev`。

记下框架仓库的绝对路径，后面的应用构建需要环境变量 `FENESTRA_ROOT` 指向它：

```powershell
$env:FENESTRA_ROOT = "D:\tools\fenestra"
```

```bash
export FENESTRA_ROOT="$HOME/tools/fenestra"
```

## 3. 创建第一个应用

```powershell
fns init hello-fns --template vue
```

可选模板：

| 模板 | 说明 |
| ---- | ---- |
| `plain` | 原生 HTML/CSS/JS，无构建步骤 |
| `vue` / `vue-ts` | Vue 3 + Vite（JavaScript / TypeScript） |
| `react` / `react-ts` | React + Vite（JavaScript / TypeScript） |
| `vanilla-ts` | Vite + TypeScript，无框架 |
| `svelte` | Svelte 5 + Vite |
| `solid` | Solid + Vite |

Vue / React 模板需要先安装依赖并产出 `frontend/dist`，`fns build` 会优先嵌入该目录。以下命令回到 `hello-fns` 项目根目录执行：

```powershell
cd hello-fns\frontend
npm install
npm run build
cd ..
```

`fns init` 不止生成空壳：它同时写入了示例命令（`src/commands.h/.cpp`）、生成物（C++ 注册表在 `generated/`，TypeScript 绑定在 `frontend/src/generated/`）与全部接线。在 `hello-fns` 根目录执行 `fns build`（或在其父目录执行 `fns build --dir hello-fns`）即可构建。下面拆解这套命令是怎么工作的。

## 4. 写第一个命令

打开 `fns init` 生成的 `hello-fns/src/commands.h`——用 `FNS_COMMAND` 标注的函数就是暴露给前端的命令：

```cpp
#pragma once
#include <string>

#ifndef FNS_COMMAND
#define FNS_COMMAND
#endif

FNS_COMMAND
std::string greet(const std::string& name);
```

对应的实现在 `hello-fns/src/commands.cpp`：

```cpp
#include "commands.h"

std::string greet(const std::string& name) { return "Hello, " + name + "!"; }
```

以下命令均在 `hello-fns` 项目根目录执行。注册表与 TypeScript 声明在 `fns init` 时已自动生成；以后修改 `commands.h` 再手动重新生成：

```powershell
fns gen bindings src\commands.h generated --ts-out frontend\src\generated
```

```bash
fns gen bindings src/commands.h generated --ts-out frontend/src/generated
```

输出：

- `generated/command_registry.gen.cpp`：命令适配器与 `fns::gen::register_commands`；
- `frontend/src/generated/bindings.gen.ts`：类型化前端函数，内部调用 `@fenestra-js/client` 的 `invoke`。

TypeScript 绑定落在 `frontend/src/generated` 内，前端代码可用相对路径直接引用；省略 `--ts-out` 时默认仍与注册表同目录（便于框架仓库自身校验生成物）。

生成器按**参数名**映射 JSON 字段，所以前端要传 `{"name": "..."}`；默认能力名为 `app.greet`。

`bindings.gen.ts` 依赖 npm 包 `@fenestra-js/client`（框架仓库内位于 `packages/fenestra-client`，纯 JS + TypeScript 类型，无原生绑定）。当前 `fns init` 已把该包写入所有模板的 `frontend/package.json`，版本范围跟随内核的稳定 `major.minor.patch`（当前为 `^0.1.0`）；进入 `frontend` 执行 `npm install` 后即可直接 import，无需再手动添加依赖。

旧项目若缺少该依赖，可在 `hello-fns/frontend` 中执行：

```powershell
npm install @fenestra-js/client
```

若需要与当前框架工作树中的客户端源码完全同步（例如使用尚未发布的新 API），把 `FENESTRA_ROOT` 替换为实际路径后改用本地包：

```powershell
npm install "$env:FENESTRA_ROOT\packages\fenestra-client"
```

```bash
npm install "$FENESTRA_ROOT/packages/fenestra-client"
```

如果直接使用模板自带的 `window.__fns` 和 `fns-ipc.js`，则不需要 import 这个 npm 包；但生成的 `bindings.gen.ts` 仍依赖它。

```ts
// frontend/src/App.ts（与 generated/ 同级）
import { greet } from "./generated/bindings.gen";

const text = await greet("Fenestra"); // 类型为 Promise<string>；greet 的运行时结果也是普通文本
```

**泛型不等于运行时转换。** 原生客户端对成功响应直接 resolve 原始 payload，不执行 `JSON.parse`。`greet` 这类字符串返回值已经去掉外层引号，可以直接显示；数字、布尔和结构化结果即使在 `bindings.gen.ts` 中被声明为 `Promise<number>`、`Promise<boolean>` 或某个接口，运行时也仍是 JSON 文本，需要显式转换：

```ts
import { invoke } from "@fenestra-js/client";

const count = Number(await invoke<string>("counter.value"));
const enabled = JSON.parse(await invoke<string>("feature.enabled")) as boolean;
// fs.stat 需已注册、授权，且 path 位于 FsOptions::roots 内。
const info = JSON.parse(await invoke<string>("fs.stat", { path: "README.md" })) as {
  path: string;
  type: "file" | "dir" | "other" | "none";
  size: number;
};
```

当前代码生成器对复杂类型的支持边界如下，不符合的形态**生成期就会拒绝**：`Value::View::require<T>` 直接支持的参数只有 `std::string / int / bool / double`（结构体参数需在本头文件声明并自行特化 `fns::Codec<T>`）；返回值支持 `std::string` / `std::string_view` / `bool` / 32 位内整型 / `double`（float 可转换）/ **64 位整型**（含 `std::size_t`，帧文本为带引号 JSON 串、TS 映射 `string` 保精度）/ **本头文件已声明的 struct**（字段支持窄标量、64 位组、bool、浮点、嵌套 struct、`vector`、`optional`、`map<std::string, …>`；生成器聚合序列化，绑定自动 `JSON.parse`）及其 `std::expected<T, fns::Error>` 形态。`void`、顶层容器/`optional`、`long`/`unsigned long`、未声明结构体与矩阵外字段会连同具体命令、类型和修法逐条报错，且不产出任何文件。第一个命令建议用上述标量类型，完整口径见 [API 参考](api.md) 的「命令运行时」与[命令序列化设计](cmdgen-serialization.md)。

### 4.1 命令上下文：不再需要全局 Runtime 指针

把 `fns::kernel::CommandContext` 声明为**首位参数**，cmdgen 会在调用时自动注入——它不进 payload、不出现在 TS 绑定里，`FNS_COMMAND_ARGS` 里也不用声明任何东西：

```cpp
#include <fns/kernel/command.h>

FNS_COMMAND
bool set_title(fns::kernel::CommandContext ctx, const std::string& title);
```

上下文里有三样东西：`ctx.runtime`（宿主 `Runtime*`，创建它的 `Runtime` 构造时已挂载，触碰窗口、对话框等平台能力经它走）、`ctx.window_index`（本次调用的来源窗口，省略时继承外层）与 `ctx.cancel`（协作式取消令牌，前端 `AbortSignal` 中止或超时后 `stop_requested()` 为真，长循环应周期性检查提前退出）。没有上下文需求就别写这个参数——两种签名共存，按需选择。

### 4.2 超时与交互式命令

Worker 命令默认 `timeout_ms = 30000` 后回 `timed_out` 错误。等待用户应答的命令（文件对话框、许可证输入等）用 `interactive` 属性豁免超时——晚到的成功结果照常回包，用户随时取消仍经 Cancel 帧送达 `ctx.cancel`：

```cpp
FNS_COMMAND_ARGS(interactive = true, thread = "worker")
std::string pick_export_path(fns::kernel::CommandContext ctx, const std::string& kind);
```

`FNS_COMMAND_ARGS` 只认 `thread` / `capability` / `timeout_ms` / `sync_ok` / `interactive` 五个键，写错名字会在生成期直接报错而不是静默失效。

需要取消或超时时，直接使用包的 `invoke` 并传 `AbortSignal`（`fns gen bindings` 生成的每个函数也都接受末位 `signal` 参数）：

```ts
import { invoke } from "@fenestra-js/client";

const controller = new AbortController();
const task = invoke<string>("report.export", { format: "pdf" }, { signal: controller.signal });
controller.abort(); // Promise 以 AbortError 拒绝，内核丢弃结果
```

## 5. 接线：注册命令并注入前端客户端

命令注册、资源生成、前端 IPC 注入，以及 Windows 的 `WebView2Loader.dll` 复制和 GUI 子系统设置，均已由当前 `fns init` 准备；下面解释具体接线，供手工增改、旧项目升级或排查时参考。

### 5.1 把生成物加入构建

编辑 `hello-fns/CMakeLists.txt`：

```cmake
add_executable(hello-fns
    src/main.cpp
    src/commands.cpp
    generated/assets.gen.cpp
    generated/command_registry.gen.cpp)

# 生成的 command_registry.gen.cpp 会 #include "commands.h"
target_include_directories(hello-fns PRIVATE src)
target_link_libraries(hello-fns PRIVATE fns_kernel fns_platform)

if(WIN32)
    # 链接 fns_platform 不会自动复制 DLL；这两个函数由 Fenestra 顶层 CMake 提供。
    fns_copy_webview2_loader(hello-fns)
    # 使用 WIN32 子系统并保留标准 main 入口，避免启动时出现控制台黑窗。
    fns_make_gui_app(hello-fns)
endif()
```

当前 `fns init` 生成的 CMake 已包含上述 `WIN32` 接线。旧项目若没有，需要手动补上并重新运行 CMake 配置；否则 Windows 上可能缺少 `WebView2Loader.dll`，或启动时附带控制台窗口。这两个函数是客户端应用需要显式调用的约定，不是链接目标的自动副作用。

### 5.2 在 main.cpp 中注册命令

命令必须在 `initialize()` 之前注册，否则页面首帧的调用可能落空；能力默认拒绝，还需要显式放行：

```cpp
#include <memory>
#include <utility>

#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"

namespace fns::gen {
std::unique_ptr<::fns::kernel::AssetProvider> make_embedded_assets();
void register_commands(::fns::kernel::CommandRegistry& registry);
}

int main() {
    fns::kernel::RuntimeConfig config;
    config.window.title = "hello-fns";
    config.asset_provider = fns::gen::make_embedded_assets();
    config.start_url = "app://localhost/index.html";

#if defined(_WIN32)
    auto platform = fns::kernel::make_win32_platform();
#elif defined(__APPLE__)
    auto platform = fns::kernel::make_cocoa_platform();
#else
    auto platform = fns::kernel::make_x11_platform();
#endif

    fns::kernel::Runtime runtime(config, std::move(platform));
    fns::gen::register_commands(runtime.commands());
    runtime.security().allow("app.greet");

    if (!runtime.initialize()) {
        return 1;
    }
    return runtime.run();
}
```

### 5.3 让页面拿到 `window.__fns`

前端客户端是一段自包含脚本，源码在框架仓库的 `include/fns/frontend/ipc_client.h` 中（常量 `kIpcClientJs`）。`fns init` 已把它写为 `frontend/fns-ipc.js`（Vite 模板是 `frontend/src/fns-ipc.js`）并在入口处导入：

```js
import "./fns-ipc.js";
import { createApp } from "vue";
import App from "./App.vue";

createApp(App).mount("#app");
```

脚本会定义 `window.__fns.invoke(method, payload)` 与 `window.__fns.onEvent(handler)`，并把调用封装成 Promise。

## 6. 前端调用命令

`fns init` 的前端模板（plain 的 `app.js`、Vite 模板的 `App` 组件）已包含调用示例。以 vue 模板的 `frontend/src/App.vue` 为例：

```vue
<script setup>
import { ref } from "vue";

const reply = ref("尚未调用");

async function callNative() {
  reply.value = await window.__fns.invoke("greet", { name: "Fenestra" });
}
</script>

<template>
  <main>
    <h1>hello-fns</h1>
    <button @click="callNative">调用 C++ 命令</button>
    <p>{{ reply }}</p>
  </main>
</template>

<style>
main { font-family: system-ui, sans-serif; margin: 3rem; }
</style>
```

重新执行 `npm run build`（或直接进入下一步的开发模式），点击按钮应显示 `Hello, Fenestra!`。

## 7. 开发态热更新（fns dev）

确保已经在 `hello-fns/frontend` 中执行过 `npm install`，然后在 `hello-fns` 项目根目录运行：

```powershell
fns dev
```

也可以在其父目录运行 `fns dev --dir hello-fns`。

`fns dev` 会：

1. 在 `frontend/` 下启动内置 Vite，只绑定 `127.0.0.1:5173`；
2. 注入 `FNS_DEV_SERVER_URL`，让应用加载 Vite 页面（HMR 生效）；
3. 构建并启动应用；退出应用时自动终止 Vite。

修改 `.vue`、`.js`、`.css` 后页面会热更新，无需重新嵌入资源。常用选项：

| 选项 | 作用 |
| ---- | ---- |
| `--port <n>` | 修改 Vite 端口 |
| `--host localhost` | 仍限回环地址，可写 `localhost` |
| `--strict-csp` | 开发态也使用生产 CSP，便于提前发现内联脚本等问题 |
| `--no-vite` | 不启动 Vite，回退到目录资源 + 文件变化自动重载 |

开发服务器**硬性禁止**绑定 `0.0.0.0` 或其他非回环地址，传入会直接报错退出；开发态 CSP 也只对回环地址放宽，生产构建始终使用严格策略。

## 8. 构建与打包

在 `hello-fns` 项目根目录生成前端产物，再嵌入并编译：

```powershell
cd frontend
npm run build
cd ..

fns build
```

在其父目录时，最后一条可写成 `fns build --dir hello-fns`。产物位于项目自己的构建目录：

- Windows：`hello-fns\build\Release\hello-fns.exe`，同目录还会复制 `WebView2Loader.dll`
- macOS / Linux：`hello-fns/build/hello-fns`（多配置生成器可能位于 `build/Release/`）

前端资源会以 zstd 压缩后嵌入可执行文件（压缩反而变大时自动存原样），应用业务前端不需要作为独立目录随包分发；但平台动态库、插件宿主和更新模块等可选产物仍需按实际启用情况一起分发。运行环境要求：

- Windows：WebView2 Runtime，以及同目录的 `WebView2Loader.dll`；
- Linux：`libwebkit2gtk-4.1` 等运行库；
- macOS：系统自带 WKWebView。

打包成压缩包即可分发。以下命令假设当前位于 `hello-fns` 的父目录：

```powershell
Compress-Archive -Path hello-fns\build\Release\hello-fns.exe, hello-fns\build\Release\WebView2Loader.dll -DestinationPath hello-fns-windows.zip
```

```bash
tar -czf hello-fns-linux.tar.gz -C hello-fns/build hello-fns
```

需要更细的控制时，在 `hello-fns` 根目录执行：

```powershell
fns embed frontend\dist generated\assets.gen.cpp  # Vite 模板嵌入构建后的 frontend/dist
fns embed frontend\dist generated\assets.gen.cpp --compress=none   # 仅本地调试：不压缩
```

`plain` 模板没有 `dist` 构建步骤，将输入目录换成 `frontend`。

发布资产与整条发布链用 CLI 一条龙，不必再手写打包脚本：`fns package --dir .` 出产物（zip 直出、mac DMG、CPack 转发的 nsis/msi/deb/appimage），`fns release --dir . --dry-run` 看计划表，`fns release --dir .` 执行（默认在写远端前停等确认，CI 用 `--yes`）。配置项在 `Fenestra.toml` 的 `[release]` 段，阶段链、断点续传与签名降级口径见 README「发布与代码签名」章。

## 9. 单实例、文件打开与深链接

编辑器、查看器类应用通常希望「双击文档不新开窗口，由已运行实例接手」。这三个能力可以一起接线：

```cpp
fns::kernel::RuntimeConfig config;
// 非空即启用单实例：第二实例把 startup_args 转发给首实例后退出。
config.single_instance_id = "com.example.mdpad";
if (argc > 1) {
    config.startup_args.assign(argv + 1, argv + argc);
}

fns::kernel::Runtime runtime(config, std::move(platform));
// macOS：接收 Finder 双击 / open -a 的 kAEOpenDocuments；其他平台返回 NotSupported。
runtime.enable_file_open_events();

if (!runtime.initialize()) {
    // Secondary 表示参数已转发给首实例，属正常退出路径。
    return runtime.instance_state() == fns::kernel::InstanceState::Secondary ? 0 : 1;
}
```

- 首实例：`initialize()` 自动取得主导权并在 UI 线程监听；转发参数以 `instance.forwarded` 发布（payload 为参数 JSON 数组）。
- 第二实例：`initialize()` 返回 false 且 `instance_state() == Secondary`，直接 `return 0`。
- macOS 冷启动双击：系统用 AppleEvent 投递文档，可能早于页面脚本注册监听。前端就绪后调用一个命令封装 `take_pending_documents()` 取回缓冲路径，之后订阅 `file.opened` 即可。
- Windows/Linux：没有运行期文件推送（`enable_file_open_events()` 返回 `NotSupported`），双击文档会拉起第二实例，路径随 `startup_args` 经单实例转发；应用从 `instance.forwarded` 或启动参数提取。
- macOS 还需要在 `Info.plist` 的 `CFBundleDocumentTypes` 里声明接受的扩展名，否则 Launch Services 不会投递。
- 深链接同理：`deep_link_scheme` 非空时解析启动/转发参数；运行期深链接仅 macOS 需额外调用 `enable_deep_link_events()`。

<a id="windows-file-drop"></a>
## 10. Windows 文件拖放

**一句话承诺**：在 Windows 上调用 `Runtime::set_file_drop_handler` 后，把文件拖进窗口就能正常触发回调并拿到真实绝对路径。框架已经把 `IDropTarget` 注册到 WebView2 的渲染子窗口（`Chrome_RenderWidgetHostHWND` 优先，逐级回退到 `Chrome_WidgetWin_1`、`Chrome_WidgetWin_0`、控制器父窗口），并会撤销 Chromium 已注册的拖放目标。

```cpp
#include <vector>

runtime.set_file_drop_handler([](std::vector<std::string> paths) {
    for (const std::string& path : paths) {
        // path 是拖入文件的真实绝对路径（UTF-8）
    }
});
```

- 需要在 WebView2 控制器就绪后调用（例如导航完成回调里）；过早调用返回 `Failed`。
- 子窗口已被 Chromium 占用时（`DRAGDROP_E_ALREADYREGISTERED`），框架先 `RevokeDragDrop` 再注册自己的目标；跨进程窗口注册失败会继续向上一层回退，最终落到控制器父窗口。
- 落点由 `DragQueryFile` 取出真实路径，C++ 回调之外，页面也会收到 `{"type":"file_drop","paths":[...]}` 的 JSON 消息。
- 传入空回调 `set_file_drop_handler({})` 会撤销 `IDropTarget` 并恢复 WebView2 原生拖放。

### 注意事项与代价

- **页面内 HTML5 拖放会失效**：启用后拖入文本/图片、`dragover` 高亮、页面自己的 `drop` 事件都不再按浏览器默认行为工作。指针事件被窗口侧的原生 `IDropTarget` 接管，这是接管 OLE 拖放的必然结果。
- **不要再调用 `set_file_drop_enabled(true)`**：那会把 `AllowExternalDrop` 改回 `TRUE`，WebView2 重新抢走拖放，回调随之失效。需要关闭时用 `set_file_drop_handler({})`，而不是重新打开外部拖放。
- 只接受文件（`CF_HDROP`）；拖入纯文本、HTML 或位图不会触发路径回调。
- 其他平台的拖放行为与限制见 [API 参考的能力矩阵](api.md)，调用方应按返回值选择降级路径。

### 踩坑记录：拖进来毫无反应

> 可检索关键词：**Windows 拖放无反应 / 红色禁止光标 / `DragEnter` 后立刻 `DragLeave` / `DROPEFFECT_NONE`**

`AllowExternalDrop(FALSE)` 只能阻止 Chromium **新建**拖放目标，拦不住它已经注册在渲染子窗口上的目标。如果只在控制器父窗口注册 `IDropTarget`，指针一进入正文区就会被渲染子窗口的目标接管，对方返回 `DROPEFFECT_NONE`——表现就是红色禁止光标、`DragEnter` 后立刻 `DragLeave`、永远收不到 `Drop`。

**mdpad 和 mote 两个狗粮应用都撞过同一个问题**，用户侧症状都是「把文件拖进来毫无反应」。修复方式就是上面的注册顺序：优先渲染子窗口，遇到已注册目标先撤销再换成本进程实现，失败再逐级回退。完整的事故记录、日志特征与修法见 [故障排查 · Windows 文件拖放无反应](troubleshooting.md#windows-file-drop-noop)。

### 旁证：Tauri 的做法

Tauri 在 Windows 上同样由窗口侧原生接管拖放，并关闭 webview 自身的 drop 能力。这属于 WebView2 生态的通行做法，可作为先例参考（本项目不是照抄它的实现）。接口与注册/撤销细节见 [API 参考 · Windows 拖放接管细节](api.md)。

<a id="windows-chinese-path"></a>
## 11. Windows 中文路径

**一句话规则**：路径在 JSON / IPC / 日志边界统一用 UTF-8；进入 Windows 平台层立即转原生宽字符（`path::native()` / `std::wstring`），不要用 `path::string()` 或 `fs::path(std::string)` 直接跨边界。

典型症状是中文文件名打开失败或乱码、中文目录定位落空、另存为预填中文名时乱码或为空。根因相同：Windows 的 `path::string()` 返回 ACP 窄串（简中系统通常是 GBK），却被当作 UTF-8 交给 `utf8_to_utf16`；反向的 `fs::path(std::string)` 又会把 UTF-8 字节按 ACP 解码。

错误写法：

```cpp
// path::string() 是 ACP 窄串，再当 UTF-8 解就是乱码
const std::string name = path.filename().string();
utf8_to_utf16(name);

// 前端传来的 UTF-8 被按 ACP 解码，可能落到另一个文件
fs::path p("资料/报告.md");
```

正确做法是全程使用原生宽字符，只在文本边界显式转换：

```cpp
// 文 → 路径：UTF-8 显式转宽字符
const std::wstring wide = utf8_to_utf16(utf8_path);
fs::path p(wide);

// 路径 → 文本：原生宽字符显式转回 UTF-8
const std::string utf8 = utf16_to_utf8(p.native());

// 对话框预填直接用 native()
dialog->SetFileName(options.default_path.filename().native().c_str());
SHCreateItemFromParsingName(options.default_path.parent_path().native().c_str(), ...);
```

### 注意事项

- 不要用 `filename().string()`、`parent_path().string()` 做「窄串往返」；内置 `fs.read` / `fs.write` / `fs.list` 与 `show_file_dialog` 已按 UTF-8 边界 + 原生宽字符实现。
- `dialog.cpp` 的校验函数是 `noexcept`：在里面调用 `path::string()`，遇到不可表示字符会抛异常并直接 `std::terminate`。校验必须按原生字符进行。
- 测试也会踩同一个坑：用 `fs::path(std::string)` 构造期望路径会读到另一个文件，CI 报的「实现有 bug」可能其实是测试错。中文用例必须和实现使用同一套显式转换。

完整的事故记录、报错文本与覆盖位置见 [故障排查 · Windows 中文路径](troubleshooting.md#windows-chinese-path)。

## 12. 常见问题

| 现象 | 原因与处理 |
| ---- | ---- |
| 配置时报 `请设置 FENESTRA_ROOT` | 当前终端未设置环境变量，或 `fns build` 与设置不在同一终端 |
| 窗口空白 | Vue/React 模板忘记 `npm run build`，`frontend/dist` 不存在；或页面脚本在 `__fns` 定义前执行 |
| `npm run dev` 启动失败 | 未在 `frontend/` 执行 `npm install`，或 Node.js 版本过低 |
| `fns dev` 提示端口被占用 | 用 `--port` 换端口，或结束占用 5173 的进程 |
| 命令返回 `Forbidden` | 未调用 `runtime.security().allow("app.greet")`，或能力名与生成物不一致 |
| 命令返回 `NotFound` | 忘记把 `generated/command_registry.gen.cpp` 加入构建，或在 `initialize()` 之后才注册 |
| 传入 `--host 0.0.0.0` 直接报错 | 预期行为：开发服务器只允许本机访问 |
| Windows 拖文件进窗口毫无反应（红色禁止光标） | 多为只在父窗口注册了 `IDropTarget`，被渲染子窗口的 Chromium 目标接管；见 [Windows 文件拖放](#windows-file-drop) |
| Windows 中文文件名打开失败/乱码 | 路径边界没有显式 UTF-8 ↔ 原生宽字符转换；见 [Windows 中文路径](#windows-chinese-path) |
| 另存为预填中文名乱码或为空 | 预填用了 `filename().string()`；改用 `filename().native()`；见 [Windows 中文路径](#windows-chinese-path) |
| 无边框窗按住内容区拖不动 | WebView 吞掉指针事件到不了原生 hit-test——前端在可拖元素 `mousedown` 调 `window.start_drag` 兜底；见 [无边框与窗口状态](#frameless-window-state) |
| 透明窗在不透明与镂空间漂移 | Win 需 DWM 合成开启、X11 需合成器在位，否则平台侧不透明回落（可观察、不崩）；见 [无边框与窗口状态](#frameless-window-state) |
| 重启后窗口位置没恢复 | `RuntimeConfig.window_state_file` 未配置（空＝特性关闭）或快照被判损坏整体回落（查 `window.state_corrupted` 日志）；见 [无边框与窗口状态](#frameless-window-state) |

更多接口细节见 [API 参考](api.md)。

## 13. 无边框窗口与窗口状态持久化 {#frameless-window-state}

WP3/WP4 两项能力的最小接线（完整契约见 [API 参考](api.md) 与
[catchup-window-system.md](catchup-window-system.md) §3.3/§3.4；能力默认全部拒绝，
用到的命令须显式 allow）。

C++ 侧：

```cpp
RuntimeConfig config;
config.window_state_file = data_dir / "window_state.json";  // 空＝关闭持久化
config.restore_on_start = true;                              // 默认即 true
config.window.frameless = true;      // 无边框（拖拽/缩放归事件流）
config.window.transparent = true;    // 透明镂空（无 DWM/合成器＝不透明回落）
Runtime app(config);
app.security().allow("window.set_drag_regions");
app.security().allow("window.start_drag");
app.security().allow("window.get_state");
app.security().allow("window.apply_state");
```

前端侧（拖拽区＝客户区**物理像素**，CSS  rect 须乘 `devicePixelRatio`；按钮位从矩形里拆洞提交）：

```js
const d = window.devicePixelRatio;
const rects = [...document.querySelectorAll("[data-drag]")].map((el) => {
  const r = el.getBoundingClientRect();
  return { x: Math.round(r.left * d), y: Math.round(r.top * d),
           width: Math.round(r.width * d), height: Math.round(r.height * d) };
});
await invoke("window.set_drag_regions", rects);          // 替换语义，整体生效

// WebView 吞事件时的兜底通道：按住即拖（Win 走 SC_MOVE 模态环，等价按住标题栏）。
titlebar.addEventListener("mousedown", () => invoke("window.start_drag", {}));
```

窗口状态无需前端参与：`initialize` 装配期自动恢复（clamp 后落位，成功发
`window.state_restored`），关窗与退出时自动快照落盘。需要显式读写时用
`window.get_state` / `window.apply_state`（payload/返回形状见 api.md）。
