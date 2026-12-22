// Supported public APIs only: this reads window metadata, never screen pixels.
// Caller must attest a native macOS PID and CGWindowID; neither is the Wine PID/HWND.
import AppKit
import CoreGraphics

struct VIWindowTarget {
    let pid: pid_t, id: CGWindowID
    // Content crop in Quartz logical points, measured at the launcher. Never assume a title bar height.
    let inset: NSEdgeInsets
    var pinSize: CGSize? = nil
}

struct VIWindowObservation {
    let pid: pid_t, id: CGWindowID, layer: Int, onScreen: Bool, opacity: Double, frame: CGRect
}

enum VIWindowDecision: Equatable {
    case hidden, visible(CGRect)

    static func resolve(_ target: VIWindowTarget, _ row: VIWindowObservation?, front: pid_t?,
                        primary: CGRect, screens: [CGRect]) -> Self {
        guard target.pid > 1, target.id != 0, front == target.pid, let row = row,
              row.pid == target.pid, row.id == target.id, row.layer == 0, row.onScreen,
              row.opacity.isFinite, row.opacity > 0, !primary.isEmpty else { return .hidden }
        let i = target.inset, r = row.frame
        if let pin = target.pinSize, (abs(r.width-pin.width)>0.1 || abs(r.height-pin.height)>0.1) { return .hidden }
        guard [i.left,i.top,i.right,i.bottom].allSatisfy({ $0.isFinite && $0 >= 0 }),
              [r.origin.x,r.origin.y,r.width,r.height].allSatisfy({ $0.isFinite }),
              r.width-i.left-i.right >= 64, r.height-i.top-i.bottom >= 64 else { return .hidden }
        // CG global display space starts at the top-left of the primary monitor. AppKit starts
        // at the bottom-left; both APIs report logical points. Do not multiply by backing scale.
        let cg = CGRect(x:r.minX+i.left, y:r.minY+i.top, width:r.width-i.left-i.right, height:r.height-i.top-i.bottom)
        let appKit = CGRect(x:primary.minX+cg.minX, y:primary.maxY-cg.maxY, width:cg.width, height:cg.height)
        return screens.contains(where:{ $0.intersects(appKit) }) ? .visible(appKit) : .hidden
    }
}

