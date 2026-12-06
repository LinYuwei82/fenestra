# cmdgen 序列化方案：struct 返回值与 64 位整型（issue #4 · phase 2）

> 状态：**已拍板，待实现**。四项口径由维护者于 2026-12-04 确认；本文档是实现与审查的唯一依据，代码改动逐条对应本文。
>
> 范围声明：本文只覆盖 fenestra 框架侧（runtime + cmdgen + 前端绑定生成 + 文档）。**mdpad 4 个手写 JSON 绕行命令的转换后置**，等 #6 Phase B session 对 `commands.cpp/h` 的改动落账后单独一笔执行（决策：框架先行，消费后置；关账评论分两段交账）。

## 1. 背景与现状

phase 1（已双推，main=`3f82a0d`）只做诊断与封堵，不支持出码：

- `tools/cmdgen/src/validator.cpp` 对 struct 返回值（:106-109）与 64 位整型参数/返回值（:32-38）一律报错退出，无产物落盘——"类型撒谎"被拒绝出码掩盖，未真正移除。
- `include/fns/command_runtime.h` 的整型模板 `Value::from` 对所有整型输出**裸 JSON number**（:36-40）；而 `tools/cmdgen/src/type_map.cpp` 把 int64/uint64 映射为 TS `string`（:163-167，防 JS 2^53 精度丢失）——两侧口径相反。
- `src/kernel/command_runtime.cpp` 的 `to_json()`（:103-120）会把"单个 JSON 字符串值"解码去引号回传（防 string 返回值双重编码）。**陷阱**：64 位若简单包成 `Value("\"123\"")`，引号会在这里被剥掉。
- `tools/cmdgen/src/emitter.cpp`：struct 参数已走 `fns::Codec<T>::from`（:177）；返回值恒走 `Value::from`（:186-193），无 struct 分支；TS 绑定 `invoke<ts_return>(…)` 直接透传原始文本、不 parse（:146-152）。
- `packages/fenestra-client`：`invoke` resolve 原始响应文本、不自动 JSON.parse（设计决策，index.js:24 与 index.d.ts:37-41 均有注释）。
- `fns::Codec` 仅声明未实例化（command_runtime.h:109-113），全仓无任何特化用户。
- `fns::Value` 目前**没有任何单元测试**（tests/ 下无引用）。
- `fns::kernel::json_escape` 在 `include/fns/kernel/log.h:65` 公开，可直接被生成物复用。

## 2. 已拍板口径（决策记录）

| # | 决策点 | 口径 | 落选方案与原因 |
|---|---|---|---|
| D1 | struct 返回值 C++ 侧 | **生成端聚合序列化**：cmdgen 按 `StructDecl` 字段表自动生成序列化函数，应用直接 `return struct` | 手写 `Codec<T>::to` 特化：与参数对称但每个结构体两份样板，mdpad 绕行只是挪位置，收益有限 |
| D2 | 前端 parse 语义 | **生成绑定内显式 parse**：非 string 返回值的绑定出 `.then(t => JSON.parse(t) as T)` | 帧 flag 自动 parse：要动 IPC 帧协议 + 内置客户端脚本 + 双端一致性测试，且推翻"invoke 不自动 parse"的既有决策；client 新增 `invokeJson`：牵动 npm 发布链与版本耦合 |
| D3 | int64/uint64 | C++ 出**带引号 JSON 串**，TS 维持 `string` | 裸数字 + TS 改 number：推翻 phase 1 review"防 2^53 精度丢失"立场，超限值静默失真 |
| D4 | mdpad 收口 | **框架先行**；4 命令转正式签名 + 真机回归等 #6 Phase B 落账后另笔 | 现在并发改 commands.cpp/h：与 Phase B session 冲突/rebase 成本 |

## 3. 端到端口径表（新契约，文档同步的依据）

