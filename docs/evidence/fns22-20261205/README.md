# fenestra#22 WP2/WP3 win32＋mac 行为档证据（2026-12-05）

构建件＝工作树（main `7e4f213` ＋ #22 quit 线程限定改动，未提交）。隔离构建目录 Win200 `D:\fns22`（VS 17 2022，Debug，`-DFENESTRA_ENABLE_ZSTD=OFF`），会话 0 直跑。同步＝`git ls-files`（除 `docs/evidence/`）＋新测试文件 tar，MD5 对齐（`393ce5feb7…`）。

- `cfg22.log`／`build22.log`／`ctest22.log`＝正码 configure/构建/`ctest -R "win32_(quit|window)"` 2/2 Passed（`win32_quit_threading 0.52s`＝actor 线程 500ms 延迟 quit 路径实证；`win32_window_lifetime` 同批绿＝#21 回归）。
- `build22m.log`／`ctest22m.log`＝**变异件红锚**：`quit()` 回退裸 `PostQuitMessage(0)`（旧缺陷＝WM_QUIT 投调用线程队列）后 `win32_quit_threading` **Timeout 59.99s**（CTestRC=8）＝场景 1 判活必红，挂死形态与 #22 正文一致。
- `build22r.log`／`ctest22r.log`＝修复件复原复跑 Passed 0.55s（红绿同批配对）。

`ctest -R "win32_"` 粗轮中 `win32_file_drop*`/`win32_close_guard` Not Run＝**既有 e2e_guard 77 跳过约定**（无交互桌面），非回归。

档位＝契约测试 exe Win200 真机（会话 0）＋变异必红；Debian13/CI 档与桌面级（race/noclose actor quit 自然退出）待后续轮。工作树未提交。

## mac 探针档（同日追加，#22 §4 观察项实测）

一次性探针 `mac/cocoa_quit_probe.mm`（/tmp 构建，链 build-mt18 静态库；每进程一场景，15s 看门狗）。日志＝stderr 输出；pre-main/pre-actor 两件为空＝run 未返回被看门狗 kill（rc 137），挂死即证据本体。

- `out-actor.log`＝**ok**：run 已起＋actor 线程 500ms 延迟 quit → `run()` 返回 0 且窗未销毁＝cocoa 非主线程 quit 无需转发层（AppKit stop/postEvent 跨线程受得住）。
- `out-pre-main.log`／`out-pre-actor.log`＝**挂死**：装配期（run 未起）quit（主线程与 actor 同型）→ `[NSApp run]` 永不返回＝cocoa 存在与 win32 旧缺陷同族的 pre-run 洞（`stop:` 无持久状态）。

固化档＝`tests/cocoa_quit_threading_test.mm`（探针定稿后扩为三场景，见下节；`cocoa_quit_threading` TIMEOUT 60）。本机 build-mt18 全量 ctest 81/81 绿（新档含）。
### mac 落码配对（同日追加，#22 §7.1 选项①执行）

- `ctest-cocoa-mutant.log`＝**变异红锚**：cocoa `quit()` 回退旧形态（无置旗直投 stop）→ `cocoa_quit_threading`（三场景）Timeout 判红（ctest 60s kill）。
- `ctest-cocoa-good.log`＝复原复跑 Passed 1.01s（红绿同批配对）。同轮全量 ctest 81/81 绿（build-mt18，mac 物理桌面）。
