import CryptoKit
import Foundation
import zlib

private let api = "https://api.github.com/repos/VI-MP/VI-MP/releases"

private func check(_ value: Bool, _ what: String) {
    if !value { fatalError(what) }
}

@MainActor private func rejects(_ reason: ClientUpdater.Failure, _ action: () async throws -> Void) async throws {
    do {
        try await action()
        fatalError("expected \(reason)")
    } catch let error as ClientUpdater.Failure {
        check(error == reason, "expected \(reason), got \(error)")
    }
}

private func sha(_ data: Data) -> String {
    SHA256.hash(data: data).map { String(format: "%02x", $0) }.joined()
}

private extension Data {
    mutating func l16(_ n: Int) { for s in [0, 8] { append(UInt8(truncatingIfNeeded: n >> s)) } }
    mutating func l32(_ n: Int) { for s in [0, 8, 16, 24] { append(UInt8(truncatingIfNeeded: n >> s)) } }
}

private func samplePE(_ byte: UInt8 = 0) -> Data {
    var pe = Data(count: 96)
    pe[0] = 0x4d; pe[1] = 0x5a; pe[60] = 64
    pe[64] = 0x50; pe[65] = 0x45; pe[68] = 0x64; pe[69] = 0x86
    pe[88] = 0x0b; pe[89] = 0x02; pe[95] = byte
    return pe
}

private struct ZipMember {
    let name: String
    var data = samplePE()
    var mode = 0x81a4     // regular file, 0644
    var deflate = false
    var descriptor = false
    var fakeSize: Int?
    var corruptCRC = false
}

private func zipFixture(_ entries: [ZipMember]) -> Data {
    var bytes = Data(), central = Data()
    for e in entries {
        let name = Data(e.name.utf8)
        var packed = e.data
        if e.deflate {
            // A raw DEFLATE stream containing one uncompressed last block.
            packed = Data([0x01])
            packed.l16(e.data.count); packed.l16(~e.data.count)
            packed.append(e.data)
        }
        let offset = bytes.count, size = e.fakeSize ?? e.data.count, method = e.deflate ? 8 : 0
        let crc = e.data.withUnsafeBytes { raw in
            Int(crc32(0, raw.bindMemory(to: UInt8.self).baseAddress, uInt(raw.count)))
        } ^ (e.corruptCRC ? 1 : 0)
        let flags = 0x800 | (e.descriptor ? 8 : 0)
        bytes.l32(0x04034b50); bytes.l16(20); bytes.l16(flags); bytes.l16(method); bytes.l32(0)
        bytes.l32(e.descriptor ? 0 : crc); bytes.l32(e.descriptor ? 0 : packed.count); bytes.l32(e.descriptor ? 0 : size)
        bytes.l16(name.count); bytes.l16(0); bytes.append(name); bytes.append(packed)
        if e.descriptor { bytes.l32(0x08074b50); bytes.l32(crc); bytes.l32(packed.count); bytes.l32(size) }
        central.l32(0x02014b50); central.l16(0x0314); central.l16(20); central.l16(flags); central.l16(method); central.l32(0)
        central.l32(crc); central.l32(packed.count); central.l32(size)
        central.l16(name.count); central.l16(0); central.l16(0); central.l16(0); central.l16(0)
        central.l32(e.mode << 16); central.l32(offset); central.append(name)
    }
    let offset = bytes.count
    bytes.append(central); bytes.l32(0x06054b50); bytes.l16(0); bytes.l16(0)
    bytes.l16(entries.count); bytes.l16(entries.count); bytes.l32(central.count); bytes.l32(offset); bytes.l16(0)
    return bytes
}

private func parts(_ prefix: String = "", byte: UInt8 = 0) -> [ZipMember] {
    [
        ZipMember(name: prefix + "ViceHook.dll", data: samplePE(byte), deflate: true, descriptor: true),
        ZipMember(name: prefix + "vimp.asi", data: samplePE(byte)),
        ZipMember(name: prefix + "vimp.exe", data: samplePE(byte), deflate: true),
    ]
}

