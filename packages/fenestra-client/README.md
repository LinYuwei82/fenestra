# @fenestra-js/client

Fenestra 的前端 IPC 薄封装：把宿主注入的 `window.__fns` 包成带 TypeScript 类型的 Promise 接口，不含 WASM 或原生绑定。

```bash
npm install @fenestra-js/client
```

```ts
import { invoke, onEvent } from "@fenestra-js/client";

const controller = new AbortController();
const result = await invoke<string>("report.export", { format: "pdf" }, { signal: controller.signal });

const off = onEvent((topic, payload) => {
  console.log(topic, payload);
});
off();
```

`fns gen bindings` 生成的 `bindings.gen.ts` 直接依赖本包：每个命令生成一个带 TypeScript 返回声明的函数，参数按名字组成 JSON，内部调用 `invoke`。

## 返回值不会自动解析

`invoke<T>()` 的泛型只是编译期声明，不做运行时校验或转换。成功时 Promise resolve 的是 **Response 帧原始文本**：

- 对 `fns gen bindings` 生成的命令，C++ 普通字符串已经去掉 JSON 外层引号，可直接当文本使用；
- 直接注册的原生 `CommandHandler` 不做这层去引号处理，响应就是 handler 返回的原始字符串；
- 数字、布尔、对象和数组仍保留 JSON 文本，即使声明为 `Promise<number>`、`Promise<boolean>` 或 `Promise<SomeInterface>`，运行时也首先是 `string`；
- 需要调用方显式 `Number(...)`、`Boolean(...)` 或 `JSON.parse(...)`。普通字符串不要再 `JSON.parse`。

```ts
const greeting = await invoke<string>("greet", { name: "Fenestra" });

const count = Number(await invoke<string>("counter.value"));
const enabled = JSON.parse(await invoke<string>("feature.enabled")) as boolean;
const stat = JSON.parse(
  await invoke<string>("fs.stat", { path: "README.md" })
) as { path: string; size: number };
```

生成器的类型声明与运行时支持面已在生成期对齐：标量参数当前直接支持 `std::string / int / bool / double`；结构体参数需要应用提供 `fns::Codec<T>` 特化（存在性仍由应用编译期兜底）；`void`、结构体、容器、`optional`、64 位整数等不支持的返回值/参数会在 `fns gen bindings` 阶段逐条报错并拒绝产出。详见框架文档「命令运行时」。

错误处理：

- `cancelled` → `AbortError`，`code === "cancelled"`
- `timed_out` → `TimeoutError`，`code === "timed_out"`
- `bad_request` / `invalid_argument` / `not_found` / `forbidden` / `not_supported` / `conflict` / `failed`
  → 普通 `Error`，`code` 为对应错误码；错误信封的 `detail` 非空时用作 `Error.message`

## 对话框

WebView 内 HTML 实现，无原生依赖，深浅色自适应，Escape 取消、Enter 确认；文案按纯文本渲染，无注入面。

```ts
import { messageBox, confirm, ask } from "@fenestra-js/client";

await messageBox({ title: "已保存", message: "文档已写入磁盘。" });

if (await confirm({ title: "未保存的修改", message: "关闭将丢弃未保存的修改，继续？" })) {
  window.close();
}

const name = await ask({ title: "新建文档", message: "文档名称：", defaultValue: "未命名" });
if (name !== null) {
  await invoke("doc.create", { name });
}
```

类型声明见 `index.d.ts`；运行时只做参数透传与事件分发。
