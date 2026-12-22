import Foundation

// Developer trial only. There is intentionally no default launcher call site.
// No folders are searched, no Documents/Downloads/environment payloads are loaded.
enum NuiPilot {
    struct Components {
        let python: URL
        let script: URL
        let dispatcher: URL
        let host: URL
    }
    @discardableResult static func attachHiddenFixture(_ p: Process, session: URL, components c: Components, enabled: Bool) -> Bool {
        guard enabled, !p.isRunning, let executable = p.executableURL else { return false }
        let fm = FileManager.default
        func regular(_ url: URL) -> Bool {
            guard url.isFileURL, url.path.hasPrefix("/"),
                  let val = try? url.resourceValues(forKeys: [.isRegularFileKey, .isSymbolicLinkKey])
            else { return false }
            return val.isRegularFile == true && val.isSymbolicLink != true
        }
        let mods = session.appendingPathComponent("mods", isDirectory: true)
        guard [c.script,c.dispatcher,c.host,mods.appendingPathComponent("vimp.exe")].allSatisfy(regular),
              fm.isExecutableFile(atPath: c.python.path), fm.isExecutableFile(atPath: c.host.path),
              p.environment?["LARP_MODS_DIR"] == mods.path else {return false}
        let args = p.arguments ?? []
        p.arguments = ["-I", "-B", c.script.path, "--hidden-fixture", "--mods", mods.path,
                       "--dispatcher", c.dispatcher.path, "--host", c.host.path,
                       "--bounds","0","0","1280","720","--",executable.path]+args
        // Python isolated mode excludes even this script's location, so the script must
        // explicitly resolve its bundled broker.py. Neither caller cwd nor PYTHONPATH is searched.
        p.executableURL = c.python
        return true
    }
}
