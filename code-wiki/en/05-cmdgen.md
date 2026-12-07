# 05 Command Binding Generator (tools/cmdgen)

> Targets: static library `fns_cmdgen` + executable `fns-gen` (`CMakeLists.txt:69-83`); `fns gen bindings` reuses the same library inline. Library layout: `tools/cmdgen/include/cmdgen/{lexer,ast,parser,validator,type_map,visitor,emitter,generator}.h` + same-named implementations under `src/` + `main.cpp`.

The generator **ships its own lexer/AST parsing and does not depend on libclang** (guaranteeing reproducibility across the three CI platforms), compiling annotated C++ declaration headers into two deterministic texts:

- `command_registry.gen.cpp`: C++ adapters + the static command table (linked into the app);
- `bindings.gen.ts`: frontend TypeScript call wrappers (`--ts-out` controls the destination).

## 1. Input syntax (annotation convention)

```cpp
struct ReadFileArgs {           // struct parameter: the app must specialize fns::Codec<T>::from
    std::string path;
    bool binary = false;        // has a default value → optional field in TS
};

FNS_COMMAND
std::string greet(const std::string& name);

FNS_COMMAND_ARGS(thread = "worker", capability = "fs.read", timeout_ms = 5000,
                 sync_ok, interactive)
std::expected<std::string, fns::Error> read_file(fns::kernel::CommandContext& ctx,
                                                 const ReadFileArgs& args);
```

- The attribute key set is fixed to `thread / capability / timeout_ms / sync_ok / interactive`; **unknown attributes are a hard error** (`parser.cpp:97-164`, rejection branch 148-153).
- `CommandContext` must be the first parameter (`parser.cpp:166-195`); once recognized it stays out of the payload/TS and the adapter injects `current_command_context()` instead (comment in `ast.h:8-12`).
- AST attribute defaults (`ast.h` `Attributes`): `thread="worker"` (async by default), `timeout_ms=30000`, `sync_ok=false`, `interactive=false` — consistent with the kernel `CommandDescriptor` defaults.
- An omitted capability is generated as `"app." + name` (`emitter.cpp:421-428`).
- Sample inputs: `examples/commands.h` (a `--check` target), `examples/demo_commands.h` (→ `generated/demo/`), and the `kCommandsHeader` embedded in `tools/cli/src/templates_project.cpp`.

## 2. The seven-stage pipeline

| Stage | File | Responsibility and key points |
| ---- | ---- | ---- |
| (1) Lexer | `src/lexer.cpp` | skips whitespace/line comments/block comments (`:51-58`)/preprocessor lines (lines starting with `#` dropped, :61-66); greedy match for binary operators (:112-120); emits offset-carrying `Token{kind,text,offset}` with a trailing `End` (:126). `TokenKind{Identifier,Number,String,Punct,End}` (`lexer.h:10-33`) |
| (2) AST | `include/cmdgen/ast.h` | pure data structures: `Param/Field/StructDecl/Attributes/CommandDecl/Module` (:8-49) |
| (3) Parser | `src/parser.cpp` | `parse_module` (:42-75) recognizes annotations; `parse_params` splits on top-level commas honoring `<>`/`()` nesting (:243-306); `parse_struct/add_field` handles `=` defaults (:308-374) |
| (4) Validator | `src/validator.cpp` | `validate_module` (:117-200) returns a list of `TypeIssue{location,type,message}`: parameter whitelist `std::string/int/bool/double` or a struct of this module (goes through Codec) (:138-156); in `std::expected<T,E>` the E must be `fns::Error` (:160-169); rejects `void` returns (:170-175) and top-level container returns (:185-192); struct returns → recursive `check_struct_closure` support matrix (:43-97, 179-184) |
| (5) Type map | `src/type_map.cpp` | `to_ts_type` (:152-203): void/string/boolean/number; **`int64/uint64/size_t/long long` → `string`** (prevents JS 2^53 precision loss); `span<const byte>`→`Uint8Array`; `optional<T>`→`T|null`; `vector<T>`→`T[]`; `map`→`Record<string,V>`; bare identifiers → TS interface names. `long`/`unsigned long` are always rejected (`is_platform_long_type` :227, width varies across platforms); `to_camel` (:231) |
| (6) Visitor | `include/cmdgen/visitor.h` + `src/visitor.cpp` | `AstVisitor` + `walk` (structs first, then commands, :8-16), reused by the emitter |
| (7) Emitter | `src/emitter.cpp` | see §3 |

Orchestration `src/generator.cpp:62-125`: read → parse → validate → emit → write; `check_outputs` (:37-58) byte-compares against existing artifacts to implement `--check` drift detection (used by the CI quality job; drift means red).

## 3. Emitted output details (`emitter.cpp`)

- `EmitResult{registry_cpp, bindings_ts}` (`emitter.h:11-35`).
- `build_serializers` (:199-235): generates `fns::gen::detail::to_value(Struct&)` for return structs in **topological order**; helper block `kDetailHelpers` (:141-194): `j_text/j_bool/j_real/j_int (8-byte integers quoted) /j_array/j_object` — runtime codec and type declarations share the same wording (design doc: `docs/cmdgen-serialization.md`).
- Registry C++ (`Emitter::run` :239-310): includes `fns/command_runtime.h` (plus `<charconv>`, `fns/kernel/log.h`, the source header as needed) → `namespace fns::gen` → `const fns::CommandEntry kCommands[]` → `register_commands(CommandRegistry&)` (payload parsing, `result.error_message()` → `CommandError{Status::Failed, detail}`).
- TS bindings (`visit_command` :324-428): function name `to_camel(name)`, trailing parameter `signal?: AbortSignal`, `/** @capability … */` comments, `invoke<string>(...)` + non-string returns get `.then(JSON.parse)` (:359-371).
- C++ adapter `fn_<name>`: scalars via `args.require<T>`, structs via `fns::Codec<Struct>::from`, context parameters inject `current_command_context()` (:385).
- Table-row field order strictly matches `fns::CommandEntry`: `{name, fn, capability|"app."+name, ExecOn::Worker|Main, timeout_ms, one_way=false, sync_ok, interactive}` (:421-428; compare `include/fns/command_runtime.h:107-117`).

Committed artifact examples: `generated/command_registry.gen.cpp:11-26`, `generated/bindings.gen.ts:5-18`, `generated/demo/` (from `examples/demo_commands.h`).

## 4. CLI and quality constraints

```bash
fns-gen [--check] <input.h> [outdir=generated] [--ts-out <dir>]
# usage errors exit with code 2 (tools/cmdgen/src/main.cpp:8-37)
```

- **Determinism**: stable output ordering, no timestamps; regenerating the same input is byte-identical, which is what makes `--check` a viable drift gate.
- Regression tests: `tests/cmdgen_test.cpp`, `tests/cmdgen_phase2_test.cpp`; CLI level `scripts/test_cli_gen.cmake`; fuzz surface `tests/fuzz` covers the parser (6 `cmdgen_*` seeds, see [11](11-testing-quality.md)).
- Known boundaries (the "generated command bindings" chapter of `README.zh-cn.md` + `docs/api.md`): complex types on the struct **parameter** side still require the app to supply `Codec::from`; struct **return values** are aggregated by the generator's serializers with no hand-written code.
