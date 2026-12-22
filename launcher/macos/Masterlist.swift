import Foundation

struct ListedServer: Decodable, Identifiable, Sendable {
    let name: String
    let ip: String
    let port: Int
    let players: Int?
    let maxPlayers: Int?
    let official: Bool?
    let locked: Bool?
    let version: String?

    enum CodingKeys: String, CodingKey {
        case name, ip, port, players, official, locked, version
        case maxPlayers = "max_players"
    }

    var address: String { "\(ip):\(port)" }
    var id: String { address }
    var label: String {
        let clean = String(name.unicodeScalars.filter { !CharacterSet.controlCharacters.contains($0) })
        let trimmed = clean.trimmingCharacters(in: .whitespacesAndNewlines)
        return trimmed.isEmpty ? address : String(trimmed.prefix(64))
    }

    var isValid: Bool {
        let octets = ip.split(separator: ".", omittingEmptySubsequences: false)
        return (1...65535).contains(port) && octets.count == 4
            && octets.allSatisfy { part in
                guard let n = UInt8(part) else { return false }
                return String(n) == part
            }
    }
}

enum Masterlist {
    static let endpoint = URL(string: "https://masterlist.vimp.app/servers")!
    static let maxBytes = 2 * 1024 * 1024

    private struct Entry: Decodable {
        let server: ListedServer?
        init(from decoder: Decoder) throws {
            // A bad entry cannot hide all the other servers.
            server = try? ListedServer(from: decoder)
        }
    }

    private struct Response: Decodable { let servers: [Entry] }

    static func parse(_ data: Data) throws -> [ListedServer] {
        guard data.count <= maxBytes else { throw URLError(.dataLengthExceedsMaximum) }
        let response = try JSONDecoder().decode(Response.self, from: data)
        var seen = Set<String>()
        var valid: [ListedServer] = []
        for entry in response.servers {
            guard let server = entry.server, server.isValid, seen.insert(server.id).inserted else { continue }
            valid.append(server)
            if valid.count == 500 { break }
        }
        return valid.sorted { a, b in
            if (a.official == true) != (b.official == true) { return a.official == true }
            if (a.players ?? 0) != (b.players ?? 0) {
                return (a.players ?? 0) > (b.players ?? 0)
            }
            let order = a.label.localizedStandardCompare(b.label)
            return order == .orderedSame ? a.address < b.address : order == .orderedAscending
        }
    }
}

enum ServerAddress {
    static func make(host input: String, port suffix: String) -> String? {
        let input = input.trimmingCharacters(in: .whitespacesAndNewlines)
        let pieces = input.split(separator: ":", omittingEmptySubsequences: false)
        guard let left = pieces.first, pieces.count <= 2,
              pieces.count == 1 || suffix.isEmpty else { return nil }
        let host = left.lowercased()
        guard host.utf8.count <= 253,
              host.range(of: #"^[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?(?:\.[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?)*$"#,
                         options: .regularExpression) != nil else { return nil }
        let portText = pieces.count == 2 ? String(pieces[1]) : (suffix.isEmpty ? "7788" : suffix)
        guard portText.range(of: #"^[0-9]{1,5}$"#, options: .regularExpression) != nil,
              let port = UInt16(portText), port > 0 else { return nil }
        return "\(host):\(port)"
    }
}
