// vimp-nui-host: draws VI:MP's resource pages (NUI) on a Mac.
//
// On Windows vimp.asi starts "the page window", vimp.exe with WebView2. That does not run under Wine, so on
// a Mac the game shows no page at all. This program is the page window for a Mac: one WKWebView per
// resource, in a transparent window that lies over the game and lets the mouse through.
//
//   game (Wine)  --starts-->  vimp-nui-mac.exe (Wine)  --local socket-->  this program
//   game (Wine)  <------------- the page protocol, local socket ------------------+
//
// vimp-nui-mac.exe (../win) tells us the game's port, where the game's client area is, whether the game is
// in front, and the keys and the mouse the game took out of its own queue for the page (VI:MP's "in-game"
// mode: the game keeps the keyboard, so this window never has to become the active one).
//
// The page protocol is the one of VI:MP's client/nui.cpp and cli/src/nui.rs: frames of
// `u32 length, u8 kind, fields (u32 length + bytes)`.
//
// Started by the launcher. It prints `PORT <n>` once it listens, and ends when its standard input closes.
// Build: launcher/macos/nui/build.sh
import AppKit
import Darwin
import WebKit

// MARK: - log

let started = Date()
func say(_ text: String) {
    let line = String(format: "%9.3f  %@\n", Date().timeIntervalSince(started), text)
    FileHandle.standardError.write(line.data(using: .utf8) ?? Data())
}

// MARK: - sockets

func writeAll(_ fd: Int32, _ data: Data) -> Bool {
    data.withUnsafeBytes { raw -> Bool in
        var off = 0
        while off < raw.count {
            let n = Darwin.write(fd, raw.baseAddress! + off, raw.count - off)
            if n < 0 {
                if errno == EINTR { continue }
                return false
            }
            off += n
        }
        return true
    }
}

func loopback(port: UInt16) -> sockaddr_in {
    var a = sockaddr_in()
    a.sin_len = UInt8(MemoryLayout<sockaddr_in>.size)
    a.sin_family = sa_family_t(AF_INET)
    a.sin_port = port.bigEndian
    a.sin_addr.s_addr = inet_addr("127.0.0.1")
    return a
}

func withSockaddr<T>(_ a: inout sockaddr_in, _ body: (UnsafePointer<sockaddr>, socklen_t) -> T) -> T {
    withUnsafePointer(to: &a) { $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { body($0, socklen_t(MemoryLayout<sockaddr_in>.size)) } }
}

func noSigPipe(_ fd: Int32) {
    var on: Int32 = 1
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, socklen_t(MemoryLayout<Int32>.size))
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, socklen_t(MemoryLayout<Int32>.size))
}

// MARK: - the page protocol

enum Kind {
    static let file: UInt8 = 1, page: UInt8 = 2, drop: UInt8 = 3, message: UInt8 = 4, focus: UInt8 = 5, reply: UInt8 = 6
    static let pfile: UInt8 = 7, ppage: UInt8 = 8, pdrop: UInt8 = 9, pmessage: UInt8 = 12
    static let call: UInt8 = 10, hello: UInt8 = 11, log: UInt8 = 13, devtools: UInt8 = 14, surface: UInt8 = 15, surfaceOff: UInt8 = 16
}
let maxFrameBytes = 64 * 1024 * 1024

func frame(_ kind: UInt8, _ fields: [Data]) -> Data {
    var body = Data([kind])
    for f in fields {
        var n = UInt32(f.count).littleEndian
        body.append(Data(bytes: &n, count: 4))
        body.append(f)
    }
    var n = UInt32(body.count).littleEndian
    var out = Data(bytes: &n, count: 4)
    out.append(body)
    return out
}

func fields(of body: Data) -> [Data] {
    var out: [Data] = []
    var at = body.startIndex
    while body.endIndex - at >= 4 {
        let n = Int(body[at]) | Int(body[at + 1]) << 8 | Int(body[at + 2]) << 16 | Int(body[at + 3]) << 24
        at += 4
        if body.endIndex - at < n { break }
        out.append(body.subdata(in: at..<at + n))
        at += n
    }
    return out
}

/// One page window: the connection of vimp-nui-mac.exe and ours to the game.
final class Session {
    let shim: Int32, game: Int32
    let gamePid: UInt32
    let surface: Bool
    private let out = DispatchQueue(label: "vimp.nui.game.out")
    private let lock = NSLock()
    private var over = false

    init(shim: Int32, game: Int32, gamePid: UInt32, surface: Bool) {
        self.shim = shim
        self.game = game
        self.gamePid = gamePid
        self.surface = surface
    }

    func send(_ kind: UInt8, _ parts: [String]) { send(kind, parts.map { Data($0.utf8) }) }
    func send(_ kind: UInt8, _ parts: [Data]) {
        let bytes = frame(kind, parts)
        out.async { [self] in
            if !ended { _ = writeAll(game, bytes) }
        }
    }

    var ended: Bool {
        lock.lock()
        defer { lock.unlock() }
        return over
    }

    /// Wake both readers before either descriptor can be released and reused.
    func end() {
        lock.lock()
        defer { lock.unlock() }
        guard !over else { return }
        over = true
        shutdown(shim, SHUT_RDWR)
        shutdown(game, SHUT_RDWR)
    }

    /// The game reader owns its descriptor. Wait for any in-flight send to finish after
    /// shutdown wakes it; sends queued after this point see the ended flag and skip.
    func closeGame() {
        end()
        out.sync { _ = Darwin.close(game) }
    }

    /// The shim connection thread owns its descriptor and is its sole writer.
    func closeShim() {
        end()
        Darwin.close(shim)
    }
}

// MARK: - file types (as cli/src/nui.rs)

func mime(_ path: String) -> String {
    switch (path as NSString).pathExtension.lowercased() {
    case "html", "htm": return "text/html; charset=utf-8"
    case "js", "mjs", "cjs": return "text/javascript; charset=utf-8"
    case "css": return "text/css; charset=utf-8"
    case "json", "map": return "application/json"
    case "webmanifest": return "application/manifest+json"
    case "xml": return "application/xml; charset=utf-8"
    case "txt": return "text/plain; charset=utf-8"
    case "wasm": return "application/wasm"
    case "svg": return "image/svg+xml"
    case "png": return "image/png"
    case "jpg", "jpeg": return "image/jpeg"
    case "webp": return "image/webp"
    case "avif": return "image/avif"
    case "gif": return "image/gif"
    case "ico": return "image/x-icon"
    case "woff": return "font/woff"
    case "woff2": return "font/woff2"
    case "ttf": return "font/ttf"
    case "otf": return "font/otf"
    case "ogg": return "audio/ogg"
    case "mp3": return "audio/mpeg"
    case "wav": return "audio/wav"
    case "m4a": return "audio/mp4"
    case "flac": return "audio/flac"
    case "aac": return "audio/aac"
    case "webm": return "video/webm"
    case "mp4": return "video/mp4"
    case "glb": return "model/gltf-binary"
    case "gltf": return "model/gltf+json"
    default: return "application/octet-stream"
    }
}

