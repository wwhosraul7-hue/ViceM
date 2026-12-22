import Foundation

/// Pure ownership model. Escape is pinned through a complete down/up sequence from our own key panel.
struct ModalFocus {
    private(set) var keyboard = false, cursor = false, escDown = false, deferredOff = false
    private(set) var owner: String?
    mutating func reset() { self = .init() }
    mutating func set(resource: String, page: String?, keyboard kb: Bool, cursor cu: Bool,
                      keep: Bool, foreground: Bool) {
        guard page == resource else { return }
        if !kb && !cu {
            guard owner == resource else { return }
            if keyboard && escDown { deferredOff = true; return }
            reset(); return
        }
        guard foreground else { reset(); return }
        // A native key window cannot simultaneously give real keys to another process.
        // For keepInput leave keyboard with the game. Cursor-only controls still work.
        // Do not transfer ownership while a physical Escape press belongs to this view.
        if escDown && owner != resource { return }
        let wantKey = kb && !keep
        if !wantKey && keyboard && escDown {
            // A partial release is conservative: avoid retaining unwanted pointer input.
            cursor = false; deferredOff = true; return
        }
        keyboard = wantKey; cursor = cu; owner = (keyboard || cursor) ? resource : nil
        deferredOff = false
    }
    mutating func down(repeated: Bool) {
        guard keyboard, !repeated else { return }
        escDown = true
    }
    mutating func up() {
        guard escDown else { return }
        escDown = false
        if deferredOff { reset() }
    }
}
import Cocoa
import WebKit
import Foundation

// Offline probe only: reads no game files, opens no ports and accepts no remote web pages.
enum Invalid: Error { case frame }
func le(_ n: Int) -> [UInt8] { (0..<4).map { UInt8(truncatingIfNeeded:n >> (8 * $0)) } }
func frame(_ kind: UInt8, _ fields: [Data]) -> Data {
    var body = Data([kind])
    for field in fields { body.append(contentsOf:le(field.count)); body.append(field) }
    return Data(le(body.count)) + body
}
struct Decoder {
    var buffer = Data()
    mutating func read(_ bytes: Data) throws -> [(UInt8,[Data])] {
        buffer.append(bytes)
        var out:[(UInt8,[Data])] = []
        func n(_ i:Int)->Int { (0..<4).reduce(0){$0 | Int(buffer[buffer.startIndex+i+$1]) << (8*$1)} }
        while buffer.count >= 4 {
            let end = 4+n(0)
            guard end > 4 && end <= (64 << 20)+4 else { throw Invalid.frame }
            if end > buffer.count { break }
            let start = buffer.startIndex; var p=5; var fields:[Data]=[]
            while p < end {
                guard end-p>=4 else {throw Invalid.frame}
                let size=n(p); p+=4
                guard end-p>=size else {throw Invalid.frame}
                fields.append(buffer.subdata(in: start+p..<start+p+size)); p+=size
            }
            out.append((buffer[start+4],fields)); buffer.removeFirst(end)
        }
        return out
    }
}
func b(_ s:String)->Data { Data(s.utf8) }

