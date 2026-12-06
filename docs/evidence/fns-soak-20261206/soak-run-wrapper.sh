#!/bin/bash
# L5 车道 · 修后口径（phys_footprint）≥2h 重取 runner
# 退出码必须落盘：上一轮 260 轮账的残项就是 $? 未留实测档。
set -u
REPO=/Users/lin/Projects/fns-soak
BIN="$REPO/build-soak/soak_probe"
OUT=/tmp/fns-L5-soak-rerun-4cc9f0b.log
ERR=/tmp/fns-L5-soak-rerun-4cc9f0b.stderr.log

cd "$REPO" || exit 64
{
  echo "fns_soak_runner: start=$(date -u +%Y-%m-%dT%H:%M:%SZ) exit_code_pending"
  echo "fns_soak_binary: sha256=$(shasum -a 256 "$BIN" | awk '{print $1}') tree_commit=4cc9f0b"
} > "$OUT"
"$BIN" --platform host --duration 7800 --interval 30 \
    --label mac-host-rerun-20261206 --churn-windows 2 --reload-main --log-level warn \
    >> "$OUT" 2>> "$ERR"
rc=$?
echo "fns_soak_runner: end=$(date -u +%Y-%m-%dT%H:%M:%SZ) exit_code=$rc" >> "$OUT"
exit "$rc"
