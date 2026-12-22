"""Loopback smoke test for the real native host, with an invisible synthetic viewport."""
import io
import json
import os
import pathlib
import select
import socket
import struct
import subprocess
import sys
import time
import wave
from contextlib import closing

build = pathlib.Path(sys.argv[1])
test = pathlib.Path(sys.argv[2])
token = 'ab' * 32
log = (test/'host.stderr').open('wb')
env = {k: v for k, v in os.environ.items() if k in ('HOME', 'TMPDIR', 'USER', 'LOGNAME', 'LANG', 'LC_ALL')}
env.update(VIMP_NUI_MAC_TOKEN=token, VIMP_NUI_MAC_TEST='1', VIMP_NUI_MAC_DEBUG_DIR=str(test))
proc = subprocess.Popen([str(build/'vimp-nui-host')], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=log, env=env)
count=0
def check(label,value=True):
    global count
    assert value, label
    count+=1
    print('ok:',label,flush=True)
def enc(kind,*fields):
    body=bytes([kind])
    for item in fields:
        if isinstance(item,str): item=item.encode()
        body+=struct.pack('<I',len(item))+item
    return struct.pack('<I',len(body))+body
def read(s,n):
    data=b''
    while len(data)<n:
        block=s.recv(n-len(data))
        if not block: raise EOFError('end of frames')
        data+=block
    return data
def frame(s):
    (n,)=struct.unpack('<I',read(s,4))
    payload=read(s,n)
    pos=1
    fields=[]
    while pos<n:
        (size,)=struct.unpack('<I',payload[pos:pos+4])
        pos+=4
        fields.append(payload[pos:pos+size].decode())
        pos+=size
    return payload[0],fields
def call(s,name,for_res):
    for _ in range(60):
        k,fields=frame(s)
        if k==10 and fields[0:2]==[for_res,name]: return json.loads(fields[2]),fields[3]
        if k==13: print('page debug:',fields[:2],flush=True)
    raise AssertionError('callback not seen: '+name)
def until_status(fn):
    status = None
    for _ in range(50):
        try:
            status=json.loads((test/'status.json').read_text())
            if fn(status):return status
        except (OSError,json.JSONDecodeError):pass
        time.sleep(.1)
    raise AssertionError('host status: '+repr(status))
fixture='''<!doctype html><meta charset="utf-8">
<body style="background:transparent;color:white"><input id="field"><div id="patch" style="position:absolute;background:#3af;left:10px;top:60px;width:100px;height:100px"></div>
<script>
const name=GetParentResourceName();
const send=(kind, value)=>fetch('https://'+name+'/'+kind,{method:'POST',body:JSON.stringify(value)});
addEventListener('message',async ev=>{
  if(ev.data.stop)return;
  const asset=await fetch('https://cfx-nui-'+name+'/sample.txt',{headers:{Range:'bytes=1-3'}});
  let audio;
  try {
    const bytes=await (await fetch('/tone.wav')).arrayBuffer();
    const c=new OfflineAudioContext(1,64,8000);
    const tone=await c.decodeAudioData(bytes);
    audio={channels:tone.numberOfChannels,length:tone.length};
  } catch(e) { audio=String(e); }
  const answer=await send('fixtureReady',{name,incoming:ev.data.id,background:getComputedStyle(document.body).backgroundColor,
    asset:{status:asset.status,body:await asset.text(),range:asset.headers.get('Content-Range')},audio});
  await send('fixtureAck',{response:await answer.json()});
});
const field=document.querySelector('#field');
field.addEventListener('input',()=>send('typing',{text:field.value}));
field.focus();
</script>'''
buffer=io.BytesIO()
with wave.open(buffer,'wb') as tone:
    tone.setnchannels(1); tone.setsampwidth(2); tone.setframerate(8000); tone.writeframes(b'\0\0'*64)