// Only native launcher-provided identity is trustworthy. A Win32 HWND/PID is not a CGWindowID/macOS PID.
struct ModalTarget {
    let pid: pid_t, window: CGWindowID, started: Date
    init?(pid: pid_t, window: CGWindowID) {
        guard pid > 0, window > 0, let a=NSRunningApplication(processIdentifier:pid),
              let d=a.launchDate, !a.isTerminated else{return nil}
        self.pid=pid;self.window=window;started=d
    }
    func foreground() -> Bool {
        guard let a=NSWorkspace.shared.frontmostApplication, a.processIdentifier==pid,
              !a.isTerminated, a.launchDate==started,
              let wins=CGWindowListCopyWindowInfo([.optionOnScreenOnly,.excludeDesktopElements],kCGNullWindowID)
                    as? [[String:Any]] else{return false}
        // Frontmost normal window in that exact process; only ID, PID and layer, never titles or pixels.
        for w in wins where (w[kCGWindowOwnerPID as String] as? NSNumber)?.int32Value==pid &&
                         (w[kCGWindowLayer as String] as? NSNumber)?.intValue==0 {
            return (w[kCGWindowNumber as String] as? NSNumber)?.uint32Value==window
        }
        return false
    }
}
final class ModalPanel:NSPanel {
    var allowKeys=false
    var keyEdge:((Bool,Bool)->Void)?
    override var canBecomeKey: Bool { allowKeys }
    override var canBecomeMain: Bool { false }
    override func sendEvent(_ e:NSEvent) {
        guard allowKeys, e.windowNumber==windowNumber, (e.type == .keyDown || e.type == .keyUp),
              e.keyCode == 53 else {super.sendEvent(e);return}
        if e.type == .keyDown {keyEdge?(true,e.isARepeat);super.sendEvent(e)}
        else {super.sendEvent(e);keyEdge?(false,false)}
    }
    // WKWebView owns the page's Escape behavior. Never dismiss during the physical keydown.
    override func cancelOperation(_ sender:Any?) {}
}
struct Params {
    let socket:String
    let rect:NSRect
    let target:VIWindowTarget?
    let interactive:Bool
    let deferredFD:Int32?
    init?(_ a:[String]) {
        guard a.count>=3, a[1]=="--socket", a[2].hasPrefix("/") else {return nil}
        socket=a[2]
        if ProcessInfo.processInfo.environment["VIMP_NUI_OFFLINE_FIXTURE"] == "1" {
            guard a.count==7,let x=Double(a[3]),let y=Double(a[4]),let w=Double(a[5]),let h=Double(a[6]),
                  [x,y,w,h].allSatisfy({$0.isFinite}),w>0,h>0,w<=4096,h<=4096 else{return nil}
            rect=NSRect(x:x,y:y,width:w,height:h);target=nil;interactive=false;deferredFD=nil;return
        }
        rect=NSRect(x:0,y:0,width:1280,height:720) // hidden until exact target is observed
        if a.count==5, a[3]=="--deferred-window-fd", let fd=Int32(a[4]), fd>=3 {
            var peer:uid_t=0, group:gid_t=0
            guard getpeereid(fd,&peer,&group)==0, peer==getuid(),
                  fcntl(fd,F_SETFD,FD_CLOEXEC)==0 else {return nil}
            target=nil;interactive=false;deferredFD=fd;return
        }
        interactive = (a.count == 13 || a.count == 16) && a.last == "--interactive"
        let n = interactive ? a.count-1 : a.count
        guard n>=3, let parsed=Self.window(Array(a[3..<n])) else { return nil }
        target=parsed;deferredFD=nil
    }
    static func window(_ a:[String]) -> VIWindowTarget? {
        guard (a.count==9 || a.count==12),a[0]=="--pid",a[2]=="--window-id",a[4]=="--content-insets",
              let pid=Int32(a[1]),pid>1,pid != getpid(),let id=UInt32(a[3]),id>0,
              let top=Double(a[5]),let left=Double(a[6]),let bottom=Double(a[7]),let right=Double(a[8]),
              [top,left,bottom,right].allSatisfy({$0.isFinite && $0>=0 && $0<=512}) else{return nil}
        var pin:CGSize?
        if a.count == 12 {
            guard a[9] == "--pin-size", let w=Double(a[10]), let h=Double(a[11]),
                  [w,h].allSatisfy({$0.isFinite && $0>=64 && $0<=32768}) else {return nil}
            pin=CGSize(width:w,height:h)
        }
        return VIWindowTarget(pid:pid,id:id,inset:NSEdgeInsets(top:top,left:left,bottom:bottom,right:right),pinSize:pin)
    }
}
struct DeferredViewport {
    let target:VIWindowTarget
    let ownerBirth:Double
    init?(_ args:[String]) {
        guard args.count==14,args[12]=="--owner-birth",
              let ownerBirth=Double(args[13]),ownerBirth.isFinite,ownerBirth>0,
              let target=Params.window(Array(args.prefix(12))) else {return nil}
        self.target=target;self.ownerBirth=ownerBirth
    }
}
func readViewport(_ fd:Int32) -> DeferredViewport? {
    defer {_ = Darwin.close(fd)}
    // Read exactly one length-bounded JSON record, followed by EOF; never read the data-plane socket.
    var data=Data(),chunk=[UInt8](repeating:0,count:256)
    while true {
        let n=chunk.withUnsafeMutableBytes {Darwin.read(fd,$0.baseAddress,$0.count)}
        if n==0 {break}
        if n<0 {if errno==EINTR {continue};return nil}
        guard data.count+n<=512 else{return nil}
        data.append(contentsOf:chunk.prefix(n))
    }
    guard let args=try? JSONDecoder().decode([String].self,from:data) else{return nil}
    return DeferredViewport(args)
}
func attach(_ path:String) throws -> FileHandle {
    var dir=stat(), node=stat(), sa=sockaddr_un()
    let parent=(path as NSString).deletingLastPathComponent
    guard lstat(parent,&dir)==0, dir.st_uid==getuid(), dir.st_mode & 0o777 == 0o700,
      dir.st_mode & S_IFMT == S_IFDIR, lstat(path,&node)==0, node.st_uid==getuid(),
      node.st_mode & 0o777 == 0o600, node.st_mode & S_IFMT == S_IFSOCK else {throw Invalid.frame}
    let bytes=Array(path.utf8CString)
    guard bytes.count <= MemoryLayout.size(ofValue:sa.sun_path) else {throw Invalid.frame}
    sa.sun_family=sa_family_t(AF_UNIX)
    let size=UInt8(MemoryLayout<sockaddr_un>.offset(of:\.sun_path)!+bytes.count)
    sa.sun_len=size
    withUnsafeMutableBytes(of:&sa.sun_path){ dest in
      for (i,c) in bytes.enumerated(){dest[i]=UInt8(bitPattern:c)}
    }
    let fd=Darwin.socket(AF_UNIX,SOCK_STREAM,0)
    guard fd >= 0 else {throw Invalid.frame}
    var ok=false
    defer {if !ok {_ = close(fd)}}
    var flag:Int32=1
    guard setsockopt(fd,SOL_SOCKET,SO_NOSIGPIPE,&flag,socklen_t(MemoryLayout<Int32>.size))==0 else {throw Invalid.frame}
    let rc=withUnsafePointer(to:&sa){$0.withMemoryRebound(to:sockaddr.self,capacity:1){Darwin.connect(fd,$0,socklen_t(size))}}
    var uid:uid_t=0,gid:gid_t=0
    guard rc==0,getpeereid(fd,&uid,&gid)==0,uid==getuid() else {throw Invalid.frame}
    ok=true
    return FileHandle(fileDescriptor:fd,closeOnDealloc:true)
}
func nameOK(_ name:String)->Bool {
    (1...64).contains(name.utf8.count) && name.utf8.allSatisfy {
        (48...57).contains($0) || (65...90).contains($0) || (97...122).contains($0) || $0==95 || $0==45
    }
}
func pathOK(_ path:String)->Bool {
    (1...260).contains(path.utf8.count) && path.utf8.allSatisfy {
        $0 >= 32 && $0 < 127 && !b("%?#:\\\"<>|").contains($0)
    } && path.split(separator:"/",omittingEmptySubsequences:false).allSatisfy{ !$0.isEmpty && $0 != "." && $0 != ".." }
}
#if VIMP_NUI_SWIFTUI_WEBPAGE
import SwiftUI

