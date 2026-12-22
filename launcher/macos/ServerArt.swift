import Foundation
import Network

enum Art: String, CaseIterable {
    case icon, banner

    var maxBytes: Int { self == .icon ? 64 * 1024 : 512 * 1024 }

    func accepts(_ data: Data) -> Bool {
        guard data.count >= 24, data.count <= maxBytes,
              data.prefix(8).elementsEqual([137, 80, 78, 71, 13, 10, 26, 10]),
              data[12..<16].elementsEqual([73, 72, 68, 82]) else { return false }
        func side(_ i: Int) -> UInt32 { data[i..<i + 4].reduce(0) { ($0 << 8) | UInt32($1) } }
        let w = side(16), h = side(20)
        switch self {
        case .icon: return w == h && (16...256).contains(w)
        case .banner: return (480...1920).contains(w) && (120...600).contains(h) && w >= 2 * h
        }
    }

    func route(_ target: ListedServer, _ version: String) -> String {
        "/server-\(rawValue)/\(target.address)/\(version).png"
    }
}

struct ServerDetails: Decodable, Sendable {
    let iconVersion: String?
    let bannerVersion: String?
    let resources: [String]?
    let vars: [String: String]?
    let server: String?

    func version(_ art: Art) -> String? {
        let s = art == .icon ? iconVersion : bannerVersion
        return s.flatMap {
            let bytes = $0.utf8
            return (1...32).contains(bytes.count) && bytes.allSatisfy {
                (48...57).contains($0) || (65...90).contains($0) || (97...122).contains($0)
            } ? $0 : nil
        }
    }

    static func clean(_ s: String, _ limit: Int) -> String {
        String(String(s.unicodeScalars.filter { !CharacterSet.controlCharacters.contains($0) })
            .prefix(limit)).trimmingCharacters(in: .whitespacesAndNewlines)
    }

    var description: String { Self.clean(vars?["sv_projectDesc"] ?? "", 400) }
    var names: [String] { (resources ?? []).prefix(200).map { Self.clean($0, 48) }.filter { !$0.isEmpty } }
    var release: String? { server.flatMap { $0.hasPrefix("VI:MP ") ? Self.clean(String($0.dropFirst(6)), 24) : nil } }

    private func regionCode(_ s: String) -> String {
        let code = String(s.split(whereSeparator: { $0 == "-" || $0 == "_" }).last ?? "").uppercased()
        guard code.range(of: #"^[A-Z]{2}$"#, options: .regularExpression) != nil else { return "" }
        return code == "UK" ? "GB" : code
    }

    var region: String {
        let own = regionCode(vars?["region"] ?? "")
        if !own.isEmpty { return own }
        let locale = vars?["locale"] ?? ""
        return locale.contains("-") || locale.contains("_") ? regionCode(locale) : ""
    }

    var mode: String {
        func known(_ s: String) -> String? {
            for word in s.lowercased().split(whereSeparator: { !$0.isLetter && !$0.isNumber }) {
                switch word {
                case "rp", "roleplay": return "rp"
                case "race", "races", "racing": return "races"
                case "free", "freeroam": return "free"
                default: break
                }
            }
            return nil
        }
        let gametype = Self.clean(vars?["gametype"] ?? "", 24)
        if gametype.isEmpty { return known(vars?["tags"] ?? "") ?? "free" }
        return known(gametype) ?? gametype
    }
}

enum ServerHTTP {
    enum Path {
        case info, picture(Art)
        var route: String {
            switch self {
            case .info: return "/info.json"
            case .picture(let art): return "/\(art.rawValue).png"
            }
        }
        var limit: Int {
            switch self {
            case .info: return 64 * 1024
            case .picture(let art): return art.maxBytes
            }
        }
    }

    // The public listing may not point the app at loopback, LAN or reserved address space.
    static func publicIPv4(_ ip: String) -> Bool {
        let bytes = ip.split(separator: ".", omittingEmptySubsequences: false).compactMap { UInt8($0) }
        guard bytes.count == 4, bytes.map(String.init).joined(separator: ".") == ip else { return false }
        let a = bytes[0], b = bytes[1], c = bytes[2]
        return !([0, 10, 127].contains(a) || a >= 224 || (a == 100 && (64...127).contains(b))
          || (a == 169 && b == 254) || (a == 172 && (16...31).contains(b))
          || (a == 192 && (b == 168 || (b == 0 && [0, 2].contains(c)) || (b == 88 && c == 99)))
          || (a == 198 && ([18, 19].contains(b) || (b == 51 && c == 100)))
          || (a == 203 && b == 0 && c == 113))
    }

    static func fetch(_ target: ListedServer, _ path: Path) async -> Data? {
        guard publicIPv4(target.ip), let port = UInt16(exactly: target.port),
              let endpoint = NWEndpoint.Port(rawValue: port) else { return nil }
        let request = Request(host: NWEndpoint.Host(target.ip), port: endpoint, path: path)
        return await withCheckedContinuation { request.start($0) }
    }

    static func body(_ data: Data, limit: Int) -> Data? {
        guard let split = data.range(of: Data([13, 10, 13, 10])), split.lowerBound <= 2048,
              let headers = String(data: data[..<split.lowerBound], encoding: .utf8) else { return nil }
        let lines = headers.components(separatedBy: "\r\n")
        let status = lines.first?.split(separator: " ").dropFirst().first
        guard status == "200" else { return nil }
        let lengths = lines.dropFirst().filter { $0.lowercased().hasPrefix("content-length:") }
        let content = data[split.upperBound...]
        guard lengths.count == 1, let expected = Int(lengths[0].dropFirst(15).trimmingCharacters(in: .whitespaces)),
              expected > 0, expected == content.count, expected <= limit else { return nil }
        return Data(content)
    }

    // Same fixed, bounded TCP HTTP request as the Windows launcher. No redirects, cookies or credentials.
    private final class Request: @unchecked Sendable {
        let line: Data
        let limit: Int
        let connection: NWConnection
        let queue = DispatchQueue(label: "app.vimp.server-art")
        var answer = Data()
        var waiting: CheckedContinuation<Data?, Never>?

        init(host: NWEndpoint.Host, port: NWEndpoint.Port, path: Path) {
            line = Data("GET \(path.route) HTTP/1.0\r\nHost: vimp\r\nConnection: close\r\n\r\n".utf8)
            limit = path.limit
            connection = NWConnection(host: host, port: port, using: .tcp)
        }

        func start(_ waiter: CheckedContinuation<Data?, Never>) {
            queue.async {
                self.waiting = waiter
                self.connection.stateUpdateHandler = { state in
                    switch state {
                    case .ready:
                        self.connection.send(content: self.line, completion: .contentProcessed { error in
                            if error == nil { self.read() } else { self.finish(nil) }
                        })
                    case .failed, .cancelled: self.finish(nil)
                    default: break
                    }
                }
                self.connection.start(queue: self.queue)
                self.queue.asyncAfter(deadline: .now() + 2) { self.finish(nil) }
            }
        }

        func read() {
            connection.receive(minimumIncompleteLength: 1, maximumLength: 16 * 1024) { data, _, done, error in
                guard self.waiting != nil else { return }
                if let data { self.answer.append(data) }
                guard error == nil, self.answer.count <= self.limit + 2052 else { self.finish(nil); return }
                if done { self.finish(ServerHTTP.body(self.answer, limit: self.limit)) } else { self.read() }
            }
        }

        func finish(_ bytes: Data?) {
            guard let waiter = waiting else { return }
            waiting = nil
            connection.stateUpdateHandler = nil
            connection.cancel()
            waiter.resume(returning: bytes)
        }
    }
}
