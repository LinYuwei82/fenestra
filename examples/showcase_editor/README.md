# showcase_editor — mini 编辑器（文档型）

fenestra#11 追赶项 D 的 showcase②（设计真源 `docs/catchup-showcase.md`，issue 级 WP-C）。
定位＝「最难退出语义的真实应用」：`file.opened`（含启动期 pending 队列补齐）、
内置 `fs.*` 命令 roots、对话框同形的逐文件临时放行、编辑置脏＋同步保存、
`quit_guard` 框架级退出拦截——全是框架一等能力，零自造轮子。

## 跑起来

```bash
cmake -S . -B build
cmake --build build --target showcase_editor
./build/showcase_editor              # macOS/Linux（Linux 需 X/Wayland 桌面）
./build/showcase_editor README.md    # 冷启动带文档＝走 startup_args→file.opened
```

Windows：`build\Debug\showcase_editor.exe`（WebView2 loader 已随构建拷贝）。

用法：编辑即置脏（黄点）；「保存」走应用侧同步落盘；「另存为…」演示
roots 之外的逐文件临时放行（目标固定在 `<state>/escape/untitled.txt`，
真实应用此步是 `request_file_dialog`，机制同一行代码——对话框确认后内核
自动登记，见 `src/kernel/runtime_dialog.cpp`）。脏状态下 Cmd+Q/关闭窗口会弹
框架确认框（「保存 / 不保存 / 取消」）。双击 `.md`/`.txt`（macOS 需文件关联，
Win/Linux 二次启动经单实例转发）即在运行实例打开。
状态目录＝`~/.fenestra-showcase-editor/`，`--state <dir>` 覆盖（相对路径自动绝对化）。

## 文件地图与教学点

| 文件 | 承担 | 对应框架能力 |
| --- | --- | --- |
| `main.cpp` | 装配根：`openable_extensions`/`startup_args`、单实例、quit_guard 接线、fs roots＋allow、e2e 双路判定 | `RuntimeConfig` 外部事件面、`security().allow`、`register_fs_commands` |
| `app.h` | 文档状态（镜像/脏/同步落盘）、路径 JSON 小工具、收口唤醒 | `save_now` 同步保存契约（quit_guard 与 document.save 共用函数体） |
| `commands.cpp` | `document.boot/change/save/open/save_as` ＋仅 `--e2e` 的 `app.e2e_finish` | `take_pending_documents` 补齐、`deliver_topic_to_window` 与内核 `file.opened` 载荷同形、`fs_temporary_scope()->add` 对话框同形登记 |
| `ui.h` | 内嵌单文件页面＋e2e 剧本 | `kIpcClientJs`；`fs.write_atomic` 乐观并发守卫（`expect_mtime`→conflict）剧本内直用 |

线程纪律：自定义命令一律 `ExecOn::Main`——镜像、脏标记、临时放行登记、
`deliver_topic_to_window` 都只在 UI 线程发生；这与 `quit_guard.save` 的
「UI 线程同步完成」契约同构，所以页面变更即推镜像（mini 编辑器不设防抖），
保存不再向页面要数据。

## e2e 与 CI

```bash
ctest --test-dir build -R e2e_showcase_editor
```

`--e2e` 剧本结构定序（事件/回包推进，零固定 sleep）：启动期补齐（条件分支，
见下）→ `fs.write` 基线 → `document.open` 镜像/渲染一致 → 编辑置脏 →
`document.save` 大小＋回读＋清点 → **未登记时 roots 外写必拒** → `save_as`
精确放行后可写 → **兄弟文件仍拒**（防「按目录放行」变异锚）→ **过期
`expect_mtime` 必 conflict 且不改内容**。判定双路：JS 结论回传 **且** 主进程
独立回读三个磁盘事实，两路都真才 0。收口由 25s 看门狗线程兜底（有界红不挂死）。
注册在 `CMakeLists.txt`（`e2e;gui` 标签、`FNS_STRICT_CSP=1`、Windows 无桌面 77 跳过），
随 ci.yml 三平台 job 跑；ctest 带 `doc/startup.md` 位置参数驱动 Linux/Windows 的
冷启动队列断言（macOS 冷启动走 odoc 原生链路＝真机档，脚本按 `boot.startup`
条件进入，不塞永绿断言）。

## 对照 mdpad 缩小了哪些面（如实）