@available(macOS 26.0,*)
private struct PassiveScheme:URLSchemeHandler {
    let serve:@MainActor (URLRequest) -> (URLResponse,Data)?
    func reply(for request:URLRequest) -> AsyncThrowingStream<URLSchemeTaskResult, any Error> {
        AsyncThrowingStream { continuation in
            let job=Task { @MainActor in
                guard !Task.isCancelled,let (response,data)=serve(request) else {
                    continuation.finish(throwing:URLError(.resourceUnavailable));return
                }
                continuation.yield(.response(response));continuation.yield(.data(data));continuation.finish()
            }
            continuation.onTermination={ _ in job.cancel() }
        }
    }
}

@available(macOS 26.0,*)
@MainActor private final class PassiveNavigation:WebPage.NavigationDeciding {
    let url:URL
    var started=false
    init(_ url:URL){self.url=url}
    func decidePolicy(for action:WebPage.NavigationAction,
                      preferences:inout WebPage.NavigationPreferences) async -> WKNavigationActionPolicy {
        guard !started, action.target?.isMainFrame == true, action.request.url==url,
              action.request.httpMethod=="GET" else{return .cancel}
        started=true;return .allow
    }
}

@available(macOS 26.0,*)
@MainActor private final class PassivePage {
    let page:WebPage, view:NSView, controller:WKUserContentController
    private var loadTask:Task<Void,Never>?
    private var commandTask:Task<Void,Never>?
    private let commands:AsyncStream<(String,[String:Any])>.Continuation
    init(url:URL,controller:WKUserContentController,scheme:PassiveScheme,onFailure:@escaping () -> Void) {
        var config=WebPage.Configuration()
        config.websiteDataStore = .nonPersistent()
        config.userContentController=controller
        config.defaultNavigationPreferences.preferredContentMode = .desktop
        config.urlSchemeHandlers[URLScheme("vimppack")!]=scheme
        let web=WebPage(configuration:config,navigationDecider:PassiveNavigation(url))
        page=web;self.controller=controller
        view=NSHostingView(rootView:WebView(web).webViewContentBackground(.hidden))
        let (stream,next)=AsyncStream<(String,[String:Any])>.makeStream(bufferingPolicy:.bufferingOldest(256))
        commands=next
        commandTask=Task { @MainActor in
            do {
                for await (source,args) in stream {
                    guard !Task.isCancelled else{return}
                    _=try await web.callJavaScript(source,arguments:args,contentWorld:.page)
                }
            } catch { if !Task.isCancelled {onFailure()} }
        }
    }
    func start(_ url:URL,onFinish:@escaping ()->Void,onFailure:@escaping ()->Void) {
        loadTask=Task { @MainActor in
            do {
                for try await event in page.load(URLRequest(url:url)) {
                    guard !Task.isCancelled else{return}
                    if case .finished=event {onFinish();return}
                }
                if !Task.isCancelled {onFailure()}
            } catch {if !Task.isCancelled {onFailure()}}
        }
    }
    func evaluate(_ js:String,_ args:[String:Any]) -> Bool {
        if case .enqueued=commands.yield((js,args)) {return true};return false
    }
    func stop() {
        commands.finish();commandTask?.cancel();loadTask?.cancel()
        page.stopLoading()
    }
}
#endif

