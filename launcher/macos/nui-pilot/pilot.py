"""Developer-only pilot. Never installs or edits Wine. See README."""
import argparse, json, os, pathlib, shutil, signal, socket, subprocess, sys, tempfile, threading, time
import importlib.util
_spec = importlib.util.spec_from_file_location("nui_bundled_broker", pathlib.Path(__file__).resolve().with_name("broker.py"))
_broker = importlib.util.module_from_spec(_spec); _spec.loader.exec_module(_broker)
Session = _broker.Session
_spec = importlib.util.spec_from_file_location("nui_window_pilot", pathlib.Path(__file__).resolve().with_name("window_pilot.py"))
_window = importlib.util.module_from_spec(_spec); _spec.loader.exec_module(_window)
P = pathlib.Path
def stop_group(proc):
    # The short-lived supervisor started a new group. If macOS denies a group signal,
    # try only the exact child we launched (Popen) instead of aborting file/FD cleanup.
    if proc is None or proc.poll() is not None:
        return
    for sig in (signal.SIGTERM,signal.SIGKILL):
        try:
            os.killpg(proc.pid,sig)
        except ProcessLookupError:
            return
        except PermissionError:
            try:
                proc.send_signal(sig)
            except (ProcessLookupError,PermissionError):
                print('NUI pilot: macOS denied a cleanup signal',file=sys.stderr)
                return
        try:
            proc.wait(timeout=1)
            return
        except subprocess.TimeoutExpired:
            if proc.poll() is not None:
                return
    print('NUI pilot: owned child did not exit within cleanup deadline',file=sys.stderr)

def child_port(fd, sock):
    cfg=json.loads(sys.stdin.buffer.readline(8192))
    # The parent is the owner. Closing its keepalive fd ends the broker and any rendering helper.
    def watch():
        if not os.read(fd,1):
            try: os.killpg(os.getpid(),signal.SIGTERM)
            except PermissionError: os.kill(os.getpid(),signal.SIGTERM)
    threading.Thread(target=watch,daemon=True).start()
    session=Session.__new__(Session)
    session.listener=socket.socket(fileno=sock);session.listener.settimeout(600)
    session.token=cfg['secret']
    def attest(crop, control, cancel):
        if _window.deferred(cfg['live'],crop,control,cancel):
            print('NUI pilot: measured and matched the native game window',file=sys.stderr,flush=True)
        elif not cancel.is_set():
            print('NUI pilot: no unambiguous window match; staying invisible',file=sys.stderr,flush=True)
    try:
        if cfg.get('defer_window'):
            session.serve(cfg['directory'],[cfg['native_host']],deferred_window=attest)
        else:
            session.serve(cfg['directory'],cfg['host'],bounds=cfg['bounds'])
    except (ConnectionRefusedError,ConnectionResetError,EOFError):
        print('NUI pilot: game listener closed before the first frame',file=sys.stderr)
        return 1
    return 0
