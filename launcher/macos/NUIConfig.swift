// Launch the bundled page host independently of the external VODKA runner.
import Darwin
import Foundation
import Security

final class MacNUIHost: @unchecked Sendable {
    enum Failure: LocalizedError {
        case missingPackage, missingClient, random, log, readiness
        var errorDescription: String? {
            switch self {
            case .missingPackage: return "The bundled macOS resource page helper is incomplete."
            case .missingClient: return "The session has no VI:MP client for the resource page helper."
            case .random: return "Could not create a private session for the macOS resource page helper."
            case .log: return "Could not create the macOS resource page helper log."
            case .readiness: return "The macOS resource page helper did not start. See its session log."
            }
        }
    }

    private let process: Process
    private let input: FileHandle
    private let wineEnvironment: [String: String]
    private let lock = NSLock()
    private var stopped = false

    private init(process: Process, input: FileHandle, wineEnvironment: [String: String]) {
        self.process = process
        self.input = input
        self.wineEnvironment = wineEnvironment
    }

    private static func regular(_ file: URL) -> Bool {
        let values = try? file.resourceValues(forKeys: [.isRegularFileKey, .isSymbolicLinkKey])
        return values?.isRegularFile == true && values?.isSymbolicLink != true
    }

    static func isAvailable(in directory: URL) -> Bool {
        let host = directory.appendingPathComponent("vimp-nui-host")
        return regular(host) && FileManager.default.isExecutableFile(atPath: host.path)
            && regular(directory.appendingPathComponent("vimp-nui-mac.exe"))
            && regular(directory.appendingPathComponent("page.js"))
    }

    // Call off the main thread. Only the disposable session's mods folder is changed.
    static func start(directory: URL, modsDirectory: URL, logURL: URL, timeout: TimeInterval = 10) throws -> MacNUIHost {
        let fm = FileManager.default
        let executable = directory.appendingPathComponent("vimp-nui-host")
        let shim = directory.appendingPathComponent("vimp-nui-mac.exe")
        let real = modsDirectory.appendingPathComponent("vimp.exe")
        guard isAvailable(in: directory) else { throw Failure.missingPackage }
        guard regular(real), regular(modsDirectory.appendingPathComponent("vimp.asi")) else { throw Failure.missingClient }

        var bytes = [UInt8](repeating: 0, count: 32)
        guard bytes.withUnsafeMutableBytes({ SecRandomCopyBytes(kSecRandomDefault, $0.count, $0.baseAddress!) }) == errSecSuccess
        else { throw Failure.random }
        let token = bytes.map { String(format: "%02x", $0) }.joined()

        // Keep this outside the original runtime and its mods. vimp.asi should not try to hook Present
        // for a helper whose picture is drawn in a separate macOS window.
        let marker = modsDirectory.appendingPathComponent("vimp-nui-frame-trial.txt")
        if !fm.fileExists(atPath: marker.path) {
            try Data("VI:MP macOS draws resource pages in a native window.\r\n".utf8).write(to: marker, options: .withoutOverwriting)
        }

        let fd = Darwin.open(logURL.path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0o600)
        guard fd >= 0 else { throw Failure.log }
        let notes = FileHandle(fileDescriptor: fd, closeOnDealloc: true)
        defer { try? notes.close() }
        let process = Process()
        let input = Pipe(), ready = Pipe()
        process.executableURL = executable
        let allowed = Set(["HOME", "TMPDIR", "USER", "LOGNAME", "LANG", "LC_ALL"])
        var env = ProcessInfo.processInfo.environment.filter { allowed.contains($0.key) }
        env["VIMP_NUI_MAC_TOKEN"] = token
        process.environment = env
        process.standardInput = input
        process.standardOutput = ready
        process.standardError = notes
        do {
            try process.run()
            let port = try readPort(ready.fileHandleForReading.fileDescriptor, timeout: timeout)
            guard process.isRunning else { throw Failure.readiness }
            // The known VODKA bridge uses this switch only for its own helper and preserves the VIMP_ values.
            func winePath(_ url: URL) -> String {
                "Z:" + url.resolvingSymlinksInPath().path.replacingOccurrences(of: "/", with: "\\")
            }
            return MacNUIHost(process: process, input: input.fileHandleForWriting, wineEnvironment: [
                "VIMP_NUI_MAC": "0",
                "VIMP_NUI_HOST": winePath(shim),
                "VIMP_NUI_MAC_PORT": String(port),
                "VIMP_NUI_MAC_TOKEN": token,
                "VIMP_NUI_MAC_VIMP": winePath(real),
            ])
        } catch {
            try? input.fileHandleForWriting.close()
            if process.isRunning { process.terminate() }
            throw error
        }
    }

    private static func readPort(_ fd: Int32, timeout: TimeInterval) throws -> UInt16 {
        let bounded = timeout.isFinite ? min(max(timeout, 0.05), 30) : 10
        let end = ProcessInfo.processInfo.systemUptime + bounded
        var line: [UInt8] = []
        while line.count < 32 {
            let remaining = end - ProcessInfo.processInfo.systemUptime
            guard remaining > 0 else { break }
            var pending = pollfd(fd: fd, events: Int16(POLLIN), revents: 0)
            let status = Darwin.poll(&pending, 1, Int32((remaining * 1000).rounded(.up)))
            if status < 0 && errno == EINTR { continue }
            guard status > 0 else { break }
            var byte: UInt8 = 0
            let size = Darwin.read(fd, &byte, 1)
            if size < 0 && errno == EINTR { continue }
            guard size == 1 else { break }
            if byte == 10 {
                let prefix = Array("PORT ".utf8)
                let digits = line.dropFirst(prefix.count)
                guard line.starts(with: prefix), !digits.isEmpty, digits.count <= 5,
                      digits.allSatisfy({ (48...57).contains($0) }),
                      let value = UInt16(String(decoding: digits, as: UTF8.self)), value != 0
                else { break }
                return value
            }
            line.append(byte)
        }
        throw Failure.readiness
    }

    // Apply to the Process after MacPlay builds its allowlisted environment and before run().
    func configure(_ game: Process) {
        var env = game.environment ?? [:]
        env.merge(wineEnvironment) { _, supplied in supplied }
        game.environment = env
    }

    var isRunning: Bool { process.isRunning }

    // The host exits on stdin EOF, including if the launcher itself disappears.
    func stop() {
        lock.lock()
        defer { lock.unlock() }
        guard !stopped else { return }
        stopped = true
        try? input.close()
    }

    deinit { stop() }
}
