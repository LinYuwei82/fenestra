# 追赶项 B 设计稿：受 capability 管控的 shell/sidecar 与 http 命令（#9）

> 状态：**已批准（D1–D7，2026-12-05）**；WP1 shell 面已落地（@b6f91bf 三笔），WP2 http 面已落地（WP2a 传输抽取 @70b0822＋WP2b 命令面 c018137）。
> 判据正文＝issue fenestra#9；本文只做裁决细化与工包拆分。

## 1. 范围

- `shell.execute` / `shell.spawn` / `shell.kill`：白名单外部进程；sidecar＝白名单条目指向
  应用捆绑二进制（`fns build` resources 段同步）。
- `http.fetch`：scheme/host 白名单的服务端代理，重定向逐跳校验。
- 两者默认拒绝、接入 CapabilityPolicy（网关既有闸门，capability＝命令同名）、拒绝信封
  `{code, detail}` 三要素（照抄 fs 纪律）。

不在本稿：CSS app-region（#14）、PTY/交互式终端、webview 级 fetch 拦截。

## 2. 裁决建议

### D1 · 白名单来源＝Fenestra.toml 配置节，框架按声明自动注册（fs 的 app-side 模型不沿用）

issue 正文明说「Fenestra.toml 声明允许的程序」——与 fs（app 传 `FsOptions`）不同，
shell/http 的白名单是**安全边界**，放配置文件更审计、也和 `[permissions]` 同一心智。

- 新增 `[shell]` 节：`[[shell.allowed]]` 数组，每项 `{ name, path, args }`：
  - `name`＝IPC 调用键（`shell.execute` payload 里的 `program`）；
  - `path`＝绝对路径，或 `$APPDIR` 前缀（应用目录锚定，sidecar 用），或裸命令名
    （运行期 PATH 解析，**要求条目显式 `resolve = "path"` 才允许**，默认拒绝 PATH 逃逸）；
  - `args`＝参数模板（见 D2）；
  - 顶层 `shell.max_output_bytes`（默认 256 KiB）、`shell.timeout_ms`（默认 30 s，
    命令级可覆盖，上限 10 min）。
- 新增 `[http]` 节：`allowed_hosts = ["https://api.foo.com", ...]`（scheme://host[:port]
  精确 origin，复用 `url_policy.h:20/:31` 的 `parse_url`/`normalize_connect_origin`）；
  `max_response_bytes` 默认 2 MiB。
- 注册时机：`Runtime::initialize()` 见配置声明才注册（新 `runtime_shell.cpp` /
  `runtime_http.cpp` TU，`runtime.h:341+` 私有声明块先例）；**未声明＝命令不存在＝网关
  NotFound＝默认拒绝且零破坏**（runtime.cpp 恰 500 行，禁止加行）。
- app-side 逃生门：同时导出 `register_shell_commands(CommandRegistry&, const ShellOptions&)`
  / `register_http_commands(...)` 自由函数（fs 模型），配置与代码双源时**配置节存在则以
  配置为准**（不做 merge，避免静默扩权）。

### D2 · 参数模板＝字面段＋单 token 占位符，禁 shell 解释器

- 模板是字符串数组，如 `args = ["--profile", "{0}", "--no-sync"]`：无 `{n}` 的段必须
  逐字相等；`{n}` 接受任意单个 argv token（不许再含空白的语义由 argv 数组天然保证）。
- 运行时 payload 传 `args: [string,...]`，按段数与字面段全等校验，不匹配＝`Forbidden`
  三要素（detail 点名 `Fenestra.toml [[shell.allowed]] name=...`）。
- 平台执行面：Windows `CreateProcessW`＋`quote_windows_arg`（MSVCRT 转义，#25 教训，
  `apply_win.cpp:35-59` 原样提取共用）；POSIX `posix_spawn` argv 数组
  （`plugin_host_transport_posix.cpp:180-216` 形态）。**任何平台都不拼 shell 命令行字符串。**

### D3 · spawn 输出面收窄：execute 捕获，spawn 不捕获（MVP）

- `shell.execute`＝跑完返回 `{exit_code, stdout, stderr}`（各自截上限，截断置
  `truncated` 旗）；Worker＋serial，命令 timeout 之外**自持 kill 状态机**（见 D4）。
- `shell.spawn`＝只回 `{pid}`（detached，新进程组）；`shell.kill {pid}`＝SIGTERM→
  有界等待→SIGKILL 升级（`dev_server.cpp:256-284` 判例；Win 走 Job Object kill-on-close
  ＋`TerminateProcess`，plugin host `plugin_host_transport_win32.cpp:190-306` 已证孤儿
  防线必须建 Job）。spawn 的 stdout/stderr 丢弃（`NUL`/`/dev/null`）；「长驻 sidecar 需要
  输出」留事件面独立笔（`shell.output` 事件＝后续账，不进本 issue 判据）。