多标签/工作区、markdown 渲染与大纲、撤销栈、自动保存与崩溃恢复写盘、
搜索替换、主题、真实文件对话框与拖放、状态整表序列化——全部未做。
本 showcase 只保留「文档语义＋安全边界＋退出拦截」的教学骨架；
完整形态看 mdpad 应用本体。

## 打包全链路（从零到安装包）

本目录带 `Fenestra.toml`（`[app] name/identifier/version`）。在仓库根实拍：

```bash
cmake --build build --target fns_cli showcase_editor
mkdir -p /tmp/editor-proj/build /tmp/editor-dist
cp examples/showcase_editor/Fenestra.toml /tmp/editor-proj/
cp build/showcase_editor /tmp/editor-proj/build/        # Windows 为 build\Release\showcase_editor.exe
./build/fns package --dir /tmp/editor-proj --out /tmp/editor-dist --targets zip
```

产物名带版本与平台三元组（如 `showcase_editor-0.1.0-macos-arm64.zip`）。
macOS 另支持 `--targets dmg`，Windows `zip/msi/nsis`，Linux `zip/deb/appimage`。

## 迁移到 vite 前端（示教下一步）

页面是内嵌单文件（CI 零 node 依赖）。要换真实前端工具链：`fns init editor-app`
脚手架起步，把 `ui.h` 里的 DOM/JS 移进 `frontend/src/`，命令声明改走
`commands.h` + `fns-gen` 出 TS 绑定，`fns dev` 热更新、`fns build` 收编产物。

## 能力声明 × 平台 × 验证层级

口径回指 `docs/capability-matrix.md`，不新设能力。验证层级图例：
**E2E**＝ctest e2e 用例（mac 本机实跑记录见 `docs/evidence/fns11-showcase-20261206/`
的 `mac-*-editor.txt`；CI 三平台以对应 HEAD 的 per-job 定账为准，定账前勿称绿）；
**真机**＝代码路径存在、需人工/真机剧本；**—**＝本 showcase 未使用。

| 能力 | win | mac | linux | 层级 |
| --- | :-: | :-: | :-: | --- |
| 自定义命令 boot/change/save/open/save_as | ✓ | ✓ | ✓ | E2E |
| 内置 fs.read/write/write_atomic（roots＋默认拒绝→显式 allow） | ✓ | ✓ | ✓ | E2E |
| 逐文件临时放行（精确路径，兄弟不连带） | ✓ | ✓ | ✓ | E2E（含兄弟拒绝锚） |
| 原生文件对话框→自动登记临时放行 | ✓ | ✓ | ✓ | 真机（登记链路内核单测另档；showcase 用同形显式登记） |
| `file.opened` 运行期（odoc/二次启动） | — | ✓ | — | 真机（mac odoc；Win/Linux 冷启动走下行） |
| 启动期 pending 队列补齐（`take_pending_documents`） | ✓ | ✓ | ✓ | E2E＝Linux/Win 面（startup 位置参数）；mac＝真机档 |
| 单实例转发 | ✓ | ✓ | ✓ | 真机（e2e 关闭单实例防 CI 锁分岔；自动化档在 system_showcase `--instance`） |
| 编辑置脏＋同步保存（`save_now` 与 `quit_guard.save` 同体） | ✓ | ✓ | ✓ | E2E（headless 分支） |
| `quit_guard` 原生确认框 | ✓ | ✓ | 部分 | 真机（Linux 会话结束只能最终通知，见 runtime_config.h 注释） |
| 乐观并发守卫 `expect_mtime`→conflict | ✓ | ✓ | ✓ | E2E |
| 窗口状态持久化（window_state_file） | ✓ | ✓ | ✓ | 人工（框架侧有独立单测/真机档） |
| `fns package` 出包 | ✓ | ✓ | ✓ | mac zip 实拍＝EVIDENCE 档；win/linux 待 CI/真机 |

## 已知限制（如实）

- 单文档、纯文本、无撤销栈；镜像＝全文推送，大文件场景应换增量/防抖（mdpad 做法）。
- 页面 `fs.read` 与应用 `ifstream` 各读一次（演示两套入口），真实应用应单源。
- 另存为目标固定在 `<state>/escape/` 下（演示口径），非用户选择。
- macOS 冷启动双击打开在 `.app` 捆绑形态才有完整链路（裸二进制 argv 面被
  odoc 裁决跳过，`src/kernel/instance_runtime.cpp:306-312`）；本 showcase 未捆绑 `.app`。
