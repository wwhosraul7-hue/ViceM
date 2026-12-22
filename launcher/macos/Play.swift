import Foundation

enum MacPlay {
    static let parts = ["ViceHook.dll", "vimp.asi", "vimp.exe"]
    static let optionalParts = ["vimp_stream.dll"]
    static let playerName = "VI-MP Mac"

    enum Failure: Error { case missingRuntime, missingGame, missingClient, badAddress, unsafeData }
    enum Display: String, CaseIterable, Sendable {
        case windowed, borderless
    }
    enum FPS: String, CaseIterable, Sendable {
        case fps20 = "20", fps30 = "30", fps40 = "40", fps60 = "60"
    }
    enum RuntimeKind: Equatable { case vodka, wineOnly, unsupported }

    struct Options: Sendable {
        var useMetalFX = false
        var frameRate: FPS = .fps30
        var display: Display = .windowed
    }

    private static func file(_ url: URL) -> Bool {
        guard let v = try? url.resourceValues(forKeys: [.isRegularFileKey, .isSymbolicLinkKey]) else { return false }
        return v.isRegularFile == true && v.isSymbolicLink != true
    }

    // A validated VODKA macOS wrapper takes an explicit game path and an isolated VODKA data/mods folder.
    // Wine alone or the Windows VODKA .exe cannot substitute for that interface.
    static func runtimeRoot(_ selection: URL) -> URL? {
        let roots = ["", "Contents/Resources", "Contents/Resources/vodka-macos", "Contents/Resources/runtime"]
        return roots.map { $0.isEmpty ? selection : selection.appendingPathComponent($0, isDirectory: true) }
            .first { runner($0) != nil }
    }

    static func runtimeKind(_ selection: URL) -> RuntimeKind {
        if runtimeRoot(selection) != nil { return .vodka }
        let wine = ["wine", "wine64", "bin/wine", "bin/wine64", "Contents/Resources/wine/bin/wine64", "Contents/MacOS/wine"]
        if wine.contains(where: { FileManager.default.isExecutableFile(atPath: selection.appendingPathComponent($0).path) }) {
            return .wineOnly
        }
        return .unsupported
    }

    static func runner(_ root: URL) -> URL? {
        let script = root.appendingPathComponent("macos/run.sh")
        let bridge = root.appendingPathComponent("macos/bridge.py")
        return file(script) && FileManager.default.isExecutableFile(atPath: script.path) && file(bridge) ? script : nil
    }

    static func game(_ root: URL) -> URL? {
        let files = ["game_scarlett_master.exe", "game/game_scarlett_master.exe"]
        return files.map { root.appendingPathComponent($0) }.first {
            (try? $0.resourceValues(forKeys: [.isRegularFileKey]).isRegularFile) == true
        }
    }

    static func clientPresent(_ root: URL?) -> Bool {
        guard let root else { return false }
        return parts.allSatisfy { file(root.appendingPathComponent($0)) }
    }

    static func prepare(session: URL, client: URL, sourceData: URL, seed: URL? = nil,
                        stageVerifiedClient: ((URL) throws -> Void)? = nil) throws {
        let fm = FileManager.default
        guard clientPresent(client) else { throw Failure.missingClient }
        let mods = session.appendingPathComponent("mods", isDirectory: true)
        let data = session.appendingPathComponent("data", isDirectory: true)
        try fm.createDirectory(at: mods, withIntermediateDirectories: true, attributes: [.posixPermissions: 0o700])
        if let stageVerifiedClient {
            try stageVerifiedClient(mods)
        } else {
            for name in parts + optionalParts where file(client.appendingPathComponent(name)) {
                try fm.copyItem(at: client.appendingPathComponent(name), to: mods.appendingPathComponent(name))
            }
        }
        try fm.createDirectory(at: session.appendingPathComponent("cache", isDirectory: true),
                               withIntermediateDirectories: false, attributes: [.posixPermissions: 0o700])
        // Never let a save in a disposable session resolve back to the player's original files.
        if fm.fileExists(atPath: sourceData.path) {
            let root = try sourceData.resourceValues(forKeys: [.isDirectoryKey, .isSymbolicLinkKey])
            guard root.isDirectory == true, root.isSymbolicLink != true,
                  let entries = fm.enumerator(at: sourceData, includingPropertiesForKeys: [.isSymbolicLinkKey, .isRegularFileKey, .isDirectoryKey])
            else { throw Failure.unsafeData }
            for case let file as URL in entries {
                let v = try file.resourceValues(forKeys: [.isSymbolicLinkKey, .isRegularFileKey, .isDirectoryKey])
                guard v.isSymbolicLink != true, v.isRegularFile == true || v.isDirectory == true else { throw Failure.unsafeData }
            }
            try fm.copyItem(at: sourceData, to: data)
        } else {
            try fm.createDirectory(at: data, withIntermediateDirectories: true, attributes: [.posixPermissions: 0o700])
        }
        if let seed { try applyBaseSave(seed, data: data) }
    }

