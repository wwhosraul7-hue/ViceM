import os,pathlib,socket,struct,subprocess,sys,tempfile
from broker import exact
P=pathlib.Path
def f(k,*fields):
    b=bytes([k])+b''.join(struct.pack('<I',len(x))+x for x in fields)
    return struct.pack('<I',len(b))+b
if sys.argv[1:2]==['game']:
    mode=sys.argv[2]
    if mode=='fallback':
        assert os.environ['VIMP_NUI_HOST']=='original' and 'VIMP_NUI_MAC_BROKER_TOKEN' not in os.environ
        sys.exit(19)
    wp=os.environ['VIMP_NUI_HOST']
    assert wp.endswith('\\vimp-nui-dispatch.exe')
    g=socket.socket();g.bind(('127.0.0.1',0));g.listen();g.settimeout(5)
    with socket.create_connection(('127.0.0.1',int(os.environ['VIMP_NUI_MAC_BROKER_PORT'])),3) as control:
        control.settimeout(5)
        control.sendall((os.environ['VIMP_NUI_MAC_BROKER_TOKEN']+' '+str(g.getsockname()[1])+'\n').encode())
        assert exact(control,1)==b'\x01'
        with g.accept()[0] as stream:
            stream.settimeout(5)
            assert exact(stream,5)==f(11)
    sys.exit(23)
if sys.argv[1:2]==['--socket']:
    assert 'VIMP_NUI_MAC_BROKER_TOKEN' not in os.environ and os.environ.get('VIMP_NUI_OFFLINE_FIXTURE')=='1'
    with socket.socket(socket.AF_UNIX) as s:
        s.connect(sys.argv[2]);s.sendall(f(11));s.recv(1)
    sys.exit(0)
with tempfile.TemporaryDirectory(dir='/tmp') as tmp:
    tmp=P(tmp);mods=tmp/'mods';mods.mkdir(mode=0o700);(mods/'vimp.exe').write_bytes(b'original')
    source=tmp/'dispatch.exe';source.write_bytes(b'fixture')
    helper=tmp/'host'
    helper.write_text('#!'+sys.executable+'\nimport runpy,sys;sys.path.insert(0,'+repr(str(P(__file__).resolve().parent))+');runpy.run_path('+repr(str(P(__file__).resolve()))+',run_name="__main__")\n')
    helper.chmod(0o700)
    base=[sys.executable,'-B',str(P(__file__).resolve().with_name('pilot.py')),'--hidden-fixture','--mods',str(mods),'--dispatcher',str(source),'--host',str(helper),'--bounds','0','0','1280','720','--',sys.executable,'-B',str(P(__file__).resolve()),'game']
    env={**os.environ,'VIMP_NUI_HOST':'original'};env.pop('VIMP_NUI_MAC_BROKER_TOKEN',None)
    before=set(P('/tmp').glob('vimp-nui.*'))
    p=subprocess.run([*base,'normal'],env=env,timeout=12,capture_output=True)
    assert p.returncode==23,(p.returncode,p.stderr)
    assert str('TOKEN') not in p.stderr.decode() and list(mods.iterdir())==[mods/'vimp.exe']
    assert set(P('/tmp').glob('vimp-nui.*'))<=before and (mods/'vimp.exe').read_bytes()==b'original'
    source.unlink()
    p=subprocess.run([*base,'fallback'],env=env,timeout=12,capture_output=True)
    assert p.returncode==19,(p.returncode,p.stderr)
    assert b'original settings' in p.stderr
    print('PASS broker hello, renderer token isolation, exact original exit code, session cleanup, unchanged original helper, default fallback')