func validName(_ s: String) -> Bool {
    !s.isEmpty && s.utf8.count <= 64 && s.utf8.allSatisfy { ($0 >= 48 && $0 <= 57) || ($0 >= 65 && $0 <= 90) || ($0 >= 97 && $0 <= 122) || $0 == 95 || $0 == 45 }
}

/// A file of a resource: relative, no empty, "." or ".." part, nothing a URL could read another way.
func validPath(_ s: String) -> Bool {
    if s.isEmpty || s.utf8.count > 260 || s.hasPrefix("/") { return false }
    for part in s.split(separator: "/", omittingEmptySubsequences: false) where part.isEmpty || part == "." || part == ".." { return false }
    return !s.unicodeScalars.contains { $0.value < 32 || $0.value == 127 || "\\:*?\"<>|#%".unicodeScalars.contains($0) }
}

/// A link a page may open outside (cli/src/nui.rs, external_link_allowed).
func externalLink(_ text: String) -> URL? {
    if text.isEmpty || text.utf8.count > 2048 { return nil }
    if text.unicodeScalars.contains(where: { $0.value <= 32 || $0.value == 127 || "\"<>\\^`|".unicodeScalars.contains($0) }) { return nil }
    guard let colon = text.firstIndex(of: ":"), let url = URL(string: text) else { return nil }
    let rest = text[text.index(after: colon)...]
    switch text[..<colon].lowercased() {
    case "https", "http": return rest.hasPrefix("//") && !(url.host ?? "").isEmpty ? url : nil
    case "discord": return rest.isEmpty ? nil : url
    default: return nil
    }
}

func js(_ s: String) -> String {
    let data = (try? JSONSerialization.data(withJSONObject: [s])) ?? Data("[\"\"]".utf8)
    let text = String(decoding: data, as: UTF8.self)
    // U+2028/2029 are line ends in older script parsers.
    return String(text.dropFirst().dropLast()).replacingOccurrences(of: "\u{2028}", with: "\\u2028").replacingOccurrences(of: "\u{2029}", with: "\\u2029")
}

// MARK: - keys (cli/src/nui_surface.rs, key_code)

func keyCode(scan: Int, extended: Bool) -> String {
    if extended {
        let ext: [Int: String] = [
            0x1C: "NumpadEnter", 0x1D: "ControlRight", 0x35: "NumpadDivide", 0x37: "PrintScreen", 0x38: "AltRight", 0x45: "NumLock",
            0x47: "Home", 0x48: "ArrowUp", 0x49: "PageUp", 0x4B: "ArrowLeft", 0x4D: "ArrowRight", 0x4F: "End", 0x50: "ArrowDown",
            0x51: "PageDown", 0x52: "Insert", 0x53: "Delete", 0x5B: "MetaLeft", 0x5C: "MetaRight", 0x5D: "ContextMenu",
        ]
        return ext[scan] ?? ""
    }
    let main = [
        "", "Escape", "Digit1", "Digit2", "Digit3", "Digit4", "Digit5", "Digit6", "Digit7", "Digit8", "Digit9", "Digit0", "Minus", "Equal",
        "Backspace", "Tab", "KeyQ", "KeyW", "KeyE", "KeyR", "KeyT", "KeyY", "KeyU", "KeyI", "KeyO", "KeyP", "BracketLeft", "BracketRight",
        "Enter", "ControlLeft", "KeyA", "KeyS", "KeyD", "KeyF", "KeyG", "KeyH", "KeyJ", "KeyK", "KeyL", "Semicolon", "Quote", "Backquote",
        "ShiftLeft", "Backslash", "KeyZ", "KeyX", "KeyC", "KeyV", "KeyB", "KeyN", "KeyM", "Comma", "Period", "Slash", "ShiftRight",
        "NumpadMultiply", "AltLeft", "Space", "CapsLock", "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "Pause", "ScrollLock",
        "Numpad7", "Numpad8", "Numpad9", "NumpadSubtract", "Numpad4", "Numpad5", "Numpad6", "NumpadAdd", "Numpad1", "Numpad2", "Numpad3",
        "Numpad0", "NumpadDecimal", "", "", "IntlBackslash", "F11", "F12",
    ]
    return scan >= 0 && scan < main.count ? main[scan] : ""
}

// MARK: - the window

/// Over the game, see-through, the mouse goes through it. In the in-game mode it says it is the key window
/// while a page holds the focus, so WebKit draws the page as an active one (caret, :hover); the real keys
/// stay with the game, which hands them to us.
final class PagePanel: NSPanel {
    var pretendKey = false {
        didSet {
            if pretendKey == oldValue { return }
            NotificationCenter.default.post(name: pretendKey ? NSWindow.didBecomeKeyNotification : NSWindow.didResignKeyNotification, object: self)
        }
    }
    override var isKeyWindow: Bool { pretendKey || super.isKeyWindow }
    override var canBecomeKey: Bool { true }
    override var canBecomeMain: Bool { false }
}

/// A page's place in the stack.
final class Layer: NSView {
    var z = 0
    override var isFlipped: Bool { true }
    override func hitTest(_ point: NSPoint) -> NSView? { isHidden ? nil : super.hitTest(point) }
}

final class Relay: NSObject, WKScriptMessageHandler {
    weak var page: Page?
    func userContentController(_ c: WKUserContentController, didReceive message: WKScriptMessage) { page?.told(message) }
}

/// One resource's page (or one of the player's own pages, `personal`).
final class Page: NSObject, WKNavigationDelegate, WKUIDelegate {
    let name: String
    let personal: Bool
    let layer = Layer()
    let web: WKWebView
    unowned let host: Host
    var ready = false
    var waiting: [String] = []  // messages (JSON) for a page that is still loading

    init(host: Host, name: String, personal: Bool, order: Int) {
        self.host = host
        self.name = name
        self.personal = personal
        let cfg = WKWebViewConfiguration()
        cfg.websiteDataStore = host.store
        cfg.setURLSchemeHandler(host.scheme, forURLScheme: personal ? "nuip" : "nui")
        cfg.mediaTypesRequiringUserActionForPlayback = []
        let relay = Relay()
        if !personal {
            cfg.userContentController.add(relay, name: "vimp")
            let source = host.pageScript.replacingOccurrences(of: "__RES__", with: js(name))
            cfg.userContentController.addUserScript(WKUserScript(source: source, injectionTime: .atDocumentStart, forMainFrameOnly: false))
        }
        web = WKWebView(frame: .zero, configuration: cfg)
        super.init()
        relay.page = self
        web.setValue(false, forKey: "drawsBackground")
        web.underPageBackgroundColor = .clear
        web.navigationDelegate = self
        web.uiDelegate = self
        web.allowsMagnification = false
        web.autoresizingMask = [.width, .height]
        layer.z = personal ? order - 1_000_000 : order
        layer.autoresizingMask = [.width, .height]
        layer.addSubview(web)
    }

