# 迁移与升级指南

本文说明如何把已有 Fenestra 应用升级到当前版本，以及从旧版 CLI、旧模板和旧更新配置迁移。当前代码没有移除公开 API，多数升级只需要重新生成绑定并重编译；下面列出需要人工确认的点。**2026-12-07 有一条例外**：更新器 v2 重建对 `fns::updater` 是破坏性改语义（清单谱系、配置类型、下载与安装入口全换），见 §5；v1 的公开面整体保留在归档档 `fns::updater_back` 中，可随时切门回到旧行为。

## 1. 升级框架与 CLI

1. 拉取目标版本（建议使用发布 tag，而不是浮动分支）：

   ```bash
   git -C /path/to/fenestra fetch --tags
   git -C /path/to/fenestra checkout <目标 tag>   # 例如 v0.1.0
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

**2026-12-07 更新器 v2 重建**（`docs/updater-v2-rebuild-plan.md`）：本节原先描述的是 v1 行为，该实现已整体归档为 `updater-back/`（门 `FENESTRA_ENABLE_UPDATER_BACK`，仍编译、行为不变）。v2 模块（`updater/`，门 `FENESTRA_ENABLE_UPDATER`）**不向后兼容**，从 v1 迁过来的要点：

1. 命名空间与头目录同名（`fns/updater/*.h`、`fns::updater`），但类型换血：`UpdateConfig` → `UpdaterOptions`（这里的 `UpdateConfig` 指 v1 的 `fns::updater::UpdateConfig`，归档后叫 `fns::updater_back::UpdateConfig`；内核另有一个同名声明 `fns::UpdateConfig`（`include/fns/kernel/config.h:56`，`AppConfig::update`），与更新器模块无关、本轮未动）；`Updater::check_now()` → `AutoUpdater::check_for_updates()`（返回 `std::optional<UpdateInfo>`，`nullopt`＝没有更新的版本）；`download_now(info, path)` → `download_update(info, platform, arch, progress, stop)`（返回 `DownloadResult`，落盘路径由 `UpdaterOptions::download_dir` 与清单条目决定，不再由调用方给文件名）。
2. 清单谱系换新：单份 `manifest-feed.json`，payload 必须 `schema: 2` **且** `format: "fns-v2"`；旧的「`url` + hex `sha256` 单产物」改为 `files[]` 多产物（每项 `url` + base64 `sha512`，解码后恰 64 字节，`size` / `platform` / `arch` 可选）。**v1 清单在 v2 一律 `UnsupportedSchema`**，反之亦然。
3. 公钥配置改法：单钥字段 `public_key_hex` 已删除，改用 `UpdaterOptions::keyring`（`Keyring::add({key_id, KeyPurpose::Manifest, "<hex>"})`，登记即校验，**无空 keyring 回退**）。轮换密钥＝新旧两把并挂一个发布周期后摘旧钥。
4. 游标文件格式换谱系：按 `product` + `format` + `channel` 三元组分键，旧 `state_file` 的内容不可复用——升级时删掉旧 state，或注入自定义 `ReleaseStateStore`。`release_seq` 仍必须单调递增，且 `0` 保留为「本地未发版」哨兵值。
5. 安装仍要显式选策略：`apply_update(package, strategy)` 签名保持，但**单参自动派发重载与 `[[deprecated]]` 标记已删除**（连带 `check_deprecated_apply.py` 静态门一起删，误用从结构上不可能），四个内置策略名不变。
6. 新增能力：`InstallPolicy` 三档（`DeferredAtStartup` 默认／`ImmediateOnQuit`／`RelaunchNow`，平台可承诺范围见 `README.zh-cn.md`「自动更新」章）、`PendingInstall` 待装标记与 `install_pending_at_startup()`、`UpdaterService`＋`UpdateEventBus` 事件流、`.part` 断点续传（四种触发回退全量重下）。**自动轮询与自动下载默认关闭**（`poll_interval = 0`、`auto_download = false`）。
7. 渠道语义未变：订阅 `stable` 拒 beta 清单（`ChannelNotAllowed`），订阅 `beta` 同时接收两者；清单缺省 `channel` 仍按 `stable` 读；`version` 仍是 `major.minor.patch` 三元组（v2 校验更严：不 trim、不接受 `v` 前缀），预发布标识放 tag 不放 `version`。

若暂时不迁移，把编译开关从 `FENESTRA_ENABLE_UPDATER` 切到 `FENESTRA_ENABLE_UPDATER_BACK` 并改回 `fns::updater_back` 头路径即可回到 v1 行为（缓冲期两 target 可同时构建）；`examples/update_smoke` 目前仍是 v1 归档档的端到端样例。

## 6. 本轮新增能力与行为变化

### 6.1 命令默认异步与 `sync_ok`

`CommandDescriptor::exec_on` 的默认值已从 `Main` 改为 `Worker`。升级时逐项确认：

- 需要触碰窗口、WebView 或平台 UI 的命令显式标 `exec_on = ExecOn::Main`，否则会在工作线程执行；
- 纯内存读取可设 `sync_ok = true` 留在 IPC/UI 线程同步执行，但处理器不得阻塞（该选项仅对 `Worker` 命令生效）；
- `serial = true` 的排队任务现在同样受 `timeout_ms` 约束：队首长期占用串行许可时，后续任务会按时超时，超时/取消会从同名队列摘除并释放串行许可；依赖旧行为的重试逻辑需要改为显式取消或放宽超时；
- 前端错误对象统一带 `code`：`cancelled` → `AbortError`，`timed_out` → `TimeoutError`，`bad_request` / `invalid_argument` / `not_found` / `forbidden` / `not_supported` / `conflict` / `failed` 为普通 `Error`。

### 6.2 崩溃恢复与渲染进程重建

`RuntimeConfig` 新增崩溃恢复字段：

| 字段 | 默认值 | 说明 |
| ---- | ---- | ---- |
| `crash_handler_enabled` | `true` | 安装宿主进程崩溃处理器 |
| `crash_dump_dir` | 空 | 报告目录；为空时只写 stderr |
| `crash_app_id` | `"fenestra"` | 报告中的应用标识；置空禁用处理器 |
| `crash_app_version` | 空 | 为空时使用内核 `kVersionString` |

- 报告写入 `crash-<app_id>-<pid>.json`，Windows 同时生成 `.dmp`；同一进程多次崩溃追加写入，不覆盖。
- 需要在启动时处理上次崩溃的应用，应在 `initialize()` 之前订阅 `crash.recovered`，或在 `initialize()` 后读取 `last_crash()`；事件 payload 为原始 JSON。
- `webview.crashed` 表示渲染进程崩溃（payload 为窗口索引），与宿主进程崩溃处理器是两条链路。`webview_auto_restart` 默认开启，`webview_max_restarts` 默认 3；达到上限只记录 `webview.restart_exhausted` 日志，不再重建。
- 重建会销毁并重建 WebView 与 IPC 桥，之前保存的裸指针需要重新获取。Windows 端 WebView2 环境改为进程级共享，销毁时先摘除事件处理器与 `app://` 资源过滤器，重建不再累积句柄和 `msedgewebview2` 子进程。

### 6.3 单实例与深链接

```cpp
config.single_instance_id = "com.example.demo";
config.startup_args = {argv[0], argv[1]};   // 通常直接来自 main
config.deep_link_scheme = "demo";
config.activate_on_forward = true;          // 默认值
```

- 从实例 `claim_instance()` 返回 `Secondary` 表示已转发命令行，应直接 `return 0`；此时 `initialize()` 返回 false 且不创建窗口（未显式调用时 `initialize` 会自动判定一次）。
- 主实例在 UI 线程发布 `instance.forwarded`（参数 JSON 数组）与 `deep_link.opened`（原始 URL）；首次启动自带的深链接在 `initialize()` 内发布，订阅者需提前注册。
- Windows 用命名互斥体 + 命名管道，POSIX 用临时目录文件锁 + UNIX 域套接字。运行期深链接仅 macOS 通过 `enable_deep_link_events()`（AppleEvent）支持；Windows/Linux 返回 `NotSupported`，依赖二次启动命令行转发。
- 协议注册仍默认 dry-run，未显式关闭 `dry_run` 不会改动系统状态。

### 6.4 无障碍

新增 `AccessibilityOptions`、`apply_accessibility`、`focus_webview`、`refresh_accessibility` 与 `accessibility_support`；`forward_accessibility_preferences` 默认开启，系统偏好变化时发布 `accessibility.changed` 并重新注入页面。

能力需按平台如实降级：

- Windows 以窗口标题作为可访问名称，`set_accessible_role` 只接受 `Window`，对话框/警告框角色与菜单独立名称不支持；
- macOS 用 `NSAccessibilityLabel` / `NSAccessibilitySubrole` 表达名称与对话框/警告框语义；
- Linux 通过 ATK 设置角色，`Application` 角色不支持。

不要假定 `set_accessible_role` / `set_accessible_name` 在所有平台成功，先查 `accessibility_support()` 再选择降级路径。

### 6.5 发布链入口（新增，旧入口未删）

- 新增 `fns package` 与 `fns release`（`--dry-run` / `--yes` / `status`）：产物打包与「构建→签名→清单→验签→上传→打 tag→发布」整条链可在本地一条命令跑完，进度落项目内 `.fns-release/<version>/state.json`，重跑同一条命令＝从停住的阶段续跑。
- **不迁移也有兼容**：`scripts/gen_release_manifest.py`、`sign_macos.sh`、`notarize_macos.sh`、`sign_windows.ps1`、`package_appimage.sh` 仍是 `fns release` 的编排壳，本轮未加弃用提示、未删除；既有 CI 步骤与手工脚本流程照常可用。**2026-12-07 追加**：脚本本身仍在原位、仍无弃用提示，但 `gen_release_manifest.py` 的输出已随更新器 v2 换成单份 `manifest-feed.json`（`schema: 2` + `format: "fns-v2"`、`files[]` 多产物、base64 `sha512`），且 v2 模块**不认领** v1 清单；用旧两份形态（`manifest-<platform>.json`）自造渠道者需切新形态或改开归档门 `FENESTRA_ENABLE_UPDATER_BACK`。
- （2026-12-06 追记，fenestra#10 WP-F）上一条「本轮未加弃用提示」是写作时点快照：现旧入口单独调用时会在 stderr 打 `[deprecated]` 提示（指向 `fns release --dir <项目根>`，`package_appimage.sh` 另指 `fns package`）；`fns release` 的编排调用自动置 `FNS_ORCHESTRATION=1` 抑制提示，stdout 判据不受新行影响。脚本删除仍未执行（清理逐项确认制）。CI `release.yml` 同步新增单一真源通道：仓库变量 `FNS_RELEASE_SINGLE_SOURCE=true` 或 dispatch `release_single_source` 勾选、且仅 `v*` tag 触发时生效，**默认关闭＝发布行为与旧版逐字一致**；beta/main 触发与 Gitee/npm 渠道不受影响。
- （2026-12-06 追记，publish Gate 0＝**新的默认安全拦截**）上一条那句「默认关闭＝发布行为与旧版逐字一致」只约束**链模式选择**（legacy 逐步脚本 vs `fns release` 单一真源），不覆盖**发布时机**。发布时机自本笔起多一道人工门：CI `release.yml` 的 publish job 在链模式解析、清单生成与任何远端写之前检查仓库变量 `FNS_PUBLISH_APPROVE`——**未设或不为 `true` ⇒ publish job 红在门，GitHub Release／Gitee／npm 零写**。即：推 `v*` tag 不再等于立刻真发＝四平台构建照常跑 → publish 停在人工门（step summary 里列出全部产物 sha256）→ 人工核对后 `gh variable set FNS_PUBLISH_APPROVE --body true` ＋ 只重跑 publish job → 才真发；发完 `gh variable delete FNS_PUBLISH_APPROVE` 收门。beta（dispatch）与 stable（tag）两支同受此门约束；推 main 仍因 job 级 `if` 直接跳过 publish。沿用本 workflow 的第三方项目请注意：**这道门默认是拦，不是放**。
- 私钥引用口径：`[release].secret_key_ref` 只接受 `env:VAR`（值＝私钥文件路径）与 `file:PATH`，不再接受直接把十六进制私钥写进配置；`.fns-release/` 与私钥文件应留在 `.gitignore` 覆盖范围内。

## 7. 构建与产物

- CMake 最低版本提升到 3.28，编译器需要 C++23；
- 前端资源默认用 zstd 压缩后嵌入；若资源本身已压缩导致体积变大，会自动回退为原样存储，无需手工干预；
- Windows 缺少签名证书时产物名带 `-unsigned` 后缀，这是预期行为，不影响运行；
- Windows 运行环境需要 WebView2 Runtime，Linux 需要 WebKitGTK 4.1 运行库；
- 走 `fns package` / `fns release` 时，项目内会生成 `.fns-release/<version>/{assets,manifests,state.json}`，属可再生的中间产物，建议自行加入 `.gitignore`（`fns init` 模板只在 `[release]` 注释里提醒私钥入库风险，不生成 `.gitignore`）。

## 8. 升级检查清单

- [ ] `fns gen bindings ... --check` 通过；
- [ ] `runtime.security().allow(...)` 与生成的能力名一致；
- [ ] 命令在 `initialize()` 之前注册；
- [ ] UI 亲和性命令已标记 `exec_on = ExecOn::Main`，内存级读取按需设置 `sync_ok`；
- [ ] 需要同步处理的 `crash.recovered` 已在 `initialize()` 之前订阅；
- [ ] 单实例从实例路径直接返回 0，深链接 scheme 与协议注册一致；
- [ ] 无障碍能力按 `accessibility_support()` 降级；
- [ ] 前端入口与构建产物目录（`frontend/dist`）匹配；
- [ ] 更新配置的渠道与 `release_seq` 正确；
- [ ] （更新器 v2）清单地址改单份 `manifest-feed.json`、payload 带 `format: "fns-v2"`、公钥由 `public_key_hex` 改 `Keyring` 登记、旧 v1 游标文件已删、`apply_update` 显式传策略；
- [ ] 全量单元测试与 `e2e_*` 端到端测试通过。
