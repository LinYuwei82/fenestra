# 06 fns 工程 CLI（tools/cli）

> 目标 `fns_cli`，输出名 `fns`（`CMakeLists.txt:86-112`）：17 个源文件，链接 `fns_cmdgen` + `fns_icon`，Windows 加 `ws2_32`。入口 `src/main.cpp` 路由；通用件 `cli_common.{h,cpp}`（fail/env/极简 JSON/`git_no_prompt_prefix`/`.gitignore` 覆盖检测等，`cli_common.h:10-48`）与进程封装 `proc.{h,cpp}`。

## 1. 子命令总表

| 命令 | 实现 | 行为要点 |
| ---- | ---- | ---- |
| `fns init <dir> [--template NAME]` | `main.cpp:51-81` `command_init` | 建 `src/`+`frontend/`；`remove_template_frontend_files` 清理冲突模板残留；`scaffold_project` 写 `main.cpp/commands.h/CMakeLists.txt/Fenestra.toml`；`write_frontend_template` 写前端；`scaffold_commands` 直接调 `fns::cmdgen::generate` 生成初始绑定 |
| `fns embed <frontend> <out.cpp>` | `embed.cpp:218-238` | 见 §3；默认 zstd，无 zstd 硬错并提示 `--compress=none` |
| `fns gen bindings <input.h> [outdir] [--ts-out dir] [--check]` | `main.cpp:277-313` | 转发 cmdgen 库；outdir 默认 `generated`；多余参数即失败 |
| `fns icon <src.png> [outdir=build/icons]` | `icon.cpp` | 见 §4 |
| `fns build --dir <app>` | `main.cpp:166-209` + `90-132` | embed → CMake configure（Windows 强制 `-G "Visual Studio 17 2022" -A x64`，其他 `-DCMAKE_BUILD_TYPE=Release`）→ `--build --config Release --parallel` → 按 `Fenestra.toml [[package.resources]]` 拷资源（`package_resources.cpp`）；`run_build_command` 流式合并 stdout/stderr，失败重打末 40 行；需 `FENESTRA_ROOT` 定位框架仓库 |
| `fns dev --dir <app>` | `main.cpp:236-275` + `dev_server.cpp` | 见 §5 |
| `fns package --dir <app> [--out] [--targets zip,dmg,nsis,msi,deb,appimage]` | `package_cmd.cpp:364-461` | 见 §6 |
| `fns release --dir <app> [--dry-run \| --yes \| status]` | `release.cpp:243-270` | 见 §7 |

全局压缩开关 `--compress=zstd|none` / `--no-compress` 只对 `embed|build|dev` 生效（`main.cpp:350-376`）。`print_usage`（`main.cpp:315-337`）是命令面文案真源。

## 2. 模板系统

- 模板名全集（`templates.cpp:327-333`）：`plain, vue, react, vanilla-ts, vue-ts, react-ts, svelte, solid`；`is_known_template` 校验。
- 三份基础模板（raw-string 内容）：`templates.cpp:19-280`（plain/vue/react 的 index/script/style/package.json），文件清单 `kPlainFiles/kVueFiles/kReactFiles`（:281-305），切换模板清理列表含 `src/App.svelte`、`src/main.jsx|ts|tsx`（:314）。
- 进阶模板：`templates_extra.cpp:13-415`（vanilla-ts/vue-ts/react-ts/svelte/solid）+ `write_extra_template`。
- 公共件 `templates_common.{h,cpp}`：`TemplateFile`、`slugify`、`write_text`、`write_files`（替换 `@NAME@/@SLUG@/@FNS_CLIENT_VERSION@` 占位符，:79-92）、`client_dependency_version() = "^" + fns::kernel::kVersionString`（:73-77，npm 包版本与框架同轨）、`make_vite_config`（写死 `server.host="127.0.0.1"`，:94-100）。
- C++ 工程骨架 `templates_project.cpp`：`kCommandsHeader/kCommandsSource/kProjectMainTemplate/kProjectCMakeTemplate/kProjectTomlTemplate`（Fenestra.toml 样例默认注释态，含密钥放置说明 :160）；`scaffold_project`（:165-176）、`scaffold_commands`（:178-194，注册表进 `generated/`、TS 绑定进 `frontend/src/generated`）。