    func load(_ path: String) {
        var parts = URLComponents()
        parts.scheme = personal ? "nuip" : "nui"
        parts.host = name.lowercased()
        parts.path = "/" + path
        if let url = parts.url { web.load(URLRequest(url: url)) }
    }

    func run(_ script: String) {
        web.evaluateJavaScript(script) { [name] _, error in
            if let error = error as NSError?, error.code != 4 /* page gone */ { say("page \(name): script: \(error.localizedDescription)") }
        }
    }

    func message(_ json: String) {
        if personal {
            // The player's own pages only get the newest state.
            layer.isHidden = json.contains("\"paused\":true")
            if ready { run("window.postMessage(\(json),'*')") } else { waiting = [json] }
        } else if ready {
            run("__vimpNui.message(\(json))")
        } else {
            if waiting.count >= 256 { waiting.removeFirst() }
            waiting.append(json)
        }
    }

    func nowReady() {
        if ready { return }
        ready = true
        for json in waiting { message(json) }
        waiting = []
        host.pageReady(self)
    }

    // What page.js says.
    func told(_ message: WKScriptMessage) {
        // Only the resource's own documents: a frame from elsewhere (an embedded video) has no say.
        guard message.frameInfo.securityOrigin.protocol == "nui", let body = message.body as? [String: Any], let t = body["t"] as? String else { return }
        switch t {
        case "ready":
            if message.frameInfo.isMainFrame { nowReady() }
        case "call":
            guard let id = body["id"] as? NSNumber else { return }
            let target = (body["res"] as? String).flatMap { $0.isEmpty ? nil : $0 } ?? name
            host.call(from: self, localId: id.intValue, res: target, name: body["name"] as? String ?? "", body: body["body"] as? String ?? "{}")
        case "open":
            if let text = body["url"] as? String { host.openOutside(text) }
        case "log":
            guard let msg = body["msg"] as? String else { return }
            host.pageLog(name, String(msg.prefix(512)), (body["stack"] as? String).map { String($0.prefix(2048)) })
        default: break
        }
    }

    func webView(_ webView: WKWebView, didFinish navigation: WKNavigation!) { nowReady() }
    func webView(_ webView: WKWebView, didFail navigation: WKNavigation!, withError error: Error) { say("page \(name): \(error.localizedDescription)") }
    func webView(_ webView: WKWebView, didFailProvisionalNavigation navigation: WKNavigation!, withError error: Error) {
        say("page \(name): cannot load: \(error.localizedDescription)")
    }
    func webViewWebContentProcessDidTerminate(_ webView: WKWebView) {
        say("page \(name): its WebKit process ended; loading it again")
        ready = false
        webView.reload()
    }

    // The page itself stays a file of a resource. A link elsewhere opens in the browser.
    func webView(_ webView: WKWebView, decidePolicyFor action: WKNavigationAction, decisionHandler: @escaping (WKNavigationActionPolicy) -> Void) {
        guard let url = action.request.url else { return decisionHandler(.cancel) }
        let scheme = (url.scheme ?? "").lowercased()
        if action.targetFrame?.isMainFrame ?? true {
            if scheme == (personal ? "nuip" : "nui") || scheme == "about" { return decisionHandler(.allow) }
            if !personal && action.navigationType == .linkActivated { host.openOutside(url.absoluteString) }
            return decisionHandler(.cancel)
        }
        decisionHandler(["nui", "nuip", "https", "http", "about", "data", "blob"].contains(scheme) && !(personal && scheme == "nui") ? .allow : .cancel)
    }

    func webView(_ webView: WKWebView, createWebViewWith configuration: WKWebViewConfiguration, for action: WKNavigationAction,
                 windowFeatures: WKWindowFeatures) -> WKWebView? {
        if !personal, let url = action.request.url { host.openOutside(url.absoluteString) }
        return nil
    }
}

/// Serves nui://<resource>/<file> (and nuip://<name>/<file>, the player's own pages) from what the game sent.
final class Scheme: NSObject, WKURLSchemeHandler {
    unowned let host: Host
    init(host: Host) { self.host = host }

    func webView(_ webView: WKWebView, start task: WKURLSchemeTask) {
        guard let url = task.request.url, let owner = url.host?.lowercased() else {
            return task.didFailWithError(URLError(.badURL))
        }
        let personal = url.scheme?.lowercased() == "nuip"
        var path = url.path
        while path.hasPrefix("/") { path.removeFirst() }
        let files = personal ? host.personalFiles[owner] : host.files[owner]
        var found = files?[path]
        if found == nil, let files = files {
            let low = path.lowercased()
            found = files.first { $0.key.lowercased() == low }?.value
        }
        var headers = ["Access-Control-Allow-Origin": "*", "Cache-Control": "no-store", "Accept-Ranges": "bytes"]
        guard var data = found else {
            if !personal { say("page \(owner): no file \(path)") }
            headers["Content-Type"] = "text/plain; charset=utf-8"
            task.didReceive(HTTPURLResponse(url: url, statusCode: 404, httpVersion: "HTTP/1.1", headerFields: headers)!)
            task.didReceive(Data("not found".utf8))
            return task.didFinish()
        }
        let type = mime(path)
        headers["Content-Type"] = type
        if type.hasPrefix("text/html") || type.hasPrefix("text/css") {
            // Windows serves resources as https://cfx-nui-<resource>/; here that is nui://<resource>/.
            if let text = String(data: data, encoding: .utf8), text.range(of: "cfx-nui-", options: .caseInsensitive) != nil {
                data = Data(text.replacingOccurrences(of: "https?://cfx-nui-([A-Za-z0-9_-]+)/", with: "nui://$1/", options: [.regularExpression, .caseInsensitive]).utf8)
            }
            // The player's own pages run apart from everything, as in a sandboxed frame.
            if personal { headers["Content-Security-Policy"] = "sandbox allow-scripts" }
        }
        var status = 200
        if let range = task.request.value(forHTTPHeaderField: "Range"), range.hasPrefix("bytes="), !data.isEmpty {
            let ends = range.dropFirst(6).split(separator: "-", maxSplits: 1, omittingEmptySubsequences: false)
            let total = data.count
            var first = 0, last = total - 1
            if ends.count == 2, ends[0].isEmpty, let n = Int(ends[1]) {
                first = max(0, total - n)
            } else if let a = ends.first.flatMap({ Int($0) }) {
                first = a
                if ends.count == 2, let b = Int(ends[1]) { last = min(b, total - 1) }
            }
            if first <= last && first < total {
                data = data.subdata(in: first..<last + 1)
                headers["Content-Range"] = "bytes \(first)-\(last)/\(total)"
                status = 206
            }
        }
        headers["Content-Length"] = String(data.count)
        task.didReceive(HTTPURLResponse(url: url, statusCode: status, httpVersion: "HTTP/1.1", headerFields: headers)!)
        task.didReceive(data)
        task.didFinish()
    }

