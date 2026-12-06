#!/bin/bash
# 点击探针档 v2：先 focus+raise 窗口，指针分 ButtonPress/ButtonRelease 两段投递，多坐标候选。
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
INFO=$(xwininfo -id "$WIN" 2>/dev/null | tr '\n' ' ' | tr -s ' ')
{ echo "READY=$READY PAGE_COORD=[$COORD] WIN=$WIN"
  echo "GEOM=[$GEOM]"
  echo "XWININFO=[$INFO]"
  echo "POINTER_BEFORE=$(xdotool getmouselocation 2>/dev/null | tr '\n' ' ')"
} >"$TAG-driver.txt"
xdotool windowfocus "$WIN" 2>>"$TAG-driver.txt"; echo "FOCUS_RC=$?" >>"$TAG-driver.txt"
xdotool windowraise "$WIN" 2>>"$TAG-driver.txt"; echo "RAISE_RC=$?" >>"$TAG-driver.txt"
sleep 1
if [ "$READY" = "1" ]; then
  for cand in "150 80" "150 126" "640 400"; do
    read -r CX CY <<<"$cand"
    xdotool mousemove "$CX" "$CY"
    sleep 0.4
    echo "POINTER_AT=${CX},${CY} LOC=$(xdotool getmouselocation | tr '\n' ' ')" >>"$TAG-driver.txt"
    xdotool mousedown 1; sleep 0.2; xdotool mouseup 1
    echo "CLICK_CANDIDATE=$CX,$CY" >>"$TAG-driver.txt"
    sleep 2
    if [ -s click-report.json ] && grep -q '"clicked":true' click-report.json 2>/dev/null; then
      echo "HIT_AT=$CX,$CY" >>"$TAG-driver.txt"; break
    fi
    if ! pgrep -f "build-x11/xiaotu-[s]ite" >/dev/null; then echo "APP_EXITED_AFTER=$CX,$CY" >>"$TAG-driver.txt"; break; fi
  done
fi
cat "$TAG-driver.txt"
wait $APP
code=$?
end=$(date +%s)
{ echo "EXITCODE=$code"; echo "ELAPSED_SEC=$((end-start))";
  echo "DRIVER=xdotool windowfocus+raise, mousemove 停留 0.4s, mousedown/up 分投, 坐标候选 150,80 / 150,126 / 640,400（合成 X 指针事件，非物理鼠标）";
  cat "$TAG-driver.txt"; } >"$TAG-exit.txt"
kill $XV 2>/dev/null; wait $XV 2>/dev/null
echo "== $TAG exit=$code elapsed=$((end-start))s =="
cat "$TAG.log"
echo "=== click-report.json ==="; cat click-report.json 2>/dev/null