private actor FetchFixture {
    private var payloads: [String: Data] = [:]
    private var requested: [String] = []

    func set(_ url: String, _ data: Data) { payloads[url] = data }
    func requests() -> [String] { requested }

    func fetch(_ url: URL, _ file: URL, _ limit: Int64) throws {
        let key = url.absoluteString
        requested.append(key)
        guard let data = payloads[key] else { throw ClientUpdater.Failure.http(404) }
        guard data.count <= limit else { throw ClientUpdater.Failure.tooLarge }
        try data.write(to: file, options: .withoutOverwriting)
    }

    func release(_ version: String, _ zip: Data, draft: Bool = false, prerelease: Bool = false,
                 listed: String? = nil, apiDigest: String? = nil, duplicate: Bool = false,
                 address: String? = nil, signedParts: [String: String] = [:]) throws -> Data {
        let tag = "v" + version
        let name = "VI-MP-\(tag)-windows-x64.zip"
        let base = "https://github.com/VI-MP/VI-MP/releases/download/\(tag)/"
        let zipURL = address ?? base + name, sumsURL = base + "SHA256SUMS.txt"
        var sums = "\u{feff}\(listed ?? sha(zip))  \(name)\r\n\r\nFiles in the zip:\r\n"
        if duplicate { sums += "\(sha(zip))  \(name)\r\n" }
        for (part, hash) in signedParts { sums += "\(hash)  \(part)\r\n" }
        let sumsData = Data(sums.utf8)
        var asset: [String: Any] = ["name": name, "browser_download_url": zipURL, "size": zip.count]
        if let apiDigest { asset["digest"] = "sha256:" + apiDigest }
        let raw = try JSONSerialization.data(withJSONObject: [
            "tag_name": tag, "draft": draft, "prerelease": prerelease,
            "assets": [asset, ["name": "SHA256SUMS.txt", "browser_download_url": sumsURL, "size": sumsData.count,
                               "digest": "sha256:" + sha(sumsData)]],
        ])
        payloads[api + "/tags/" + tag] = raw
        payloads[zipURL] = zip; payloads[sumsURL] = sumsData
        return raw
    }

    func list(_ releases: [Data]) throws {
        let rows = try releases.map { try JSONSerialization.jsonObject(with: $0) }
        payloads[api + "?per_page=30"] = try JSONSerialization.data(withJSONObject: rows)
    }
}

