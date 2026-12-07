# 05 命令绑定生成器（tools/cmdgen）

> 目标：静态库 `fns_cmdgen` + 可执行 `fns-gen`（`CMakeLists.txt:69-83`）；`fns gen bindings` 内联复用同一库。库布局：`tools/cmdgen/include/cmdgen/{lexer,ast,parser,validator,type_map,visitor,emitter,generator}.h` + `src/` 同名实现 + `main.cpp`。

生成器**自带词法/AST 解析，不依赖 libclang**（保证三平台 CI 可复现），把带注解的 C++ 声明头文件编译成两份确定性文本：

- `command_registry.gen.cpp`：C++ 适配器 + 静态命令表（链接进应用）；
- `bindings.gen.ts`：前端 TypeScript 调用封装（`--ts-out` 控制落点）。

## 1. 输入语法（注解约定）

```cpp
struct ReadFileArgs {           // struct 参数：需应用特化 fns::Codec<T>::from
    std::string path;
    bool binary = false;        // 有默认值 → TS 字段可选
};

FNS_COMMAND
std::string greet(const std::string& name);

FNS_COMMAND_ARGS(thread = "worker", capability = "fs.read", timeout_ms = 5000,
                 sync_ok, interactive)
std::expected<std::string, fns::Error> read_file(fns::kernel::CommandContext& ctx,
                                                 const ReadFileArgs& args);
```

- 属性键集合固定为 `thread / capability / timeout_ms / sync_ok / interactive`，**未知属性直接报错**（`parser.cpp:97-164`，拒绝分支 148-153）。
- `CommandContext` 必须是首参（`parser.cpp:166-195`），识别后不进 payload/TS，适配器改注入 `current_command_context()`（`ast.h:8-12` 注释）。
- AST 属性默认值（`ast.h` `Attributes`）：`thread="worker"`（默认异步）、`timeout_ms=30000`、`sync_ok=false`、`interactive=false`——与内核 `CommandDescriptor` 默认口径一致。
- 缺省 capability 生成为 `"app." + name`（`emitter.cpp:421-428`）。
- 样例输入：`examples/commands.h`（`--check` 目标之一）、`examples/demo_commands.h`（→ `generated/demo/`）、模板内嵌 `tools/cli/src/templates_project.cpp` 的 `kCommandsHeader`。

## 2. 流水线七阶段

| 阶段 | 文件 | 职责与关键点 |
| ---- | ---- | ---- |
| ① 词法 | `src/lexer.cpp` | 跳过空白/行注释/块注释（`:51-58`）/预处理行（`#` 开头丢弃，`:61-66`）；双目运算符优先匹配（`:112-120`）；产出带 offset 的 `Token{kind,text,offset}`，末尾补 `End`（`:126`）。`TokenKind{Identifier,Number,String,Punct,End}`（`lexer.h:10-33`） |
| ② AST | `include/cmdgen/ast.h` | 纯数据结构：`Param/Field/StructDecl/Attributes/CommandDecl/Module`（:8-49） |
| ③ 解析 | `src/parser.cpp` | `parse_module`（:42-75）识别注解；`parse_params` 按顶层逗号切分并尊重 `<>`/`()` 嵌套（:243-306）；`parse_struct/add_field` 处理 `=` 默认值（:308-374） |
| ④ 校验 | `src/validator.cpp` | `validate_module`（:117-200）返回 `TypeIssue{location,type,message}` 列表：参数白名单 `std::string/int/bool/double` 或本模块 struct（走 Codec）（:138-156）；`std::expected<T,E>` 的 E 必须是 `fns::Error`（:160-169）；拒绝 `void` 返回（:170-175）与顶层容器返回（:185-192）；返回 struct → 递归 `check_struct_closure` 支持矩阵（:43-97, 179-184） |
| ⑤ 类型映射 | `src/type_map.cpp` | `to_ts_type`（:152-203）：void/string/boolean/number；**`int64/uint64/size_t/long long` → `string`**（防 JS 2^53 精度丢失）；`span<const byte>`→`Uint8Array`；`optional<T>`→`T|null`；`vector<T>`→`T[]`；`map`→`Record<string,V>`；裸标识符→TS interface 名。`long`/`unsigned long` 一律拒绝（`is_platform_long_type` :227，跨平台宽度不定）；`to_camel`（:231） |
| ⑥ 遍历 | `include/cmdgen/visitor.h` + `src/visitor.cpp` | `AstVisitor` + `walk`（先 structs 后 commands，:8-16），供 emitter 复用 |
| ⑦ 发射 | `src/emitter.cpp` | 见 §3 |

编排 `src/generator.cpp:62-125`：读入→解析→校验→发射→落盘；`check_outputs`（:37-58）与已有产物逐字节比对实现 `--check` 漂移检测（CI quality 任务用，漂移即红）。

## 3. 发射产物细节（`emitter.cpp`）

- `EmitResult{registry_cpp, bindings_ts}`（`emitter.h:11-35`）。
- `build_serializers`（:199-235）：按**拓扑序**为返回 struct 生成 `fns::gen::detail::to_value(Struct&)`；helper 块 `kDetailHelpers`（:141-194）：`j_text/j_bool/j_real/j_int（8 字节整数加引号）/j_array/j_object`——运行时编解码与类型声明同口径（设计文：`docs/cmdgen-serialization.md`）。
- 注册表 C++（`Emitter::run` :239-310）：include `fns/command_runtime.h`（按需 `<charconv>`、`fns/kernel/log.h`、源 header）→ `namespace fns::gen` → `const fns::CommandEntry kCommands[]` → `register_commands(CommandRegistry&)`（payload 解析、`result.error_message()` → `CommandError{Status::Failed, detail}`）。
- TS 绑定（`visit_command` :324-428）：函数名 `to_camel(name)`、尾参 `signal?: AbortSignal`、`/** @capability … */` 注释、`invoke<string>(...)` + 非 string 返回 `.then(JSON.parse)`（:359-371）。
- C++ 适配器 `fn_<name>`：标量用 `args.require<T>`、struct 用 `fns::Codec<Struct>::from`、上下文参数注入 `current_command_context()`（:385）。
- 表行字段顺序与 `fns::CommandEntry` 严格一致：`{name, fn, capability|"app."+name, ExecOn::Worker|Main, timeout_ms, one_way=false, sync_ok, interactive}`（:421-428；对照 `include/fns/command_runtime.h:107-117`）。

入库产物实例：`generated/command_registry.gen.cpp:11-26`、`generated/bindings.gen.ts:5-18`、`generated/demo/`（来自 `examples/demo_commands.h`）。

## 4. CLI 与质量约束

```bash
fns-gen [--check] <input.h> [outdir=generated] [--ts-out <dir>]
# 用法错误退出码 2（tools/cmdgen/src/main.cpp:8-37）
```

- **确定性**：输出排序稳定、无时间戳；同一输入重复生成逐字节相同，`--check` 才能当漂移门。
- 回归测试：`tests/cmdgen_test.cpp`、`tests/cmdgen_phase2_test.cpp`；CLI 级 `scripts/test_cli_gen.cmake`；fuzz 面 `tests/fuzz` 覆盖解析器（`cmdgen_*` 种子 6 个，见 [11](11-testing-quality.md)）。
- 已知边界（`README.zh-cn.md`「生成命令绑定」章 + `docs/api.md`）：struct **参数**侧复杂类型仍需应用补 `Codec::from`；struct **返回值**由生成器聚合序列化无需手写。
