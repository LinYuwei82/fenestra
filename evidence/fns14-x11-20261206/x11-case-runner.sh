#!/bin/bash
# 用法: fns14-x11-case.sh <tag> <args...>   （在 Xvfb :98 下跑一个档，原件日志落在 out/）
set -u
TAG="$1"; shift
BASE="$HOME/fns14-x11"; OUT="$BASE/out"
mkdir -p "$OUT"; cd "$OUT" || exit 1
rm -f selftest-report.json click-probe.json click-report.json
export DISPLAY=:98
export WEBKIT_DISABLE_COMPOSITING_MODE=1
export WEBKIT_DISABLE_DMABUF_RENDERER=1
pkill -f 'Xvfb :98' 2>/dev/null; sleep 1
Xvfb :98 -screen 0 1440x900x24 -ac >"$OUT/$TAG-xvfb.log" 2>&1 &
XV=$!
sleep 2
start=$(date +%s)
timeout 340 "$BASE/build-x11/xiaotu-site" "$@" >"$TAG.log" 2>&1
code=$?
end=$(date +%s)
{ echo "EXITCODE=$code"; echo "ELAPSED_SEC=$((end-start))"; echo "ARGS=$*"; echo "ENV=$(env | grep -E '^FNS_PROBE' | tr '\n' ' ')"; } >"$TAG-exit.txt"
kill $XV 2>/dev/null; wait $XV 2>/dev/null
echo "== $TAG exit=$code elapsed=$((end-start))s =="
cat "$TAG.log"