@main private enum ClientUpdaterTests {
    static func main() async throws {
        let fm = FileManager.default
        let tmp = fm.temporaryDirectory.appendingPathComponent("vimp-updater-tests-" + UUID().uuidString)
        try fm.createDirectory(at: tmp, withIntermediateDirectories: false)
        defer { try? fm.removeItem(at: tmp) }
        let root = tmp.appendingPathComponent("VI-MP/Client")
        let files = FetchFixture()
        let updater = ClientUpdater(root: root, fetch: { try await files.fetch($0, $1, $2) })
        let firstZip = zipFixture(parts("VI-MP-v1.2.3-windows-x64/", byte: 1))
        let secondZip = zipFixture(parts(byte: 2) + [ZipMember(name: "vimp_stream.dll", data: samplePE(2))])
        let stable = try await files.release("1.2.3", firstZip, apiDigest: sha(firstZip))
        await files.set(api + "/latest", stable)
        let beta9 = try await files.release("1.2.4-beta.9", zipFixture(parts()), prerelease: true)
        let beta10 = try await files.release("1.2.4-beta.10", secondZip, prerelease: true)
        let draft = try await files.release("9.0.0", zipFixture(parts()), draft: true)
        try await files.list([beta9, stable, beta10, draft])

        let stableOffer = try await updater.check(channel: .stable, currentVersion: "1.2.0")!
        let newestBeta = try await updater.check(channel: .beta)!
        check(stableOffer.version == "1.2.3", "stable uses the latest release, not a beta")
        check(newestBeta.version == "1.2.4-beta.10", "numeric prerelease order")
        check(try await updater.check(channel: .stable, currentVersion: "1.2.4-beta.10") == nil, "ordinary checks cannot downgrade")
        check(try await updater.find(version: "v1.2.3")?.version == "1.2.3", "exact version selection can choose stable")
        check(try await updater.find(version: "2.0.0") == nil, "missing exact version")
        try await rejects(.badRelease) { _ = try await updater.find(version: "") }
        let before = await files.requests()
        try await rejects(.notConfirmed) { _ = try await updater.install(stableOffer, confirmed: false) }
        check(await files.requests() == before, "no assets downloaded without confirmation")
        check(!fm.fileExists(atPath: root.path), "neither checks nor rejected installs write managed storage")
        check(before.allSatisfy { $0.hasPrefix(api) }, "check contacts only the release API")
        let first = try await updater.install(stableOffer, confirmed: true)
        check(try Data(contentsOf: first.directory.appendingPathComponent("ViceHook.dll")) == samplePE(1), "verified deflate + data descriptor")
        let sessionOne = tmp.appendingPathComponent("session-one")
        try fm.createDirectory(at: sessionOne, withIntermediateDirectories: false)
        try samplePE(99).write(to: first.directory.appendingPathComponent("vimp_stream.dll"))
        try first.copyVerifiedParts(to: sessionOne)
        check(!fm.fileExists(atPath: sessionOne.appendingPathComponent("vimp_stream.dll").path),
              "an optional file added after verification cannot reach the next session")
        check(try Data(contentsOf: sessionOne.appendingPathComponent("vimp.asi")) == samplePE(1), "verified bytes staged")
        let second = try await updater.install(newestBeta, confirmed: true)
        check(try Data(contentsOf: second.directory.appendingPathComponent("vimp_stream.dll")) == samplePE(2), "optional verified module retained")
        check(try await updater.current()?.version == second.version, "new pointer published")
        let reopened = ClientUpdater(root: root, fetch: { try await files.fetch($0, $1, $2) })
        check(await reopened.canRollback(), "rollback survives app relaunch")
        check(await reopened.rollbackCandidate()?.directory == first.directory, "the UI can display the actual rollback target")
        check(try await reopened.rollback()?.directory == first.directory, "rollback returns old verified binaries")
        check(try await reopened.rollback()?.directory == second.directory, "rollback retained the alternate, too")
        check(fm.fileExists(atPath: first.directory.path) && fm.fileExists(atPath: second.directory.path), "no usable install was discarded")
        try Data("wrong locally edited file".utf8).write(to: second.directory.appendingPathComponent("vimp.asi"), options: .atomic)
        let sessionTwo = tmp.appendingPathComponent("session-two")
        try fm.createDirectory(at: sessionTwo, withIntermediateDirectories: false)
        try await rejects(.invalidClient) { try second.copyVerifiedParts(to: sessionTwo) }
        check(!fm.fileExists(atPath: sessionTwo.appendingPathComponent("vimp.asi").path), "a modified binary is never copied")
        check(try await reopened.current()?.directory == first.directory, "corrupt active install falls back rather than starting it")

        let good = zipFixture(parts())
        _ = try await files.release("1.3.0", good, listed: String(repeating: "0", count: 64))
        let badHash = try await updater.find(version: "1.3.0")!
        try await rejects(.hashMismatch) { _ = try await updater.install(badHash, confirmed: true) }
        _ = try await files.release("1.3.1", good, apiDigest: String(repeating: "0", count: 64))
        let conflict = try await updater.find(version: "1.3.1")!, requestsBeforeConflict = await files.requests().count
        try await rejects(.hashMismatch) { _ = try await updater.install(conflict, confirmed: true) }
        check(await files.requests().count == requestsBeforeConflict + 1, "conflicting published hashes stop before archive download")
        _ = try await files.release("1.3.2", good, duplicate: true)
        let duplicate = try await updater.find(version: "1.3.2")!
        try await rejects(.invalidChecksums) { _ = try await updater.install(duplicate, confirmed: true) }
        _ = try await files.release("1.3.3", good, address: "https://github.com/someone/other/releases/download/v1.3.3/client.zip")
        try await rejects(.unsafeURL) { _ = try await updater.find(version: "1.3.3") }
        _ = try await files.release("1.3.4", good, signedParts: ["vimp.asi": String(repeating: "0", count: 64)])
        let badPart = try await updater.find(version: "1.3.4")!
        try await rejects(.hashMismatch) { _ = try await updater.install(badPart, confirmed: true) }

        let cases: [([ZipMember], ClientUpdater.Failure)] = [
            (parts() + [ZipMember(name: "../outside")], .unsafeArchive),
            (parts() + [ZipMember(name: "sidecar", mode: 0xa1ff)], .unsafeArchive),
            (parts() + [ZipMember(name: "VIMP.EXE")], .unsafeArchive),
            (parts() + [ZipMember(name: "/absolute")], .unsafeArchive),
            (parts() + [ZipMember(name: #"drive\backslash"#)], .unsafeArchive),
            (parts() + [ZipMember(name: "big", fakeSize: 512 * 1024 * 1024)], .tooLarge),
            (parts("VI-MP-v0.9.0-windows-x64/"), .invalidClient),
            (Array(parts().dropLast()), .invalidClient),
            ([ZipMember(name: "ViceHook.dll", corruptCRC: true)] + Array(parts().dropFirst()), .unsafeArchive),
            ([ZipMember(name: "ViceHook.dll", data: Data("not a PE file".utf8))] + Array(parts().dropFirst()), .invalidClient),
        ]
        for (i, row) in cases.enumerated() {
            let v = "1.4.\(i)"
            _ = try await files.release(v, zipFixture(row.0))
            let offer = try await updater.find(version: v)!
            try await rejects(row.1) { _ = try await updater.install(offer, confirmed: true) }
            check(try await updater.current()?.directory == first.directory, "bad update never replaced the previously usable payload")
        }
        check(!fm.fileExists(atPath: tmp.appendingPathComponent("outside").path), "archive paths never escape")
        let shipped = URL(string: "https://github.com/VI-MP/VI-MP/releases/download/v1.2.3/VI-MP-v1.2.3-windows-x64.zip")!
        check(ClientReleaseURL.allowed(URL(string: "https://release-assets.githubusercontent.com/a?temporary=token")!, from: shipped), "official CDN redirect")
        check(!ClientReleaseURL.allowed(URL(string: "https://release-assets.githubusercontent.com.evil.invalid/a")!, from: shipped), "host suffix does not grant trust")
        check(!ClientReleaseURL.allowed(URL(string: "http://release-assets.githubusercontent.com/a")!, from: shipped), "HTTP redirect blocked")
        check(!ClientReleaseURL.allowed(URL(string: "https://username@release-assets.githubusercontent.com/a")!, from: shipped), "credential redirect blocked")
        check(!ClientReleaseURL.allowed(URL(string: "https://release-assets.githubusercontent.com/a")!, from: URL(string: api + "/latest")!), "API origin cannot redirect even to a CDN")

        let shadow = tmp.appendingPathComponent("real-client")
        try fm.createDirectory(at: shadow, withIntermediateDirectories: false)
        let link = tmp.appendingPathComponent("link")
        try fm.createSymbolicLink(at: link, withDestinationURL: shadow)
        let wrongRoot = ClientUpdater(root: link, fetch: { try await files.fetch($0, $1, $2) })
        try await rejects(.unsafeStorage) { _ = try await wrongRoot.install(stableOffer, confirmed: true) }
        check(try fm.contentsOfDirectory(atPath: shadow.path).isEmpty, "never writes through a symlinked install root")
        print("ClientUpdater: offline release, authorization, ZIP, integrity, rollback and URL policy checks passed")
    }
}