private final class ResourcePage {
    let url:URL, view:NSView, controller:WKUserContentController
    let legacy:WKWebView?
    var navigation:WKNavigation?,ready=false
    var queue:[(Any,Int)]=[],queuedBytes=0
    var sendModern:((String,[String:Any])->Bool)?
    var stopModern:(()->Void)?
    init(url:URL,view:NSView,controller:WKUserContentController,legacy:WKWebView?=nil) {
        self.url=url;self.view=view;self.controller=controller;self.legacy=legacy
    }
}
private final class OverlayContent: NSView {
    weak var interactiveView: NSView?
    override func hitTest(_ point: NSPoint) -> NSView? {
        guard let view = interactiveView else { return nil }
        return view.hitTest(convert(point, from: superview))
    }
}
final class Host:NSObject, WKURLSchemeHandler, WKNavigationDelegate, WKScriptMessageHandler, NSWindowDelegate {
    private let io:FileHandle
    private let fixture=ProcessInfo.processInfo.environment["VIMP_NUI_OFFLINE_FIXTURE"] == "1"
    private let panel:ModalPanel
    private let target:ModalTarget?
    private var follower:VIGameWindowFollower?
    private let deferredFD:Int32?
    private var focus=ModalFocus(), monitor:Timer?
    private var applying=false
    private let content = OverlayContent()
    private var pages: [String: ResourcePage] = [:]
    private var byView: [ObjectIdentifier: String] = [:]
    private var byController: [ObjectIdentifier: String] = [:]
    private let modern:Bool
    private var files:[String:Data]=[:]
    private var bytes=0
    private var next:UInt32=1
    private var calls:[String:(resource: String, token: String)]=[:]
    private var fatal=false
    init(io:FileHandle,rect:NSRect,target:VIWindowTarget?,interactive:Bool,deferredFD:Int32?) throws {
        let renderer=ProcessInfo.processInfo.environment["VIMP_NUI_RENDERER"]
        modern=renderer=="swiftui-webpage"
        guard renderer==nil || modern else {throw Invalid.frame}
        if modern {
            #if VIMP_NUI_SWIFTUI_WEBPAGE
            guard #available(macOS 26.0,*),!interactive else {throw Invalid.frame}
            #else
            throw Invalid.frame
            #endif
        }
        self.deferredFD=deferredFD
        self.target=interactive ? target.flatMap { ModalTarget(pid:$0.pid,window:$0.id) } : nil
        self.io=io
        panel=ModalPanel(contentRect:rect,styleMask:[.borderless,.nonactivatingPanel],backing:.buffered,defer:false)
        super.init()
        panel.backgroundColor = .clear; panel.isOpaque=false; panel.hasShadow=false
        panel.ignoresMouseEvents=true; panel.level = .floating;panel.delegate=self
        content.frame=NSRect(origin:.zero,size:rect.size)
        content.autoresizingMask = [.width, .height]
        panel.contentView=content
        panel.becomesKeyOnlyIfNeeded=true
        panel.keyEdge={ [weak self] down,rep in
            guard let self=self else{return}
            if down {self.focus.down(repeated:rep)}
            else {let had=self.focus.deferredOff;self.focus.up(); if had {self.applyFocus()}}
        }
        if let target=target {
            guard let f=VIGameWindowFollower(panel:panel,target:target) else {throw Invalid.frame}
            follower=f;f.start()
        } else if !fixture && deferredFD == nil {throw Invalid.frame}
        if self.target != nil {
            monitor=Timer.scheduledTimer(withTimeInterval:0.12,repeats:true) {[weak self] _ in
                guard let self=self, self.focus.owner != nil,
                      self.target?.foreground() != true else{return}
                self.focus.reset();self.applyFocus()
            }
        }
    }
    private func scriptController() -> WKUserContentController {
        let controller=WKUserContentController()
        controller.add(self,name:"nui")
        controller.addUserScript(WKUserScript(source:Self.shim,injectionTime:.atDocumentStart,forMainFrameOnly:true))
        return controller
    }
    private func makeView() -> WKWebView {
        let config=WKWebViewConfiguration()
        config.websiteDataStore = .nonPersistent()
        config.setURLSchemeHandler(self,forURLScheme:"vimppack")
        config.userContentController=scriptController()
        config.defaultWebpagePreferences.preferredContentMode = .desktop
        let view=WKWebView(frame:content.bounds, configuration:config)
        view.autoresizingMask = [.width, .height]
        view.isHidden=true
        view.navigationDelegate=self
        if #available(macOS 13.3, *) { view.isInspectable = fixture }
        if #available(macOS 12, *) { view.underPageBackgroundColor = .clear }
        return view
    }
    private func refreshVisibility() {
        follower?.setPageReady(pages.values.contains { $0.ready })
    }
    private func removePage(_ resource: String) {
        guard let state=pages.removeValue(forKey:resource) else { return }
        byView.removeValue(forKey:ObjectIdentifier(state.view))
        byController.removeValue(forKey:ObjectIdentifier(state.controller))
        state.controller.removeScriptMessageHandler(forName:"nui")
        state.legacy?.navigationDelegate=nil
        state.legacy?.stopLoading()
        state.stopModern?()
        state.view.removeFromSuperview()
        calls=calls.filter { $0.value.resource != resource }
        if focus.owner == resource { focus.reset(); applyFocus() }
        refreshVisibility()
    }
    private func state(for view: WKWebView) -> (String, ResourcePage)? {
        guard let r=byView[ObjectIdentifier(view)], let p=pages[r], p.view === view else { return nil }
        return (r,p)
    }
    private func applyFocus() {
        guard !applying else{return}
        applying=true;defer{applying=false}
        let owner = focus.owner.flatMap { pages[$0] }
        let canInteract = !fixture && owner?.ready == true && panel.isVisible && target?.foreground()==true
        let key = canInteract && focus.keyboard
        content.interactiveView = canInteract && focus.cursor ? owner?.view : nil
        panel.ignoresMouseEvents = content.interactiveView == nil
        if !key && panel.isKeyWindow {
            panel.makeFirstResponder(nil);panel.resignKey()
        }
        panel.allowKeys=key
        if key {
            panel.makeKey()
            if panel.isKeyWindow {panel.makeFirstResponder(owner?.view)}
            else {focus.reset();panel.allowKeys=false;content.interactiveView=nil;panel.ignoresMouseEvents=true}
        }
    }
    func windowDidResignKey(_ notification:Notification) {
        guard !applying else{return}
        focus.reset();applyFocus()
    }
    func windowWillClose(_ notification:Notification) { focus.reset();panel.ignoresMouseEvents=true }
    func start(){
        DispatchQueue.global(qos:.userInitiated).async {
            var d=Decoder()
            do {
                var chunk = [UInt8](repeating:0,count:64<<10)
                while true {
                    let count = chunk.withUnsafeMutableBytes { Darwin.read(self.io.fileDescriptor,$0.baseAddress,$0.count) }
                    if count == 0 { break }
                    if count < 0 { if errno == EINTR { continue }; throw Invalid.frame }
                    let data = Data(chunk.prefix(count))
                    let frames=try d.read(data)
                    if !frames.isEmpty{ DispatchQueue.main.sync{
                        for (k,f) in frames {do{try self.accept(k,f)}catch{self.stop(1);break}}
                    }}
                }
                DispatchQueue.main.async {self.stop(d.buffer.isEmpty ? 0:1)}
            }catch{DispatchQueue.main.async{self.stop(1)}}
        }
        if let fd=deferredFD {
            DispatchQueue.global(qos:.utility).async { [weak self] in
                guard let evidence=readViewport(fd) else {return}
                DispatchQueue.main.async { [weak self] in self?.attachViewport(evidence) }
            }
        }
        send(11,[])
    }
    private func attachViewport(_ evidence:DeferredViewport) {
        guard !fatal,!fixture,deferredFD != nil,target==nil,follower==nil,
              let app=NSRunningApplication(processIdentifier:evidence.target.pid),!app.isTerminated,
              let bound=app.launchDate?.timeIntervalSince1970,bound==evidence.ownerBirth,
              let verified=VIGameWindowFollower(panel:panel,target:evidence.target) else{return}
        // Deferred activation is passive for the whole session; no stored focus request can arm it.
        follower=verified;verified.start();refreshVisibility()
    }
    func stop(_ rc:Int32){if !fatal{fatal=true; hide();try? io.close();exit(rc)}}
    private func hide(){
        focus.reset();applyFocus();for resource in Array(pages.keys){removePage(resource)};panel.ignoresMouseEvents=true
        panel.makeFirstResponder(nil);panel.orderOut(nil)
    }
    func send(_ kind:UInt8,_ fields:[Data]) {do{try io.write(contentsOf:frame(kind,fields))}catch{stop(1)}}
    private func evaluate(_ source:String,arguments:[String:Any],in state:ResourcePage) {
        if let view=state.legacy {
            view.callAsyncJavaScript(source,arguments:arguments,in:nil,in:.page){ _ in }
        } else if state.sendModern?(source,arguments) != true, let r=byController[ObjectIdentifier(state.controller)] {
            removePage(r)
        }
    }
    private func sendMessage(_ payload:Any,to p:ResourcePage) {
        evaluate("window.dispatchEvent(new MessageEvent('message',{data:p}));",arguments:["p":payload],in:p)
    }
    private func install(_ p:ResourcePage,resource:String) {
        p.view.frame=content.bounds;p.view.autoresizingMask=[.width,.height];p.view.isHidden=true
        pages[resource]=p;byView[ObjectIdentifier(p.view)]=resource
        byController[ObjectIdentifier(p.controller)]=resource
        content.addSubview(p.view)
    }
    #if VIMP_NUI_SWIFTUI_WEBPAGE
    @available(macOS 26.0,*)
    private func installModern(_ url:URL,resource:String) {
        let controller=scriptController()
        let key=ObjectIdentifier(controller)
        let failed={ [weak self] in
            guard let self, self.byController[key]==resource else{return}
            self.removePage(resource)
        }
        let backend=PassivePage(url:url,controller:controller,scheme:PassiveScheme { [weak self] request in
            guard let self,self.byController[key]==resource else{return nil}
            return self.asset(request,resource:resource)
        },onFailure:failed)
        let p=ResourcePage(url:url,view:backend.view,controller:controller)
        p.sendModern=backend.evaluate; p.stopModern=backend.stop
        install(p,resource:resource)
        backend.start(url,onFinish:{ [weak self,weak p] in
            guard let self,let p,self.pages[resource] === p else{return}
            if self.fixture {fputs("finish SwiftUI \(url)\n",stderr)}
            self.pageReady(p)
        },onFailure:failed)
    }
    #endif
    // No expansion into arbitrary game or remote pages in the engineering pilot.
    private let pilotResources: Set<String> = ["vimp-derby", "vimp-trainer"]
    private func accept(_ k:UInt8,_ f:[Data]) throws {
        func s(_ i:Int) throws -> String {guard i<f.count,let result=String(data:f[i],encoding:.utf8) else {throw Invalid.frame};return result}
        switch k {
        case 1,2:
            guard f.count == (k==1 ? 3 : 2) else {throw Invalid.frame}
            let res=try s(0).lowercased(),path=try s(1).replacingOccurrences(of:"\\",with:"/")
            guard nameOK(res),pathOK(path) else {throw Invalid.frame}
            guard pilotResources.contains(res) else { return }
            let key=res+"/"+path
            if k==1 {
                bytes-=files[key]?.count ?? 0; bytes+=f[2].count
                guard bytes<=64<<20,files.count<2048 else {throw Invalid.frame}
                files[key]=f[2]
            } else {
                var u=URLComponents();u.scheme="vimppack";u.host=res;u.path="/"+path
                guard let url=u.url, files[key] != nil else {throw Invalid.frame}
                removePage(res)
                #if VIMP_NUI_SWIFTUI_WEBPAGE
                if #available(macOS 26.0,*),modern {
                    installModern(url,resource:res);return
                }
                #endif
                let view=makeView(),state=ResourcePage(url:url,view:view,controller:view.configuration.userContentController,legacy:view)
                install(state,resource:res)
                state.navigation=view.load(URLRequest(url:url))
                if state.navigation == nil { removePage(res) }
            }
        case 3:
            guard f.count==1,nameOK(try s(0)) else {throw Invalid.frame}
            let res=try s(0).lowercased()
            guard pilotResources.contains(res) else { return }
            removePage(res)
            for key in Array(files.keys) where key.hasPrefix(res+"/"){bytes-=files.removeValue(forKey:key)?.count ?? 0}
        case 4:
            guard f.count==2,f[1].count<=256<<10 else {throw Invalid.frame}
            let res=try s(0).lowercased()
            guard nameOK(res) else {throw Invalid.frame}
            guard let state=pages[res] else { return }
            let msg=try JSONSerialization.jsonObject(with:f[1],options:[.fragmentsAllowed])
            if state.ready { sendMessage(msg,to:state) } else {
                let size=f[1].count
                while state.queue.count>=256 || state.queuedBytes+size>2<<20 {
                    state.queuedBytes -= state.queue.removeFirst().1
                }
                state.queue.append((msg,size));state.queuedBytes+=size
            }
        case 5:
            guard f.count==3 || f.count==4 else {throw Invalid.frame}
            let res=try s(0).lowercased()
            guard nameOK(res),f.dropFirst().allSatisfy({$0==Data([48]) || $0==Data([49])}) else {throw Invalid.frame}
            guard pilotResources.contains(res) else { return }
            // A request received while another app is foreground cannot arm a future auto-activation.
            guard pages[res] != nil else { return }
            focus.set(resource:res,page:res,keyboard:f[1]==Data([49]),cursor:f[2]==Data([49]),
                      keep:f.count==4 && f[3]==Data([49]),foreground:!fixture && target?.foreground()==true)
            applyFocus()
        case 6:
            guard f.count==2,f[1].count<=256<<10 else {throw Invalid.frame}
            let id=try s(0)
            if let call=calls.removeValue(forKey:id),let state=pages[call.resource]{
                evaluate("window.__vimpreply(i,t);",arguments:["i":call.token,"t":try s(1)],in:state)
            }
        case 7,8,9,12,14,16: break  // Do not expose personal/remote pages, Win shared surface, or remote inspector.
        default: throw Invalid.frame
        }
    }
    func webView(_ v: WKWebView, decidePolicyFor a: WKNavigationAction, decisionHandler: (WKNavigationActionPolicy) -> Void) {
        let samePage = state(for:v).map { state in
            !state.1.ready && a.targetFrame?.isMainFrame == true && a.request.url == state.1.url
            && a.request.httpMethod == "GET"
        } ?? false
        decisionHandler(samePage ? .allow : .cancel)
    }
    func webView(_ v: WKWebView, didFinish n: WKNavigation!) {
        if fixture { fputs("finish \(String(describing: v.url))\n",stderr) }
        guard let (_,p)=state(for:v), p.navigation === n, v.url==p.url else { return }
        pageReady(p)
    }
    private func pageReady(_ p:ResourcePage) {
        p.ready=true;p.view.isHidden=false;refreshVisibility();applyFocus()
        let queue=p.queue;p.queue.removeAll();p.queuedBytes=0
        for (payload,_) in queue{sendMessage(payload,to:p)}
    }
    func webView(_ v: WKWebView, didFail n: WKNavigation!, withError error: Error) {
        if let (res,p)=state(for:v), p.navigation === n { removePage(res) }
    }
    func webView(_ v: WKWebView, didFailProvisionalNavigation n: WKNavigation!, withError error: Error) {
        if let (res,p)=state(for:v), p.navigation === n { removePage(res) }
    }
    func webViewWebContentProcessDidTerminate(_ v: WKWebView) {
        if let (res,_)=state(for:v) { removePage(res) }
    }
    func webView(_ v:WKWebView,start task:WKURLSchemeTask) {
        guard let (host,_)=state(for:v),let (response,data)=asset(task.request,resource:host) else {
            task.didFailWithError(Invalid.frame);return
        }
        task.didReceive(response);task.didReceive(data);task.didFinish()
    }
    private func asset(_ request:URLRequest,resource host:String) -> (URLResponse,Data)? {
        guard let url=request.url,url.scheme=="vimppack",
              url.host==host,url.port==nil,url.user==nil,url.password==nil,
              request.httpMethod=="GET" else {return nil}
        let path=String(url.path.dropFirst())
        if fixture {fputs("asset \(path)\n",stderr)}
        guard pathOK(path),let stored=files[host+"/"+path] else {return nil}
        let type=["html":"text/html","css":"text/css","js":"text/javascript","mjs":"text/javascript","json":"application/json","svg":"image/svg+xml","png":"image/png","jpg":"image/jpeg","woff2":"font/woff2","woff":"font/woff","ttf":"font/ttf","otf":"font/otf"][(path as NSString).pathExtension.lowercased()] ?? "application/octet-stream"
        var data=stored
        if type=="text/html"{data=b("""
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; script-src vimppack: 'unsafe-inline'; style-src vimppack: 'unsafe-inline'; img-src vimppack: data:; font-src vimppack:; media-src vimppack:; connect-src 'none'; frame-src 'none'; base-uri 'none'; form-action 'none'">
""")+data}
        return (URLResponse(url:url,mimeType:type,expectedContentLength:data.count,textEncodingName:nil),data)
    }
    func webView(_ v:WKWebView,stop task:WKURLSchemeTask) {}
    func userContentController(_ c:WKUserContentController,didReceive m:WKScriptMessage) {
        guard m.frameInfo.isMainFrame,let res=byController[ObjectIdentifier(c)],
              let state=pages[res],state.controller === c,
              state.legacy==nil || state.legacy===m.webView,
              let url=m.frameInfo.request.url,url==state.url,
              let d=m.body as? [String:String], let kind=d["kind"] else {return}
        if fixture && kind=="fixture" { print("PASS: DOM received message and server callback: "+(d["body"] ?? ""));stop(d["body"]=="2/3 ack" ? 0 : 1);return }
        guard kind=="call",let name=d["name"],nameOK(name),let body=d["body"],body.utf8.count<=64<<10,
              let token=d["id"],let t=UInt32(token),t>0,calls.count<128,next<UInt32.max else{return}
        let id=String(next);next+=1;calls[id]=(resource:res,token:token)
        send(10,[b(res),b(name),b(body),b(id)])
        DispatchQueue.main.asyncAfter(deadline:.now()+5) { [weak self] in self?.calls.removeValue(forKey:id) }
    }
    static let shim=#"""
