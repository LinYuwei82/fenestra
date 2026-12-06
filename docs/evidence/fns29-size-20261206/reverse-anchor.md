# dead_strip 反向锚扩面（注册剥离变异 → e2e 必红）

命题（#29 子任务 3）：`/OPT:REF`＋`/dead_strip` 把「仅经容器注册」的命令引用当作可裁——
既有单测断言之外，把证据推到 **子集 e2e／真实 invoke** 面，并给反向锚：
**「注册被剥离」的变异体必须红**，绿对照与还原后置同轮闭环。

变异定义（两平台同一刀）：`examples/ipc_smoke/main.cpp` 注册行改为常量短路，
`const bool greet_added = true;  // MUTATION: registration stripped`——invoke 面从此拿不到 `app.greet`。

## mac 锚（本机 arm64，size 档 `-Oz`+dead_strip）

| 件 | 读数 |
|---|---|
| 变异源 | `/tmp/fns29-anchor/src/ipc_smoke/main.cpp:37`（marker 行 grep 命中） |
| 变异体 | `/tmp/fns29-anchor/ipc_smoke_anchor`＝1,015,968 B，`6d13501916e0d94a505e83da5fb2628e87f86551167d6f623c39d1bc052e99c4` |
| **红（变异体真跑）** | `/tmp/fns29-anchor/anchor-run.out`：`runtime.initialized` 后 **`{"level":"warn","message":"ipc.error","fields":{{"code":"not_found"}}}`**，无 `ipc_smoke: OK`，进程滞留被外部终止 |
| 绿对照（干净件同 harness） | `build-size-mac/ipc_smoke`：`ipc_smoke: OK`（`/tmp/fns29-e2e-ipc_smoke.oz.out`） |
| 刀落证据 | 变异体与干净 size 件字节/sha 不同；且红因精确落在点名断言路径（not_found） |

## Windows 锚（PC@192.168.2.200，build-size 档）

Windows 首刀（r1，缓冲 stdout）在 console 会话被 40s 硬杀时输出整体丢失（`MUT-STDOUT` 空＝取证缺陷非产品红），
故 r2 在变异源同时加 `setvbuf(stdout, nullptr, _IONBF, 0)` 把 stdout 改无缓冲，重做全闭环：

| 件 | 读数 |
|---|---|
| 干净 size 件 | 806,400，`d64ce179364d89249ced102182d39048d76cc3a0821f5b509c9c456ca7a81987` |
| 变异体 r2 | 804,864（**−1,536 B**＝注册代码被裁的字节刀痕），`dd473d2f720042f4cf3751da9fff10e4db39aa646d4084095ae30a51d5ea2b92` |
| 绿对照 ×2 | 干净 size 件与干净 rel 件（`a5acda9e…683b`）console 会话真跑均 `ipc_smoke: OK` |
| **红（变异体真跑，schtasks 落 console 会话）** | `D:\fns29-mut5.log`：VERIFY 钉死跑件 sha＝`dd473d2f…2b92`；stdout 逐行 `runtime.initialized` → **`ipc.error {"code":"not_found"}`**；终态 **`MUT5-KILLED-ALIVE=1`**（进程滞留，无 `ipc_smoke: OK`） |
| 还原后置 | 源树复原 `D:\fns29-main-orig.cpp` 重编后 size 件复算＝`d64ce179…1987`（与变异前书值逐字符同） |

### 判例登记

- 假红一轮被否证弃用：mut4 批的 `for %F`（单 %）语法错令拷贝段中止（CP1-RC=1），RUN 段跑的是旧件——
  其「红」不作证据；重做 anch3/anch4 干净 staging 后（VERIFY 先行钉 sha）才采 mut5 账。
- Windows 变异体必须走 console 会话（schtasks ONCE＋/Run）：ssh Services 会话无桌面 ⇒ WebView2 直接 77-skip，不构成 e2e。
- 缓冲 stdout＋硬杀＝取证黑洞；杀进程剧本前必无缓冲（r2 加 setvbuf 的动因）。

## 结论

dead_strip 裁「注册面代码」在 **mac 与 Windows 两侧、e2e 真实 invoke 面上都可被反向锚逼红**，
红因精确＝`ipc.error not_found`，且字节刀痕（−1,536 B）与红相互独立地各证一刀。
「仅凭单测断言绿」不能覆盖该风险；命令注册面的尺寸门应保留 e2e 层。