    func webView(_ webView: WKWebView, stop task: WKURLSchemeTask) {}
}

// MARK: - the host

struct Place: Equatable {
    var visible = false, front = false
    var x = 0, y = 0, w = 0, h = 0, screenW = 0, screenH = 0
}

struct InputEvent {
    var kind = 0, flags = 0, mods = 0
    var a: UInt32 = 0
    var x = 0, y = 0
}

final class Host: NSObject {
    let token: String
    let pageScript: String
    let store = WKWebsiteDataStore.nonPersistent()
    let testing = ProcessInfo.processInfo.environment["VIMP_NUI_MAC_TEST"] == "1"
    let debugDir = ProcessInfo.processInfo.environment["VIMP_NUI_MAC_DEBUG_DIR"]
    /// Not tried in the game yet, so off unless asked for: see `refresh`.
    let keepUnderArrow = ProcessInfo.processInfo.environment["VIMP_NUI_MAC_UNDER_ARROW"] == "1"
    lazy var scheme = Scheme(host: self)
    var session: Session?
    var files: [String: [String: Data]] = [:], personalFiles: [String: [String: Data]] = [:]
    var pages: [String: Page] = [:], personal: [String: Page] = [:]
    var order = 0
    var calls: [UInt32: (page: Page, localId: Int)] = [:]
    var nextCall: UInt32 = 1
    var place = Place()
    var ingame = false       // the game hands us the keys and the mouse (frame 15 went out)
    var focus = (res: "", kb: false, cursor: false, keep: false)
    var frontIsWine = true
    var winePid: pid_t = 0   // the Wine program last seen in front: the game
    var arrow: (number: Int, level: Int)?  // VI:MP's own arrow cursor, a small window of the game, while it shows
    var underArrow = false
    var gameLayer = 0
    var shownWhy = ""
    var tookFront: NSRunningApplication?  // window mode: who to give the front back to
    // mouse
    var leftDown = false
    var clicks = (button: -1, x: 0, y: 0, at: 0.0, count: 0)
    var eventNumber = 0
    var highSurrogate: UInt16?

    let panel: PagePanel
    let stack = Layer()

    init(token: String, pageScript: String) {
        self.token = token
        self.pageScript = pageScript
        panel = PagePanel(contentRect: NSRect(x: 0, y: 0, width: 640, height: 360), styleMask: [.borderless, .nonactivatingPanel], backing: .buffered, defer: false)
        super.init()
        panel.isOpaque = false
        panel.backgroundColor = .clear
        panel.hasShadow = false
        panel.ignoresMouseEvents = true
        panel.hidesOnDeactivate = false
        panel.isReleasedWhenClosed = false
        panel.animationBehavior = .none
        panel.isMovable = false
        panel.level = NSWindow.Level(rawValue: 1)
        panel.collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary, .stationary, .ignoresCycle]
        panel.title = "VI:MP pages"
        stack.frame = panel.contentLayoutRect
        stack.autoresizingMask = [.width, .height]
        panel.contentView = stack
        let center = NSWorkspace.shared.notificationCenter
        center.addObserver(self, selector: #selector(frontChanged), name: NSWorkspace.didActivateApplicationNotification, object: nil)
        frontChanged()
        // The game's window can change its level without moving (windowed to borderless): look once a second,
        // and four times a second while a page has the mouse (VI:MP's arrow comes and goes).
        var tick = 0
        Timer.scheduledTimer(withTimeInterval: 0.25, repeats: true) { [weak self] _ in
            guard let self = self, self.session != nil else { return }
            tick += 1
            if self.focus.cursor || tick % 4 == 0 { self.refresh() }
        }
    }

    // MARK: a page window starts and ends

    func begin(_ s: Session) {
        guard !s.ended else { return }
        if let old = session { end(old, "a newer page window took over") }
        session = s
        ingame = false
        say("the game's page window is connected (game pid \(s.gamePid), in-game mode asked: \(s.surface))")
        s.send(Kind.hello, [String]())
    }

    func end(_ s: Session, _ why: String) {
        s.end()
        guard session === s else { return }
        say("the page window is over: \(why)")
        session = nil
        releaseFront()
        for page in pages.values { page.layer.removeFromSuperview() }
        for page in personal.values { page.layer.removeFromSuperview() }
        pages = [:]
        personal = [:]
        files = [:]
        personalFiles = [:]
        calls = [:]
        focus = ("", false, false, false)
        place = Place()
        ingame = false
        leftDown = false
        refresh()
    }

    // MARK: from the game