- 只允许 kill 本 pid 表登记过的进程（进程内注册表，重启即失效），杜绝 pid 撞号杀用户进程；
  进程退出后句柄回收（waitpid/CloseHandle），`resource_leak_test` 同款 pending 归零断言＋
  leak_probe 子进程计数已有采样点（`examples/leak_probe/main.cpp:85`）。

### D4 · 超时＝主动杀，不等 executor 弃结果

命令执行器 timeout 只丢迟到结果不杀进程（`command_executor.h:17-26` 契约）——shell/http
handler 必须自持 deadline：到点 kill 子进程/断连后返回 `{code: timed_out 对应 Status,
detail}`（复用 `ipc_bridge.cpp:246/:251` 的 TimedOut 信封语义，handler 内部先杀再交还）。
`shell.execute` 的 kill 在收集线程内完成，保证返回时**无存活子进程**（孤儿判据）。

### D5 · http 传输层＝把 updater 的 HttpClient 抽成 kernel 公共层（updater 反向依赖）

`updater/include/fns/updater/http.h` 已是三平台统一抽象（get/get_stream＋非200零投递＋
分块间取消），抽取＝搬家而非重设计：

- 头移至 `include/fns/kernel/http_transport.h`（`fns::kernel` 命名空间），实现移
  `src/platform/http/{winhttp,curl,apple,none}.cpp`（CMake 选型逻辑 `CMakeLists.txt:161-181`
  随迁）；updater 保留 `fns/updater/http.h` 薄别名转发（include＋using），API 不破。
- 接口为 fetch 扩容：`HttpRequest { method, url, headers[], body }`＋`HttpResponse
  { status, headers[], body }`；**关闭平台自动重定向**（curl `FOLLOWLOCATION 0`、WinHTTP
  `WINHTTP_OPTION_REDIRECT_POLICY_NEVER`、NSURLSession delegate `willPerformHTTPRedirection`
  改判），重定向环由 `http.fetch` 命令层驱动：逐跳用 D1 的 origin 白名单校验 Location，
  ≤5 跳，超限/未声明 host＝`Forbidden` 三要素。
  （现状三后端都是自动跟随——curl `MAXREDIRS 20`、WinHTTP/NSURLSession 默认——**不关掉就
  做不了逐跳校验**，这是抽取必须动的第一个语义点。）
- 响应体上限 `max_response_bytes`（默认 2 MiB，超限截断置 `truncated`＋`body_b64` 场景先
  不做）：body 为合法 UTF-8 时原样返回；非法 UTF-8 返回 `{code: Failed, detail:
  "response body is not valid UTF-8 (binary not supported yet)"}`——MVP 边界如实。
- 返回信封：`{"status":200,"headers":{...},"body":"..."}`（headers 过滤
  `set-cookie` 原样透传与否＝透传，代理语义不归框架裁 cookie）。
- User-Agent 不冒充 updater：默认 `fenestra-http/1.0`，payload 可覆盖 header。
- Worker＋serial＝false（http 并发是常态，走 executor 普通队列；shell.execute 同样
  serial＝false，进程间无共享态——与 fs 的 serial＝true 不同，判据里注明）。

### D6 · tools/cli sidecar 捆绑＝`[package.resources]` 文件表＋安装期落盘，不做内嵌解压

asset_bundle 无解盘 API，内嵌二进制再解盘有签名/执行权限/杀软三重坑。MVP＝**目录捆绑**：

- `[package]` 增 `resources = [{ src = "tools/foo-cli", dest = "bin/foo-cli" }]`（dest 相对
  应用目录）；`fns build` 在 `build_project`（`tools/cli/src/main.cpp:194-222`）后拷贝落盘
  ＋POSIX 置可执行位；Windows/mac 走既有 CPack `install()` 规则扩展（`CMakeLists.txt:1386+`
  为框架侧，应用侧模板 `templates_project.cpp:96-101` 同步）。
- sidecar 白名单写法＝`path = "$APPDIR/bin/foo-cli"`；`$APPDIR` 解析＝
  `Platform::app_dir()` 既有面（无则新加 platform 查询，Win `GetModuleFileNameW` 目录段／
  mac bundle Resources 上层／Linux exe 目录）。
- 端到端 showcase＝examples 下新 example 或既有 example 加一个 echo CLI（`fns build` 三平台
  可调用），真机判据 Win200/H255 重点（空格/中文/引号注入样例）。

### D7 · 安全边界文档四件套

api.md 新节（命令契约＋payload/返回形状）、capability-matrix 增 shell/http 行（平台×验证
层级）、troubleshooting「白名单不匹配/重定向被拦」排障节、本稿 §4 注入纪律（无 shell
解释器、argv 数组、Windows 宽参数）写进文档正文。

## 3. 命令面（descriptor 形状）