| C++ 返回类型 | Value 文本 | 帧文本（to_json 后） | 生成绑定 | 前端收到 |
|---|---|---|---|---|
| `std::string` / `std::string_view` | `"…"` | 解码去引号 → 原始文本 | `invoke<string>(…)` 透传 | `string`（现状不变） |
| `bool` / 32 位内整型 / `float` / `double` | `true` / `42` / `3.5` | 同左（JSON 文本） | `invoke<string>(…).then(t => JSON.parse(t) as number/boolean)` | `number` / `boolean` |
| `int64_t` / `uint64_t` / `long long` / `std::size_t` | `"42"`（带引号，不被剥） | `"42"` | 同上，cast `string` | `string` |
| 本文件已声明 struct | `{"…":…}` | 原样 | 同上，cast `Struct` | 对象 |

统一判据一句话：**C++ 返回类型为 `std::string` / `std::string_view` → 绑定透传；其余一律绑定层自动 JSON.parse**。注意判定基准是 C++ 返回类型而非 TS 类型——int64 组在 TS 侧同样是 `string`，但帧文本带引号，必须 parse 才能得到不带引号的字符串值。这条同时保住 mdpad 现行"命令返回 JSON 文本、前端自 parse"的用法（string 返回值零变化）。

## 4. 设计明细

### 4.1 运行时 `Value`（include/fns/command_runtime.h + src/kernel/command_runtime.cpp）

1. 私有构造扩为 `Value(std::string text, bool is_error, bool json_text = false)`，新增成员 `bool json_text_ = false`。语义：text_ 已是最终 JSON 文本，`to_json()` 不得解码。
2. 整型模板按宽度拆两个约束：
   - `sizeof(T) < 8`（非 bool）：现行为逐字不变（裸数字）；
   - `sizeof(T) == 8`（非 bool）：新分支 `Value("\"" + std::to_string(value) + "\"", false, true)`。
3. `to_json()` 首行改为 `if (error_ || json_text_) return text_;`，其余解码路径不动。
4. **删除 `Codec<T>::to` 声明**：聚合序列化路线下该扩展点是死 API（字段矩阵不支持时 validator 直接报错，不给 Codec::to 兜底口子）；留声明属半成品。`Codec<T>::from`（参数解码）保留。
5. 边界盘点：全仓 `Value::from(` 调用点（fs 命令、cmdgen 生成物、dialog 路径）中 `sizeof==8` 实参逐一列出供 diff 审查确认无隐性行为变化。

### 4.2 type_map.cpp

| 类型 | 现映射 | 新映射 | 理由 |
|---|---|---|---|
| `long` / `unsigned long` | number / 未映射 | **拒绝**（`to_ts_type` 返回 nullopt，validator 定向报错） | 宽度平台相关（Win 32 / Unix 64），序列化口径无法统一；phase 1 拒绝在前，无既有生成物受影响 |
| `std::size_t` / `size_t` | number | **string**（并入 64 位组） | 受支持平台上均 64 位，运行时 `sizeof==8` 会加引号，TS 必须跟改才不撒谎 |
| `std::optional<T>` | `T \| undefined` | **`T \| null`** | 序列化缺省出 `null`（JSON 惯例）；`undefined` 与 `JSON.parse` 结果不符即撒谎。全仓无 Codec 特化用户，口径变更无既有依赖 |

其余映射不动。

### 4.3 validator.cpp

1. `is_supported_return_scalar`：
   - 64 位组（int64/uint64/long long/std:: 变体 + size_t）从拒绝改**接受**（口径已对齐 D3）；
   - `long` / `unsigned long` 定向拒绝，文案："宽度随平台变化（Windows 32 位 / Unix 64 位），序列化口径无法统一。修法：改用 int32_t / int64_t 显式宽度类型。"
