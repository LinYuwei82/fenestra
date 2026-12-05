# #8 真机档证据（2026-12-05 深夜）

issue #8「高频窗口与系统集成能力」追赶轮的真机执行证据。结论口径与判例见
`docs/catchup-window-system.md` §7 与 `docs/capability-matrix.md` §3.12–§3.15、§4.1 第 8/9 项。
本目录只存原始证据，判读在 docs。

## 源码锚点

- 同步基线＝`57cb855`（tar 打包工作树内容），驱动为本仓
  `examples/system_showcase/main.cpp`（argv 六模式 `hotkey|autostart|state|frameless|focus|instance`，
  判据行 `SHOWCASE <TAG>` 走 stdout、框架 JSONL 走 stderr，**不注册 ctest**）。
- 同步时该文件带一处**未提交**改动（frameless 面板 HTML，仅服务截图观感）：
  sha256 `b639bed6fb488e1895888c55e07622633d232de85f27168e28dd289a9f41707a`，
  三台机器字节相同。
- 收证后 main 前移的 `4e062b9`／`2fb9d98` 只碰 `.github/workflows/release.yml` 与
  `scripts/sign_windows.ps1`，不触 #8 面 ⇒ 三台跑的是同一份源码。
- mac 另跑仓内 `tests/hotkey_cocoa_tap_test.mm`（ctest #80，Passed 1.11 s）。

## 三台环境

| 目录 | 机器 | 系统 | 构建 |
| --- | --- | --- | --- |
| `mac/` | 本机 | macOS 15.8.3 / arm64 | 仓内 `build-8r`（Xcode Release） |
| `win200/` | `192.168.2.200` | Windows 10.0.26300.9974 | `D:\fns8r`，VS 17 2022 Release，`ZSTD=OFF`、`FENESTRA_BUILD_TESTS=ON`（关则无该目标） |
| `debian13/` | `192.168.50.130` | Debian 13 trixie / Linux 6.12.115+deb13.1-amd64 | `~/fns8r`，Makefiles Release；`xvfb-run -a -s "-screen 0 1280x800x24"`，xserver 21.1.16、xdotool 3.20160805.1 |

Win 侧 console 会话（session 1）的跑法＝`schtasks /Create ... /SC ONCE /RL HIGHEST` + `/Run`，
外层 CRLF `.cmd` 包装；ssh 直接跑落在 session 0（见「已知环境约束」1）。

## 目录内容

- `mac/`：`mac-run.txt`（WP3 基线／离屏 clamp／损坏回落／maximize、WP2 自启四态、
  WP4 窗口与拖拽、#26 focus、二实例转发）、`wp4-frameless.txt`、
  `frameless-transparent.png`（圆角＋半透明实拍）、`wp1-hotkey-tap-ctest.txt`，
  以及首轮分档 `fns8-{as,as2,fr,hk,run1-3}.{out,err}`。
- `win200/`：`res-wp1-console.log`（console 会话 WP1 命中/自注册档；**其 clash 段＝串行首轮、
  双 ok 属假阴**，冲突判据以 `res-b.log` 重叠轮为准）、`res-b.log`（重叠对撞 `conflict` RC=3
  ＋异组合并存 ＃26 focus／二实例）、`res-c.log`（WP3 五档＋WP4）、`res-reg-absent.txt`、
  `as-{on,off,get}.txt`＋`as-get.err`／`res-hk-session0.log`（session 0 反证）／
  `cfg2.log`／`build-sc.log`、`res/*.txt|err`（WP3 五档＋WP4＋#26 逐档）、
  `res/wp4-screen.png`、`res/wp4b-screen.png`、`res-wp4b.log`、
  探针源 `fns8r-hkgle.ps1`。
- `debian13/`：`run-evidence.txt`（WP1a–d＋WP2＋WP3＋#26 汇总流水）、`res/*.log`
  （逐档原始输出，含 WP4 的 `xprop`/`xwininfo` 外部探针）、`res/wp1-xprobe.log`
  ＋源 `fns8r-xprobe.c`／`fns8r-xprobe2.c`／`fns8r-deb-xprobe.sh`（纯 C 反证）。

## 每档判据（日志行 ＋ 外部探针双料）

- WP1：`REGISTER ... status=ok` / `HIT seq=1` / `SUMMARY hits=1` / 对撞进程
  `REGISTER ... status=conflict`＋`CLASHRC=3` / 异组合双 `ok`（`DISTINCTRC=0`）；
  探针＝同拍对撞进程、注册表与 `.desktop` 侧写、退出后重注册。
- WP2：`SET action=on|off status=ok` ＋ `GET enabled=1|0` 四态；探针＝
  `reg query HKCU\...\Run`、跨进程 `autostart_enabled()` 读数、
  `~/.config/autostart/<id>.desktop` 逐字内容与删除。
- WP3：`RESTORED_GEOMETRY` / `GEOMETRY_AFTER_MOVE` / `state_corrupted{entry_invalid}` /
  落盘 JSON；探针＝状态文件字节、屏外坐标注入、JSON 断尾注入。
- WP4：`WINDOW_SHOWN open=1 frameless=1 transparent=1`；探针＝Win style/exstyle 位解码
  ＋截图、mac 截图、Debian `_MOTIF_WM_HINTS` decorations=0 ＋ `Depth: 32` ＋ `IsViewable`
  （Xvfb 截图全白＝既有判例，降级三料）。
- #26：`FOCUS index=0/1` 交替；二实例＝`CLAIM state=2` Secondary RC=0 ＋ Primary
  `FORWARDED payload=["deep://demo"]`。

## 已知环境约束（不记作产品红）

1. **Win ssh＝session 0**：`RegisterHotKey` gle=1459（需交互式窗口站）→ 框架映射
   `Status::Failed` 属如实上报；热键档改由 console 会话跑（`res-wp1-console.log`）。
2. **Xvfb＋xdotool 不产出 passive-grab 的 `KeyPress`**：同配置**独立纯 C
   `XGrabKey` 探针**亦不触发（仅见修饰键 37/64 与 `MappingNotify` type=34），
   故 `debian13` 的 `hits=0`＝触发面不可证，非后端缺陷；libXi 缺符号致 XTEST 探针未建。
3. **裸 Xvfb 无 WM**：最大化几何不生效；起 `xfwm4 --replace` 后 xprop 见
   `_NET_WM_STATE_MAXIMIZED_{HORZ,VERT}`、`_NET_FRAME_EXTENTS=0,0,24,0`、1280×776。
   GTK maximize 异步 ⇒ 同拍读数与落盘读数分开看（驱动 `max=0`／文件 `"maximized":true`）。

## 未覆盖项（留后续真人／专项轮）

mac 物理实按热键；Win 重启后自启拉起；Debian 真桌面会话的自启与热键触发；
H255 双屏拔线 clamp 与跨 DPI；真实桌面合成器下的透明观感与无边框拖拽/贴边手感；
页面级多窗转发「只达目标窗」双窗页订阅档（契约层已锚
`tests/event_forwarding_test.cpp:217` 起，本轮无页面侧运行证据）。
