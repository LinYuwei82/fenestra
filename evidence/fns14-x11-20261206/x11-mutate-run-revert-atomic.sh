#!/bin/bash
set -eu
BASE="$HOME/fns14-x11"; OUT="$BASE/out"; TAG=x11-run14-clickprobe-mutated-recheck
cd "$BASE"
cp fenestra/src/platform/linux/x11_webview.cpp "$BASE/x11_webview.cpp.before-mut"
python3 - <<'PY'
import pathlib
p=pathlib.Path.home()/("fns14-x11/fenestra/src/platform/linux/x11_webview.cpp")
s=p.read_text(encoding="utf-8")
old="    gtk_container_add(GTK_CONTAINER(container), web_);"
new="    gtk_box_pack_start(GTK_BOX(container), web_, TRUE, TRUE, 0);"
assert old in s
p.write_text(s.replace(old,new),encoding="utf-8")
print("MUTATED", pathlib.Path(p).sha256().hexdigest() if False else "")
PY
cmake --build build-x11 --target xiaotu_site 2>&1 | tail -1
"$BASE/fns14-x11-click.sh" "$TAG" >"$OUT/$TAG-stdout.txt" 2>&1 || true
cp "$OUT/click-probe.json" "$OUT/$TAG.click-probe.json"
cp "$OUT/click-report.json" "$OUT/$TAG.click-report.json"
cp fenestra/src/platform/linux/x11_webview.cpp "$BASE/x11_webview.cpp.mutated-copy"
cp "$BASE/x11_webview.cpp.before-mut" fenestra/src/platform/linux/x11_webview.cpp
sha256sum fenestra/src/platform/linux/x11_webview.cpp "$BASE/x11_webview.cpp.mutated-copy"
cmake --build build-x11 --target xiaotu_site 2>&1 | tail -1
cat "$OUT/$TAG-stdout.txt"
