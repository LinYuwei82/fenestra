#!/usr/bin/env python3
# MoteFenestra 关于窗真机验收：注入 dylib 自动“开关于窗→原生关闭→terminate”。
# 用法: run_about_accept.py <scenario:cycle|reuse> <rounds> [--app PATH] [--dirty]
import json, os, shutil, signal, subprocess, sys, tempfile, time
from pathlib import Path

ROOT = Path('/tmp/fenestra-accept-20261203')
DYLIB = ROOT / 'libquiet_about_cycle.dylib'
IPS = Path.home() / 'Library/Logs/DiagnosticReports'
APP_DEFAULT = '/Users/lin/Projects/mote/build/head-repro/MoteFenestra.app'
EDIT_JS = ("(function(){var e=document.querySelector('.block[contenteditable=true]');"
           "if(!e)return 'no-editor';e.focus();"
           "return String(document.execCommand('insertText',false,'dirty probe'));})()")

def reports(): return {p.name for p in IPS.glob('MoteFenestra-*.ips')}

def new_reports(before):
    out = []
    for name in sorted(reports() - before):
        try:
            with (IPS / name).open() as f:
                f.readline()
                d = json.load(f)
            out.append({'file': name, 'signal': d.get('exception', {}).get('signal')})
        except Exception as e:
            out.append({'file': name, 'error': str(e)})
    return out

def run(scenario, index, app_path, dirty):
    root = Path(tempfile.mkdtemp(prefix=f'mote-about-accept-'))
    app = root / 'MoteFenestra.app'
    shutil.copytree(app_path, app, symlinks=True)
    env = {**os.environ,
           'DYLD_INSERT_LIBRARIES': str(DYLIB),
           'DYLD_FORCE_FLAT_NAMESPACE': '1',
           'MOTE_UPDATE_URL': 'http://127.0.0.1:9/manifest.json',
           'NSUnbufferedIO': 'YES',
           'AUTO_ABOUT_MODE': scenario,
           'AUTO_ABOUT_CYCLES': '3'}
    if dirty:
        env['MOTE_KEYLOG'] = '1'
        env['MOTE_EVAL'] = EDIT_JS
        env['AUTO_ALERT'] = 'confirm'
    logpath = ROOT / f'app-{scenario}{"-dirty" if dirty else ""}-r{index:03d}.log'
    before = reports()
    start = time.monotonic()
    with logpath.open('wb') as log:
        p = subprocess.Popen([str(app / 'Contents/MacOS/MoteFenestra')],
                             stdout=log, stderr=subprocess.STDOUT,
                             env=env, start_new_session=True)
        timed_out = False
        try:
            rc = p.wait(timeout=30)
        except subprocess.TimeoutExpired:
            timed_out = True
            p.send_signal(signal.SIGTERM)
            try:
                rc = p.wait(timeout=5)
            except subprocess.TimeoutExpired:
                p.kill(); rc = p.wait()
    shutil.rmtree(root, ignore_errors=True)
    text = logpath.read_text(errors='replace')
    row = {'scenario': scenario + ('-dirty' if dirty else ''), 'round': index,
           'pid': p.pid, 'exit_code': rc, 'timed_out': timed_out,
           'seconds': round(time.monotonic() - start, 2),
           'reports': new_reports(before),
           'open_marks': text.count('CYCLE_OPEN') + text.count('REUSE_OPEN'),
           'close_marks': text.count('AUTO_MOTE_CLOSE_ABOUT window='),
           'terminate_mark': 'AUTO_MOTE_TERMINATE' in text,
           'menu_missing': 'AUTO_MOTE_ABOUT_MENU_MISSING' in text,
           'eval_ok': ('EVAL ok=1 value="true"' in text) if dirty else None,
           'dirty_confirmed': ('dirty=1' in text) if dirty else None,
           'log': str(logpath)}
    with (ROOT / 'results-app.jsonl').open('a') as f:
        f.write(json.dumps(row, ensure_ascii=False) + '\n')
    print(json.dumps(row, ensure_ascii=False), flush=True)
    return row

if __name__ == '__main__':
    scenario = sys.argv[1]
    rounds = int(sys.argv[2])
    app = APP_DEFAULT
    dirty = '--dirty' in sys.argv
    if '--app' in sys.argv:
        app = sys.argv[sys.argv.index('--app') + 1]
    rows = [run(scenario, i, app, dirty) for i in range(1, rounds + 1)]
    valid = [r for r in rows if r['exit_code'] == 0 and not r['timed_out']
             and r['terminate_mark'] and not r['menu_missing']
             and (not dirty or (r['eval_ok'] and r['dirty_confirmed']))]
    print('SUMMARY', scenario, 'dirty' if dirty else 'clean',
          'valid', len(valid), '/', len(rows),
          'codes', sorted({r['exit_code'] for r in rows}),
          'reports', sum(len(r['reports']) for r in rows), flush=True)
