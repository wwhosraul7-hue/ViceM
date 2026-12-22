import AppKit
import WebKit

private let landing = URL(string: "vimp-ui://bundle/launcher/index.html")!

// Only package-owned assets are served. No local filesystem URL or remote page gets the IPC bridge.
@MainActor
final class AppAssets: NSObject, WKURLSchemeHandler {
    private let root = Bundle.main.resourceURL!.appendingPathComponent("UI", isDirectory: true)
    private var images: [String: Data] = [:]
    private var order: [String] = []
    private var budget = 0

    func has(_ route: String) -> Bool { images[route] != nil }
    func cache(_ route: String, _ value: Data) {
        if images[route] != nil { return }
        while let oldest = order.first, budget + value.count > 32 * 1024 * 1024 {
            order.removeFirst()
            budget -= images.removeValue(forKey: oldest)?.count ?? 0
        }
        order.append(route)
        images[route] = value
        budget += value.count
    }

    private let types = ["html": "text/html", "css": "text/css", "js": "text/javascript", "ttf": "font/ttf"]

    func webView(_ webView: WKWebView, start task: any WKURLSchemeTask) {
        guard let url = task.request.url, url.scheme == landing.scheme, url.host == landing.host,
              task.request.httpMethod == "GET", url.query == nil, url.fragment == nil else {
            task.didFailWithError(URLError(.badURL)); return
        }
        if let bytes = images[url.path] {
            task.didReceive(URLResponse(url: url, mimeType: "image/png", expectedContentLength: bytes.count, textEncodingName: nil))
            task.didReceive(bytes)
            task.didFinish()
            return
        }
        let parts = url.pathComponents.dropFirst()
        let file = url.lastPathComponent
        let web = ["index.html", "app.js", "launcher.css"]
        let allowed = (parts.count == 2 && parts.first == "launcher" && web.contains(file))
            || url.path == "/design/vimp.css"
            || (parts.count == 3 && parts.first == "assets" && parts.dropFirst().first == "fonts"
                && file.range(of: #"^[-A-Za-z]+\.ttf$"#, options: .regularExpression) != nil)
        guard allowed, let mime = types[url.pathExtension],
              let data = try? Data(contentsOf: root.appendingPathComponent(String(url.path.dropFirst()))) else {
            task.didFailWithError(URLError(.fileDoesNotExist)); return
        }
        let response = URLResponse(url: url, mimeType: mime, expectedContentLength: data.count,
                                   textEncodingName: mime.hasPrefix("text/") ? "utf-8" : nil)
        task.didReceive(response)
        task.didReceive(data)
        task.didFinish()
    }

    func webView(_ webView: WKWebView, stop task: any WKURLSchemeTask) {}

    private lazy var localeTables = loadLocales()

    private func loadLocales() -> [String: Any] {
        let folder = root.appendingPathComponent("launcher/locales")
        var locales: [String: Any] = [:]
        for url in (try? FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: nil)) ?? []
            where url.pathExtension == "json" {
            guard let data = try? Data(contentsOf: url),
                  let json = try? JSONSerialization.jsonObject(with: data) else { continue }
            locales[url.deletingPathExtension().lastPathComponent] = json
        }
        return locales
    }

    func label(_ key: String, prefer: String?, values: [String: String] = [:]) -> String {
        let locale = prefer.flatMap { $0.isEmpty ? nil : $0 } ?? Locale.preferredLanguages.first ?? "en"
        let language = String(locale.prefix { $0 != "-" && $0 != "_" })
        let text = [locale, language, "en"].lazy.compactMap { (self.localeTables[$0] as? [String: String])?[key] }.first ?? key
        return values.reduce(text) { $0.replacingOccurrences(of: "{" + $1.key + "}", with: $1.value) }
    }

    func bootstrap() -> String {
        let data = try! JSONSerialization.data(withJSONObject: localeTables, options: [.fragmentsAllowed])
        let literal = String(decoding: data, as: UTF8.self)
        return """
            Object.defineProperties(window, {
                vimpPlatform: {value: 'macos'},
                vimpLocales: {value: \(literal)},
                ipc: {value: Object.freeze({postMessage: (message) =>
                    window.webkit.messageHandlers.vimp.postMessage(message)})}
            });
            """
    }
}

@MainActor
final class Launcher: NSObject, NSApplicationDelegate, WKScriptMessageHandler, WKNavigationDelegate {
    private var window: NSWindow!
    private var view: WKWebView!
    private let defaults = UserDefaults.standard
    private var manual: [String: String] = [:]
    private var favorites: [String: String] = [:]
    private var servers: [ListedServer] = []
    private let assets = AppAssets()
    private var details: [String: ServerDetails] = [:]
    private var bannerQueue: [String] = []
    private var bannerSet = Set<String>()
    private var bannerTasks = 0
    private var tried = false
    private var failed = false
    private var fetching = false
    private var playProcess: Process?
    private var playTimer: Timer?
    private var playSession: [String: Any]?
    private var playFolder: URL?
    private var playPreparation: UUID?
    private var playNUI: MacNUIHost?
    private var reportedNUIExit = false
    private var playStarted = 0.0
    private var clientSeenAt: TimeInterval?
    private var welcomed = false
    private var playIssue: PlayIssue?
    private let clientUpdater = ClientUpdater()
    private var managedClient: ClientUpdater.Installation?
    private var clientUpdating = false
    private var clientLoading = true

