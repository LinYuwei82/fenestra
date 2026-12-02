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

`fns gen bindings` 生成的 `bindings.gen.ts` 直接依赖本包：每个命令生成一个类型化函数，参数按名字组成 JSON，内部调用 `invoke`。

- `cancelled` → `AbortError`，`code === "cancelled"`
- `timed_out` → `TimeoutError`，`code === "timed_out"`
- `bad_request` / `invalid_argument` / `not_found` / `forbidden` / `not_supported` / `failed`
  → 普通 `Error`，`code` 为对应错误码

类型声明见 `index.d.ts`；运行时只做参数透传与事件分发。