| 命令 | capability | exec_on | serial | timeout |
|---|---|---|---|---|
| `shell.execute` | 同名 | Worker | false | 30 s 默认，payload 可覆 |
| `shell.spawn` | 同名 | Worker | false | 5 s（仅建进程） |
| `shell.kill` | 同名 | Worker | false | 5 s |
| `http.fetch` | 同名 | Worker | false | 30 s 默认，payload 可覆 |

- payload 守卫照 fs：未知字段/类型错＝`InvalidArgument`（三要素 detail 点名缺失键）；
  白名单外/模板不匹配/未声明 host＝`Forbidden`。
- 注册面测试克隆 `tests/fs_commands_test.cpp:93-123`（registered 计数、capability==name、
  exec_on/serial 断言）＋网关帧级 `events_security_test.cpp:127-199` 同款 forbidden 断言。

## 4. 工包拆分（串行，逐包复核门同 #8 纪律：ctest＋format＋500 行＋Debian syntax＋变异实测）

- **WP1**＝kernel shell（`shell_commands.{h,cpp}`＋win32/posix 执行半段＋配置解析节
  `[shell]`＋`runtime_shell.cpp` 注册＋`tests/shell_commands_test.cpp`）。判据：模板匹配
  全分支、注入样例（空格/中文/引号/`"`/`\\`）单测表驱动、timeout-kill 真进程用例（用
  sleep 二进制跨平台桩）、kill 注册表语义、孤儿断言（测试内枚举子进程计数）。
- **WP2**＝http 传输层抽取搬家（updater 四实现→`src/platform/http/`，薄别名，updater 既有
  测试全绿为拆前基线）＋`http_commands.{h,cpp}`（`[http]` 节、逐跳重定向环、UTF-8/上限
  边界）＋`tests/http_commands_test.cpp`（复用 `tests/support/local_http_server.*` 环回（原 `updater/tests/`，中立化迁出）
  server 判例，重定向逐跳拦截用例）。
- **WP3**＝tools/cli resources＋`$APPDIR` sidecar＋example 端到端（本地 mac 档先行，
  Win/Debian 真机档随 WP4）。
- **WP4**＝真机判据轮（Win200/H255 注入样例＋三平台 sidecar e2e＋leak_probe 扩展跑）＋
  文档四件套回写＋capability-matrix 增行。

## 5. 风险与开放项

- **NSURLSession 关闭自动重定向**需 delegate 且当前实现是 semaphore 同步风格——搬家时一并
  扩 delegate 面，风险在 mac 档（mac 本机可全测，风险最低）。
- **WinHTTP redirect policy** 是 session 级选项，updater 与 fetch 的超时/UA 不同——
  扩展 `HttpRequest` 携带 per-request 选项，勿共享 session 缓存。
- `[shell]`/`[http]` 是 config 解析器（自定义子集，非真 TOML）的首个「表数组」节
  （`[[shell.allowed]]`）：`config_lexical.cpp` 需支持 `[[section.array]]` 形态——**这是
  本稿唯一的净新增解析面**，工作量单列在 WP1；若嫌重可退化为
  `shell.allowed = "name|path|arg1|arg2; ..."` 分号行式（丑但零新语法），批准时裁定。
  （已裁：保留表数组，WP1 已按此落地并过门；见 §6 复审补注。）
- posix 端 `posix_spawn` 无 setpgid file action 标准保证——POSIX 半段建议 fork+exec
  （dev_server 判例）而非硬套 posix_spawn，细节 WP1 落码时定。
- http.fetch 与 `allowed_connect_origins`（CSP）是两条独立闸：前者管框架代理，后者管
  webview 直连；文档要写清互不隐含。

## 6. 状态

- 2026-12-05 深夜：初稿落盘（基于 @f892d4a 源码实测的复用面清单，file:line 已核）。
  D1–D7 待裁；批准前不动产品码。
- 2026-12-05：D1–D7 批准，WP1 开工。
- 2026-12-05（复审补注，两处文档口径）：
  - **D1 配置唯一来源**：`[shell]`/`[http]` 白名单以 Fenestra.toml 为**唯一生效来源**；
    应用代码直调 `register_*_commands` 仅作库级默认值/逃生门，配置节存在时以配置为准
    （不 merge）。配置没写＝命令面不存在＝网关 NotFound——api.md（WP4）必须把这句写进
    命令面节，防「代码声明了就能用」的误解。
  - **D3 spawn 适用场景**：spawn 丢弃 stdout/stderr＝只用于**后台常驻进程**；需要看输出
    的场景（调试工具、取结果）用 shell.execute。`shell.output` 事件是后续账，不进本 issue。
  - **量级项裁定**：表数组 `[[shell.allowed]]` 已随 WP1 落地并通过门（ctest 90/90＋
    Debian 语法档），不再退化分号行式；`[http]` 为标量＋既有列表语法，零新增解析面。