try:
    assert select.select([proc.stdout],[],[],8)[0], 'native helper startup timed out'
    line=proc.stdout.readline().decode().strip()
    host_port=int(line.split()[1])
    check('native host loopback readiness',line.startswith('PORT ') and 0<host_port<65536)
    with closing(socket.socket()) as listener:
        listener.bind(('127.0.0.1',0));listener.listen();listener.settimeout(8)
        port=listener.getsockname()[1]
        with closing(socket.create_connection(('127.0.0.1',host_port),5)) as bad:
            bad.sendall(f'H {"00"*32} {port} 88 100 1\n'.encode())
            check('wrong token denied',not bad.recv(1))
            check('wrong token did not connect to game',not select.select([listener],[],[],.2)[0])
        with closing(socket.create_connection(('127.0.0.1',host_port),5)) as shim:
            shim.sendall(f'H {token} {port} 88 100 1\n'.encode())
            game,_=listener.accept()
            with closing(game):
                game.settimeout(12)
                check('correct token acknowledged',shim.recv(1)==b'K')
                check('game protocol hello',frame(game)==(11,[]))
                # Geometry is valid but invisible: never present an overlay over the user's desktop.
                shim.sendall(b'G 0 0 0 0 800 450 1728 1080\nS F 800 450 FE IN IE\n')
                check('surface metadata forwarded unchanged',frame(game)==(15,['F','800','450','FE','IN','IE']))
                for name in ['alpha','beta']:
                    text='abcdef' if name=='alpha' else 'uvwxyz'
                    game.sendall(enc(1,name,'index.html',fixture)+enc(1,name,'sample.txt',text)
                      +enc(1,name,'tone.wav',buffer.getvalue())+enc(2,name,'index.html')
                      +enc(4,name,json.dumps({'id':name+':early'})))
                    message,identifier=call(game,'fixtureReady',name)
                    check(name+' honest origin and queued message',message['name']==name and message['incoming']==name+':early')
                    check(name+' transparent page CSS',message['background']=='rgba(0, 0, 0, 0)')
                    expected='bcd' if name=='alpha' else 'vwx'
                    check(name+' byte range response',message['asset']=={'status':206,'body':expected,'range':'bytes 1-3/6'})
                    check(name+' WebKit audio decoding',message['audio']=={'channels':1,'length':64})
                    reply={'roundTrip':name}
                    game.sendall(enc(6,identifier,json.dumps(reply)))
                    message,_=call(game,'fixtureAck',name)
                    check(name+' callbacks complete same-resource request',message=={'response':reply})
                check('separate ready page records',until_status(lambda x:len([p for p in x['pages'] if p['ready']])==2)['visible'] is False)
                game.sendall(enc(5,'beta','1','0','0'))
                until_status(lambda x:x['focus']['res']=='beta')
                shim.sendall(b'I 3 0 0 90 0 0\n')
                message,_=call(game,'typing','beta')
                check('Wine plain text goes only to focused resource',message=={'text':'Z'})
                game.sendall(enc(3,'beta'))
                check('dropping focused page releases focus',until_status(lambda x:len(x['pages'])==1 and x['focus']['res']=='')['pages'][0]['name']=='alpha')
            check('disconnect disposes the pages',until_status(lambda x:not x['session'] and not x['pages'])['visible'] is False)
        # Consecutive helpers reuse local descriptors. A late close from an old session
        # must not shut down the next game or inherit the old resource/focus state.
        def connect_pair():
            next_shim = socket.create_connection(('127.0.0.1', host_port), 5)
            next_shim.sendall(f'H {token} {port} 88 100 1\n'.encode())
            next_game, _ = listener.accept()
            next_game.settimeout(4)
            assert next_shim.recv(1) == b'K' and frame(next_game) == (11, [])
            return next_shim, next_game
        previous_shim, previous_game = connect_pair()
        try:
            for _ in range(8):
                new_shim, new_game = connect_pair()
                previous_shim.close()
                previous_game.close()
                previous_shim, previous_game = new_shim, new_game
                new_shim.sendall(b'S F 800 450 FE IN IE\n')
                assert frame(new_game) == (15, ['F','800','450','FE','IN','IE'])
            check('overlapping reconnects keep the current game and shim sockets', True)
        finally:
            previous_shim.close()
            previous_game.close()
    proc.stdin.close()
    check('host exits on launcher stdin EOF',proc.wait(timeout=4)==0)
    print(f'{count} checks, no game, desktop overlay intentionally kept hidden',flush=True)
finally:
    if proc.poll() is None:
        proc.terminate()
        try:proc.wait(timeout=2)
        except subprocess.TimeoutExpired:proc.kill();proc.wait()
    log.close()
