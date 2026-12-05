#!/bin/bash
# 点击探针档：宿主后台跑，驱动脚本从 click-probe.json 取页面坐标，xdotool 合成 X 指针按钮事件。
set -u
TAG="$1"; shift
BASE="$HOME/fns14-x11"; OUT="$BASE/out"
mkdir -p "$OUT"; cd "$OUT" || exit 1
rm -f click-probe.json click-report.json selftest-report.json
export DISPLAY=:98
export WEBKIT_DISABLE_COMPOSITING_MODE=1
export WEBKIT_DISABLE_DMABUF_RENDERER=1
pkill -f "[X]vfb :98" 2>/dev/null; pkill -f "build-x11/xiaotu-[s]ite" 2>/dev/null; sleep 1
Xvfb :98 -screen 0 1440x900x24 -ac >"$OUT/$TAG-xvfb.log" 2>&1 &
XV=$!
sleep 2
start=$(date +%s)
"$BASE/build-x11/xiaotu-site" --click-probe >"$TAG.log" 2>&1 &
APP=$!
READY=0
for i in $(seq 1 120); do
  if [ -s click-probe.json ]; then READY=1; break; fi
  sleep 0.5
done
COORD=$(python3 - <<'PY'
import json
try:
    d = json.load(open("click-probe.json"))
    print(int(round(d["x"])), int(round(d["y"])), d["href"])
except Exception as exc:
    print("ERR", repr(exc))
PY
)
read -r PX PYC PHREF <<<"$COORD"
WIN=$(xdotool search --name "小兔在线" | head -1)
GEOM=$(xdotool getwindowgeometry "$WIN" 2>/dev/null | tr '\n' ' ')
WX=$(xdotool getwindowgeometry --shell "$WIN" 2>/dev/null | awk -F= '/^X=/{print $2}')
WY=$(xdotool getwindowgeometry --shell "$WIN" 2>/dev/null | awk -F= '/^Y=/{print $2}')
WX=${WX:-0}; WY=${WY:-0}
if [ "${PX:-ERR}" = "ERR" ]; then AX=0; AY=0; else AX=$((WX + PX)); AY=$((WY + PYC)); fi
{ echo "READY=$READY PAGE_COORD=[$COORD] WIN=$WIN"; echo "GEOM=[$GEOM]"; echo "WIN_ORIGIN=$WX,$WY ABS_TARGET=$AX,$AY"; } >"$TAG-driver.txt"
if [ "$READY" = "1" ]; then
  sleep 1
  xdotool mousemove "$AX" "$AY" click 1 2>>"$TAG-driver.txt"
  echo "CLICK_RC=$?" >>"$TAG-driver.txt"
fi
cat "$TAG-driver.txt"
wait $APP
code=$?
end=$(date +%s)
{ echo "EXITCODE=$code"; echo "ELAPSED_SEC=$((end-start))";
  echo "DRIVER=xdotool mousemove+click1 (合成 X 指针事件，非物理鼠标)"; cat "$TAG-driver.txt"; } >"$TAG-exit.txt"
kill $XV 2>/dev/null; wait $XV 2>/dev/null
echo "== $TAG exit=$code elapsed=$((end-start))s =="
cat "$TAG.log"
echo "=== click-report.json ==="; cat click-report.json 2>/dev/null