2. struct 返回值拒绝分支（:106-109）替换为：返回类型（expected 解包后）为本文件已声明 struct → 放行，并**递归校验返回值可达闭包**的字段支持矩阵（§4.4）；闭包内字段不在矩阵 → issue（定位到 `结构体 'X' 字段 'y'`，文案给可改类型清单）。
3. 顶层容器返回（`vector` / `optional` / `map` 直接作返回类型）仍拒绝，文案更新："phase 2 顶层返回仅支持标量与 struct。修法：包进 struct 返回。"
4. 参数侧维持现状（string/int/bool/double + Codec struct），仅文案微调："phase 2 仅打通返回值方向的 64 位与 struct；参数侧 64 位需 `Value::View::require` 扩展，另行排期。"
5. **仅被用作返回值的 struct 闭包**受字段矩阵严格校验；只作参数的 struct 维持现有宽松（Codec 用户自解码），避免打破参数路线。

### 4.4 emitter.cpp（核心增量）

**字段支持矩阵**（返回值可达 struct 的每个字段，类型名白名单匹配，不做表达式推理；`char`、枚举、`shared_ptr`、未声明标识符等一律 validator 报错，不静默出 `unknown`）：

| 字段类型 | 出码表达式 | JSON 结果 |
|---|---|---|
| `std::string` / `std::string_view` | `detail::j_text(v.f)` | 转义串 |
| `bool` | `detail::j_bool(v.f)` | `true`/`false` |
| ≤32 位整型白名单 | `detail::j_int(v.f)` | number |
| 64 位整型白名单 | `detail::j_int(v.f)`（模板按 sizeof 分派） | 带引号串 |
| `float` / `double` | `detail::j_real(v.f)` | number（to_chars 最短往返） |
| 嵌套已声明 struct S | `detail::to_value(v.f).to_json()` | 对象 |
| `vector<支持类型>` | `detail::j_array(v.f, [](const auto& e){ return <expr(e)>; })` | 数组 |
| `optional<支持类型>` | `(v.f ? std::string(<expr(*v.f)>) : std::string("null"))` | 值或 `null` |
| `map / unordered_map<std::string, 支持类型>` | `detail::j_object(v.f, [](const auto& k, const auto& val){ return detail::j_text(k) + ":" + <expr(val)>; })` | 对象 |

**registry_cpp 生成物形状**（有返回值可达 struct 时才注入 helper 段，并补 `#include <charconv>`、`#include "fns/kernel/log.h"`）：

```cpp
namespace fns::gen::detail {
inline std::string j_text(std::string_view s) { return "\"" + ::fns::kernel::json_escape(s) + "\""; }
inline std::string j_bool(bool v) { return v ? "true" : "false"; }
template <class T> requires(std::is_integral_v<T> && !std::is_same_v<T, bool> && sizeof(T) == 8)
inline std::string j_int(T v) { return "\"" + std::to_string(v) + "\""; }
template <class T> requires(std::is_integral_v<T> && !std::is_same_v<T, bool> && sizeof(T) < 8)
inline std::string j_int(T v) { return std::to_string(v); }
inline std::string j_real(double v) { char buf[64]; const auto r = std::to_chars(buf, buf + sizeof(buf), v);
    return r.ec == std::errc{} ? std::string(buf, r.ptr) : std::string("null"); }
template <class C, class F> inline std::string j_array(const C& items, F&& f) { /* "[" ,拼接 "]" */ }
template <class M, class F> inline std::string j_object(const M& m, F&& f) { /* "{" ,拼接 "}" */ }

// 按依赖拓扑序（被引用 struct 先出码；引用环在 C++ 层本就编不过，cmdgen 不诊断）
inline fns::Value to_value(const Meta& v) { /* … */ }
inline fns::Value to_value(const FileResult& v) {
    std::string o = "{";
    o += "\"name\":" + j_text(v.name);
    o += ",\"size\":" + j_int(v.size);        // int64 → "123"
    o += ",\"tags\":" + j_array(v.tags, [](const auto& e) { return j_text(e); });
    o += ",\"meta\":" + to_value(v.meta).to_json();
    o += ",\"extra\":" + (v.extra ? std::string(j_text(*v.extra)) : std::string("null"));
    o += "}";
    auto out = fns::Value::parse(o);          // 防御：parse 失败回错误信封，不产非法帧
    if (!out) return fns::Value::error({std::string("聚合序列化失败: FileResult")});
    return *out;
}
}  // namespace fns::gen::detail
```