    private struct PlayIssue: Equatable {
        let id: String
        let key: String
        var required: String? = nil
        var versionProblem = false
        var json: [String: Any] {
            ["id": id, "key": key, "required": required.map { $0 as Any } ?? NSNull(), "versionProblem": versionProblem]
        }
    }

    private let links = [
        "discord": "https://discord.gg/PAAVfqVw6M",
        "fluxer": "https://fluxer.gg/d1mOVKb1",
        "github": "https://github.com/VI-MP/VI-MP",
        "releases": "https://github.com/VI-MP/VI-MP/releases",
    ]

    func applicationDidFinishLaunching(_ notification: Notification) {
        manual = defaults.dictionary(forKey: "manualServers") as? [String: String] ?? [:]
        favorites = defaults.dictionary(forKey: "favoriteServers") as? [String: String] ?? [:]
        let config = WKWebViewConfiguration()
        config.setURLSchemeHandler(assets, forURLScheme: landing.scheme!)
        config.userContentController.addUserScript(WKUserScript(source: assets.bootstrap(),
                                                                 injectionTime: .atDocumentStart,
                                                                 forMainFrameOnly: true))
        config.userContentController.add(self, name: "vimp")
        view = WKWebView(frame: .zero, configuration: config)
        view.navigationDelegate = self
        window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 1280, height: 790),
                          styleMask: [.titled, .closable, .miniaturizable, .resizable], backing: .buffered, defer: false)
        window.title = "VI:MP"
        window.minSize = NSSize(width: 1100, height: 640)
        window.contentView = view
        window.center()
        window.makeKeyAndOrderFront(nil)
        view.load(URLRequest(url: landing))
    }

    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }

    func applicationWillTerminate(_ notification: Notification) {
        playTimer?.invalidate()
        playNUI?.stop()
    }

    func webView(_ webView: WKWebView, decidePolicyFor navigationAction: WKNavigationAction,
                 decisionHandler: @escaping (WKNavigationActionPolicy) -> Void) {
        let fromMain = navigationAction.targetFrame?.isMainFrame == true
        decisionHandler(fromMain && navigationAction.request.url == landing ? .allow : .cancel)
    }

    func userContentController(_ userContentController: WKUserContentController, didReceive message: WKScriptMessage) {
        guard message.name == "vimp", message.frameInfo.isMainFrame, message.frameInfo.request.url == landing,
              let body = message.body as? String, body.utf8.count <= 4096,
              let msg = try? JSONSerialization.jsonObject(with: Data(body.utf8)) as? [String: Any],
              let command = msg["cmd"] as? String else { return }
        let string: (String) -> String = { msg[$0] as? String ?? "" }
        switch command {
        case "ready":
            state(); refresh()
            Task { [weak self] in await self?.loadClient() }
        case "refresh": refresh()
        case "mac_play": play(string("id"))
        case "mac_fps":
            guard let value = MacPlay.FPS(rawValue: string("value")) else { return }
            defaults.set(value.rawValue, forKey: "macFPS")
            state()
        case "mac_display":
            guard let value = MacPlay.Display(rawValue: string("value")) else { return }
            defaults.set(value.rawValue, forKey: "macDisplay")
            state()
        case "mac_client_update": checkClientUpdate()
        case "mac_client_source":
            guard !clientLoading, !clientUpdating, playProcess == nil, playPreparation == nil else { return }
            let source = string("source")
            if source == "bundled", bundledClient != nil {
                defaults.set(true, forKey: "macUseBundledClient")
            } else if source == "managed", verifiedManagedClient != nil {
                defaults.set(false, forKey: "macUseBundledClient")
            } else { return }
            playIssue = nil
            state()
        case "mac_server_update":
            guard let issue = playIssue, issue.versionProblem, issue.id == string("id") else { return }
            checkClientUpdate(required: issue.required)
        case "mac_metal_fx":
            guard let enabled = msg["enabled"] as? Bool else { return }
            defaults.set(enabled, forKey: "macMetalFX")
            state()
        case "mac_base_save":
            guard let enabled = msg["enabled"] as? Bool, playSeed != nil else { return }
            defaults.set(enabled, forKey: "macBaseSave")
            state()
        case "manual":
            if msg["on"] as? Bool == false {
                manual.removeValue(forKey: string("addr"))
            } else if let address = ServerAddress.make(host: string("host"), port: string("port")),
                      manual[address] != nil || manual.count < 500 {
                manual[address] = String(string("name").trimmingCharacters(in: .whitespacesAndNewlines).prefix(48))
            } else {
                call("notice", ["kind": "bad", "key": "mac.address"])
            }
            defaults.set(manual, forKey: "manualServers")
            state()
        case "manual_clear":
            manual.removeAll()
            defaults.set(manual, forKey: "manualServers")
            state()
        case "fav":
            let id = string("id")
            let listed = servers.first { $0.address == id }?.label
            if msg["on"] as? Bool == true {
                guard let name = manual[id] ?? listed ?? favorites[id],
                      favorites[id] != nil || favorites.count < 500 else { return }
                favorites[id] = name.isEmpty ? id : name
            } else {
                favorites.removeValue(forKey: id)
            }
            defaults.set(favorites, forKey: "favoriteServers")
            state()
        case "settings":
            let language = string("language")
            guard language.isEmpty || language.range(of: #"^[a-z]{2}(-[A-Z]{2})?$"#, options: .regularExpression) != nil else { return }
            defaults.set(language, forKey: "languagePreference")
            state()
        case "copy":
            let value = string("text")
            guard servers.contains(where: { $0.address == value }) || manual[value] != nil || favorites[value] != nil else { return }
            NSPasteboard.general.clearContents()
            if NSPasteboard.general.setString(value, forType: .string) {
                call("notice", ["kind": "ok", "key": "mac.copied"])
            }
        case "open":
            if let link = links[string("link")], let url = URL(string: link) { NSWorkspace.shared.open(url) }
        case "banner":
            let id = string("addr")
            guard let server = servers.first(where: { $0.address == id }),
                  let version = details[id]?.version(.banner),
                  !assets.has(Art.banner.route(server, version)), bannerSet.insert(id).inserted else { return }
            bannerQueue.append(id)
            pumpBanners()
        case "news", "public": break
        default: break // Do not pass through Windows commands or arbitrary URLs.
        }
    }

    private var bundledClient: URL? {
        let root = Bundle.main.resourceURL?.appendingPathComponent("PlayClient", isDirectory: true)
        return MacPlay.clientPresent(root) ? root : nil
    }

    private var verifiedManagedClient: ClientUpdater.Installation? {
        guard let installed = managedClient, MacPlay.clientPresent(installed.directory) else { return nil }
        return installed
    }

    private var useBundledClient: Bool {
        bundledClient != nil && (defaults.bool(forKey: "macUseBundledClient") || verifiedManagedClient == nil)
    }

    private var playClient: URL? {
        if useBundledClient { return bundledClient }
        return verifiedManagedClient?.directory ?? bundledClient
    }

    private var playClientVersion: String? {
        if !useBundledClient, let installed = verifiedManagedClient { return MacPlay.release(installed.version) }
        guard bundledClient != nil else { return nil }
        return (Bundle.main.infoDictionary?["VIMPPlayClientVersion"] as? String).flatMap(MacPlay.release)
    }

    private var playOptions: MacPlay.Options {
        MacPlay.Options(useMetalFX: defaults.bool(forKey: "macMetalFX"),
                        frameRate: MacPlay.FPS(rawValue: defaults.string(forKey: "macFPS") ?? "") ?? .fps30,
                        display: MacPlay.Display(rawValue: defaults.string(forKey: "macDisplay") ?? "") ?? .windowed)
    }

    private var supportsPlayArchitecture: Bool {
#if arch(arm64)
        return true
#else
        return false
#endif
    }

    private var nuiDirectory: URL? {
        guard let directory = Bundle.main.resourceURL?.appendingPathComponent("nui", isDirectory: true),
              MacNUIHost.isAvailable(in: directory) else { return nil }
        return directory
    }

    private var supportsPlay: Bool { supportsPlayArchitecture && nuiDirectory != nil }

    private func loadClient() async {
        guard clientLoading else { return }
        defer { clientLoading = false; state() }
        if let installed = try? await clientUpdater.current(), MacPlay.clientPresent(installed.directory) {
            managedClient = installed
        }
    }

    private func word(_ key: String, values: [String: String] = [:]) -> String {
        assets.label(key, prefer: defaults.string(forKey: "languagePreference"), values: values)
    }
    private func tell(_ kind: String, _ key: String) { call("notice", ["kind": kind, "key": key]) }

    private func checkClientUpdate(required: String? = nil) {
        guard supportsPlay, !clientLoading, !clientUpdating else { return }
        guard playProcess == nil, playPreparation == nil else { return tell("info", "mac.update_close_game") }
        clientUpdating = true
        state()
        Task { [weak self] in
            guard let self else { return }
            defer { clientUpdating = false; state() }
            do {
                let current = playClientVersion
                let offer: ClientUpdater.Offer?
                if let required {
                    // An arbitrary newer client is not a substitute for the server's exact protocol version.
                    offer = try await clientUpdater.find(version: required)
                } else {
                    offer = try await clientUpdater.check(channel: current?.contains("-") == true ? .beta : .stable,
                                                          currentVersion: current)
                }
                guard let offer else { return tell("info", required == nil ? "mac.update_current" : "mac.update_unavailable") }
                guard let version = MacPlay.release(offer.version), version != current, offer.archiveBytes > 0 else {
                    return tell("info", "mac.update_current")
                }
                let alert = NSAlert()
                alert.messageText = word("mac.update_confirm_title", values: ["version": version])
                alert.informativeText = word("mac.update_confirm_text", values: [
                    "current": current ?? word("mac.update_none"),
                    "size": ByteCountFormatter.string(fromByteCount: offer.archiveBytes, countStyle: .file),
                ])
                alert.addButton(withTitle: word("mac.update_download"))
                alert.addButton(withTitle: word("common.cancel"))
                // The scoped native dialog, not web IPC, grants permission to download exactly this offer.
                guard alert.runModal() == .alertFirstButtonReturn else { return }
                let installed = try await clientUpdater.install(offer, confirmed: true)
                guard MacPlay.clientPresent(installed.directory) else { return tell("bad", "mac.update_failed") }
                managedClient = installed
                defaults.set(false, forKey: "macUseBundledClient")
                playIssue = nil
                tell("ok", "mac.update_done")
            } catch {
                tell("bad", "mac.update_failed")
            }
        }
    }

    private var playSeed: URL? {
        guard let seed = Bundle.main.resourceURL?.appendingPathComponent("PlayBaseSave", isDirectory: true),
              FileManager.default.fileExists(atPath: seed.path) else { return nil }
        return seed
    }
    private var useBaseSave: Bool { (defaults.object(forKey: "macBaseSave") as? Bool) ?? true }

    private func chooseFolder(key: String, title: String, suggested: URL?, valid: (URL) -> Bool,
                              invalid: (URL) -> Void) -> URL? {
        if let saved = defaults.url(forKey: key), valid(saved) { return saved }
        if let suggested, valid(suggested) { defaults.set(suggested, forKey: key); return suggested }
        let panel = NSOpenPanel()
        panel.title = title
        panel.canChooseDirectories = true
        panel.canChooseFiles = false
        panel.allowsMultipleSelection = false
        panel.directoryURL = suggested?.deletingLastPathComponent()
        guard panel.runModal() == .OK, let folder = panel.url else { return nil }
        guard valid(folder) else { invalid(folder); return nil }
        defaults.set(folder, forKey: key)
        return folder
    }

    private func play(_ id: String) {
        guard playProcess == nil, playPreparation == nil else { return tell("info", "mac.play_busy") }
        guard !clientLoading, !clientUpdating else { return tell("info", "mac.update_wait") }
        guard supportsPlayArchitecture else { return tell("bad", "mac.play_unavailable") }
        guard let nuiDirectory else { return tell("bad", "mac.browse_only") }
        guard let row = servers.first(where: { $0.address == id }), row.locked != true,
              ServerAddress.make(host: id, port: "") == id, let client = playClient else {
            return tell("bad", "mac.play_unavailable")
        }
        let home = FileManager.default.homeDirectoryForCurrentUser
        let downloads = home.appendingPathComponent("Downloads")
        let runtimeCandidates = [
            downloads.appendingPathComponent("vodka-macos-crossarch-quick-start"),
            downloads.appendingPathComponent("vodka-macos"),
            home.appendingPathComponent("Applications/VODKA Launcher.app"),
            URL(fileURLWithPath: "/Applications/VODKA Launcher.app"),
        ]
        let suggested = runtimeCandidates.first { MacPlay.runtimeRoot($0) != nil } ?? runtimeCandidates.first
        guard let runtime = chooseFolder(key: "macVodkaRuntime", title: word("mac.choose_vodka"),
                                         suggested: suggested, valid: { MacPlay.runtimeRoot($0) != nil },
                                         invalid: { path in
                                             tell("bad", MacPlay.runtimeKind(path) == .wineOnly ? "mac.wine_only" : "mac.not_vodka")
                                         }),
              let game = chooseFolder(key: "macVodkaGame", title: word("mac.choose_game"),
                                      suggested: downloads.appendingPathComponent("Scarlett"),
                                      valid: { MacPlay.game($0) != nil },
                                      invalid: { _ in tell("bad", "mac.no_game") }) else { return }

        let token = UUID()
        playPreparation = token
        playIssue = nil
        playSession = ["stage": "starting", "addr": id, "name": row.label]
        state()
        let options = playOptions
        let seed = useBaseSave ? playSeed : nil
        let selectedManaged = useBundledClient ? nil : verifiedManagedClient
        let sourceData = home.appendingPathComponent(".cache/vodka-macos/data", isDirectory: true)
        Task { [weak self] in
            guard let self else { return }
            var host: MacNUIHost?
            var errorKey = "mac.play_prepare_failed"
            defer {
                if playPreparation == token { playPreparation = nil }
                host?.stop()
            }
            do {
                let folder = try await Task.detached { () throws -> URL in
                    let fm = FileManager.default
                    let parent = try fm.url(for: .applicationSupportDirectory, in: .userDomainMask, appropriateFor: nil, create: true)
                        .appendingPathComponent("VI-MP/Play", isDirectory: true)
                    try fm.createDirectory(at: parent, withIntermediateDirectories: true, attributes: [.posixPermissions: 0o700])
                    let folder = parent.appendingPathComponent(token.uuidString, isDirectory: true)
                    let stage: ((URL) throws -> Void)? = selectedManaged.map { item in
                        { try item.copyVerifiedParts(to: $0) }
                    }
                    try MacPlay.prepare(session: folder, client: client, sourceData: sourceData, seed: seed,
                                        stageVerifiedClient: stage)
                    return folder
                }.value
                guard playPreparation == token else { return }
                errorKey = "mac.play_nui_failed"
                host = try await Task.detached {
                    try MacNUIHost.start(directory: nuiDirectory,
                                         modsDirectory: folder.appendingPathComponent("mods", isDirectory: true),
                                         logURL: folder.appendingPathComponent("nui-host.log"))
                }.value
                guard playPreparation == token else { return }
                errorKey = "mac.play_error"
                let p = try MacPlay.make(runtime: runtime, gameRoot: game, session: folder,
                                         address: id, name: MacPlay.playerName, options: options)
                host?.configure(p)
                let log = folder.appendingPathComponent("vodka.log")
                guard FileManager.default.createFile(atPath: log.path, contents: nil, attributes: [.posixPermissions: 0o600]) else {
                    throw CocoaError(.fileWriteUnknown)
                }
                let stream = try FileHandle(forWritingTo: log)
                defer { try? stream.close() }
                p.standardOutput = stream; p.standardError = stream
                p.standardInput = FileHandle.nullDevice
                try p.run()
                playFolder = folder
                playProcess = p
                playNUI = host
                reportedNUIExit = false
                host = nil
                playStarted = ProcessInfo.processInfo.systemUptime
                clientSeenAt = nil
                welcomed = false
                playTimer = Timer.scheduledTimer(withTimeInterval: 1, repeats: true) { [weak self] _ in
                    DispatchQueue.main.async { self?.checkPlay() }
                }
                state()
            } catch {
                playSession = nil
                updatePlayIssue(PlayIssue(id: id, key: errorKey))
            }
        }
    }

    private func updatePlayIssue(_ issue: PlayIssue) {
        guard playIssue != issue else { return }
        playIssue = issue
        if playProcess?.isRunning == true { playSession?["stage"] = "running" }
        state()
        tell("bad", issue.key)
    }

    private func checkPlay() {
        guard let p = playProcess, let folder = playFolder, let id = playSession?["addr"] as? String else { return }
        let now = ProcessInfo.processInfo.systemUptime
        if p.isRunning, !reportedNUIExit, playNUI?.isRunning == false {
            reportedNUIExit = true
            tell("bad", "mac.play_nui_ended")
        }
        switch MacPlay.observe(session: folder) {
        case .connected:
            welcomed = true
            if (playSession?["stage"] as? String) != "ingame" || playIssue != nil {
                playIssue = nil
                playSession?["stage"] = "ingame"
                state()
            }
        case .versionRejected(let needed):
            updatePlayIssue(PlayIssue(id: id, key: "mac.play_version_rejected", required: needed, versionProblem: true))
        case .refused:
            updatePlayIssue(PlayIssue(id: id, key: "mac.play_refused"))
        case .missingWine:
            updatePlayIssue(PlayIssue(id: id, key: "mac.play_no_wine"))
        case .runtimeCrash:
            updatePlayIssue(PlayIssue(id: id, key: "mac.play_crashed"))
        case .noClient:
            if !welcomed, let key = MacPlay.waitFailure(runtimeElapsed: now - playStarted, clientElapsed: nil) {
                updatePlayIssue(PlayIssue(id: id, key: key))
            }
        case .waiting, .deferring:
            if (playSession?["stage"] as? String) == "ingame" {
                clientSeenAt = now
                playSession?["stage"] = "starting"
                state()
            }
            if clientSeenAt == nil { clientSeenAt = now }
            if playIssue == nil, let first = clientSeenAt,
               let key = MacPlay.waitFailure(runtimeElapsed: now - playStarted, clientElapsed: now - first) {
                updatePlayIssue(PlayIssue(id: id, key: key))
            }
        }
        if !p.isRunning {
            let status = p.terminationStatus
            playTimer?.invalidate()
            playTimer = nil
            playProcess = nil
            playFolder = nil
            playSession = nil
            playNUI?.stop()
            playNUI = nil
            if playIssue == nil {
                if status == 0 && welcomed {
                    state()
                    tell("info", "mac.play_ended")
                } else {
                    let key = p.terminationReason == .uncaughtSignal || status != 0 ? "mac.play_crashed" : "mac.play_exited_early"
                    updatePlayIssue(PlayIssue(id: id, key: key))
                }
            } else { state() }
        }
    }

    private func refresh() {
        guard !fetching else { return }
        fetching = true
        Task { [self] in
            let config = URLSessionConfiguration.ephemeral
            config.timeoutIntervalForResource = 10
            var request = URLRequest(url: Masterlist.endpoint, cachePolicy: .reloadIgnoringLocalCacheData, timeoutInterval: 8)
            request.setValue("application/json", forHTTPHeaderField: "Accept")
            let session = URLSession(configuration: config)
            defer { session.finishTasksAndInvalidate() }
            do {
                let (data, response) = try await session.data(for: request)
                guard let http = response as? HTTPURLResponse, http.statusCode == 200,
                      http.url?.scheme == "https", http.url?.host == Masterlist.endpoint.host else {
                    throw URLError(.badServerResponse)
                }
                servers = try Masterlist.parse(data)
                let live = Set(servers.map(\.address))
                details = details.filter { live.contains($0.key) }
                failed = false
                tried = true
                state()
                await refreshDetails()
            } catch {
                failed = true
            }
            tried = true
            fetching = false
            state()
        }
    }

    private func refreshDetails() async {
        // Bounded parallelism; advertise the public list as soon as it is available, then enrich it.
        let candidates = servers.filter { ServerHTTP.publicIPv4($0.ip) }
        for low in stride(from: 0, to: candidates.count, by: 8) {
            await withTaskGroup(of: (ListedServer, ServerDetails?).self) { group in
                for server in candidates[low..<min(low + 8, candidates.count)] {
                    group.addTask {
                        let data = await ServerHTTP.fetch(server, .info)
                        return (server, data.flatMap { try? JSONDecoder().decode(ServerDetails.self, from: $0) })
                    }
                }
                for await (server, info) in group {
                    if let info { details[server.address] = info }
                }
            }
            state()
            await withTaskGroup(of: (String, Data?).self) { group in
                for server in candidates[low..<min(low + 8, candidates.count)] {
                    guard let version = details[server.address]?.version(.icon) else { continue }
                    let route = Art.icon.route(server, version)
                    guard !assets.has(route) else { continue }
                    group.addTask { (route, await ServerHTTP.fetch(server, .picture(.icon))) }
                }
                for await (route, data) in group {
                    if let data, Art.icon.accepts(data) { assets.cache(route, data) }
                }
            }
            state()
        }
    }

    private func pumpBanners() {
        while bannerTasks < 4, !bannerQueue.isEmpty {
            let id = bannerQueue.removeFirst()
            guard let server = servers.first(where: { $0.address == id }),
                  let version = details[id]?.version(.banner) else { bannerSet.remove(id); continue }
            bannerTasks += 1
            Task { [self] in
                if let data = await ServerHTTP.fetch(server, .picture(.banner)), Art.banner.accepts(data) {
                    assets.cache(Art.banner.route(server, version), data)
                    state()
                }
                bannerTasks -= 1
                bannerSet.remove(id)
                pumpBanners()
            }
        }
    }

    private func artURL(_ row: ListedServer?, _ info: ServerDetails?, _ kind: Art) -> Any {
        guard let row, let version = info?.version(kind) else { return NSNull() }
        let route = kind.route(row, version)
        return assets.has(route) ? route : NSNull() as Any
    }

    private func state() {
        let listed = Dictionary(uniqueKeysWithValues: servers.map { ($0.address, $0) })
        let ids = Set(listed.keys).union(manual.keys).union(favorites.keys).sorted()
        let rows: [[String: Any]] = ids.map { id in
            let row = listed[id]
            let info = details[id]
            let label = manual[id].flatMap { $0.isEmpty ? nil : $0 } ?? row?.label ?? favorites[id] ?? id
            return ["id": id, "name": label, "addr": id, "mode": info?.mode ?? "free",
                    "region": info?.region ?? "", "description": info?.description ?? "", "resources": info?.names ?? [],
                    "icon": artURL(row, info, .icon), "banner": info?.version(.banner).map { $0 as Any } ?? NSNull(),
                    "photo": artURL(row, info, .banner),
                    "public": row != nil, "listed": row != nil, "official": row?.official ?? false,
                    "locked": row?.locked ?? false, "fav": favorites[id] != nil,
                    "manual": manual[id] == nil ? NSNull() as Any : id,
                    "players": max(0, min(1000, row?.players ?? 0)),
                    "slots": max(0, min(1000, row?.maxPlayers ?? 0)),
                    "version": info?.release ?? String((row?.version ?? "").prefix(24))]
        }
        let options = playOptions
        call("state", ["servers": rows, "session": playSession.map { $0 as Any } ?? NSNull(),
                       "macPlay": supportsPlay && playClient != nil, "macSupported": supportsPlay,
                       "macBrowseOnly": supportsPlayArchitecture && !supportsPlay,
                       "macFromBundle": useBundledClient,
                       "macCanChooseSource": supportsPlay && bundledClient != nil && verifiedManagedClient != nil,
                       "macPlayIssue": playIssue.map { $0.json as Any } ?? NSNull(),
                       "macClientVersion": playClientVersion.map { $0 as Any } ?? NSNull(), "macClientUpdating": clientLoading || clientUpdating,
                       "macFPS": options.frameRate.rawValue, "macDisplay": options.display.rawValue,
                       "macMetalFX": options.useMetalFX, "macBaseSaveAvailable": playSeed != nil, "macBaseSave": useBaseSave,
                       "settings": ["language": defaults.string(forKey: "languagePreference") ?? ""],
                       "macVersion": Bundle.main.infoDictionary?["VIMPReleaseVersion"] as? String ?? "",
                       "publicList": ["open": true, "tried": tried, "count": servers.count,
                                      "errorKey": failed ? "mac.list_error" : ""]])
    }

    private func call(_ function: String, _ data: [String: Any]) {
        view.callAsyncJavaScript("window.vimp?.[method]?.(payload)", arguments: ["method": function, "payload": data],
                                 in: nil, in: .page, completionHandler: nil)
    }
}

MainActor.assumeIsolated {
    let app = NSApplication.shared
    let launcher = Launcher()
    app.delegate = launcher
    app.setActivationPolicy(.regular)
    let menu = NSMenu()
    let item = NSMenuItem()
    let applicationMenu = NSMenu()
    applicationMenu.addItem(withTitle: "Quit VI:MP", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q")
    item.submenu = applicationMenu
    menu.addItem(item)
    app.mainMenu = menu
    withExtendedLifetime(launcher) { app.run() }
}
