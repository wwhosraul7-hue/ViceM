import Foundation
var f=ModalFocus()
func set(_ r:String, _ k:Bool, _ c:Bool, _ keep:Bool=false, _ fg:Bool=true) {
    f.set(resource:r,page:"derby",keyboard:k,cursor:c,keep:keep,foreground:fg)
}
assert(f.owner == nil)
set("other",true,true); assert(f.owner == nil)
set("derby",true,true,false,false); assert(f.owner == nil)
set("derby",true,true); assert(f.keyboard && f.cursor)
set("other",false,false); assert(f.keyboard)
f.up(); assert(f.keyboard)
f.down(repeated:false); f.down(repeated:true)
set("derby",false,false); assert(f.keyboard && f.deferredOff); f.up(); assert(f.owner == nil)
set("derby",true,true); set("derby",false,false); assert(f.owner == nil)  // click close
set("derby",false,true,true);assert(!f.keyboard && f.cursor)
set("derby",true,false,true);assert(!f.keyboard && !f.cursor && f.owner == nil)
set("derby",true,false);f.down(repeated:false);set("derby",false,false);f.reset()
f.up();assert(f.owner == nil && !f.deferredOff && !f.escDown)
set("derby",true,true);f.down(repeated:false);set("derby",false,false)
set("derby",true,true);f.up();assert(f.keyboard && !f.deferredOff)
func trainer(_ kb:Bool, _ cursor:Bool) {
    f.set(resource:"trainer",page:"trainer",keyboard:kb,cursor:cursor,keep:false,foreground:true)
}
trainer(false,false);assert(f.owner == "derby")
f.down(repeated:false);trainer(true,true);assert(f.owner == "derby")
set("derby",false,false);f.up();assert(f.owner == nil)
trainer(true,true);assert(f.owner == "trainer")
set("derby",false,false);assert(f.owner == "trainer")
print("PASS: focus owner/scope, game foreground, held/repeated Escape, keyup handoff, refocus, mouse close, keepInput, blur/disconnect")