// A passive HUD window. Use a second explicit, consented focus path for interactive menus.
@MainActor
final class VIGameWindowFollower: NSObject {
    private let target: VIWindowTarget, game: NSRunningApplication
    private weak var panel: NSPanel?
    private var timer: Timer?, last: VIWindowDecision = .hidden, ready = false
    private let workspace = NSWorkspace.shared
    private let traceViewport = ProcessInfo.processInfo.environment["VIMP_NUI_TRACE_VIEWPORT"] == "1"
    private func trace(_ state: String, panelNumber: Int) {
        guard traceViewport else { return }
        // IDs only; no title, pixels, filesystem path or resource data.
        fputs("NUI viewport: \(state) gamePID=\(target.pid) gameWindowID=\(target.id) hostPID=\(getpid()) panelWindowID=\(panelNumber)\n", stderr)
    }
    init?(panel:NSPanel, target:VIWindowTarget) {
        guard target.pid > 1, target.pid != getpid(), target.id != 0,
              let app = NSRunningApplication(processIdentifier:target.pid), !app.isTerminated,
              panel.styleMask.contains(.nonactivatingPanel) else { return nil }
        self.target=target; self.game=app; self.panel=panel
        super.init()
        panel.orderOut(nil); panel.ignoresMouseEvents=true
        panel.hidesOnDeactivate=false; panel.level = .normal
        panel.collectionBehavior=[.transient,.ignoresCycle,.fullScreenAuxiliary]
    }
    func start() {
        guard timer == nil else { return }
        let nc=workspace.notificationCenter
        for name in [NSWorkspace.didActivateApplicationNotification,NSWorkspace.didHideApplicationNotification,
                     NSWorkspace.didUnhideApplicationNotification,NSWorkspace.activeSpaceDidChangeNotification,
                     NSWorkspace.didTerminateApplicationNotification] {
            nc.addObserver(self,selector:#selector(changed),name:name,object:nil)
        }
        NotificationCenter.default.addObserver(self,selector:#selector(changed),name:NSApplication.didChangeScreenParametersNotification,object:nil)
        // Only window alignment is sampled here (30Hz), independent of WKWebView drawing cadence.
        let t = Timer(timeInterval:1/30.0,target:self,selector:#selector(changed),userInfo:nil,repeats:true)
        t.tolerance=0.004; timer=t; RunLoop.main.add(t,forMode:.common); changed()
    }
    func setPageReady(_ value:Bool) {ready=value; changed()}
    func stop() {
        timer?.invalidate();timer=nil;ready=false
        workspace.notificationCenter.removeObserver(self);NotificationCenter.default.removeObserver(self)
        hide()
    }
    private func hide() {
        if let panel, panel.isVisible {
            trace("hidden", panelNumber: panel.windowNumber)
            panel.orderOut(nil)
        }
        last = .hidden
    }
    @objc private func changed() {
        guard let panel, ready, !game.isTerminated, !game.isHidden,
              workspace.frontmostApplication?.processIdentifier==target.pid,
              let primary=NSScreen.screens.first?.frame else {hide();return}
        // IncludingWindow limits the query to the attested target, even if another app shares its title.
        // No window name is read, no request for screen recording or accessibility permission.
        guard let rows=CGWindowListCopyWindowInfo(.optionIncludingWindow,target.id) as? [[String:Any]], rows.count==1,
              let row=rows.first, let owner=row[kCGWindowOwnerPID as String] as? NSNumber,
              let num=row[kCGWindowNumber as String] as? NSNumber,
              let layer=row[kCGWindowLayer as String] as? NSNumber,
              let shown=row[kCGWindowIsOnscreen as String] as? NSNumber,
              let alpha=row[kCGWindowAlpha as String] as? NSNumber,
              let bounds=row[kCGWindowBounds as String] as? NSDictionary,
              let rect=CGRect(dictionaryRepresentation:bounds as CFDictionary) else {hide();return}
        let obs=VIWindowObservation(pid:owner.int32Value,id:num.uint32Value,layer:layer.intValue,
                                    onScreen:shown.boolValue,opacity:alpha.doubleValue,frame:rect)
        let decision=VIWindowDecision.resolve(target,obs,front:workspace.frontmostApplication?.processIdentifier,
                                              primary:primary,screens:NSScreen.screens.map{$0.frame})
        switch decision {
        case .hidden: hide()
        case .visible(let frame):
            if last != decision {panel.setFrame(frame,display:true)}
            if !panel.isVisible || last == .hidden {
                panel.order(.above,relativeTo:Int(target.id))
                if panel.isVisible && panel.windowNumber > 0 {
                    trace("ordered", panelNumber: panel.windowNumber)
                }
            }
            last=decision
        }
    }
}

// Optional bootstrap when the launcher knows the native child PID and the target window's
// measured outer bounds but not its CGWindowID. Never select a process by name/title.
// The selected ID is then pinned for this session; stop, don't retarget, on window loss.
struct VIStableWindowPin {
    private var seen:CGWindowID?, since:TimeInterval=0
    mutating func sample(pid:pid_t,front:pid_t?,expected: CGRect?,at time:TimeInterval,
                         rows:[VIWindowObservation]) -> CGWindowID? {
        guard pid>1, front==pid, let expected, !expected.isEmpty, time.isFinite else {seen=nil; return nil}
        let matches=rows.filter { r in
            r.pid==pid && r.id != 0 && r.layer==0 && r.onScreen && r.opacity > 0 &&
            abs(r.frame.origin.x-expected.origin.x)<=1 && abs(r.frame.origin.y-expected.origin.y)<=1 &&
            abs(r.frame.width-expected.width)<=1 && abs(r.frame.height-expected.height)<=1
        }
        guard matches.count==1, let id=matches.first?.id else {seen=nil; return nil}
        if id != seen || since>time {seen=id;since=time;return nil}
        return time-since>=0.20 ? id : nil
    }
}