    static func applyBaseSave(_ seed: URL, data: URL) throws {
        let fm = FileManager.default
        func dirs(_ root: URL) -> [URL] {
            ((try? fm.contentsOfDirectory(at: root, includingPropertiesForKeys: [.isDirectoryKey, .isSymbolicLinkKey])) ?? [])
                .filter {
                    guard let v = try? $0.resourceValues(forKeys: [.isDirectoryKey, .isSymbolicLinkKey]) else { return false }
                    return v.isDirectory == true && v.isSymbolicLink != true
                }.sorted { $0.lastPathComponent < $1.lastPathComponent }
        }
        let saves = data.appendingPathComponent("7952987A/saves", isDirectory: true)
        let slots = dirs(saves).first.flatMap { dirs($0).first }
            ?? saves.appendingPathComponent("0009000000000001/00000000-0000-0000-0000-00007952987a", isDirectory: true)
        let slotName = #"^SARC[0-9]{4}~[0-9a-fA-F]+$"#
        let seeds = dirs(seed).filter { $0.lastPathComponent.range(of: slotName, options: .regularExpression) != nil }
        guard !seeds.isEmpty else { throw Failure.unsafeData }
        for slot in seeds {
            guard let items = fm.enumerator(at: slot, includingPropertiesForKeys: [.isSymbolicLinkKey, .isRegularFileKey, .isDirectoryKey]) else {
                throw Failure.unsafeData
            }
            for case let item as URL in items {
                let v = try item.resourceValues(forKeys: [.isSymbolicLinkKey, .isRegularFileKey, .isDirectoryKey])
                guard v.isSymbolicLink != true, v.isRegularFile == true || v.isDirectory == true else { throw Failure.unsafeData }
            }
        }
        try fm.createDirectory(at: slots, withIntermediateDirectories: true)
        // 'data' is the fresh per-launch copy, never the player's original VODKA folder.
        for old in dirs(slots) where old.lastPathComponent.range(of: slotName, options: .regularExpression) != nil {
            try fm.removeItem(at: old)
        }
        for slot in seeds { try fm.copyItem(at: slot, to: slots.appendingPathComponent(slot.lastPathComponent)) }
    }

    static func make(runtime selectedRuntime: URL, gameRoot: URL, session: URL, address: String, name: String,
                     options: Options = Options()) throws -> Process {
        guard ServerAddress.make(host: address, port: "") == address else { throw Failure.badAddress }
        guard let runtime = runtimeRoot(selectedRuntime), let script = runner(runtime) else { throw Failure.missingRuntime }
        guard let executable = game(gameRoot) else { throw Failure.missingGame }
        let p = Process()
        p.executableURL = script
        p.currentDirectoryURL = runtime
        // No shell interpolation, no credentials, and no ambient developer overrides.
        let allowed = Set(["HOME", "USER", "LOGNAME", "PATH", "LANG", "LC_ALL", "TMPDIR"])
        var env = ProcessInfo.processInfo.environment.filter { allowed.contains($0.key) }
        env["VIMP_SERVER"] = address
        env["VIMP_NAME"] = name
        env["VIMP_FREEROAM"] = "1"
        env["LARP_MACOS_DATA"] = session.appendingPathComponent("data").path
        env["LARP_MACOS_CACHE"] = session.appendingPathComponent("cache").path
        env["LARP_MODS_DIR"] = session.appendingPathComponent("mods").path
        let host = session.appendingPathComponent("mods/vimp.exe").resolvingSymlinksInPath().path
        env["VIMP_NUI_HOST"] = "Z:" + host.replacingOccurrences(of: "/", with: "\\")
        if !options.useMetalFX { env["LARP_UPSCALER"] = "off" }
        env["LARP_FRAME_GENERATION"] = "off"
        env["LARP_FRAME_RATE"] = options.frameRate.rawValue
        env["LARP_DISPLAY_MODE"] = options.display.rawValue
        env["LARP_LAZY_PIPELINES"] = "1"
        env["LARP_HDR"] = "0"
        env["LARP_SHADOW_SLABS"] = "0"
        p.environment = env
        p.arguments = [executable.path, "--", "--console", "series-s", "--", "-skipToIIS"]
        return p
    }

    enum Observation: Equatable {
        case noClient, waiting, deferring, connected, versionRejected(String?), refused, missingWine, runtimeCrash
    }