## 3. embed 资源格式（`embed.cpp`）

1. `collect_assets` 递归收集 + **排序保证可复现**（:54-78）。
2. `compress_zstd`（:100-121，开启校验和）；`store_asset` 压缩后反而更大则回退存原文（:123-132）。
3. 生成 C++（:155-185）：每资源一个 `kFileN[]` 字节数组 + `kFileNStored/kFileNOriginal` 常量；`kManifest[]` 为 `fns::kernel::AssetEntry{logical, ptr, stored, original, AssetCompression::Zstd|None}`。
4. 编译期护栏（:188-193）：存在 Zstd 条目但未定义 `FENESTRA_HAS_ZSTD` 时 `#error`（防"嵌入时压缩了、运行时不解压全 404"）。
5. 入口 `make_embedded_assets()`（:195-199）→ 应用 `config.asset_provider` 接入。

## 4. icon（`icon.cpp`）

一张源图（PNG/JPEG，stb 解码）产出三套：`kIcoSizes={16,24,32,48,64,128,256}`、`kIcnsSizes={16..1024}`、`kPngSizes={16..1024}`（:22-24）；自研 ICO 容器（PNG 负载，:111-137）+ 自研 ICNS 容器（type 映射 :142，容器 :164-181）+ PNG 集（:228）；输出 `icon.ico`/`icon.icns`/`png/icon-<size>.png`。图像解码依赖 `fns_icon` 目标（vendored stb，告警抑制，`CMakeLists.txt:113-122`）。

## 5. dev server（`dev_server.{h,cpp}`）

- `is_loopback_dev_host`（:151）：**只接受 `127.0.0.1`/`localhost`**，`--host 0.0.0.0` 或非回环直接报错退出（`main.cpp:238-241` 同律）。
- 有 `dev` 脚本（`has_dev_script` :51）→ `DevServer::start`（:155）spawn `npm run dev --host 127.0.0.1 --strictPort`，`port_reachable` 200ms connect 探测就绪（:74，`ready_timeout_ms=30000`），就绪后注入 `FNS_DEV_SERVER_URL` 加载 Vite 页面；退出 `stop` 终止开发服务器（:248-256）。
- `--no-vite` 回退 `FNS_DEV_ASSETS` 目录资源 + `FNS_DEV_RELOAD=1` 指纹轮询（内核 `DevReloader`）。
- `--strict-csp` 注入 `FNS_STRICT_CSP=1` 强制生产 CSP（CI e2e 恒设）。

## 6. package（`package_cmd.cpp`）

targets 白名单 `zip|dmg|nsis|msi|deb|appimage`（:416），按平台 `target_supported_here` 过滤：

- **zip 直出**（:116）：自研 zip 写入，收 bundle 产物。
- **DMG**（:142-239）：组装 staging 目录 + `hdiutil` 产出（macOS）。
- **AppImage**（:266-322）：调 linuxdeploy（`find_program`，缺失"灰跳"——跳过并说明原因，不伪绿，:407 附近）。
- **nsis/msi/deb**（:324-360）：转发 CPack（需 `build/CPackConfig.cmake`；NSIS 脚本 `packaging/fenestra.nsi`、MSI 走 WIX、DEB 走 CPack DEB）。
- 资源拷贝共用 `package_resources.cpp`（非 ASCII 路径段宽字符处理，判例见 `601ef4d`）。

## 7. release 阶段机（可续跑，口径真源 `docs/catchup-release-chain.md`）

### 7.1 配置模型 `release_config.{h,cpp}`