嵌套 `to_value(...).to_json()` 依赖既有事实：object 文本不以 `"` 开头，解码路径不触碰，原样透传。

**adapter 返回值分支**（emitter.cpp:186-193）：解包 expected 后为已声明 struct → `return fns::gen::detail::to_value(*result);`（非 expected 直接 `to_value(call)`）；标量维持 `fns::Value::from`。

**TS 出码**（emitter.cpp:146-152）：`ts_return == "string"` 现状逐字不动；否则函数体改为

```ts
return invoke<string>("name", { … }, { signal }).then((text) => JSON.parse(text) as T);
```

接口生成不动：字段名原样（JSON key = 成员名，与参数侧 `args.at(name)` 口径一致；`to_camel` 仅作用于函数名）；`has_default` 字段保留 `?`——参数/返回共用同一 interface，`?` 表达参数侧可选性，返回值对象该键总存在，文档注明。

### 4.5 client 包（packages/fenestra-client）

**运行时零改动，不发新版**。仅 index.js `invoke` JSDoc 与 index.d.ts:34-45 注释补一句：生成绑定已对非 string 返回值自动 JSON.parse；绕过绑定直接 `window.__fns.invoke` 仍需自行转换。

## 5. 测试矩阵

新增 `tests/command_runtime_test.cpp`（CMake 链 fns_kernel，`add_test`）——补 Value 零单测的空洞：

- 64 位 `from` → `to_json` **保留引号**（int64_t / uint64_t / long long / size_t）；
- string `from` → `to_json` 去引号（回归护栏，行为不得变）；
- ≤32 位整型 / bool / double 裸文本；负值、0、`INT64_MAX`、`UINT64_MAX`；
- error 值 `to_json` / `error_message`；`parse` 合法/非法/带空白；`View::require_*` 与 `at` 缺省 "null"。

`tests/cmdgen_test.cpp`：

| 用例 | 动作 |
|---|---|
| `kUnsupported` 中 `FileResult load()`、`std::int64_t big()` | 负例**转正**（移入新正例源） |
| struct 返回值正例 | validate 通过；registry 含 `detail::to_value`、拓扑序、helper 段与 include；TS 含 `.then((text) => JSON.parse(text) as FileResult)` |
| "厨房水槽" struct（string + bool + int32 + int64 + double + optional + vector + 嵌套 struct + map） | 字段级出码形状断言（含 `: null`、`j_array`、`j_object`） |
| int64 返回值正例 | registry `Value::from` 调用不变 + TS `Promise<string>` parse 形状 |
| 负例 | `long` 返回拒绝（新文案）；返回值 struct 含矩阵外字段（如 `std::shared_ptr`）拒绝；顶层 `vector`/`optional` 返回仍拒绝（文案更新断言）；参数 64 位仍拒绝（文案更新断言）；`void` 拒绝不变 |
| 既有断言 | :122 `invoke<number>(\"window_size\"…)` → 新 parse 形状；:280 issues 计数随转正重算；:118/:113 string 返回形状**必须不变**（回归护栏） |
| 无产物落盘 / `--check` 漂移 | 既有机制覆盖新出码：转正后的 struct 源正常产出，`--check` 零漂移 |

构建与运行：独立目录 `build-iss4p2` 全量构建 + 全量 ctest；`fns gen bindings --check` 对现有产物验证；vanilla-ts 模板四步 macOS 实测；Windows 真机（192.168.2.200，schtasks 桌面会话法见既有 remote-test 记录）随回归批次。

## 6. 文档同步清单

| 文件 | 改动 |
|---|---|
| `docs/api.md` | 命令层新增"返回值序列化口径"小节：§3 表 + §4.4 字段矩阵 + Codec 参数侧边界 + 绑定自动 parse 语义 + size_t/long/optional 口径 |
| `README.md:24` | "复杂类型需补齐 Codec / Value::from，成功响应不自动 JSON 解析" → struct 返回值与 64 位序列化已由生成器支持；参数复杂类型仍需 `Codec::from`；生成绑定对非 string 返回值自动 JSON.parse |
| `docs/getting-started.md` | 核查返回值类型口径段落，如提及"返回值需手工 parse"则同步 |
| `mkdocs.yml` | nav 注册本文档（设计文档条目，与"外部事件设计"并列） |

