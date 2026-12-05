# showcase_clipboard — 剪贴板历史（简单工具型）

fenestra#11 追赶项 D 的 showcase①（设计真源 `docs/catchup-showcase.md`，issue 级 WP-B）。
定位＝「一个真实应用长什么样」：自定义命令、服务端事件推送、窗口状态持久化、
历史落盘、`fns package` 出包——全是框架一等能力，零自造轮子。

## 跑起来

```bash
cmake -S . -B build
cmake --build build --target showcase_clipboard
./build/showcase_clipboard            # macOS/Linux（Linux 需 X/Wayland 桌面）
```

Windows：`build\Debug\showcase_clipboard.exe`（WebView2 loader 已随构建拷贝）。

用法：复制任何文本即被记录（≤300ms 内出现在列表）；点击条目写回剪贴板；
「清空」清掉历史且不会把当前剪贴板立刻录回来；窗口位置与最近一条历史
重启后恢复（`~/.fenestra-showcase-clipboard/`，可用 `--state <dir>` 覆盖）。

## 文件地图与教学点

| 文件 | 承担 | 对应框架能力 |
| --- | --- | --- |
| `main.cpp` | 装配根：参数、RuntimeConfig、基线设定、e2e 双路判定 | `Runtime` 组合根、`window_state_file` 持久化 |
| `app.h` | 历史状态、JSON 小工具、观察线程 | `StateStore` 原子落盘、`Platform::post` 线程纪律、`deliver_topic_to_window` 事件定向投递 |
| `commands.cpp` | `clipboard.list/clear/copy` ＋仅 `--e2e` 注册的两个剧本命令 | `CommandRegistry::add`、`CommandResult`/`CommandError` 信封、默认拒绝（未注册＝网关 NotFound） |
| `ui.h` | 内嵌单文件页面＋e2e 剧本 | `kIpcClientJs` 内联（`invoke`/`onEvent`/AbortSignal 契约） |

线程纪律（本 showcase 刻意示范的坑）：三平台剪贴板后端不承诺跨线程读，所以
观察线程只负责「醒」，读写全部经 `platform().post` 回 UI 线程；post 排队的任务
用 `shared_ptr` 存活旗短路，watcher 析构后不悬垂。

## e2e 与 CI

```bash
ctest --test-dir build -R e2e_showcase_clipboard
```

`--e2e` 剧本结构定序（事件/回包推进，零固定 sleep）：捕获→队首→move-to-top
（含去重长度锚）→清空复位基线→再捕获；判定是双路的——JS 断言结论回传
（`app.e2e_finish`）**且**主进程独立回读落盘文件与捕获计数，两路都真才 0。
超时由观察线程兼任的看门狗收口（25s），红了是快红/有界红，不是挂死。
注册在 `CMakeLists.txt`（`e2e;gui` 标签、`FNS_STRICT_CSP=1`、Windows 无桌面 77 跳过），
随 ci.yml 三平台 job 跑。

## 打包全链路（从零到安装包）

本目录带 `Fenestra.toml`（`[app] name/identifier/version`）。在仓库根实拍：

```bash
cmake --build build --target fns_cli showcase_clipboard
mkdir -p /tmp/clip-proj/build /tmp/clip-dist
cp examples/showcase_clipboard/Fenestra.toml /tmp/clip-proj/
cp build/showcase_clipboard /tmp/clip-proj/build/        # Windows 为 build\Release\showcase_clipboard.exe
./build/fns package --dir /tmp/clip-proj --out /tmp/clip-dist --targets zip
```

产物名带版本与平台三元组（如 `showcase_clipboard-0.1.0-macos-arm64.zip`）。
macOS 另支持 `--targets dmg`，Windows `zip/msi/nsis`，Linux `zip/deb/appimage`。

## 迁移到 vite 前端（示教下一步）

页面是内嵌单文件（CI 零 node 依赖）。要换真实前端工具链：`fns init clip-app`
脚手架起步，把 `ui.h` 里的 DOM/JS 移进 `frontend/src/`，命令声明改走
`commands.h` + `fns-gen` 出 TS 绑定（`docs/getting-started.md` 第 4–6 节即此链路），
`fns dev` 热更新、`fns build` 收编产物。

## 能力声明 × 平台 × 验证层级

口径回指 `docs/capability-matrix.md`，不新设能力。验证层级图例：
**E2E**＝ctest e2e 用例（本机实跑记录见 `docs/evidence/fns11-showcase-20261206/`；
CI 三平台以对应 HEAD 的 per-job 定账为准，定账前勿称绿）；**人工**＝代码路径存在、
仅交互档未拍；**—**＝本 showcase 未使用。

| 能力 | win | mac | linux | 层级 |
| --- | :-: | :-: | :-: | --- |
| 自定义命令 list/copy/clear | ✓ | ✓ | ✓ | E2E（copy/clear 在剧本内）|
| 事件推送（clipboard.captured） | ✓ | ✓ | ✓ | E2E |
| 剪贴板文本读写 | ✓ | ✓ | ✓ | E2E |
| 历史落盘/重启恢复（最近一条，v1 口径） | ✓ | ✓ | ✓ | E2E（落盘回读）；恢复展示档＝人工 |
| 窗口状态持久化（window_state_file） | ✓ | ✓ | ✓ | 人工（框架侧有独立单测/真机档） |
| 变更检测＝轮询（默认 ≤300ms，非系统事件） | ✓ | ✓ | ✓ | E2E；延迟随 `--poll-ms` 可调 |
| `fns package` 出包 | ✓ | ✓ | ✓ | mac zip 实拍＝EVIDENCE 档；win/linux 待 CI/真机 |

## 已知限制（如实）

- 变更检测是轮询：框架无系统剪贴板监听 API，README 与事件载荷都不假装「实时」。
- v1 持久化只保最近一条历史（教学点在 `StateStore` 的原子读写，不做整表序列化）。
- 仅文本剪贴板（框架另有 html/png 面，本 showcase 未接线）。
- 单窗口应用；多窗/托盘/全局快捷键属 showcase③（#8 关账后另议）。
