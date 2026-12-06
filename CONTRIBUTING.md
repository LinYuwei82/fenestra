# 贡献指南

感谢参与 Fenestra。本文描述本仓库的开发环境、质量闸门与提交约定；上手教程见 [docs/getting-started.md](docs/getting-started.md)，架构与设计见 [docs/cpp-desktop-framework.html](docs/cpp-desktop-framework.html)。

## 环境要求

| 项 | 版本 / 说明 |
| ---- | ---- |
| CMake | ≥ 3.28 |
| 编译器 | MSVC 19.4x（VS 2022）/ GCC 13 / AppleClang，需支持 C++23（`std::expected` 等） |
| Windows | WebView2 运行时（系统依赖）；SDK 已 vendored 在 `third_party/webview2/` |
| macOS | Xcode Command Line Tools（Cocoa/WKWebView 系统自带） |
| Linux | GTK3 与 WebKitGTK 4.1 开发包（缺失时回退占位后端，仍可构建） |
| 默认 | zstd（`fns embed/build` 默认资源压缩，应用构建必需） |
| 可选 | SQLite3（`FENESTRA_ENABLE_SQLITE=ON`）、linuxdeploy（AppImage） |

## 构建与测试

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build -C Release --output-on-failure
```

与 CI 对齐的预设见 `CMakePresets.json`（`ci-linux` / `ci-windows` / `ci-macos`）。可复现构建默认开启（`FENESTRA_REPRODUCIBLE=ON`），排查问题时可传 `-DFENESTRA_REPRODUCIBLE=OFF`。

## 提交前自查清单

CI 的 `quality` / `perf` / `bench-history` 任务会在 PR 上执行同样的检查，本地先过一遍能省一轮往返：

1. **格式**：`bash scripts/format.sh --check`（范围与 CI 一致：`include/fns/kernel/`、`include/fns/command_runtime.h`、`src/kernel/`、`src/platform/` 下的 C/C++ 源文件；自动修复用 `--fix`）。启用提交前钩子，每个 clone 执行一次：

   ```bash
   git config core.hooksPath .githooks
   ```
2. **静态检查**：`.clang-tidy`；CI 的 quality 任务跑在 Ubuntu 26.04 镜像上（24.04 的 clang-tidy 18 解析不了 C++23 `<expected>`）。
3. **警告即错误**：MSVC `/W4 /WX`，其他编译器 `-Wall -Wextra -Werror`。
4. **单文件 ≤ 500 行**：`python scripts/check_line_limit.py`（`third_party/` vendored 代码豁免）。这是本仓库的工程约束——超限时优先拆模块，而不是申请豁免。
5. **生成物无漂移**：改了 `tools/cmdgen` 或命令注解后，重新生成并提交 `generated/`，`fns gen bindings ... --check` 必须通过（CI 检测漂移直接失败）。
6. **性能预算**：`FENESTRA_ENABLE_BENCH=ON` 构建后运行 `fns_bench`；单指标相对最近一条历史回归超过 30% 会被 `bench-history` 任务标记并写入摘要（仅告警，不拦截流水线）。复现本地对比：

   ```bash
   cmake -S . -B build-bench -DFENESTRA_ENABLE_BENCH=ON
   cmake --build build-bench --config Release
   build-bench/fns_bench | tee bench.log
   python scripts/bench_history.py --log bench.log --history bench/history/history.jsonl \
     --platform macos --commit local --tolerance 0.30
   ```

   CI 共享 runner 抖动较大，疑似噪声时以多次采样中位数复判，不要为单次尖峰做热路径改动。
7. **SBOM**：依赖或许可证文件变更后 `python scripts/gen_sbom.py` 重新生成。
8. **Objective-C++ 生命周期**：第一方 `.mm` 默认按 ARC 编译（`CMakeLists.txt` 的 `-fobjc-arc`，如 `http_apple.mm` / `cocoa_platform.mm`）。确需 MRC 的文件只能把 Objective-C 对象限制在单一线程（通常是主线程），禁止跨线程或跨 block 持有；回调线程要交出数据时，就在回调内就地转成 `std::string` 等 C++ 值，不得依赖 autorelease pool 或 `__block` 变量续命。
9. **命令异常边界**：命令派发链的处理器调用点（`CommandRegistry::invoke`、IPC 桥 Worker 任务、`CommandExecutor` 任务体）捕获异常时不得吞掉线索：`std::exception` 把 `what()`、其余标注"非标准异常"，一并写入 `CommandError.detail` 随错误信封下发前端（狗粮 #10 复盘，issue #5）。新增处理器调用边界同样遵守；UI 线程亲和 API 的线程误用要给独立错误码（如 `wrong_thread`）与含改法的 detail，不与参数错误混用布尔返回。

## 行为变更的文档同步

- 升级工具链 / runner 镜像视为可复现性变更：同步 `.github/workflows/ci.yml` 与 `README.zh-cn.md` 的「工具链与可复现构建」表格。
- 公开接口变更：同步 [docs/api.md](docs/api.md)；面向新用户的流程变更：同步 [docs/getting-started.md](docs/getting-started.md) 与 `README.zh-cn.md`。
- 英文文档（`docs/en/`）不复制代码：可执行内容一律放 `docs/_shared/snippets/` 并用 `--8<-- "…"` 引用，中英两篇共用同一份片段；一致性由 `scripts/check_docs_i18n_parity.py` 在 `docs` 流水线把关（设计见 [docs/catchup-docs-en.md](docs/catchup-docs-en.md)）。
- 根 `README.md` 是英文落地页、`README.zh-cn.md` 是中文全册手册（真源，见 §8 翻根裁决于 [docs/catchup-docs-en.md](docs/catchup-docs-en.md)）。英文首页不在上述 parity 闸内：只允许出现 `README.zh-cn.md` 与 `docs/` 中文页已入账的表述，不新增能力声明、不把未验项写成已验；能力口径变更一律先改中文侧再同步它，涉及命令与配置的细节直接链回中文页而不内联复制（`--8<--` 片段在 GitHub 上不展开，故根 README 一律用链接而非片段引用命令）。
- 诊断事件（`Diagnostic`）新增字段需遵循「发生了什么 + 具体哪个值 + 改哪个配置字段」三要素约定。

## 提交约定

Commit message 采用 Conventional Commits，描述用中文：

```
fix(kernel): instance.forwarded/deep_link.opened 回传页面事件帧
feat(cmdgen): 支持命令级 serial 属性
docs: README 增加五分钟上手一节
chore(generated): 刷新生成物
```

- 范围（scope）用模块名：`kernel` / `cmdgen` / `cli` / `platform` / `generated` / `ci` / `docs`，可逗号并列（`fix(dialog,ci)`）。
- 纯格式化改动用 `style:` 前缀单独提交，不与逻辑改动混合。
- 涉及生成物的改动请把源与生成物放在同一提交，避免中间态漂移。

## PR 流程

1. 从 `main` 拉分支，或直接从 fork 提交。
2. 保证上述自查清单通过；三平台矩阵（Windows / Ubuntu / macOS）与 quality / perf 在 CI 中全部绿。
3. PR 描述写清动机与行为变化；涉及协议或生成器的改动请附前后对照。
4. 合并采用 squash 语义审视：每个提交应自洽可构建，生成物不漂移。

## 凭据与安全

代码签名、公证与更新清单的密钥只存在于 CI Secrets 与本机钥匙串，**永远不进入仓库**（包括测试、示例与文档）。缺失凭据时 CI 走 `unsigned` / warning 降级路径，不会失败；贡献者无需配置任何凭据即可完成全部开发工作。

供应链相关改动（新增依赖、vendored 代码）请在 PR 中说明来源、版本与许可证，并更新 SBOM。
