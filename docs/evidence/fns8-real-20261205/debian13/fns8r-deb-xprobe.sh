#!/usr/bin/env bash
set -x
cc -o /tmp/fns8r-xprobe /tmp/fns8r-xprobe.c -lX11 2>&1 | tail -3
/tmp/fns8r-xprobe > /tmp/xprobe.log 2>&1 &
P=$!
sleep 2
xdotool key --clearmodifiers ctrl+alt+F12
sleep 2
xdotool key ctrl+alt+F12
sleep 1
kill $P 2>/dev/null
cat /tmp/xprobe.log