## 7. 风险与边界（逐条关闭清单）

1. **`to_json` 回归面**：仅 `sizeof==8` 整型的 `from` 走新分支；string/bool/≤32 位/double 全链路逐字不变。实现时在 diff 中附全仓 `Value::from(` 调用点盘点。
2. **size_t / long / optional 的 TS 映射为收紧性变更**：phase 1 拒绝出码在前，无既有生成物受影响；diff 时点名是否有手写 .d.ts 依赖旧映射。
3. **`Codec::to` 删除**：若未来要开放"用户自定义返回值序列化"，恢复声明 + SFINAE 分派即可，不构成不可逆决定。
4. **optional→`null` 同时作用于参数接口**：参数解码由用户 Codec 自决，文档写明 `args.at(k)` 见 `"null"` 即缺省。
5. **聚合序列化只认类型名白名单**：矩阵外字段一律 validator 报错，不静默降级 `unknown`。
6. **map 键仅接受 `std::string`**：其余键类型无 JSON object 口径，拒绝。
7. **嵌套声明顺序**：C++ 值成员后置引用本就编译失败，cmdgen 不承担诊断，生成物按拓扑序兜住合法输入。
8. **float/double**：`j_real` 与 `Value::from(double)` 同用 to_chars 最短往返，两条路径口径一致。
9. mdpad 4 命令转换与真机回归判据**后置**，关账评论分两段交账（框架段 ✅ / 消费段 ⏳ 挂 #6 Phase B 之后）。

## 8. 执行序与交账映射

实现序：① runtime Value + 单测 → ② type_map / validator → ③ emitter → ④ cmdgen_test 全矩阵 → ⑤ build-iss4p2 全量 ctest + `--check` + vanilla-ts 四步（macOS）→ ⑥ 文档 → ⑦ 逐文件 diff + 风险分析交审 → ⑧ 提交/推送/关账**均等明示**；mdpad 段单列。

issue #4 判据映射：

| 判据 | 交账 |
|---|---|
| cmdgen_test 无产物落盘 + `--check` 漂移 | 框架段（本方案 ⑤） |
| vanilla-ts 四步一次通过（macOS + Windows 实测） | 框架段（Windows 随回归批次） |
| struct 返回值支持落地 | 框架段（本方案全部） |
| mdpad 4 绕行命令改正式签名 + 真机回归 | **消费段，后置**（D4） |
| README「类型安全绑定」表述同步修正 | 框架段（§6） |

> **2026-12-06 勘误（翻根）**：本稿写作时根 `README.md` 即中文全册手册；现根 `README.md` 为英文落地页（提交 `5a1cca3`），
> 手册在 `README.zh-cn.md`。本稿内不带行号的 `README` 引用按此理解；带行号的锚按两段位移换算（684 行逐行实测）：原行号 ≤ 396 → 现文 = 原 − 10（手册头部英文摘要块删除所致）；原行号 ≥ 397 → 现文 = 原 − 8（#10 WP-F 在「发布与代码签名」章追加 2 行）。
> 旧第 17 行起逐行对齐，684 行仅 3 处不符＝被改写的「文档」英文入口行、旧 447 行（#10 WP-F 重写）与旧 695 行（许可笔 Apache-2.0→MIT）。个别锚在翻根前已随手册正文增长而漂移，引用前回 `README.zh-cn.md` 现文核对。
> 历史段落不改写，仅本条追加。
> 本稿表格里 `README.md:24`（「复杂类型需补齐 `Codec` / `Value::from`」）的现位：`README.zh-cn.md:26`（特性·绑定生成）
> 与 `:506`（「生成命令绑定」章）；原锚在翻根前已指向「工程 CLI」段落（实测），属既有漂移，非本次翻根引入。