    func fromGame(_ s: Session, _ kind: UInt8, _ f: [Data]) {
        guard session === s else { return }
        func text(_ i: Int) -> String { i < f.count ? String(decoding: f[i], as: UTF8.self) : "" }
        switch kind {
        case Kind.file, Kind.pfile:
            guard f.count >= 3 else { return }
            let name = text(0), path = text(1).replacingOccurrences(of: "\\", with: "/")
            guard validName(name), validPath(path) else { return say("ignored a file with an odd name: \(name)/\(path)") }
            if kind == Kind.file { files[name.lowercased(), default: [:]][path] = f[2] } else { personalFiles[name.lowercased(), default: [:]][path] = f[2] }
        case Kind.page, Kind.ppage:
            let own = kind == Kind.ppage
            let name = text(0)
            var path = text(1).replacingOccurrences(of: "\\", with: "/")
            while path.hasPrefix("/") { path.removeFirst() }
            guard validName(name), validPath(path) else { return say("ignored a page with an odd name: \(name)/\(path)") }
            drop(name, personal: own, keepFiles: true)
            order += 1
            let page = Page(host: self, name: name, personal: own, order: order)
            if own { personal[name] = page } else { pages[name] = page }
            page.layer.frame = stack.bounds
            page.web.frame = page.layer.bounds
            stack.addSubview(page.layer)
            restack()
            page.load(path)
            say("page of \(name): \(path)" + (own ? " (the player's own)" : ""))
            refresh()
        case Kind.drop, Kind.pdrop:
            drop(text(0), personal: kind == Kind.pdrop, keepFiles: false)
            refresh()
        case Kind.message, Kind.pmessage:
            guard let page = kind == Kind.message ? pages[text(0)] : personal[text(0)], f.count >= 2 else { return }
            // What goes into the page as script must be JSON and nothing else.
            guard (try? JSONSerialization.jsonObject(with: f[1], options: [.fragmentsAllowed])) != nil else { return say("page \(page.name): a message that is not JSON was dropped") }
            page.message(text(1).replacingOccurrences(of: "\u{2028}", with: "\\u2028").replacingOccurrences(of: "\u{2029}", with: "\\u2029"))
        case Kind.focus:
            let on = text(1) == "1" || text(2) == "1"
            setFocus(res: on ? text(0) : "", kb: text(1) == "1", cursor: text(2) == "1", keep: text(3) == "1")
        case Kind.reply:
            guard let id = UInt32(text(0)), let waiting = calls.removeValue(forKey: id) else { return }
            let answer = text(1)
            waiting.page.run("__vimpNui.reply(\(waiting.localId),\(js(answer.isEmpty ? "{}" : answer)))")
        case Kind.devtools:
            if #available(macOS 13.3, *) {
                for page in pages.values { page.web.isInspectable = true }
                say("the pages can now be inspected from Safari's Develop menu")
            } else {
                say("the WebKit inspector requires macOS 13.3 or later")
            }
        case Kind.surfaceOff:
            if ingame {
                ingame = false
                say("the game cannot use the in-game mode (its vimp log says why): a page that asks for the keyboard now takes the front itself")
                applyFocus()
            }
        default: break
        }
    }

    func drop(_ name: String, personal own: Bool, keepFiles: Bool) {
        let page = own ? personal.removeValue(forKey: name) : pages.removeValue(forKey: name)
        if !keepFiles {
            if own { personalFiles[name.lowercased()] = nil } else { files[name.lowercased()] = nil }
        }
        guard let page = page else { return }
        page.layer.removeFromSuperview()
        page.web.configuration.userContentController.removeAllScriptMessageHandlers()
        calls = calls.filter { $0.value.page !== page }
        if !own && focus.res == name { setFocus(res: "", kb: false, cursor: false, keep: false) }
    }

    func restack() {
        let top = focus.res
        for page in pages.values { page.layer.z = (page.layer.z % 1_000_000) + (page.name == top ? 1_000_000 : 0) }
        stack.sortSubviews({ a, b, _ in
            let za = (a as? Layer)?.z ?? 0, zb = (b as? Layer)?.z ?? 0
            return za < zb ? .orderedAscending : za > zb ? .orderedDescending : .orderedSame
        }, context: nil)
    }

    // MARK: from a page

    func pageReady(_ page: Page) {
        say("page \(page.name) is loaded")
        if !page.personal && page.name == focus.res { applyFocus() }
        refresh()
    }

    func call(from page: Page, localId: Int, res: String, name: String, body: String) {
        guard let s = session, validName(res) else { return }
        let id = nextCall
        nextCall = nextCall == UInt32.max ? 1 : nextCall + 1
        calls[id] = (page, localId)
        s.send(Kind.call, [res, name, body, String(id)])
    }

    func pageLog(_ res: String, _ msg: String, _ stack: String?) {
        say("page \(res): \(msg)")
        session?.send(Kind.log, stack.map { [res, msg, $0] } ?? [res, msg])
    }

    func openOutside(_ text: String) {
        guard let url = externalLink(text) else { return say("a page asked to open a link that is not allowed") }
        say("opening \(url.scheme ?? "")://\(url.host ?? "") in the browser, as a page asked")
        NSWorkspace.shared.open(url)
    }

    // MARK: focus

    func setFocus(res: String, kb: Bool, cursor: Bool, keep: Bool) {
        focus = (res, kb, cursor, keep)
        leftDown = false
        restack()
        applyFocus()
        writeStatus()
    }

    var focused: Page? { focus.res.isEmpty ? nil : pages[focus.res] }

    func applyFocus() {
        let page = focused
        if let page = page, focus.kb { panel.makeFirstResponder(page.web) } else if !focus.kb { panel.makeFirstResponder(nil) }
        if ingame {
            releaseFront()
            panel.pretendKey = page != nil
            return
        }
        // Window mode (no in-game sections, or the game gave them up): as vimp.exe does on Windows, the page's
        // window takes the front while a page wants the keyboard, or the mouse without keeping the game's input.
        panel.pretendKey = false
        if page != nil && (focus.kb || (focus.cursor && !focus.keep)) {
            if tookFront == nil {
                tookFront = NSWorkspace.shared.frontmostApplication
                say("page \(focus.res) takes the keyboard and the mouse (window mode)")
            }
            panel.ignoresMouseEvents = false
            NSApp.activate(ignoringOtherApps: true)
            panel.makeKeyAndOrderFront(nil)
        } else {
            releaseFront()
        }
        refresh()
    }

    func releaseFront() {
        panel.ignoresMouseEvents = true
        guard let back = tookFront else { return }
        tookFront = nil
        if back.processIdentifier != getpid() { back.activate(options: []) }
    }

    // MARK: where the game is

    @objc func frontChanged() {
        let app = NSWorkspace.shared.frontmostApplication
        let name = (app?.executableURL?.lastPathComponent ?? "").lowercased()
        frontIsWine = app == nil || name.hasPrefix("wine") || testing
        if let app = app, name.hasPrefix("wine") { winePid = app.processIdentifier }
        refresh()
    }

    func placed(_ p: Place) {
        if p == place { return }
        if p.w != place.w || p.h != place.h || p.screenW != place.screenW || p.screenH != place.screenH {
            say("the game's client area: \(p.w)x\(p.h) at \(p.x),\(p.y) of Wine's \(p.screenW)x\(p.screenH) screen")
        }
        place = p
        refresh()
    }

    /// The game's client area in AppKit's coordinates. Wine counts from the top left of its screen, in its
    /// own pixels: those are the Mac's points, or twice as many in Wine's "Retina mode". On a MacBook with a
    /// notch Wine's screen is the part below the notch (1728x1080 of 1728x1117), so the two screens share
    /// their bottom edge, not their top one: the place is counted from the bottom.
    var target: NSRect? {
        guard let main = NSScreen.screens.first, place.w >= 64, place.h >= 64, place.screenW > 0 else { return nil }
        let k = main.frame.width / CGFloat(place.screenW)
        let w = CGFloat(place.w) * k, h = CGFloat(place.h) * k
        return NSRect(x: main.frame.minX + CGFloat(place.x) * k, y: main.frame.minY + CGFloat(place.screenH - place.y - place.h) * k, width: w, height: h)
    }

    /// The window level the game's own window is on (0 for a normal window, more when it fills the screen).
    func lookForGameLayer(_ rect: NSRect) {
        guard let main = NSScreen.screens.first,
              let list = CGWindowListCopyWindowInfo([.optionOnScreenOnly, .excludeDesktopElements], kCGNullWindowID) as? [[String: Any]] else { return }
        let want = CGRect(x: rect.minX, y: main.frame.maxY - rect.maxY, width: rect.width, height: rect.height)  // top-left origin
        var best = 0
        var seen = ""
        var pointer: (number: Int, level: Int)?
        let pointerSide = 32 * main.frame.width / CGFloat(max(place.screenW, 1))  // 32 of Wine's pixels
        for w in list {
            // The game's windows: those of the Wine program that was in front (macOS names it by its window's title).
            guard let pid = w[kCGWindowOwnerPID as String] as? Int32, pid != getpid(),
                  pid == winePid || (w[kCGWindowOwnerName as String] as? String ?? "").lowercased().hasPrefix("wine"),
                  let b = w[kCGWindowBounds as String] as? [String: CGFloat], let layer = w[kCGWindowLayer as String] as? Int else { continue }
            let bounds = CGRect(x: b["X"] ?? 0, y: b["Y"] ?? 0, width: b["Width"] ?? 0, height: b["Height"] ?? 0)
            seen += String(format: " [%.0f,%.0f %.0fx%.0f level %d]", bounds.minX, bounds.minY, bounds.width, bounds.height, layer)
            if abs(bounds.width - pointerSide) < 1.5 && abs(bounds.height - pointerSide) < 1.5, let number = w[kCGWindowNumber as String] as? Int {
                pointer = (number, layer)
            }
            // The game's window holds the client area and is about as wide.
            if bounds.insetBy(dx: -2, dy: -2).contains(want) && bounds.width - want.width < 40 && bounds.height - want.height < 120 { best = max(best, layer) }
        }
        gameLayer = best
        arrow = pointer
        // For whoever looks into a misplaced page: Wine's windows as macOS has them (from the top left).
        if debugDir != nil && seen != lastSeen {
            lastSeen = seen
            say(String(format: "Wine's windows:%@; the client area should be at %.0f,%.0f %.0fx%.0f", seen, want.minX, want.minY, want.width, want.height))
        }
    }
    var lastSeen = ""

    var lastLayerLook = 0.0

    func refresh() {
        var why = ""
        if session == nil { why = "no page window" }
        else if pages.isEmpty && personal.isEmpty { why = "no page is open" }
        else if !place.visible { why = "the game's window is hidden or minimized" }
        else if target == nil { why = "the game's window has no size yet" }
        else if tookFront == nil && !place.front { why = "the game is not in front (Wine)" }
        else if tookFront == nil && !frontIsWine { why = "another program is in front" }
        if why.isEmpty, let rect = target {
            let now = ProcessInfo.processInfo.systemUptime
            if now - lastLayerLook > 0.2 {
                lastLayerLook = now
                lookForGameLayer(rect)
            }
            // One level above the game's window. VI:MP's arrow should stay above the pages: in a window it is far
            // above (level 21 against 0). When the game fills the screen (level 27) the arrow may be on the game's
            // own level, and so under the pages. VIMP_NUI_MAC_UNDER_ARROW=1 then puts the pages on the arrow's
            // level, right under it. That has not been tried in the game, so it is off unless asked for.
            var wanted = gameLayer <= 0 ? 1 : gameLayer + 1
            var under: Int?
            if keepUnderArrow, let arrow = arrow, arrow.level <= wanted, arrow.level >= gameLayer {
                wanted = arrow.level
                under = arrow.number
            }
            let level = NSWindow.Level(rawValue: wanted)
            if panel.level != level { panel.level = level }
            if panel.frame != rect { panel.setFrame(rect, display: true) }
            let wasShown = panel.isVisible && shownWhy == ""
            if let under = under {
                panel.order(.below, relativeTo: under)
            } else if !wasShown || underArrow {
                panel.orderFrontRegardless()
            }
            if !wasShown || underArrow != (under != nil) {
                say(String(format: "the pages are shown over the game at %.0f,%.0f %.0fx%.0f (window level %d%@)", rect.minX, rect.minY, rect.width, rect.height,
                           level.rawValue, under != nil ? ", right under VI:MP's arrow" : ""))
            }
            underArrow = under != nil
        } else if panel.isVisible || shownWhy != why {
            panel.orderOut(nil)
            if shownWhy != why { say("the pages are hidden: \(why)") }
        }
        shownWhy = why
        writeStatus()
    }

    // MARK: from vimp-nui-mac.exe

    func fromShim(_ s: Session, _ lines: [Substring]) {
        guard session === s else { return }
        var events: [InputEvent] = []
        for line in lines {
            let p = line.split(separator: " ")
            guard let head = p.first else { continue }
            switch head {
            case "G":
                let n = p.dropFirst().compactMap { Int($0) }
                if n.count == 8 { placed(Place(visible: n[0] != 0, front: n[1] != 0, x: n[2], y: n[3], w: n[4], h: n[5], screenW: n[6], screenH: n[7])) }
            case "S":
                // The game's in-game mode: it keeps the front and hands the page's keys and mouse to us.
                guard p.count == 7 else { continue }
                s.send(Kind.surface, p.dropFirst().map { String($0) })
                if !ingame {
                    ingame = true
                    say("in-game mode: the game keeps the keyboard and hands the pages' keys and mouse over")
                    applyFocus()
                }
            case "I":
                let n = p.dropFirst().compactMap { Int64($0) }
                if n.count == 6 { events.append(InputEvent(kind: Int(n[0]), flags: Int(n[1]), mods: Int(n[2]), a: UInt32(truncatingIfNeeded: n[3]), x: Int(n[4]), y: Int(n[5]))) }
            case "W":
                say("vimp-nui-mac.exe: \(line.dropFirst(2))")
            default: break
            }
        }
        if !events.isEmpty { input(events) }
    }

    // MARK: keys and mouse the game hands over

    func modifiers(_ mods: Int) -> NSEvent.ModifierFlags {
        var f: NSEvent.ModifierFlags = []
        if mods & 1 != 0 { f.insert(.option) }
        if mods & 2 != 0 { f.insert(.control) }
        if mods & 4 != 0 { f.insert(.command) }
        if mods & 8 != 0 { f.insert(.shift) }
        return f
    }

    func mouse(_ page: Page, _ type: NSEvent.EventType, _ x: CGFloat, _ y: CGFloat, _ mods: Int, clicks: Int) {
        eventNumber += 1
        guard let e = NSEvent.mouseEvent(with: type, location: NSPoint(x: x, y: panel.frame.height - y), modifierFlags: modifiers(mods),
                                         timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: panel.windowNumber, context: nil,
                                         eventNumber: eventNumber, clickCount: clicks, pressure: type == .mouseMoved || type == .leftMouseUp ? 0 : 1) else { return }
        switch type {
        case .leftMouseDown: page.web.mouseDown(with: e)
        case .leftMouseUp: page.web.mouseUp(with: e)
        case .leftMouseDragged: page.web.mouseDragged(with: e)
        default: page.web.mouseMoved(with: e)
        }
    }

    func input(_ events: [InputEvent]) {
        guard ingame, let page = focused, page.ready, place.w > 0 else { return }
        let k = panel.frame.width / CGFloat(place.w)  // the game's pixels to the page's
        for (i, e) in events.enumerated() {
            let mods = e.mods & 0x0F, buttons = (e.mods >> 8) & 0x1F
            let x = (CGFloat(e.x) * k * 100).rounded() / 100, y = (CGFloat(e.y) * k * 100).rounded() / 100
            switch e.kind {
            case 1, 2:
                let vk = Int(e.a & 0xFF), scan = Int((e.a >> 8) & 0xFF)
                let code = keyCode(scan: scan, extended: (e.a >> 16) & 1 != 0)
                page.run("__vimpNui.key(\(e.kind == 1),\(vk),\(e.x),\(mods),\((e.a >> 17) & 1 != 0),\(js(code)))")
            case 3:
                let unit = UInt16(e.a & 0xFFFF)
                var text: String
                if unit >= 0xD800 && unit < 0xDC00 {
                    highSurrogate = unit
                    continue
                } else if unit >= 0xDC00 && unit < 0xE000 {
                    guard let high = highSurrogate else { continue }
                    highSurrogate = nil
                    text = String(decoding: [high, unit], as: UTF16.self)
                } else {
                    highSurrogate = nil
                    // Control characters are the keys' business, except Enter's.
                    if (unit < 0x20 && unit != 0x0D) || unit == 0x7F { continue }
                    text = String(decoding: [unit], as: UTF16.self)
                }
                page.run("__vimpNui.text(\(js(text)),\(mods))")
            case 4:
                if i + 1 < events.count && events[i + 1].kind == 4 { continue }  // only the last of a run of moves
                mouse(page, leftDown ? .leftMouseDragged : .mouseMoved, x, y, mods, clicks: leftDown ? clicks.count : 0)
            case 5, 6:
                let down = e.kind == 5, button = Int(e.a)
                guard button >= 0 && button <= 4 else { continue }
                if down {
                    let now = ProcessInfo.processInfo.systemUptime
                    let again = clicks.button == button && now - clicks.at <= NSEvent.doubleClickInterval && abs(e.x - clicks.x) <= 4 && abs(e.y - clicks.y) <= 4
                    clicks = (button, e.x, e.y, now, again ? clicks.count + 1 : 1)
                }
                if button == 0 {
                    leftDown = down
                    mouse(page, down ? .leftMouseDown : .leftMouseUp, x, y, mods, clicks: clicks.count)
                } else {
                    let dom = [0, 2, 1, 3, 4][button]
                    page.run("__vimpNui.button(\(down),\(x),\(y),\(dom),\(buttons),\(mods))")
                }
            case 7:
                // 120 a notch; a browser scrolls 100 page pixels a notch. Away from the player scrolls up.
                let notches = Double(Int32(bitPattern: e.a)) / 120
                let dx = e.flags & 1 != 0 ? notches * 100 : 0, dy = e.flags & 1 != 0 ? 0 : -notches * 100
                page.run("__vimpNui.wheel(\(x),\(y),\(dx),\(dy),\(mods))")
            default: break
            }
        }
    }

    // MARK: for whoever looks into a problem

    var lastStatus = ""

    func writeStatus() {
        guard let dir = debugDir else { return }
        let state: [String: Any] = [
            "session": session != nil, "ingame": ingame, "hidden": shownWhy, "visible": panel.isVisible,
            "frame": [panel.frame.minX, panel.frame.minY, panel.frame.width, panel.frame.height], "level": panel.level.rawValue,
            "place": [place.visible ? 1 : 0, place.front ? 1 : 0, place.x, place.y, place.w, place.h, place.screenW, place.screenH],
            "pages": pages.values.map { ["name": $0.name, "ready": $0.ready, "z": $0.layer.z] as [String: Any] }.sorted { ($0["name"] as! String) < ($1["name"] as! String) },
            "personal": personal.keys.sorted(), "focus": ["res": focus.res, "kb": focus.kb, "cursor": focus.cursor, "keep": focus.keep] as [String: Any],
            "frontIsWine": frontIsWine, "gameLayer": gameLayer, "window": panel.windowNumber, "arrowLevel": arrow?.level ?? -1, "underArrow": underArrow,
            "screen": [NSScreen.screens.first?.frame.width ?? 0, NSScreen.screens.first?.frame.height ?? 0],
        ]
        guard let data = try? JSONSerialization.data(withJSONObject: state, options: [.sortedKeys]) else { return }
        let text = String(decoding: data, as: UTF8.self)
        if text == lastStatus { return }
        lastStatus = text
        try? data.write(to: URL(fileURLWithPath: dir).appendingPathComponent("status.json"), options: .atomic)
    }

    /// SIGUSR1: a picture of every page, as WebKit draws it, into the debug folder.
    func snapshot() {
        guard let dir = debugDir else { return }
        for page in Array(pages.values) + Array(personal.values) {
            page.web.takeSnapshot(with: nil) { image, _ in
                guard let tiff = image?.tiffRepresentation, let rep = NSBitmapImageRep(data: tiff), let png = rep.representation(using: .png, properties: [:]) else { return }
                try? png.write(to: URL(fileURLWithPath: dir).appendingPathComponent("page-\(page.name).png"))
                say("picture of page \(page.name) written")
            }
        }
    }
}

