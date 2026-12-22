import Foundation

@main
struct LauncherHostTests {
    static func fail(_ label: String) -> Never {
        FileHandle.standardError.write(Data("FAIL: \(label)\n".utf8))
        exit(1)
    }

    static func main() throws {
        let dir = URL(fileURLWithPath: CommandLine.arguments[1], isDirectory: true)
        let hostPackage = dir.appendingPathComponent("nui", isDirectory: true)
        let session = dir.appendingPathComponent("test session", isDirectory: true)
        let mods = session.appendingPathComponent("mods", isDirectory: true)
        let notes = session.appendingPathComponent("pages.log")
        let fm = FileManager.default
        var checks = 0
        func check(_ condition: Bool, _ title: String) {
            guard condition else { fail(title) }
            checks += 1
            print("ok: \(title)")
        }
        func expect(_ failure: MacNUIHost.Failure, _ title: String, _ action: () throws -> MacNUIHost) {
            do {
                let host = try action()
                host.stop()
                fail(title)
            } catch let got as MacNUIHost.Failure {
                check(got == failure, title)
            } catch {
                fail("\(title): \(error)")
            }
        }

        try fm.createDirectory(at: mods, withIntermediateDirectories: true)
        expect(.missingPackage, "missing packaged helper is reported") {
            try MacNUIHost.start(directory: dir.appendingPathComponent("missing"), modsDirectory: mods, logURL: notes)
        }
        expect(.missingClient, "missing VI:MP client is reported") {
            try MacNUIHost.start(directory: hostPackage, modsDirectory: mods, logURL: notes)
        }
        for name in ["vimp.exe", "vimp.asi"] {
            try Data().write(to: mods.appendingPathComponent(name))
        }

        let host = try MacNUIHost.start(directory: hostPackage, modsDirectory: mods, logURL: notes)
        defer { host.stop() }
        check(host.isRunning, "launcher started the actual native host")
        let marker = mods.appendingPathComponent("vimp-nui-frame-trial.txt")
        check(fm.fileExists(atPath: marker.path), "launcher wrote the trial marker in the private session mods")
        check(!fm.fileExists(atPath: hostPackage.appendingPathComponent(marker.lastPathComponent).path),
              "launcher did not put the trial marker in the bundle")
        let mode = try fm.attributesOfItem(atPath: notes.path)[.posixPermissions] as? Int
        check(mode == 0o600, "page-host log is private")

        // No game is started from this fixture.
        let game = Process()
        game.environment = ["PRESERVED": "existing launcher value", "VIMP_NUI_HOST": "obsolete"]
        host.configure(game)
        guard let env = game.environment else { fail("Wine environment") }
        check(env["PRESERVED"] == "existing launcher value", "helper configuration preserves other game environment")
        check(env["VIMP_NUI_MAC"] == "0", "the VODKA bridge will not start a second host")
        check(env["VIMP_NUI_HOST"]?.hasPrefix("Z:") == true
              && env["VIMP_NUI_HOST"]?.hasSuffix("\\nui\\vimp-nui-mac.exe") == true, "Wine points to packaged x64 shim")
        check(env["VIMP_NUI_MAC_VIMP"]?.hasSuffix("\\test session\\mods\\vimp.exe") == true,
              "Wine shim forwards other commands to session vimp.exe")
        check(env["VIMP_NUI_MAC_PORT"].flatMap(UInt16.init).map { $0 > 0 } == true, "valid local port relayed to Wine")
        let token = env["VIMP_NUI_MAC_TOKEN"] ?? ""
        check(token.utf8.count == 64 && token.utf8.allSatisfy { (48...57).contains($0) || (97...102).contains($0) },
              "a random token uses the shim's lowercase hex format")
        let original = try Data(contentsOf: notes)
        check(!String(decoding: original, as: UTF8.self).contains(token), "session token is not in the host log")

        expect(.log, "existing log is not overwritten") {
            try MacNUIHost.start(directory: hostPackage, modsDirectory: mods, logURL: notes)
        }
        host.stop()
        host.stop()
        let deadline = ProcessInfo.processInfo.systemUptime + 5
        while host.isRunning && ProcessInfo.processInfo.systemUptime < deadline { Thread.sleep(forTimeInterval: 0.02) }
        check(!host.isRunning, "the launcher closes host lifetime on stop, idempotently")

        // A packaged-but-broken helper is simulated locally; don't leave a hung child behind.
        let invalid = dir.appendingPathComponent("invalid-host", isDirectory: true)
        try fm.createDirectory(at: invalid, withIntermediateDirectories: true)
        try Data().write(to: invalid.appendingPathComponent("vimp-nui-mac.exe"))
        try Data().write(to: invalid.appendingPathComponent("page.js"))
        let fake = invalid.appendingPathComponent("vimp-nui-host")
        func replaceHost(_ body: String) throws {
            try Data(("#!/bin/sh\n" + body + "\n").utf8).write(to: fake)
            try fm.setAttributes([.posixPermissions: 0o700], ofItemAtPath: fake.path)
        }
        try replaceHost("printf 'PORT 0\\n'; exit 0")
        expect(.readiness, "invalid startup port is rejected") {
            try MacNUIHost.start(directory: invalid, modsDirectory: mods, logURL: session.appendingPathComponent("bad.log"))
        }
        try replaceHost("printf 'PORT '; exec /bin/sleep 20")
        let before = ProcessInfo.processInfo.systemUptime
        expect(.readiness, "half-written startup line times out") {
            try MacNUIHost.start(directory: invalid, modsDirectory: mods,
                                 logURL: session.appendingPathComponent("timeout.log"), timeout: 0.2)
        }
        check(ProcessInfo.processInfo.systemUptime - before < 3, "timed-out helper does not wait for a full line")
        print("\(checks) launcher checks, no Wine or game process launched")
    }
}
