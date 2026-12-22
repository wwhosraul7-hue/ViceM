from pathlib import Path
import os,json,sys,tempfile,threading,socket,struct,hashlib
from broker import Session,exact
ROOT=Path(__file__).resolve().parent
res=b'vimp-derby'
def fr(k,*f):
 b=bytes([k])+b''.join(struct.pack('<I',len(x))+x for x in f)
 return struct.pack('<I',len(b))+b
def recv(conn):
 n,=struct.unpack('<I',exact(conn,4)); assert 0<n<=2**26
 data=exact(conn,n); fields=[];p=1
 while p<n:
  size,=struct.unpack_from('<I',data,p);p+=4
  assert size<=n-p
  fields.append(data[p:p+size]);p+=size
 return data[0],fields
def send_json(conn,k,*f,document):
 conn.sendall(fr(k,*f,json.dumps(document,separators=(',',':')).encode()))
def call(conn,name,resource=res):
 k,f=recv(conn);assert k==10 and len(f)==4 and f[0]==resource,(k,f)
 if f[1]==b'fixtureerror': raise AssertionError(f[2])
 assert f[1]==name.encode(),(name,f)
 return json.loads(f[2]), f[3]
def run(bundle):
 failures=[]; base=Path(bundle)
 with tempfile.TemporaryDirectory(prefix='vnde.',dir='/tmp') as d, socket.socket() as game:
  game.bind(('127.0.0.1',0));game.listen(1);game.settimeout(10)
  broker=Session()
  def serve():
   try:broker.serve(d,['/usr/bin/env','VIMP_NUI_OFFLINE_FIXTURE=1',str(ROOT/'Host')],(0,0,1280,720))
   except BaseException as error: failures.append(error)
  worker=threading.Thread(target=serve,daemon=True);worker.start()
  with socket.create_connection(broker.listener.getsockname(),2) as shim:
   shim.settimeout(12);shim.sendall(f'{broker.token} {game.getsockname()[1]}\n'.encode());assert exact(shim,1)==b'\x01'
   with game.accept()[0] as conn:
    conn.settimeout(12);assert recv(conn)==(11,[])
    digest=hashlib.sha256(); count=0
    for path in sorted(base.rglob('*')):
     if not path.is_file(): continue
     name=('html/'+path.relative_to(base).as_posix()).encode(); contents=path.read_bytes()
     digest.update(name+b'\0'+contents);count+=1
     f=fr(1,res,name,contents); conn.sendall(f[:3]);conn.sendall(f[3:])
    conn.sendall(fr(2,res,b'html/index.html')); payload,i=call(conn,'ready');send_json(conn,6,i,document={})
    trainer=b'vimp-trainer'; page=b'html/index.html'
    trainer_html=b'''<!doctype html><script>
      const post=(name,data)=>fetch('https://vimp-trainer/'+name,{method:'POST',body:JSON.stringify(data)});
      const script=url=>new Promise((resolve)=>{const s=document.createElement('script');s.src=url;s.onload=()=>resolve(true);s.onerror=()=>resolve(false);document.head.append(s)});
      addEventListener('message', async (event)=>{
        if(event.data.type!=='isolation' && event.data.type!=='trainer-only') return;
        if(event.data.type==='trainer-only'){await post('pending',event.data);return}
        const own=await script('vimppack://vimp-trainer/html/probe.js');
        const crossCallback=await fetch('https://vimp-derby/forbidden',{method:'POST'}).then(()=>false,()=>true);
        const crossAsset=!(await script('vimppack://vimp-derby/html/probe.js'));
        const result=await post('trainerProof',{own:own && window.fixtureAssetOwner,crossCallback,crossAsset}).then(r=>r.json());
        await post('trainerReply',result);
      });
      post('ready',{resource:GetParentResourceName()});
      </script>'''
    # Same asset path exists in both origins and yields different data.
    conn.sendall(fr(1,res,b'html/probe.js',b'window.fixtureAssetOwner="derby"'))
    conn.sendall(fr(1,trainer,b'html/probe.js',b'window.fixtureAssetOwner="trainer"'))
    conn.sendall(fr(1,trainer,page,trainer_html)+fr(2,trainer,page))
    send_json(conn,4,trainer,document={'type':'isolation'}) # may queue until its own navigation completes
    state,i=call(conn,'ready',trainer);assert state=={'resource':'vimp-trainer'},state
    send_json(conn,6,i,document={'ok':True})
    state,i=call(conn,'trainerProof',trainer)
    assert state=={'own':'trainer','crossCallback':True,'crossAsset':True},state
    send_json(conn,6,i,document={'destination':'trainer'})
    state,i=call(conn,'trainerReply',trainer)
    assert state=={'destination':'trainer'},state
    send_json(conn,6,i,document={'ok':True})
    send_json(conn,4,trainer,document={'type':'trainer-only'})
    _,old=call(conn,'pending',trainer)
    conn.sendall(fr(5,trainer,b'1',b'1',b'0'))
    send_json(conn,4,res,document={'type':'garage','open':True,'models':[{'id':'dominatorbuggy','label':'Dominator Buggy'},{'id':'montagne','label':'Vapid Montagne'}],'selected':'dominatorbuggy','preview':'dominatorbuggy','previewStatus':'unavailable','previewRequest':0})
    state,i=call(conn,'fixtureassert')
    assert state['visible'] and state['title']=='Tu garaje.' and state['selected']=='Dominator Buggy' and len(state['models'])==2 and 'Vapid Montagne' in state['models'][1],state
    # Tear down Trainer while a callback is pending for each page. The late
    # Trainer response must be ignored; the Derby response still resolves.
    conn.sendall(fr(3,trainer))
    send_json(conn,6,old,document={'destination':'discard'})
    send_json(conn,6,i,document={'status':'ok'})
    preview,i=call(conn,'garagePreview');assert preview['id']=='montagne',preview;send_json(conn,6,i,document={'ok':True})
    send_json(conn,4,res,document={'type':'fixture-escape'})
    _,i=call(conn,'garageClose');send_json(conn,6,i,document={'ok':True})
    send_json(conn,4,res,document={'type':'garage','open':False})
    print('PASS:',count,'unchanged Derby files; sha256',digest.hexdigest(),'; Derby + Trainer ready → isolated assets/callbacks → Trainer drop with in-flight calls → Derby DOM',state,'→ garagePreview',preview,'→ garageClose')
  worker.join(5);assert not worker.is_alive() and not failures,failures
if __name__ == "__main__": run(sys.argv[1])
