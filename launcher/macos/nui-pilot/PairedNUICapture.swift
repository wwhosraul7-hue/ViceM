import AppKit
import AVFoundation
import ScreenCaptureKit
import ImageIO
import UniformTypeIdentifiers
import Darwin

// Verification ONLY. Obtain game PID/windowID from the verified launch handoff and
// panel PID/windowID from the trusted NUI host. Never discover by window title.
// This tool does not authenticate untrusted command-line claims or grant permission.
struct Failure: LocalizedError {
    var text: String
    init(_ text: String) { self.text = text }
    var errorDescription: String? { text }
}
struct Identity: Equatable { let pid: Int32; let id: UInt32 }
func identity(_ pid: String, _ wid: String) throws -> Identity {
    guard let p = Int32(pid), p > 1, let w = UInt32(wid), w > 0 else { throw Failure("invalid identity") }
    return .init(pid:p, id:w)
}
func crop(_ display:CGRect, _ game:CGRect, _ panel:CGRect) throws -> CGRect {
    let rects = [display, game, panel]
    guard rects.allSatisfy({ r in [r.origin.x,r.origin.y,r.width,r.height].allSatisfy(\.isFinite) && r.width >= 64 && r.height >= 64 }),
          display.contains(game), game.insetBy(dx:-1,dy:-1).contains(panel) else { throw Failure("unmeasurable, straddled, or mismatched geometry") }
    let area = game.intersection(panel)
    guard area.width >= 64, area.height >= 64 else { throw Failure("empty viewport") }
    return area.offsetBy(dx:-display.minX,dy:-display.minY)
}
func ordered(_ ids: [UInt32], _ game: UInt32, _ panel: UInt32) -> Bool {
    guard panel != game, let p = ids.firstIndex(of:panel), let g = ids.firstIndex(of:game) else { return false }
    return p < g  // CGWindowList returns front-to-back.
}
func clipSeconds(_ args:[String]) throws -> Int? {
    if args.count==5{return nil}
    guard args.count==7,args[5]=="--clip-seconds",let n=Int(args[6]),(3...10).contains(n) else {
        throw Failure("clip duration must be 3–10 seconds")
    }
    return n
}
func selftest() throws {
    let d = CGRect(x:-1440,y:-200,width:1440,height:900)
    let g = CGRect(x:-1410,y:-190,width:800,height:620)
    let p = CGRect(x:-1410,y:-170,width:800,height:600)
    let measured = try crop(d,g,p)
    precondition(measured == CGRect(x:30,y:30,width:800,height:600))
    precondition((try? crop(d,g,p.offsetBy(dx:500,dy:0))) == nil)
    precondition((try? crop(d,g.offsetBy(dx:-500,dy:0),p)) == nil)
    precondition(ordered([4,2,1],1,2) && !ordered([1,2],1,2) && !ordered([1],1,2) && !ordered([1],1,1))
    let sample=["--verified-pair","123","124","234","235"]
    let defaultClip=try clipSeconds(sample)
    let timed=try clipSeconds(sample+["--clip-seconds","5"])
    precondition(defaultClip==nil && timed==5)
    precondition((try? clipSeconds(sample+["--clip-seconds","0"])) == nil)
    precondition((try? clipSeconds(sample+["--clip-seconds","11"])) == nil)
    print("PASS: negative-origin display crop, wrong window geometry/order, bounded optional clip duration")
}
@available(macOS 14.0,*)
@MainActor struct AuthorisedPair {
    let gameSC:SCWindow, panelSC:SCWindow, display:SCDisplay
    let local:CGRect, game:Identity, panel:Identity
    let scale:CGFloat
    init(_ g:Identity,_ p:Identity) async throws {
        guard g.id != p.id, g.pid != p.pid, CGPreflightScreenCaptureAccess() else { throw Failure("wrong IDs or missing recording permission (not requested)") }
        let c = try await SCShareableContent.excludingDesktopWindows(true,onScreenWindowsOnly:true)
        func find(_ k:Identity) throws -> SCWindow {
            guard let w=c.windows.first(where: { $0.windowID==k.id && $0.owningApplication?.processID==k.pid && $0.isOnScreen }) else { throw Failure("supplied window missing or owner changed") }
            return w
        }
        let ownG=try find(g), ownP=try find(p); gameSC=ownG; panelSC=ownP; game=g; panel=p
        guard let d=c.displays.first(where:{ $0.frame.contains(ownG.frame) && $0.frame.contains(ownP.frame) }) else { throw Failure("no single containing display") }
        display=d; local=try crop(d.frame,gameSC.frame,panelSC.frame)
        scale=CGFloat(SCContentFilter(display:d,including:[gameSC,panelSC]).pointPixelScale)
        guard scale.isFinite, scale>=1, scale<=4, local.width*scale<=8192, local.height*scale<=8192 else { throw Failure("unsupported capture scale or size") }
    }
    func checkWindowState() throws {
        guard NSWorkspace.shared.frontmostApplication?.processIdentifier == game.pid else { throw Failure("game not in foreground; inconclusive") }
        guard let rows=CGWindowListCopyWindowInfo([.optionOnScreenOnly,.excludeDesktopElements],kCGNullWindowID) as? [[String:Any]] else { throw Failure("no window metadata") }
        let selected = rows.compactMap { row -> UInt32? in
            guard let id=(row[kCGWindowNumber as String] as? NSNumber)?.uint32Value,
                  id == game.id || id == panel.id,
                  let pid=(row[kCGWindowOwnerPID as String] as? NSNumber)?.int32Value,
                  pid == (id==game.id ? game.pid : panel.pid),
                  let dict=row[kCGWindowBounds as String] as? NSDictionary,
                  let bounds=CGRect(dictionaryRepresentation:dict as CFDictionary),
                  bounds == (id==game.id ? gameSC.frame : panelSC.frame) else {return nil}
            return id
        }
        guard selected.count==2,ordered(selected,game.id,panel.id) else {throw Failure("target hidden, geometry changed, or panel not above game; inconclusive")}
    }
    @available(macOS 15.0,*)
    func clip(to url:URL, seconds:Int) async throws {
        try checkWindowState()
        let filter=SCContentFilter(display:display,including:[gameSC,panelSC])
        let config=SCStreamConfiguration()
        let boundedScale=min(scale,3840/local.width,2160/local.height)
        config.width=Int(local.width*boundedScale)/2*2
        config.height=Int(local.height*boundedScale)/2*2
        config.sourceRect=local;config.showsCursor=false;config.ignoreShadowsDisplay=true
        config.capturesAudio=false;config.captureMicrophone=false
        config.minimumFrameInterval=CMTime(value:1,timescale:60)
        config.queueDepth=3
        let state=ClipState()
        let opts=SCRecordingOutputConfiguration()
        opts.outputURL=url;opts.outputFileType = .mp4;opts.videoCodecType = .h264
        guard opts.availableOutputFileTypes.contains(.mp4),opts.availableVideoCodecTypes.contains(.h264) else {
            throw Failure("MP4 recording unavailable")
        }
        let output=SCRecordingOutput(configuration:opts,delegate:state)
        let stream=SCStream(filter:filter,configuration:config,delegate:nil)
        try stream.addRecordingOutput(output)
        var capturing=false
        do {
            try await stream.startCapture()
            capturing=true
            let startup=DispatchTime.now().uptimeNanoseconds+1_500_000_000
            while !state.read().started && DispatchTime.now().uptimeNanoseconds<startup {
                try checkWindowState(); try await Task.sleep(nanoseconds:100_000_000)
                if state.read().error {throw Failure("recording failed to start")}
            }
            guard state.read().started else{throw Failure("recording start not observed")}
            let until=DispatchTime.now().uptimeNanoseconds+UInt64(seconds)*1_000_000_000
            while DispatchTime.now().uptimeNanoseconds<until {
                try checkWindowState()
                guard !state.read().error else{throw Failure("recording failed")}
                try await Task.sleep(nanoseconds:100_000_000)
            }
            try checkWindowState()
            try await stream.stopCapture()
            capturing=false
            let flush=DispatchTime.now().uptimeNanoseconds+2_000_000_000
            while !state.read().finished && DispatchTime.now().uptimeNanoseconds<flush {
                guard !state.read().error else{throw Failure("recording could not finish")}
                try await Task.sleep(nanoseconds:100_000_000)
            }
            let final=state.read()
            guard final.finished,!final.error,
                  CMTimeGetSeconds(output.recordedDuration)>=Double(seconds)-0.5,
                  output.recordedFileSize>0 else{throw Failure("recording incomplete")}
        } catch {
            if capturing {try? await stream.stopCapture()}
            throw error
        }
    }
    func image(_ combined:Bool) async throws -> CGImage {
        try checkWindowState()
        let filter=SCContentFilter(display:display,including:combined ? [gameSC,panelSC] : [gameSC])
        let config=SCStreamConfiguration()
        config.width=Int((local.width*scale).rounded()); config.height=Int((local.height*scale).rounded())
        config.sourceRect=local; config.showsCursor=false; config.capturesAudio=false
        config.ignoreShadowsDisplay=true
        let image=try await SCScreenshotManager.captureImage(contentFilter:filter,configuration:config)
        try checkWindowState()
        guard image.width==config.width, image.height==config.height else {throw Failure("unexpected raster geometry")}
        return image
    }
}
@available(macOS 15.0,*)
private final class ClipState:NSObject,SCRecordingOutputDelegate {
    private let lock=NSLock()
    private var status=(started:false,finished:false,error:false)
    func read() -> (started:Bool,finished:Bool,error:Bool) {lock.withLock{status}}
    func recordingOutputDidStartRecording(_ recordingOutput:SCRecordingOutput) {lock.withLock{status.started=true}}
    func recordingOutputDidFinishRecording(_ recordingOutput:SCRecordingOutput) {lock.withLock{status.finished=true}}
    func recordingOutput(_ recordingOutput:SCRecordingOutput,didFailWithError error:Error) {lock.withLock{status.error=true}}
}
func png(_ im:CGImage, _ to:URL) throws {
    guard let dest=CGImageDestinationCreateWithURL(to as CFURL,UTType.png.identifier as CFString,1,nil) else { throw Failure("cannot create PNG") }
    CGImageDestinationAddImage(dest,im,nil)
    guard CGImageDestinationFinalize(dest) else {throw Failure("cannot finalize PNG")}
}
@main struct Main {
    @MainActor static func main() async {
        do {
            let args=Array(CommandLine.arguments.dropFirst())
            if args == ["--self-test"] {try selftest(); return}
            guard #available(macOS 14.0,*),args.count>=5,args[0]=="--verified-pair" else {
                throw Failure("usage: --self-test | --verified-pair GAME_PID GAME_ID HOST_PID PANEL_ID [--clip-seconds N]")
            }
            let seconds=try clipSeconds(args)
            let pair=try await AuthorisedPair(try identity(args[1],args[2]),try identity(args[3],args[4]))
            let a=DispatchTime.now().uptimeNanoseconds
            let base=try await pair.image(false), b=DispatchTime.now().uptimeNanoseconds
            let composite=try await pair.image(true), c=DispatchTime.now().uptimeNanoseconds
            let dir=FileManager.default.temporaryDirectory.appendingPathComponent("VI-MP-NUIPair-"+UUID().uuidString,isDirectory:true)
            try FileManager.default.createDirectory(at:dir,withIntermediateDirectories:false,attributes:[.posixPermissions:0o700])
            do {
                try png(base,dir.appendingPathComponent("game-only.png"))
                try png(composite,dir.appendingPathComponent("game-and-nui.png"))
                if let seconds {
                    guard #available(macOS 15.0,*) else{throw Failure("clip requires macOS 15 or newer")}
                    try await pair.clip(to:dir.appendingPathComponent("game-and-nui.mp4"),seconds:seconds)
                }
            } catch {try? FileManager.default.removeItem(at:dir);throw error}
            print("\(dir.path)\n\(base.width)x\(base.height); sequential intervals (ms): \((b-a)/1000000), \((c-b)/1000000); visual inspection required, never pixel-diff a moving scene")
        } catch {
            FileHandle.standardError.write(Data(("Error: "+error.localizedDescription+"\n").utf8)); exit(1)
        }
    }
}
