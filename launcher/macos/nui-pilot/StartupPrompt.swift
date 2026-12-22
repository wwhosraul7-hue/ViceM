import AppKit
import ScreenCaptureKit
import Vision

@_silgen_name("vi_same_session_descendant")
private func sameSession(_ pid: Int32, _ group: Int32, _ birth: UInt64, _ executable: UnsafePointer<CChar>) -> Int32

private enum State: String {
    case waitingAtGameStart = "waiting_at_game_start"
    case profilePicker = "profile_picker_manual"
    case unknown, blocked, unavailable, joined
}

private func classify(_ strings: [String], joined: Bool = false) -> State {
    if joined { return .joined }
    let lines = strings.map {
        $0.folding(options: [.caseInsensitive, .diacriticInsensitive], locale: Locale(identifier: "en_US_POSIX"))
            .split(whereSeparator: { $0.isWhitespace }).joined(separator: " ")
    }
    let words = " " + lines.joined(separator: " ").split(whereSeparator: { !$0.isLetter && !$0.isNumber }).joined(separator: " ") + " "
    if words.contains(" account picker ") || words.contains(" selector de perfil ") {
        return .profilePicker
    }
    let deny = ["captcha", "login", "log in", "sign in", "sign into", "account", "profile", "password", "verify",
                "permission", "authorize", "consent", "agree", "accept", "agreement", "licencia", "licence",
                "iniciar sesion", "cuenta", "perfil", "contrasena", "permiso", "autorizacion", "aceptar",
                "verification", "code", "privacidad", "privacy", "terms", "terminos", "age", "edad",
                "download", "update", "actualizacion", "error", "warning", "advertencia", "confirm"]
    if deny.contains(where: { words.contains(" " + $0 + " ") }) { return .blocked }
    let title = ["grand theft auto vi", "grand theft auto 6"]
    let prompts = ["press enter to start", "press enter to play",
                   "pulsa enter para comenzar", "presiona enter para comenzar"]
    // Both cues must be clearly recognized as complete, separate lines.
    guard lines.filter({ title.contains($0) }).count == 1,
          lines.filter({ prompts.contains($0) }).count == 1 else { return .unknown }
    return .waitingAtGameStart
}

private func inspect(_ image: CGImage) throws -> State {
    let request = VNRecognizeTextRequest()
    request.recognitionLevel = .accurate
    request.recognitionLanguages = ["en-US", "es-ES"]
    request.usesLanguageCorrection = false
    try VNImageRequestHandler(cgImage: image).perform([request])
    let strings = (request.results ?? []).compactMap { $0.topCandidates(1).first?.string }
    return classify(strings)
}

@available(macOS 14, *)
@main
private struct StartupPrompt {
    @MainActor
    static func main() async {
        let a = CommandLine.arguments
        if a.count == 2 && a[1] == "--self-test" {
            let clean = ["Grand Theft Auto VI", "Press Enter To Start"]
            precondition(classify(clean) == .waitingAtGameStart)
            precondition(classify(["Grand Theft Auto 6", "Presiona Enter para comenzar"]) == .waitingAtGameStart)
            for blocked in ["Sign in", "Password", "Select your profile", "Captcha required", "Permiso", "Confirma tu cuenta", "Accept terms"] {
                precondition(classify(clean + [blocked]) == .blocked)
            }
            precondition(classify(clean, joined: true) == .joined)
            precondition(classify(["Press Enter to continue"]) == .unknown)
            precondition(classify(["Grand Theft Auto VI", "Press Enter to continue"]) == .unknown)
            precondition(classify(["Press Enter to start"]) == .unknown)
            precondition(classify(clean + clean) == .unknown)
            precondition(classify(["ACCOUNT PICKER", "F", "PLAYER", "Shift"]) == .profilePicker)
            precondition(classify(["ACCOUNT PICKER F PLAYER Shift", "Press Enter to start"]) == .profilePicker)
            precondition(classify(["ACCOUNT PICKER", "PLAYER"]) == .profilePicker)
            precondition(classify(["SELECTOR DE PERFIL"]) == .profilePicker)
            print("PASS: title + exact start prompt, rejects generic prompts, duplicates, security and joined sessions")
            return
        }
        // Developer-only test of a supplied game fixture. Never captures the screen.
        if a.count == 3 && a[1] == "--verify-fixture" {
            let url = URL(fileURLWithPath: a[2])
            guard let src = CGImageSourceCreateWithURL(url as CFURL, nil),
                  let image = CGImageSourceCreateImageAtIndex(src, 0, nil),
                  let state = try? inspect(image) else { exit(3) }
            print(state.rawValue)
            return
        }
        guard (a.count == 7 || (a.count == 8 && a[7] == "--joined")), a[1] == "--inspect",
              let group = Int32(a[2]), group > 1, let birth = UInt64(a[3]), birth > 0, a[4].hasPrefix("/"),
              let pid = Int32(a[5]), pid > 1, let id = UInt32(a[6]), id > 0 else {
            fputs("usage: StartupPrompt --inspect GROUP BIRTH WINE_PATH PID WINDOW_ID [--joined]\n", stderr)
            exit(2)
        }
        if a.count == 8 { print(State.joined.rawValue); return }
        func attested() -> Bool {
            getpgid(pid) == group && NSWorkspace.shared.frontmostApplication?.processIdentifier == pid &&
                a[4].withCString { sameSession(pid, group, birth, $0) } == 1
        }
        // Never request a new permission, and never fall back to capturing a display.
        guard CGPreflightScreenCaptureAccess(), attested() else { print(State.unavailable.rawValue); return }
        do {
            let source = try await SCShareableContent.excludingDesktopWindows(true, onScreenWindowsOnly: true)
            let verified = source.windows.filter {
                $0.windowID == id && $0.owningApplication?.processID == pid && $0.isOnScreen &&
                $0.windowLayer == 0 && $0.frame.width >= 320 && $0.frame.height >= 200
            }
            guard verified.count == 1, let window = verified.first, attested() else {
                print(State.unavailable.rawValue); return
            }
            let filter = SCContentFilter(desktopIndependentWindow: window)
            let config = SCStreamConfiguration()
            config.showsCursor = false
            config.ignoreShadowsSingleWindow = true
            let cap = min(2, 1920 / max(window.frame.width, window.frame.height))
            config.width = Int(window.frame.width * cap)
            config.height = Int(window.frame.height * cap)
            let image = try await SCScreenshotManager.captureImage(contentFilter: filter, configuration: config)
            guard attested() else { print(State.unavailable.rawValue); return }
            let state = try inspect(image)
            // Neither the pixels nor the recognized text leave this process.
            print(attested() ? state.rawValue : State.unavailable.rawValue)
        } catch {
            print(State.unavailable.rawValue)
        }
    }
}
