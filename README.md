# Fenestra

[![CI](https://github.com/LinYuwei82/fenestra/actions/workflows/ci.yml/badge.svg)](https://github.com/LinYuwei82/fenestra/actions/workflows/ci.yml)
[![License](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

**中文**：[README.zh-cn.md](README.zh-cn.md) —— 中文全册手册（安装 / zstd / CLI / 基准 / 签名与发布 / 更新器全文）。

> **Source of truth stays on the Chinese side.** `docs/capability-matrix.md` and every other
> `docs/*.md` page define each capability row, platform status and verification tier, and
> [README.zh-cn.md](README.zh-cn.md) is the full Chinese manual this page is drawn from; `docs/en/`
> pages are English copies sharing one snippet source with the Chinese side. This root page is a
> landing entry: it adds no capability claim beyond those sources, and rows marked `Unverified` or
> `Unconfirmable` in the matrix stay open here.

**Fenestra** is a desktop application framework implemented in **C++23** in the spirit of Tauri.
The kernel and backend logic are written in C++, the front end can use any stack that compiles to
HTML / JavaScript / CSS, and the runtime reuses the system WebView — aiming for minimal weight and
performance.

This repository is a **compilable, complete implementation**, containing:

- **Kernel and platform backends**: windows, WebView, IPC, the asset protocol, CSP, single instance,
  crash recovery and OS integration, covering Windows (WebView2), macOS (WKWebView) and Linux
  (WebKitGTK).
- **Command gateway and binding generator**: parses annotated C++ declarations and emits the backend
  command registry plus typed TypeScript front-end bindings; the generator carries its own lexer /
  AST parser and does not depend on libclang.
- **Engineering CLI (`fns`)**: `init / embed / gen bindings / icon / build / dev`. Generated
  artifacts are committed, so the repository builds an application out of the box.
- **Optional extensions**: a separate-process plugin host, an updater module, and packaging, signing
  and release scripts. The updater ships in two trust tiers: **Simple** (the default — HTTPS plus
  SHA-512 plus the operating system's own package signature, no keys to configure, and it reads a
  plain JSON manifest in the shape electron-updater publishes, and it also consumes an electron-builder
  `latest.yml` directly through `make_electron_feed_source()`) and **High** (opt-in Ed25519 manifest
  envelope with a replay cursor, which electron-updater does not offer). `fns release` carries the
  matching **keyless** publishing tier (`trust_tier = "simple"` with no `secret_key_ref`): a first
  release needs no signing material, while the default tier still hard-requires it. Full text in
  [README.zh-cn.md](README.zh-cn.md#自动更新可选模块).

## Documentation

English copies (status and evidence back-reference the same row of the Chinese page):

- [Getting Started](docs/en/getting-started.md) · [Capability Matrix](docs/en/capability-matrix.md) ·
  [API Reference](docs/en/api.md)
- [Code Wiki (English)](code-wiki/en/README.md) — module-by-module reading guide for people who
  change the code, with `file:line` evidence.
- [Documentation site](https://linyuwei82.github.io/fenestra/)

Chinese originals are the source of truth: [README.zh-cn.md](README.zh-cn.md) (full install, zstd, CLI, bench,
quality gates, packaging and signing, resource protocol, updater),
[docs/capability-matrix.md](docs/capability-matrix.md) (capability × platform × verification tier with
evidence links), [docs/api.md](docs/api.md), [docs/getting-started.md](docs/getting-started.md),
[CONTRIBUTING.md](CONTRIBUTING.md).

## How status is phrased here

The capability matrix carries five verification tiers — In use, Partial, Not used, Unverified,
Unconfirmable — and the English pages reuse those tiers unchanged. Physical checks that require a
human at the machine (real key presses, reboot-autostart, unplug/clamp behaviour, compositor
translucency) and the long-running soak gap remain open and are written as open, not as passed.
Nothing on this page should be read as a blanket "fully verified" claim.

Two engineering constraints worth knowing before you send a patch:

- First-party source files added or modified should stay at **≤ 500 lines**
  (`python scripts/check_line_limit.py` prints the current historical exceptions).
- Compilers run with warnings as errors (MSVC `/W4 /WX`, others `-Wall -Wextra -Werror`), and the CI
  `perf` job also enforces a binary-size budget via `scripts/check_binary_size.py`.

## Requirements to build from source

CMake ≥ 3.28 and a C++23 compiler (Windows: VS 2022; macOS: Xcode Command Line Tools; Linux: GCC 13 /
Clang). `fns embed` / `fns build` compress embedded resources with zstd by default, so zstd must be
installed and findable by CMake; the exact commands are in the "zstd" and "Build" sections of
[README.zh-cn.md](README.zh-cn.md).

## License

MIT — see [LICENSE](LICENSE).

## Repository

- GitHub: https://github.com/LinYuwei82/fenestra
- Gitee: https://gitee.com/lin-yuwei168/fenestra
