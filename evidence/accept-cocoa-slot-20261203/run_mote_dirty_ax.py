#!/usr/bin/env python3
import argparse, json, os, signal, subprocess, tempfile, time, shutil
from pathlib import Path

APP='/Users/lin/Projects/mote/build/head-repro/MoteFenestra.app'
OUT=Path('/tmp/fenestra-accept-20261203'); IPS=Path.home()/'Library/Logs/DiagnosticReports'
EDIT_JS="(function(){var e=document.querySelector('.block[contenteditable=true]');if(!e)return 'no-editor';e.focus();return String(document.execCommand('insertText',false,'dirty probe'));})()"

def reports(): return {p.name for p in IPS.glob('MoteFenestra-*.ips')}
def new_reports(before):
    out=[]
    for name in sorted(reports()-before):
        try:
            with (IPS/name).open() as f: f.readline(); d=json.load(f)
            out.append({'file':name,'signal':d.get('exception',{}).get('signal'),'faultingThread':d.get('faultingThread')})
        except Exception as e: out.append({'file':name,'error':str(e)})
    return out

class Target:
    def __init__(self,pid): self.pid=pid; self.actions=[]
    def osa(self,command,timeout=8):
        script=f'tell application "System Events" to tell (first process whose unix id is {self.pid}) to {command}'
        r=subprocess.run(['osascript','-e',script],capture_output=True,text=True,timeout=timeout)
        row={'command':command,'rc':r.returncode,'out':r.stdout.strip(),'err':r.stderr.strip()}
        self.actions.append(row); return row
    def wait_button(self,title,timeout=6):
        end=time.time()+timeout
        while time.time()<end:
            if self.pid_alive() is False: return False
            r=self.osa(f'exists button "{title}" of window 1')
            if r['rc']==0 and r['out']=='true': return True
            time.sleep(.2)
        return False
    def pid_alive(self):
        try: os.kill(self.pid,0); return True
        except ProcessLookupError: return False
    def quit_menu(self):
        return self.osa('click menu item "Quit MoteFenestra" of menu 1 of menu bar item 2 of menu bar 1')
    def click_close(self): return self.osa('click button 1 of window 1')
    def click_button(self,title): return self.osa(f'click button "{title}" of window 1')

def run(scenario,index):
    root=Path(tempfile.mkdtemp(prefix=f'mote-ax-{scenario}-'));app=root/'MoteFenestra.app'
    shutil.copytree(APP,app,symlinks=True)
    save=root/'dirty-save.md';env={**os.environ,'MOTE_KEYLOG':'1','MOTE_UPDATE_URL':'http://127.0.0.1:9/manifest.json','MOTE_EVAL':EDIT_JS}
    if scenario.startswith('close-'):
        ans=scenario[6:];env['MOTE_ANSWER']=ans
        if ans=='save':env['MOTE_SAVE_AS']=str(save)
    logpath=OUT/f'ax-{scenario}-r{index:03d}.log';log=logpath.open('wb');before=reports();start=time.monotonic()
    p=subprocess.Popen([str(app/'Contents/MacOS/MoteFenestra')],stdout=log,stderr=subprocess.STDOUT,env=env,start_new_session=True)
    t=Target(p.pid);checks=[];invalid=None;timed_out=False;rc=None
    try:
        time.sleep(3.4)
        text=logpath.read_text(errors='replace')
        dirty='EVAL ok=1 value="true"' in text and 'dirty=1' in text
        checks.append({'dirty_confirmed':dirty})
        if not dirty: invalid='dirty-not-confirmed'
        else:
            if scenario=='quit-confirm':
                t.quit_menu()
                if not t.wait_button('退出'): invalid='quit-confirm-dialog-missing'
                else: t.click_button('退出')
            elif scenario=='quit-cancel-then-confirm':
                t.quit_menu()
                if not t.wait_button('取消'): invalid='quit-dialog-missing'
                else:
                    t.click_button('取消');time.sleep(.7)
                    alive=p.poll() is None
                    windows=t.osa('get name of every window')
                    checks.append({'cancel_left_alive':alive,'windows':windows['out']})
                    if not alive or '未命名 - Mote' not in windows['out']: invalid='quit-cancel-did-not-preserve-main-window'
                    else:
                        t.quit_menu()
                        if not t.wait_button('退出'): invalid='second-quit-dialog-missing'
                        else:t.click_button('退出')
            elif scenario.startswith('close-'):
                t.click_close()
                if scenario=='close-cancel':
                    time.sleep(.9);alive=p.poll() is None;windows=t.osa('get name of every window')
                    checks.append({'cancel_left_alive':alive,'windows':windows['out']})
                    if not alive or '未命名 - Mote' not in windows['out']: invalid='close-cancel-did-not-preserve-main-window'
                    else:
                        t.quit_menu()
                        if not t.wait_button('退出'):invalid='cleanup-quit-dialog-missing'
                        else:t.click_button('退出')
            else: invalid='unknown-scenario'
        try:rc=p.wait(timeout=10)
        except subprocess.TimeoutExpired:
            timed_out=True;invalid=invalid or 'process-did-not-exit';t.osa('get name of every window')
            p.send_signal(signal.SIGTERM)
            try:rc=p.wait(timeout=3)
            except subprocess.TimeoutExpired:p.kill();rc=p.wait()
        time.sleep(.8);text=logpath.read_text(errors='replace')
        row={'scenario':scenario,'round':index,'pid':p.pid,'exit_code':rc,'timed_out':timed_out,'invalid_reason':invalid,
             'valid':invalid is None and not timed_out and rc==0,'seconds':round(time.monotonic()-start,2),'checks':checks,
             'reports':new_reports(before),'save_exists':save.exists(),'save_bytes':save.stat().st_size if save.exists() else 0,
             'native_save_logged':'NATIVE save ' in text,'actions':t.actions,'log':str(logpath),'app_root':str(root)}
        with (OUT/'results-ax-accept.jsonl').open('a') as f:f.write(json.dumps(row,ensure_ascii=False)+'\n')
        print(json.dumps({k:row[k] for k in ['scenario','round','exit_code','valid','invalid_reason','reports','save_exists']},ensure_ascii=False),flush=True)
        return row
    finally:
        if p.poll() is None:p.kill();p.wait()
        log.close()

if __name__=='__main__':
    ap=argparse.ArgumentParser();ap.add_argument('scenario');ap.add_argument('rounds',type=int);ap.add_argument('--start',type=int,default=1);a=ap.parse_args()
    rows=[run(a.scenario,i) for i in range(a.start,a.start+a.rounds)]
    valid=[r for r in rows if r['valid']]
    print('SUMMARY',a.scenario,'valid',len(valid),'/',len(rows),'codes',sorted({r['exit_code'] for r in valid}),'reports',sum(len(r['reports']) for r in valid))
