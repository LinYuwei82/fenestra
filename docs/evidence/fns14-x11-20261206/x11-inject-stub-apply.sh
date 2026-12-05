#!/bin/bash
set -eu
BASE="$HOME/fns14-x11"
cd "$BASE"
python3 - <<'PY'
import pathlib
src = pathlib.Path.home()/"fns14-x11/site/desktop/src/main.cpp"
s = src.read_text(encoding="utf-8")
old = """  send('fns-probe:' + __PHASE__ + ':' + JSON.stringify(report));
})();"""
new = """  send('fns-probe:' + __PHASE__ + ':' + JSON.stringify(report));
  send('{"phase":' + __PHASE__ + ',"INJECTED":1}');
  send('fns-probe:9:{"INJECTED":1}');
})();"""
assert s.count(old) == 1, "anchor not unique"
out = s.replace(old, new)
(pathlib.Path.home()/"fns14-x11/x11-inject-stub-main.cpp").write_text(out, encoding="utf-8")
src.write_text(out, encoding="utf-8")
print("STUBBED")
PY
cmake --build build-x11 --target xiaotu_site 2>&1 | tail -1
cd "$BASE/out"
FNS_PROBE_TIMEOUT_MS=300000 "$BASE/fns14-x11-case.sh" x11-run15-inject-300s --selftest 2>&1 | tail -1
cp selftest-report.json x11-run15-inject-300s.report.json
echo "INJECTED 命中=$(grep -c INJECTED x11-run15-inject-300s.report.json || true)"
cd "$BASE"
cp "$BASE/site/desktop/src/main.cpp" "$BASE/x11-inject-stub-main.cpp"