// MARK: - connections

func sameBytes(_ a: String, _ b: String) -> Bool {
    let x = Array(a.utf8), y = Array(b.utf8)
    if x.count != y.count { return false }
    var diff: UInt8 = 0
    for i in 0..<x.count { diff |= x[i] ^ y[i] }
    return diff == 0
}

/// vimp-nui-mac.exe has connected: its first line, our connection to the game, then both streams.
func serve(_ shim: Int32, host: Host) {
    noSigPipe(shim)
    var wait = timeval(tv_sec: 5, tv_usec: 0)
    setsockopt(shim, SOL_SOCKET, SO_RCVTIMEO, &wait, socklen_t(MemoryLayout<timeval>.size))
    var first: [UInt8] = []
    var byte: UInt8 = 0
    while first.count < 256, Darwin.read(shim, &byte, 1) == 1, byte != 10 { first.append(byte) }
    let p = String(decoding: first, as: UTF8.self).split(separator: " ")
    guard byte == 10, p.count == 6, p[0] == "H", sameBytes(String(p[1]), host.token), let port = UInt16(p[2]), port != 0, let pid = UInt32(p[4]) else {
        say("a connection that is not the game's page window was closed")
        close(shim)
        return
    }
    wait = timeval(tv_sec: 0, tv_usec: 0)
    setsockopt(shim, SOL_SOCKET, SO_RCVTIMEO, &wait, socklen_t(MemoryLayout<timeval>.size))
    let game = socket(AF_INET, SOCK_STREAM, 0)
    var address = loopback(port: port)
    guard game >= 0, withSockaddr(&address, { connect(game, $0, $1) }) == 0 else {
        say("cannot reach the game on local port \(port): \(String(cString: strerror(errno)))")
        if game >= 0 { close(game) }
        close(shim)
        return
    }
    noSigPipe(game)
    let session = Session(shim: shim, game: game, gamePid: pid, surface: p[5] == "1")
    DispatchQueue.main.async { host.begin(session) }
    guard writeAll(shim, Data("K".utf8)) else {
        session.closeGame()
        session.closeShim()
        DispatchQueue.main.async { host.end(session, "vimp-nui-mac.exe went away") }
        return
    }

    // The game's frames.
    Thread.detachNewThread {
        var pending = Data()
        var buffer = [UInt8](repeating: 0, count: 1 << 16)
        var why = "the game closed the connection"
        reading: while true {
            let n = Darwin.read(game, &buffer, buffer.count)
            if n < 0 && errno == EINTR { continue }
            if n <= 0 { break }
            pending.append(buffer, count: n)
            while pending.count >= 4 {
                let s = pending.startIndex
                let length = Int(pending[s]) | Int(pending[s + 1]) << 8 | Int(pending[s + 2]) << 16 | Int(pending[s + 3]) << 24
                if length > maxFrameBytes {
                    why = "the game sent an oversized frame"
                    break reading
                }
                if pending.count < 4 + length { break }
                if length > 0 {
                    let kind = pending[s + 4]
                    let parts = fields(of: pending.subdata(in: s + 5..<s + 4 + length))
                    DispatchQueue.main.async { host.fromGame(session, kind, parts) }
                }
                pending = pending.subdata(in: s + 4 + length..<pending.endIndex)
            }
        }
        session.closeGame()
        DispatchQueue.main.async { host.end(session, why) }
    }

    // vimp-nui-mac.exe's lines.
    var pending = ""
    var buffer = [UInt8](repeating: 0, count: 1 << 14)
    while true {
        let n = Darwin.read(shim, &buffer, buffer.count)
        if n < 0 && errno == EINTR { continue }
        if n <= 0 { break }
        pending += String(decoding: buffer[0..<n], as: UTF8.self)
        guard let lastBreak = pending.lastIndex(of: "\n") else {
            if pending.utf8.count > 1 << 16 { break }
            continue
        }
        let whole = String(pending[..<lastBreak])
        pending = String(pending[pending.index(after: lastBreak)...])
        DispatchQueue.main.async { host.fromShim(session, whole.split(separator: "\n")) }
    }
    session.closeShim()
    DispatchQueue.main.async { host.end(session, "vimp-nui-mac.exe went away (the game ended, or closed its page window)") }
}

