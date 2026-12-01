# 迁移与升级指南

本文说明如何把已有 Fenestra 应用升级到当前版本，以及从旧版 CLI、旧模板和旧更新配置迁移。当前代码没有移除公开 API，多数升级只需要重新生成绑定并重编译；下面列出需要人工确认的点。

## 1. 升级框架与 CLI

1. 拉取目标版本（建议使用发布 tag，而不是浮动分支）：

   ```bash
   git -C /path/to/fenestra fetch --tags
   git -C /path/to/fenestra checkout v0.2.0
   ```

2. 重新构建 CLI：

   ```bash
   cmake -S /path/to/fenestra -B /path/to/fenestra/build -DCMAKE_BUILD_TYPE=Release
   cmake --build /path/to/fenestra/build --parallel
   ```

3. 确认应用使用的 `FENESTRA_ROOT` 指向同一份检出，再重新生成绑定并构建：

   ```bash
   fns gen bindings src/commands.h generated
   fns build --dir my-app
   ```

Windows 下把 `cmake` 换成 VS 生成器即可，CLI 位于 `build\Release\fns.exe`。

## 2. 从 `fns-gen` 迁移到 `fns gen bindings`

旧的独立生成器 `fns-gen` 已并入主 CLI，参数保持一致：

```bash
# 旧
fns-gen src/commands.h generated

# 新
fns gen bindings src/commands.h generated
```

CI 中可用 `--check` 校验生成物是否与头文件同步（有差异时返回非零）：

```bash
fns gen bindings src/commands.h generated --check
```

迁移后请确认：

- `generated/command_registry.gen.cpp` 已加入目标源文件；
- 生成文件里的 `#include "commands.h"` 能找到对应头文件（通常需要 `target_include_directories(... PRIVATE src)`）；
- 命令能力名仍为默认的 `app.<命令名>`，若有 `FNS_COMMAND_ARGS(...)` 自定义能力，`runtime.security().allow(...)` 要同步修改。

## 3. 前端模板迁移

现有 `plain`、`vue`、`react` 模板保持兼容；本版本新增 `vanilla-ts`、`vue-ts`、`react-ts`、`svelte`。需要换模板时建议新建工程再搬运业务代码：

```bash
fns init my-app-ts --template vue-ts
```

从已有 Vue/React 工程迁移到 TypeScript 时注意：

- 入口文件改为 `main.ts` / `main.tsx`，`index.html` 的 `script` 路径同步修改；
- Vue 需要 `src/shims-vue.d.ts` 声明 `*.vue` 模块；
- `tsconfig.json` 使用 `moduleResolution: "Bundler"` 与 `noEmit: true`，类型检查交给编辑器或 `tsc --noEmit`；
- 模板自带的 `vite.config.js` 里包含开发态 CSP 插件与 `server.host = "127.0.0.1"`，迁移时不要丢失。

## 4. 开发态与 CSP 变更

`fns dev` 现在内置 Vite，并强制遵守以下约束：

- 只绑定 `127.0.0.1` / `localhost`，传入 `0.0.0.0` 会直接报错退出；
- 开发态 CSP 只对回环地址放宽，生产构建始终使用严格策略；
- 需要提前验证生产 CSP 时使用 `fns dev --strict-csp`，或设置 `FNS_STRICT_CSP=1`。

如果你的应用自行启动 Vite 或使用自定义开发服务器，请把地址限制在回环地址。非回环开发地址不会获得放宽策略，HMR 可能因 CSP 被拦截。

若应用需要请求受信任的外部接口（例如更新清单、业务 API），升级后在 `RuntimeConfig` 中显式配置白名单：

```cpp
config.allowed_connect_origins = {"https://api.example.com"};
```

只接受 http/https 的精确 origin（可带端口），会追加到 `connect-src`；默认空值仍保持 `connect-src 'self'`。未配置时外部请求会被 CSP 拦截，且页面侧通常只会看到 fetch 失败。

## 5. 自动更新渠道

更新清单新增 `channel` 字段（`stable` / `beta`），`UpdateConfig` 新增 `channel`，默认 `ReleaseChannel::Stable`：

- stable 订阅只接收 `channel=stable` 的清单；
- beta 订阅同时接收 beta 与 stable；
- stable 收到 beta 清单会返回 `ChannelNotAllowed`。

从旧版本升级时：

1. 如果此前发布过没有 `channel` 字段的清单，解析时按 `stable` 处理，无需改历史清单；
2. 自建 beta 渠道请显式设置 `UpdateConfig::channel = ReleaseChannel::Beta`；
3. `release_seq` 必须单调递增，升级后不要回退该值，否则会触发 `ReplayDetected`；
4. 清单 `version` 仍是 `major.minor.patch` 数字三元组，预发布标识放在发布 tag 上（如 `v0.2.1-beta.12`），不要写进 `version`。

发布清单现已使用 Ed25519 签名；若你使用官方发布流程，请确认应用内 `public_key_hex` 与 README 中记录的当前公钥一致。

## 6. 构建与产物

- CMake 最低版本提升到 3.28，编译器需要 C++23；
- 前端资源默认用 zstd 压缩后嵌入；若资源本身已压缩导致体积变大，会自动回退为原样存储，无需手工干预；
- Windows 缺少签名证书时产物名带 `-unsigned` 后缀，这是预期行为，不影响运行；
- Windows 运行环境需要 WebView2 Runtime，Linux 需要 WebKitGTK 4.1 运行库。

## 7. 升级检查清单

- [ ] `fns gen bindings ... --check` 通过；
- [ ] `runtime.security().allow(...)` 与生成的能力名一致；
- [ ] 命令在 `initialize()` 之前注册；
- [ ] 前端入口与构建产物目录（`frontend/dist`）匹配；
- [ ] 更新配置的渠道与 `release_seq` 正确；
- [ ] 全量单元测试与 `e2e_*` 端到端测试通过。
