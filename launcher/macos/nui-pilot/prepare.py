from pathlib import Path
s=Path("Template.swift").read_text()
n='return controller'
script=r"""
window.addEventListener('message',e=>{
 if(e.data?.type==='fixture-escape'){
  document.dispatchEvent(new KeyboardEvent('keydown',{key:'Escape',bubbles:true}));
  document.dispatchEvent(new KeyboardEvent('keyup',{key:'Escape',bubbles:true}));
  return;
 }
 if(e.data?.type!=='garage'||!e.data?.open||window.__fixtureRan) return;
 window.__fixtureRan=true; queueMicrotask(async()=>{
 try {
  const elem=id=>document.getElementById(id), labels=[...elem('garage-models').querySelectorAll('button')].map(b=>b.textContent.trim());
  const payload={visible:!!elem('garage').getBoundingClientRect().width && getComputedStyle(elem('garage')).display!=='none',title:elem('garage-title').textContent.trim(),selected:elem('garage-preview-model').textContent,models:labels};
  const response=await fetch('https://vimp-derby/fixtureassert',{method:'POST',body:JSON.stringify(payload)});
  const result=await response.json();
  if(result.status!=='ok') throw Error('fixture result rejected');
  elem('garage-next').click();
 } catch(error){await fetch('https://vimp-derby/fixtureerror',{method:'POST',body:JSON.stringify({message:String(error)})});}
 });
});
"""
assert n in s
s=s.replace(n,'if fixture { controller.addUserScript(WKUserScript(source:#"""\n'+script+'\n"""#,injectionTime:.atDocumentEnd,forMainFrameOnly:true)) }\n        '+n)
Path("Host.swift").write_text(s)