(() => {
 const real=window.fetch.bind(window), pending=new Map(); let seq=1;
 window.GetParentResourceName=()=>location.hostname;
 window.__vimpreply=(i,t)=>{const p=pending.get(i);if(p){pending.delete(i);p.resolve(new Response(t||'{}',{headers:{'Content-Type':'application/json'}}))}};
 window.fetch=(u,o={})=>{
   let href; try{ href=new URL(u,location.href) }catch{return Promise.reject(new Error('Invalid URL'))}
   const same = ['https:','http:'].includes(href.protocol) && !href.port && !href.username && !href.password && !href.search && !href.hash && [location.hostname,'cfx-nui-'+location.hostname].includes(href.hostname);
   if(!same || String(o.method||'GET').toUpperCase()!=='POST')return href.protocol==='vimppack:' ? real(u,o) : Promise.reject(new Error('Network disabled'));
   return new Promise((resolve,reject)=>{
      if(pending.size>=128){reject(new Error('Callback queue full'));return} const id=String(seq++);pending.set(id,{resolve,reject});
      setTimeout(()=>{if(pending.delete(id))reject(new Error('Callback timeout'))},5000);
      window.webkit.messageHandlers.nui.postMessage({kind:'call',id,name:href.pathname.slice(1),body:String(o.body??'{}')});
   })
 }
})();
"""#
}
guard let p=Params(CommandLine.arguments) else {fputs("usage: Host --socket PATH --pid MAC_PID --window-id CG_ID --content-insets TOP LEFT BOTTOM RIGHT [--interactive] | --deferred-window-fd FD\n",stderr);exit(2)}
let app=NSApplication.shared
app.setActivationPolicy(.accessory)
let host=try Host(io:attach(p.socket),rect:p.rect,target:p.target,interactive:p.interactive,deferredFD:p.deferredFD)
host.start()
app.run()
