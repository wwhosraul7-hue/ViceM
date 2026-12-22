import AppKit
import CoreGraphics
import Darwin
import Foundation

// Diagnostic only. The caller must have started a fresh, isolated VODKA process
// group, observed this session's game welcome, and supplied the expected native Wine executable.
// This never requests screen/audio recording/accessibility rights or returns window names.
@_silgen_name("proc_pidpath")
private func systemPidPath(_ pid: Int32, _ buffer: UnsafeMutableRawPointer, _ n: UInt32) -> Int32

struct WindowIdentity: Equatable {
    let pid: Int32, id: UInt32
}
struct Candidate {
    let identity: WindowIdentity
    let group: Int32, onScreen: Bool, layer: Int, size: CGSize, sameExecutable: Bool
}
func select(_ candidates: [Candidate], group: Int32, foreground: Int32) -> WindowIdentity? {
    guard group > 1, foreground > 1 else { return nil }
    let visible = candidates.filter {
        $0.group == group && $0.sameExecutable && $0.onScreen && $0.layer == 0 &&
        $0.identity.id > 0 && $0.size.width >= 320 && $0.size.height >= 200
    }
    guard visible.count == 1, let f = visible.first, f.identity.pid == foreground else { return nil }
    return f.identity
}
func executablePath(_ pid: Int32) -> String? {
    var b = [UInt8](repeating:0,count:4096)
    let count = b.withUnsafeMutableBytes{systemPidPath(pid,$0.baseAddress!,UInt32($0.count))}
    guard count > 0, let end=b.firstIndex(of:0) else {return nil}
    return String(bytes:b[..<end],encoding:.utf8)
}
func sameFile(_ a:String, _ b:String) -> Bool {
    var sa=stat(),sb=stat()
    return stat(a,&sa)==0 && stat(b,&sb)==0 && sa.st_dev==sb.st_dev && sa.st_ino==sb.st_ino
}
// Frame and content are in the same top-left Quartz logical-points coordinate space.
func insets(frame:CGRect, content:CGRect) -> [CGFloat]? {
    let v=[content.minY-frame.minY,content.minX-frame.minX,frame.maxY-content.maxY,frame.maxX-content.maxX]
    guard [frame.origin.x,frame.origin.y,frame.width,frame.height,content.origin.x,content.origin.y,content.width,content.height].allSatisfy({$0.isFinite}),
          content.width>=320,content.height>=200, v.allSatisfy({$0>=0 && $0<=128}) else {return nil}
    return v
}
if CommandLine.arguments.count == 2 && CommandLine.arguments[1] == "--self-test" {
    func c(_ pid:Int32,_ id:UInt32,_ g:Int32,_ ok:Bool=true)->Candidate {
        Candidate(identity:.init(pid:pid,id:id),group:g,onScreen:true,layer:0,size:CGSize(width:800,height:450),sameExecutable:ok)
    }
    let game=c(51,100,50)
    precondition(select([game,c(3,2,2)],group:50,foreground:51) == game.identity)
    precondition(select([game,c(51,101,50)],group:50,foreground:51) == nil)
    precondition(select([c(51,100,11)],group:50,foreground:51) == nil)
    precondition(select([c(51,100,50,false)],group:50,foreground:51) == nil)
    precondition(select([game],group:50,foreground:30) == nil)
    let f=CGRect(x:10,y:20,width:800,height:450)
    precondition(insets(frame:f,content:CGRect(x:12,y:44,width:796,height:424)) == [24,2,2,2])
    precondition(insets(frame:f,content:CGRect(x:8,y:20,width:802,height:450)) == nil)
    print("PASS: exact game-group + executable + unique foreground window; ambiguity, wrong owner and loss-of-focus fail closed")
} else if CommandLine.arguments.count==3 && CommandLine.arguments[1]=="--capture-launch-birth" {
    guard let group=Int32(CommandLine.arguments[2]),group>1,getpgid(group)==group else{exit(3)}
    let stamp=vi_process_birth(group);guard stamp>0 else{exit(3)};print(stamp)
} else {
    let a=CommandLine.arguments
    guard (a.count==5 || a.count==10 && a[5]=="--measured-content-rect"), a[1]=="--probe", let pg=Int32(a[2]), pg>1, let birth=UInt64(a[3]), birth>0, a[4].hasPrefix("/"),
        let front=NSWorkspace.shared.frontmostApplication?.processIdentifier else { exit(2) }
    guard let rows=CGWindowListCopyWindowInfo([.optionOnScreenOnly,.excludeDesktopElements],kCGNullWindowID) as? [[String:Any]] else { exit(3) }
    var frames:[UInt32:CGRect]=[:]
    let candidates:[Candidate]=rows.compactMap { row in
        guard let p=(row[kCGWindowOwnerPID as String] as? NSNumber)?.int32Value, p==front,
              getpgid(p)==pg, vi_same_session_descendant(p,pg,birth,a[4])==1,
              let binary=executablePath(p),sameFile(binary,a[4]),
              let n=(row[kCGWindowNumber as String] as? NSNumber)?.uint32Value,
              let bounds=row[kCGWindowBounds as String] as? [String:Any], let w=bounds["Width"] as? NSNumber,
              let h=bounds["Height"] as? NSNumber, let x=bounds["X"] as? NSNumber, let y=bounds["Y"] as? NSNumber, let layer=row[kCGWindowLayer as String] as? NSNumber else {return nil}
        frames[n]=CGRect(x:x.doubleValue,y:y.doubleValue,width:w.doubleValue,height:h.doubleValue)
        return Candidate(identity:.init(pid:p,id:n),group:pg,onScreen:true,layer:layer.intValue,
                         size:CGSize(width:w.doubleValue,height:h.doubleValue),sameExecutable:true)
    }
    guard let id=select(candidates,group:pg,foreground:front) else {exit(3)}
    guard let frame=frames[id.id], let app=NSRunningApplication(processIdentifier:id.pid),
          !app.isTerminated, let launched=app.launchDate else{exit(3)}
    var out:[String:Any]=["pid":id.pid,"windowID":id.id,"ownerLaunchTime":launched.timeIntervalSince1970,"frameQuartzPoints":[frame.minX,frame.minY,frame.width,frame.height],"contentInsets":NSNull()]
    if a.count==10 {
        let ns=a[6...9].compactMap{Double($0)}
        guard ns.count==4,let measured=insets(frame:frame,content:CGRect(x:ns[0],y:ns[1],width:ns[2],height:ns[3])) else{exit(3)}
        out["contentInsets"]=measured
    }
    guard let json=try? JSONSerialization.data(withJSONObject:out),let line=String(data:json,encoding:.utf8) else{exit(3)}
    print(line)
}