// MARK: - start

signal(SIGPIPE, SIG_IGN)
setvbuf(stdout, nil, _IOLBF, 0)
let environment = ProcessInfo.processInfo.environment
guard let token = environment["VIMP_NUI_MAC_TOKEN"], token.utf8.count == 64, token.utf8.allSatisfy({ ($0 >= 48 && $0 <= 57) || ($0 >= 97 && $0 <= 102) }) else {
    FileHandle.standardError.write(Data("vimp-nui-host: VIMP_NUI_MAC_TOKEN must be 64 hex characters. The VI:MP launcher starts this program.\n".utf8))
    exit(2)
}
// page.js lies beside the program.
let beside = URL(fileURLWithPath: CommandLine.arguments[0]).resolvingSymlinksInPath().deletingLastPathComponent()
guard let script = [beside.appendingPathComponent("page.js"), beside.appendingPathComponent("../host/page.js")].compactMap({ try? String(contentsOf: $0, encoding: .utf8) }).first else {
    FileHandle.standardError.write(Data("vimp-nui-host: page.js is missing beside the program. Run launcher/macos/nui/build.sh.\n".utf8))
    exit(2)
}

let listener = socket(AF_INET, SOCK_STREAM, 0)
var bound = loopback(port: 0)
var boundLength = socklen_t(MemoryLayout<sockaddr_in>.size)
guard listener >= 0, withSockaddr(&bound, { bind(listener, $0, $1) }) == 0, listen(listener, 4) == 0,
      withUnsafeMutablePointer(to: &bound, { $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { getsockname(listener, $0, &boundLength) } }) == 0 else {
    FileHandle.standardError.write(Data("vimp-nui-host: cannot listen on a local port.\n".utf8))
    exit(3)
}