    static func release(_ input: String) -> String? {
        let version = input.hasPrefix("v") ? String(input.dropFirst()) : input
        guard version.utf8.count <= 32,
              version.range(of: #"^[0-9]+[.][0-9]+[.][0-9]+(?:-[0-9A-Za-z]+(?:[.][0-9A-Za-z]+)*)?$"#,
                            options: .regularExpression) != nil else { return nil }
        return version
    }

    private static func requiredRelease(_ reason: String) -> (matches: Bool, version: String?) {
        for prefix in ["This server runs VI:MP ", "Update VI:MP to "] where reason.hasPrefix(prefix) {
            let version = String(reason.dropFirst(prefix.count).prefix { !$0.isWhitespace && $0 != "+" })
            return (true, release(version))
        }
        return (false, nil)
    }

    private static let linePrefix = try! NSRegularExpression(
        pattern: #"^\[[0-9]{2}:[0-9]{2}(?::[0-9]{2}(?:[.][0-9]{3})?)?(?: s[0-9]+[.][0-9]{3})?\] "#)

    // Only the current session's primary local client log is read. Never put raw server text, local paths or
    // names from those logs into the web view. A version drawn there must pass release validation.
    static func inspect(clientLog: String, runtimeLog: String) -> Observation {
        var state: Observation = .noClient
        for row in clientLog.split(whereSeparator: { $0.isNewline }) {
            let line = String(row)
            guard let hit = linePrefix.firstMatch(in: line, range: NSRange(line.startIndex..., in: line)),
                  let prefix = Range(hit.range, in: line) else { continue }
            let content = String(line[prefix.upperBound...])
            if content.hasPrefix("build: vimp.asi ") && state == .noClient { state = .waiting }
            if content.hasPrefix("connecting: ") && [.noClient, .waiting, .deferring].contains(state) { state = .deferring }
            if content.hasPrefix("welcome: we are player "),
               let id = UInt16(content.dropFirst("welcome: we are player ".count)), id > 0 { state = .connected }
            if content.hasPrefix("the server has sent nothing for "), content.hasSuffix("s: joining again") {
                state = .waiting
            }
            if content.hasPrefix("refused: ") {
                let needed = requiredRelease(String(content.dropFirst("refused: ".count)))
                state = needed.matches ? .versionRejected(needed.version) : .refused
            }
        }
        if state == .noClient || state == .waiting || state == .deferring {
            let runtime = runtimeLog.lowercased()
            for line in runtime.split(whereSeparator: { $0.isNewline }) {
                if line.contains("place metalsharp-wine.app next to start vodka.command")
                    || line.contains("select crossover.app or the path to bin/wine")
                    || line.contains("wine runtime not found") || line.contains("wine executable not found")
                    || line.contains("no such file or directory") && (line.contains("/bin/wine64") || line.contains("/bin/wine")) {
                    return .missingWine
                }
                if line.contains("unhandled page fault") || line.contains("segmentation fault") || line.contains("signal 11")
                    || line.contains("exc_bad_access") { return .runtimeCrash }
            }
        }
        return state
    }

    // Do not treat a slow title screen/profile picker as a connection failure. Neither deadline presses a key,
    // disconnects, or terminates the game: a later welcome can still make the session in-game.
    static func waitFailure(runtimeElapsed: TimeInterval, clientElapsed: TimeInterval?) -> String? {
        if let clientElapsed { return clientElapsed >= 75 ? "mac.play_no_response" : nil }
        return runtimeElapsed >= 180 ? "mac.play_loading" : nil
    }

    private static func tail(_ url: URL) -> String {
        guard file(url), let handle = try? FileHandle(forReadingFrom: url) else { return "" }
        defer { try? handle.close() }
        let maxSize: UInt64 = 131072
        let end = (try? handle.seekToEnd()) ?? 0
        try? handle.seek(toOffset: end > maxSize ? end - maxSize : 0)
        let data = (try? handle.read(upToCount: Int(maxSize))) ?? Data()
        return String(decoding: data, as: UTF8.self)
    }

    static func observe(session: URL, name: String = playerName) -> Observation {
        let mods = session.appendingPathComponent("mods", isDirectory: true)
        let ascii = name.utf8.filter { (48...57).contains($0) || (65...90).contains($0) || (97...122).contains($0) || $0 == 45 || $0 == 95 }
        let name = String(decoding: ascii, as: UTF8.self)
        let chosen = name.isEmpty ? "vimp.log" : "vimp-" + name + ".log"
        let primary = mods.appendingPathComponent(chosen)
        let client = file(primary) ? primary : mods.appendingPathComponent("vimp.log")
        return inspect(clientLog: tail(client), runtimeLog: tail(session.appendingPathComponent("vodka.log")))
    }
}