def supervise(env,args,mods,dispatcher,host,host_prefix,bounds,live=None,verbose=False):
    # env is the sanitized Process.environment prepared by MacPlay.make, not a saved profile.
    # Browser fixture is selected only by explicit host_prefix and cannot be sent by the game.
    game=None; broker=None; childfd=None; keep=None; listener=None; staged=None
    def interrupt(signum,frame):
        raise KeyboardInterrupt
    previous={sig: signal.signal(sig,interrupt) for sig in (signal.SIGTERM,signal.SIGINT)}
    try:
        with tempfile.TemporaryDirectory(prefix='vimp-nui.',dir='/tmp') as directory:
            try:
                mods=P(mods); dispatcher=P(dispatcher); host=P(host)
                if not (mods.is_dir() and not mods.is_symlink() and mods.stat().st_uid==os.getuid()
                        and not (mods.stat().st_mode & 0o077) and (mods/'vimp.exe').is_file()
                        and not (mods/'vimp.exe').is_symlink() and dispatcher.is_file() and not dispatcher.is_symlink()
                        and host.is_file() and not host.is_symlink() and os.access(host,os.X_OK)):
                    raise ValueError('pilot components missing or session permissions are unsafe')
                target=mods/'vimp-nui-dispatch.exe'
                with dispatcher.open('rb') as src, target.open('xb') as dst:
                    staged=target;shutil.copyfileobj(src,dst)
                session=Session();listener=session.listener
                childfd,keep=os.pipe()
                broker=subprocess.Popen([sys.executable,'-I','-B',str(P(__file__).resolve()),'--broker',
                    str(childfd),str(listener.fileno())],stdin=subprocess.PIPE,
                    stdout=None if verbose else subprocess.DEVNULL,stderr=None if verbose else subprocess.DEVNULL,
                    pass_fds=(childfd,listener.fileno()),start_new_session=True)
                os.close(childfd);childfd=None
                trial={**env,**session.environment(geometry=bool(live)),'VIMP_NUI_HOST':'Z:'+str(target.resolve()).replace('/','\\')}
                listener.close();listener=None
            except (OSError,ValueError,RuntimeError):
                if broker is not None: stop_group(broker);broker=None
                trial=env.copy()
                print('NUI pilot not available; launching with original settings.',file=sys.stderr)
            game=subprocess.Popen(args,env=trial,start_new_session=True)
            if broker is not None:
                selected=None
                if live:
                    # start_new_session made the child its own group leader; capture its
                    # actual birth stamp before the broker accepts metadata from a game.
                    try:
                        born=subprocess.run([live[0],'--capture-launch-birth',str(game.pid)],
                                            check=True,capture_output=True,timeout=1.2)
                        birth=int(born.stdout.strip())
                        if birth>0: selected=dict(probe=live[0],wine=live[1],group=game.pid,birth=birth)
                    except (OSError,ValueError,subprocess.SubprocessError):
                        print('NUI pilot: could not attest launch group; staying invisible',file=sys.stderr)
                cfg=dict(directory=directory,host=host_prefix+[str(host)],native_host=str(host),
                         bounds=bounds,secret=session.token,live=selected,defer_window=bool(live))
                broker.stdin.write((json.dumps(cfg)+'\n').encode());broker.stdin.close()
            return game.wait()
    except KeyboardInterrupt:
        return 130
    finally:
        if childfd is not None: os.close(childfd)
        if keep is not None: os.close(keep)
        if broker is not None: stop_group(broker)
        if game is not None and game.poll() is None: stop_group(game)
        if listener is not None: listener.close()
        if staged is not None: staged.unlink(missing_ok=True)
        for sig,old in previous.items(): signal.signal(sig,old)
def main():
    if sys.argv[1:2]==['--broker']:return child_port(int(sys.argv[2]),int(sys.argv[3]))
    p=argparse.ArgumentParser()
    p.add_argument('--mods',required=True);p.add_argument('--dispatcher',required=True);p.add_argument('--host',required=True)
    p.add_argument('--bounds',nargs=4,type=int,default=(0,0,1280,720));p.add_argument('--hidden-fixture',action='store_true')
    p.add_argument('--live-probe'); owner=p.add_mutually_exclusive_group(); owner.add_argument('--wine'); owner.add_argument('--wine-bundle');p.add_argument('--verbose',action='store_true')
    p.add_argument('command',nargs=argparse.REMAINDER);a=p.parse_args()
    if len(a.command)<2 or a.command[0]!='--' or not P(a.command[1]).is_absolute():
        p.error('expected -- /absolute/path [original args ...]')
    live=None
    if not a.hidden_fixture:
        wine=a.wine or (_window.crossarch_window_owner(a.wine_bundle) if a.wine_bundle else None)
        if not (a.live_probe and wine and all(P(x).is_absolute() and P(x).is_file() and os.access(x,os.X_OK) for x in (a.live_probe,wine))):
            p.error('live pilot requires an explicit identity probe and exact native Wine executable or trusted bundle')
        live=(a.live_probe,wine)
    return supervise(os.environ.copy(),a.command[1:],a.mods,a.dispatcher,a.host,
                     ['/usr/bin/env','VIMP_NUI_OFFLINE_FIXTURE=1'],a.bounds,live=live,verbose=a.verbose)
if __name__=='__main__':raise SystemExit(main())