let app = NSApplication.shared
app.setActivationPolicy(.accessory)  // no Dock icon, no menu bar
let host = Host(token: token, pageScript: script)
// Timers in the pages keep their pace while this program is never the active one.
let awake = ProcessInfo.processInfo.beginActivity(options: [.userInitiatedAllowingIdleSystemSleep, .latencyCritical], reason: "VI:MP resource pages")

Thread.detachNewThread {
    while true {
        let c = accept(listener, nil, nil)
        if c < 0 {
            if errno == EINTR { continue }
            break
        }
        Thread.detachNewThread { serve(c, host: host) }
    }
}
// Whoever started us holds the other end of our standard input: when it goes, so do we.
if isatty(0) == 0 {
    Thread.detachNewThread {
        var byte: UInt8 = 0
        while true {
            let n = Darwin.read(0, &byte, 1)
            if n == 0 || (n < 0 && errno != EINTR) { break }
        }
        exit(0)
    }
}
signal(SIGUSR1, SIG_IGN)
let usr1 = DispatchSource.makeSignalSource(signal: SIGUSR1, queue: .main)
usr1.setEventHandler { host.snapshot() }
usr1.resume()
signal(SIGTERM, SIG_IGN)
let term = DispatchSource.makeSignalSource(signal: SIGTERM, queue: .main)
term.setEventHandler { exit(0) }
term.resume()

print("PORT \(UInt16(bigEndian: bound.sin_port))")
if let main = NSScreen.screens.first {
    say(String(format: "main screen: %.0fx%.0f points, %.0fx pixels a point", main.frame.width, main.frame.height, main.backingScaleFactor))
}
say("listening on local port \(UInt16(bigEndian: bound.sin_port))")
app.run()
