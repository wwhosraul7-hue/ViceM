import Foundation

@main
struct MasterlistTests {
    static func main() throws {
        let fixture = #"""
        {"servers":[
            {"name":"Busy","ip":"198.51.100.2","port":7788,"players":20},
            {"name":"Official","ip":"203.0.113.7","port":7790,"players":1,"max_players":64,"official":true,"locked":true},
            {"name":"duplicate","ip":"203.0.113.7","port":7790,"players":100},
            {"name":"Bad IP","ip":"127.0.0.01","port":7788},
            {"name":"Bad port","ip":"127.0.0.1","port":65536},
            {"name":"Bad type","ip":"127.0.0.1","port":"7788"},
            null,
            {"name":"\u0000  ","ip":"192.0.2.1","port":7788,"max_players":null}
        ]}
        """#
        let result = try Masterlist.parse(Data(fixture.utf8))
        precondition(result.map(\.label) == ["Official", "Busy", "192.0.2.1:7788"])
        precondition(result.first?.maxPlayers == 64 && result.first?.locked == true)
        let empty = try Masterlist.parse(Data(#"{"servers":[]}"#.utf8))
        precondition(empty.isEmpty)
        precondition((try? Masterlist.parse(Data(#"{"error":"down"}"#.utf8))) == nil)
        precondition((try? Masterlist.parse(Data(repeating: 32, count: Masterlist.maxBytes + 1))) == nil)
        let many: [[String: Any]] = (1...510).map { ["name": "Server", "ip": "192.0.2.1", "port": $0] }
        let capped = try Masterlist.parse(JSONSerialization.data(withJSONObject: ["servers": many]))
        precondition(capped.count == 500)
        precondition(ServerAddress.make(host: "Play.example.com", port: "") == "play.example.com:7788")
        precondition(ServerAddress.make(host: "127.0.0.1:7991", port: "") == "127.0.0.1:7991")
        precondition(ServerAddress.make(host: "play.example.com", port: "65536") == nil)
        precondition(ServerAddress.make(host: "https://example.com", port: "") == nil)
        precondition(ServerAddress.make(host: "example.com:7788", port: "7990") == nil)
        precondition(ServerHTTP.publicIPv4("8.8.4.4"))
        for ip in ["127.0.0.1", "169.254.169.254", "192.168.1.1", "100.64.1.1", "203.0.113.1", "224.0.0.1", "8.8..4.4"] {
            precondition(!ServerHTTP.publicIPv4(ip))
        }
        let complete = Data("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}".utf8)
        precondition(ServerHTTP.body(complete, limit: 64) == Data("{}".utf8))
        precondition(ServerHTTP.body(complete.dropLast(), limit: 64) == nil)
        precondition(ServerHTTP.body(complete, limit: 1) == nil)
        let redirect = Data("HTTP/1.1 302 Found\r\nContent-Length: 2\r\n\r\n{}".utf8)
        precondition(ServerHTTP.body(redirect, limit: 64) == nil)
        func pngHeader(_ w: UInt32, _ h: UInt32) -> Data {
            var bytes: [UInt8] = [137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82]
            for n in [w, h] { bytes += [24,16,8,0].map { UInt8(truncatingIfNeeded: n >> $0) } }
            return Data(bytes)
        }
        precondition(Art.icon.accepts(pngHeader(96, 96)))
        precondition(Art.banner.accepts(pngHeader(1280, 400)))
        precondition(!Art.icon.accepts(pngHeader(1280, 400)))
        precondition(!Art.banner.accepts(pngHeader(1920, 700)))
        let info = try JSONDecoder().decode(ServerDetails.self, from: Data(#"{"iconVersion":"ab12","bannerVersion":"../bad","vars":{"locale":"en-GB","gametype":"Roleplay"}}"#.utf8))
        precondition(info.version(.icon) == "ab12" && info.version(.banner) == nil && info.region == "GB" && info.mode == "rp")
        print("macOS masterlist, address, HTTP and picture checks passed")
    }
}