`ReleaseConfig{targets, channel, secret_key_ref, public_key(64hex), github_repo, tag_prefix="v", notarize_profile, notes_file, version}`（`release_config.h:12-55`），来自 `Fenestra.toml [release]` 段。私钥引用**只接受 `env:VAR`（值＝路径）与 `file:PATH` 前缀白名单**；`SecretRefState{kFileOk,kBadRef,kMissing,kInRepo}`——引用落在项目目录且未被 `.gitignore` 覆盖＝**入库检测，拒跑**。`resolve_github_repo` 解析远端。

### 7.2 密钥与远端

- `release_secret.{h,cpp}`：`SecretKeyFile` RAII——签名期物化为系统临时目录 **0600 随机名** hex 文件，阶段结束即删（`release_secret.h:13-33`）；`resolve_signer` 顺序 `FNS_SIGN_PATH` → fns 同目录 → PATH。
- `release_remote.{h,cpp}`：`gh_release_view/local_sha256/gh_upload_asset/gh_create_draft/gh_publish/tag_on_remote(三态:有/无/未知)/push_tag/count_prefixed_tags`（:12-51）。

### 7.3 状态机与闸门 `release_pipeline.cpp`

- `load_release_state/save_release_state`（:147-185）读写 `.fns-release/<version>/state.json`（`{"version","tag","seq","sha","done":[...]}`）；`ReleaseState::has`（:138）——**已完成阶段自动跳过，断点续跑**（v1 无 `--only`）。
- `gate_allows`（:188-210）：`--yes` 直通；**非交互终端且未显式 `--yes` 一律停**（写远端前的交互门）。
- `assemble`（:58-134）前置校验：fns-sign/gh/scripts 目录/secret 引用/tag 一致性。
- `release_execute`（:212-255）步序：

  ```
  plan → build → package → sign(binary)(非阻塞) → manifest → sign(manifest)
       → verify → upload-assets → tag → publish-release → status
  ```

### 7.4 各阶段 `release_stages.cpp`

| 阶段 | 位置 | 要点 |
| ---- | ---- | ---- |
| plan | :215-245 | `seq = count_prefixed_tags + 1`；记录 HEAD sha；建 `assets/`、`manifests/` |
| build / package | :247/:257 | 复用 §5/§6 逻辑 |
| sign(binary) | :272-324 | 调 `scripts/sign_macos.sh` / `notarize_macos.sh` / `sign_windows.ps1`；**失败仅告警不阻断**（分级降级如实回显，不冒充绿） |
| manifest | :326+ | `usable_python()` + `scripts/gen_release_manifest.py` 产 payload+信封 |
| sign(manifest) | :355-380 | fns-sign Ed25519 |
| verify | :383-421 | **未签清单（零信封）＝硬停不上传**；公钥复验 + 版本一致性 |
| upload | :424-465 | 先过 gate 再建 draft+上传；**资产判等只信服务端 digest**：同名同 digest＝跳过、同名异内容＝停手不覆盖（防半发布被抹平）；404 与错误区分 |
| tag / publish | :467/:485 | `push_tag` → `gh_publish` |

只读侧（`release.cpp`）：`release_dry_run`（:41-105，打印阶段链+探测结果，**零写操作**）、`release_status`（:112-241，复查线上 tag/Release/资产/信封验签/版本，异常标红；Gitee 列 reserved）。

## 8. 周边工具

- **fns-sign**（`tools/sign/src/main.cpp`，目标 :356-359）：`sign --manifest --key <128hex> --out` 写信封 `{"payload":base64,"signature":base64}`（:86-95）；`verify --manifest --envelope --key <64|128hex>`（:98-131）。无 keygen。
- **e2e_guard**（`tools/e2e_guard/main.cpp`）：Windows GUI e2e 前置守卫——存在真实交互桌面（`ProcessIdToSessionId` + `WinSta0` + WTS Active）时透传子进程退出码；否则打印原因并退 **77**，配合 CTest `SKIP_RETURN_CODE 77` 变灰不变红；逃生开关 `FNS_E2E_ALLOW_HEADLESS=1|true|yes`。
