#!/usr/bin/env bash
# 复现 fenestra vs Tauri 2 尺寸 ladder（macOS arm64 实测档）。
# 前置：rustup stable、Xcode CLT、cmake≥3.16、本机可访问 rsproxy.cn（crates.io 直连会卡在 index）。
set -uo pipefail

SRC=${SRC:-/Users/lin/Projects/fenestra}
WORK=${WORK:-/tmp/fns-size-repro}
mkdir -p "$WORK"

echo "=== fenestra 侧 ==="
# 地板档：工程默认 Release（-O3 -DNDEBUG）
cmake -S "$SRC" -B "$WORK/fns-o3" -DCMAKE_BUILD_TYPE=Release -DFENESTRA_BUILD_TESTS=ON >/dev/null
( cd "$WORK/fns-o3" && make asset_smoke -j8 >/dev/null 2>&1 )
cp "$WORK/fns-o3/asset_smoke" "$WORK/fns-o3.stripped"; strip -x "$WORK/fns-o3.stripped"

# 体积档：必须覆盖 CMAKE_CXX_FLAGS_RELEASE，否则 -O3 在后面把 -Oz 顶掉
cmake -S "$SRC" -B "$WORK/fns-oz" -DCMAKE_BUILD_TYPE=Release -DFENESTRA_BUILD_TESTS=ON \
  -DCMAKE_CXX_FLAGS="-Oz" -DCMAKE_CXX_FLAGS_RELEASE="-Oz -DNDEBUG" -DCMAKE_EXE_LINKER_FLAGS="-Wl,-dead_strip" >/dev/null
( cd "$WORK/fns-oz" && make asset_smoke generated_registry_test command_runtime_test -j8 >/dev/null 2>&1 )
cp "$WORK/fns-oz/asset_smoke" "$WORK/fns-oz.stripped"; strip -x "$WORK/fns-oz.stripped"

# dead_strip 后置判据：静态注册表不能被削
( cd "$WORK/fns-oz" && ./generated_registry_test && ./command_runtime_test )

echo "=== Tauri 2 侧（对照工程原件在本目录 tauri/）==="
T="$WORK/tauri"; mkdir -p "$T"; cp -R "$(dirname "$0")/tauri/." "$T/"
for lvl in s z; do
  sed -i '' "s/^opt-level = .*/opt-level = \"$lvl\"/" "$T/Cargo.toml"
  CARGO_TARGET_DIR="$WORK/tauri-$lvl" ( cd "$T" && cargo build --release ) >/dev/null 2>&1
done
# 默认档：删掉 [profile.release] 段
grep -v -E '^(opt-level|lto|codegen-units|panic|strip)' "$T/Cargo.toml" > "$T/Cargo.toml.plain"
mv "$T/Cargo.toml.plain" "$T/Cargo.toml"
CARGO_TARGET_DIR="$WORK/tauri-default" ( cd "$T" && cargo build --release ) >/dev/null 2>&1
cp "$WORK/tauri-default/release/minimal" "$WORK/tauri-default.stripped"; strip -x "$WORK/tauri-default.stripped"

echo "=== 读数 ==="
for b in "$WORK/fns-o3/asset_smoke" "$WORK/fns-o3.stripped" "$WORK/fns-oz.stripped" \
         "$WORK/tauri-default/release/minimal" "$WORK/tauri-default.stripped" \
         "$WORK/tauri-s/release/minimal" "$WORK/tauri-z/release/minimal"; do
  [ -f "$b" ] && printf '%-46s %9s B  __text=%s\n' "${b#$WORK/}" "$(stat -f %z "$b")" \
    "$(size -m "$b" 2>/dev/null | awk '/Section __text:/{print $3; exit}')"
done
