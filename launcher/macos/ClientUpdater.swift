import CryptoKit
import Darwin
import Foundation
import zlib

/// The Windows runtime used by VODKA, not the native launcher app. Downloads are never automatic.
actor ClientUpdater {
    enum Channel: String, Sendable { case stable, beta }

    struct Offer: Sendable {
        let version: String
        let archiveBytes: Int64
        fileprivate let archive: Asset
        fileprivate let sums: Asset
    }

    struct Installation: Sendable {
        let version: String
        let directory: URL
        fileprivate let files: [String: String]

        /// Recheck the bytes that will be launched, not just the source paths checked at app startup.
        /// Only assets in this verified installation's manifest may reach a fresh VODKA session.
        func copyVerifiedParts(to destination: URL) throws {
            try Disk.directory(directory, create: false)
            try Disk.directory(destination, create: false)
            for (name, expected) in files.sorted(by: { $0.key < $1.key }) {
                try Task.checkCancellation()
                let data = try Disk.data(directory.appendingPathComponent(name), limit: ClientZIP.maxFile)
                guard Digest.hash(data) == expected else { throw Failure.invalidClient }
                try data.write(to: destination.appendingPathComponent(name), options: .withoutOverwriting)
            }
        }
    }

    enum Failure: LocalizedError, Equatable {
        case notConfirmed, busy, noRelease, badRelease, unsafeURL, tooLarge, http(Int), invalidChecksums
        case hashMismatch, unsafeArchive, invalidClient, unsafeStorage

        var errorDescription: String? {
            switch self {
            case .notConfirmed: return "Client download was not confirmed."
            case .busy: return "Another client change is in progress."
            case .noRelease: return "This release does not contain an official VI:MP Windows client and checksum file."
            case .badRelease: return "The release metadata or version does not match."
            case .unsafeURL: return "The release pointed outside VI:MP's official GitHub downloads."
            case .tooLarge: return "A release file exceeded the download or extraction limit."
            case .http(let status): return "GitHub returned HTTP \(status)."
            case .invalidChecksums: return "The release has no unambiguous SHA-256 checksum for this client."
            case .hashMismatch: return "A download did not match its published SHA-256 checksum."
            case .unsafeArchive: return "The verified ZIP has an unsupported or unsafe file layout."
            case .invalidClient: return "The client is missing a required Windows binary or an installed file no longer matches."
            case .unsafeStorage: return "The managed client folder has an unexpected layout."
            }
        }
    }

    private static let api = "https://api.github.com/repos/VI-MP/VI-MP/releases"
    private static let binaryNames = ["ViceHook.dll", "vimp.asi", "vimp.exe"]
    private static let optionalNames = ["vimp_stream.dll"]
    private static let maxZip: Int64 = 512 * 1024 * 1024
    private static let maxSums: Int64 = 16 * 1024 * 1024
    private static let maxAPI: Int64 = 8 * 1024 * 1024
    typealias Fetch = @Sendable (URL, URL, Int64) async throws -> Void

    private let root: URL
    private let fetch: Fetch
    private var changing = false

    init() {
        root = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
            .appendingPathComponent("VI-MP/ManagedClient", isDirectory: true)
        fetch = { try await ReleaseDownload.fetch($0, to: $1, limit: $2) }
    }

    /// Explicit dependency injection for fixture tests; the app never accepts a network override.
    init(root: URL, fetch: @escaping Fetch) {
        self.root = root
        self.fetch = fetch
    }

    /// A check reads release metadata only. The active client's version wins over the bundled default.
    func check(channel: Channel, currentVersion: String? = nil) async throws -> Offer? {
        let installed = try current()?.version ?? currentVersion
        let local = try installed.map { try Version($0) }
        switch channel {
        case .stable:
            let release: Release = try await metadata("/latest")
            let v = try Version(release.tag)
            guard !release.draft, !release.prerelease, v.pre.isEmpty, release.tag == "v" + v.text else { throw Failure.badRelease }
            if let local, v <= local { return nil }
            return try Self.offer(release, version: v)
        case .beta:
            let releases: [Release] = try await metadata("?per_page=30")
            let eligible = releases.compactMap { release -> (Version, Release)? in
                guard !release.draft, let v = try? Version(release.tag), release.tag == "v" + v.text,
                      release.prerelease == !v.pre.isEmpty else { return nil }
                return (v, release)
            }
            guard let (v, release) = eligible.max(by: { $0.0 < $1.0 }) else { return nil }
            if let local, v <= local { return nil }
            return try Self.offer(release, version: v)
        }
    }

    /// Explicit version selection is the only check that can offer an older payload.
    func find(version: String) async throws -> Offer? {
        let v = try Version(version)
        let release: Release
        do { release = try await metadata("/tags/v" + v.text) }
        catch Failure.http(404) { return nil }
        guard release.tag == "v" + v.text, !release.draft, release.prerelease == !v.pre.isEmpty else { throw Failure.badRelease }
        return try Self.offer(release, version: v)
    }

    private func metadata<T: Decodable>(_ suffix: String) async throws -> T {
        guard let url = URL(string: Self.api + suffix) else { throw Failure.unsafeURL }
        let tmp = try Scratch.make(in: FileManager.default.temporaryDirectory)
        defer { try? FileManager.default.removeItem(at: tmp) }
        let file = tmp.appendingPathComponent("release.json")
        try await fetch(url, file, Self.maxAPI)
        try Task.checkCancellation()
        return try JSONDecoder().decode(T.self, from: Disk.data(file, limit: Self.maxAPI))
    }

    fileprivate struct Asset: Decodable, Sendable {
        let name: String
        let address: URL
        let size: Int64
        let digest: String?
        enum CodingKeys: String, CodingKey { case name, size, digest; case address = "browser_download_url" }
    }

    private struct Release: Decodable {
        let tag: String
        let draft: Bool
        let prerelease: Bool
        let assets: [Asset]
        enum CodingKeys: String, CodingKey { case draft, prerelease, assets; case tag = "tag_name" }
    }

    private static func offer(_ release: Release, version: Version) throws -> Offer {
        let zip = "VI-MP-v\(version.text)-windows-x64.zip"
        func only(_ name: String, limit: Int64) throws -> Asset {
            let matching = release.assets.filter { $0.name == name }
            guard !matching.isEmpty else { throw Failure.noRelease }
            guard matching.count == 1, let item = matching.first, item.size > 0 else { throw Failure.badRelease }
            guard item.size <= limit else { throw Failure.tooLarge }
            let expected = "https://github.com/VI-MP/VI-MP/releases/download/\(release.tag)/\(name)"
            guard item.address.absoluteString == expected else { throw Failure.unsafeURL }
            if let digest = item.digest { _ = try Digest.github(digest) }
            return item
        }
        let archive = try only(zip, limit: maxZip)
        return try Offer(version: version.text, archiveBytes: archive.size, archive: archive, sums: only("SHA256SUMS.txt", limit: maxSums))
    }

    func current() throws -> Installation? {
        let index = try readIndex()
        if let record = index.current, let result = try? validate(record) { return result }
        if let record = index.previous, let result = try? validate(record) { return result }
        if index.current != nil || index.previous != nil { throw Failure.invalidClient }
        return nil
    }

    func rollbackCandidate() -> Installation? {
        guard let index = try? readIndex(), let previous = index.previous else { return nil }
        return try? validate(previous)
    }

    func canRollback() -> Bool { rollbackCandidate() != nil }

    @discardableResult
    func rollback() throws -> Installation? {
        guard !changing else { throw Failure.busy }
        let index = try readIndex()
        guard let previous = index.previous else { return nil }
        let restored = try validate(previous)
        // Keep the newer install available too, unless it has since become unusable.
        let keep = index.current.flatMap { (try? validate($0)) == nil ? nil : $0 }
        try writeIndex(Index(current: previous, previous: keep))
        return restored
    }

    @discardableResult
    func install(_ offer: Offer, confirmed: Bool) async throws -> Installation {
        guard confirmed else { throw Failure.notConfirmed }
        guard !changing else { throw Failure.busy }
        changing = true
        defer { changing = false }
        try Task.checkCancellation()

        let index = try readIndex()
        let previous = [index.current, index.previous].compactMap { $0 }.first { (try? validate($0)) != nil }
        try Disk.directory(root.deletingLastPathComponent(), create: true)
        try Disk.directory(root, create: true)
        try Disk.directory(payloads, create: true)
        let staging = try Scratch.make(in: root)
        defer { try? FileManager.default.removeItem(at: staging) }

        let sumsFile = staging.appendingPathComponent("SHA256SUMS.txt")
        try await fetch(offer.sums.address, sumsFile, offer.sums.size)
        try Task.checkCancellation()
        let sums = try Disk.data(sumsFile, limit: offer.sums.size, exact: true)
        if let published = offer.sums.digest, try Digest.github(published) != Digest.hash(sums) { throw Failure.hashMismatch }
        let relevant = Set([offer.archive.name] + Self.binaryNames + Self.optionalNames)
        let listed = try Digest.listed(relevant, in: sums)
        guard let expected = listed[offer.archive.name] else { throw Failure.invalidChecksums }
        if let published = offer.archive.digest, try Digest.github(published) != expected { throw Failure.hashMismatch }

        let zipFile = staging.appendingPathComponent("client.zip")
        try await fetch(offer.archive.address, zipFile, offer.archive.size)
        try Task.checkCancellation()
        let zip = try Disk.data(zipFile, limit: offer.archive.size, exact: true)
        guard Digest.hash(zip) == expected else { throw Failure.hashMismatch }
        let folder = staging.appendingPathComponent("payload", isDirectory: true)
        try Disk.directory(folder, create: true)
        let record = try stage(zip, offer: offer, folder: folder, published: listed)

        // The files have all been verified. One rename of the pointer publishes the new version;
        // the previous directory is never renamed, overwritten or deleted.
        try Task.checkCancellation()
        try FileManager.default.moveItem(at: folder, to: payloads.appendingPathComponent(record.id, isDirectory: true))
        let result = try validate(record)
        try writeIndex(Index(current: record, previous: previous))
        return result
    }

    private struct Record: Codable {
        let id: String
        let version: String
        let files: [String: String]
    }
    private struct Index: Codable {
        let current: Record?
        let previous: Record?
    }
    private var payloads: URL { root.appendingPathComponent("payloads", isDirectory: true) }
    private var indexFile: URL { root.appendingPathComponent("index.json") }

    private func readIndex() throws -> Index {
        guard try Disk.exists(root) else { return Index(current: nil, previous: nil) }
        try Disk.directory(root.deletingLastPathComponent(), create: false)
        try Disk.directory(root, create: false)
        guard try Disk.exists(indexFile) else { return Index(current: nil, previous: nil) }
        return try JSONDecoder().decode(Index.self, from: Disk.data(indexFile, limit: 32 * 1024))
    }

    private func writeIndex(_ index: Index) throws {
        try Disk.directory(root, create: false)
        if try Disk.exists(indexFile) { _ = try Disk.fileSize(indexFile, limit: 32 * 1024) }
        try JSONEncoder().encode(index).write(to: indexFile, options: .atomic)
    }

    private func stage(_ zip: Data, offer: Offer, folder: URL, published: [String: String]) throws -> Record {
        let archive = try ClientZIP(zip)
        let prefix = String(offer.archive.name.dropLast(4)) + "/"
        let names = Self.binaryNames + Self.optionalNames
        let hasRoot = names.contains { archive.files[$0] != nil }
        let hasPrefix = names.contains { archive.files[prefix + $0] != nil }
        guard hasRoot != hasPrefix else { throw Failure.invalidClient }
        var hashes: [String: String] = [:]
        for name in names {
            try Task.checkCancellation()
            let path = hasRoot ? name : prefix + name
            guard let entry = archive.files[path] else {
                if Self.optionalNames.contains(name), published[name] == nil { continue }
                throw Failure.invalidClient
            }
            let data = try archive.extract(entry)
            // These are Win64 executables/modules. A ZIP made from an unrelated asset is not a client.
            guard PE.isAMD64(data) else { throw Failure.invalidClient }
            let hash = Digest.hash(data)
            if let listed = published[name], listed != hash { throw Failure.hashMismatch }
            try data.write(to: folder.appendingPathComponent(name), options: .withoutOverwriting)
            hashes[name] = hash
        }
        return Record(id: UUID().uuidString, version: offer.version, files: hashes)
    }

    private func validate(_ record: Record) throws -> Installation {
        guard UUID(uuidString: record.id)?.uuidString == record.id,
              try Version(record.version).text == record.version,
              Set(Self.binaryNames).isSubset(of: record.files.keys),
              Set(record.files.keys).isSubset(of: Self.binaryNames + Self.optionalNames) else { throw Failure.unsafeStorage }
        try Disk.directory(payloads, create: false)
        let directory = payloads.appendingPathComponent(record.id, isDirectory: true)
        try Disk.directory(directory, create: false)
        for (name, digest) in record.files {
            try Task.checkCancellation()
            guard try Digest.file(directory.appendingPathComponent(name), limit: ClientZIP.maxFile) == digest else {
                throw Failure.invalidClient
            }
        }
        return Installation(version: record.version, directory: directory, files: record.files)
    }
}

private struct Version: Comparable {
    let text: String
    let numbers: [Int]
    let pre: [String]

    init(_ input: String) throws {
        let v = input.hasPrefix("v") ? String(input.dropFirst()) : input
        guard !v.isEmpty else { throw ClientUpdater.Failure.badRelease }
        let parts = v.split(separator: "-", maxSplits: 1, omittingEmptySubsequences: false)
        let core = parts[0].split(separator: ".", omittingEmptySubsequences: false)
        let digits = { (s: Substring) in !s.isEmpty && s.utf8.allSatisfy { (48...57).contains($0) } }
        guard v.utf8.count <= 80, core.count == 3,
              core.allSatisfy({ digits($0) && ($0.count == 1 || $0.first != "0") }) else { throw ClientUpdater.Failure.badRelease }
        let n = core.compactMap { Int($0) }
        guard n.count == 3 else { throw ClientUpdater.Failure.badRelease }
        let p = parts.count > 1 ? parts[1].split(separator: ".", omittingEmptySubsequences: false) : []
        guard p.allSatisfy({ part in
            !part.isEmpty && part.utf8.allSatisfy {
                (48...57).contains($0) || (65...90).contains($0) || (97...122).contains($0) || $0 == 45
            } && (!digits(part) || part.count == 1 || part.first != "0")
        }) else { throw ClientUpdater.Failure.badRelease }
        text = v; numbers = n; pre = p.map(String.init)
    }

    static func < (a: Version, b: Version) -> Bool {
        if a.numbers != b.numbers { return a.numbers.lexicographicallyPrecedes(b.numbers) }
        guard !a.pre.isEmpty else { return false }
        if b.pre.isEmpty { return true }
        for (x, y) in zip(a.pre, b.pre) where x != y {
            let xd = x.utf8.allSatisfy { (48...57).contains($0) }, yd = y.utf8.allSatisfy { (48...57).contains($0) }
            if xd && yd { return x.count == y.count ? x < y : x.count < y.count }
            if xd != yd { return xd }
            return x < y
        }
        return a.pre.count < b.pre.count
    }
}

private enum Scratch {
    static func make(in root: URL) throws -> URL {
        let dir = root.appendingPathComponent(".vimp-update-" + UUID().uuidString, isDirectory: true)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: false, attributes: [.posixPermissions: 0o700])
        return dir
    }
}

private enum Disk {
    static func statAt(_ url: URL) throws -> stat? {
        var info = stat()
        if lstat(url.path, &info) == 0 { return info }
        if errno == ENOENT { return nil }
        throw ClientUpdater.Failure.unsafeStorage
    }
    static func exists(_ url: URL) throws -> Bool { try statAt(url) != nil }

    static func directory(_ url: URL, create: Bool) throws {
        if try statAt(url) == nil, create {
            try FileManager.default.createDirectory(at: url, withIntermediateDirectories: true, attributes: [.posixPermissions: 0o700])
        }
        guard let info = try statAt(url), info.st_mode & S_IFMT == S_IFDIR else { throw ClientUpdater.Failure.unsafeStorage }
    }

    static func fileSize(_ url: URL, limit: Int64, exact: Bool = false) throws -> Int64 {
        guard let info = try statAt(url), info.st_mode & S_IFMT == S_IFREG, info.st_nlink == 1 else {
            throw ClientUpdater.Failure.unsafeStorage
        }
        guard info.st_size <= limit else { throw ClientUpdater.Failure.tooLarge }
        if exact && info.st_size != limit { throw ClientUpdater.Failure.badRelease }
        return info.st_size
    }

    static func data(_ url: URL, limit: Int64, exact: Bool = false) throws -> Data {
        let size = try fileSize(url, limit: limit, exact: exact)
        let data = try Data(contentsOf: url)
        guard data.count == size else { throw ClientUpdater.Failure.unsafeStorage }
        return data
    }
}

private enum Digest {
    static func hex<D: Sequence>(_ digest: D) -> String where D.Element == UInt8 {
        digest.map { String(format: "%02x", $0) }.joined()
    }
    static func hash(_ data: Data) -> String { hex(SHA256.hash(data: data)) }

    static func file(_ url: URL, limit: Int64, exact: Bool = false) throws -> String {
        let expected = try Disk.fileSize(url, limit: limit, exact: exact)
        let handle = try FileHandle(forReadingFrom: url)
        defer { try? handle.close() }
        var hasher = SHA256(), count: Int64 = 0
        while let chunk = try handle.read(upToCount: 256 * 1024), !chunk.isEmpty {
            try Task.checkCancellation()
            count += Int64(chunk.count)
            guard count <= expected else { throw ClientUpdater.Failure.unsafeStorage }
            hasher.update(data: chunk)
        }
        guard count == expected else { throw ClientUpdater.Failure.unsafeStorage }
        return hex(hasher.finalize())
    }

    static func plain(_ raw: String) throws -> String {
        let v = raw.lowercased()
        guard v.utf8.count == 64, v.utf8.allSatisfy({ (48...57).contains($0) || (97...102).contains($0) }) else {
            throw ClientUpdater.Failure.invalidChecksums
        }
        return v
    }

    static func github(_ raw: String) throws -> String {
        guard raw.hasPrefix("sha256:") else { throw ClientUpdater.Failure.invalidChecksums }
        return try plain(String(raw.dropFirst(7)))
    }

    static func listed(_ names: Set<String>, in data: Data) throws -> [String: String] {
        guard let text = String(data: data, encoding: .utf8) else { throw ClientUpdater.Failure.invalidChecksums }
        let lines = text.first == "\u{feff}" ? text.dropFirst() : text[...]
        var found: [String: String] = [:]
        for line in lines.split(whereSeparator: \.isNewline) {
            let fields = line.split(whereSeparator: \.isWhitespace)
            guard fields.count == 2 else { continue }
            let field = fields[1]
            let name = String(field.first == "*" ? field.dropFirst() : field)
            guard names.contains(name) else { continue }
            guard found[name] == nil else { throw ClientUpdater.Failure.invalidChecksums }
            found[name] = try plain(String(fields[0]))
        }
        return found
    }
}

private enum PE {
    static func isAMD64(_ data: Data) -> Bool {
        guard data.count >= 64, data[0] == 0x4d, data[1] == 0x5a, let pe = try? data.u32(60),
              pe >= 64, pe + 26 <= data.count else { return false }
        return (try? data.u32(pe)) == 0x4550 && (try? data.u16(pe + 4)) == 0x8664
            && (try? data.u16(pe + 24)) == 0x20b
    }
}

private extension Data {
    func u16(_ at: Int) throws -> Int { try little(at, 2) }
    func u32(_ at: Int) throws -> Int { try little(at, 4) }

    private func little(_ at: Int, _ bytes: Int) throws -> Int {
        guard at >= 0, at <= count - bytes else { throw ClientUpdater.Failure.unsafeArchive }
        var out = 0
        for i in 0..<bytes { out |= Int(self[at + i]) << (8 * i) }
        return out
    }
}

/// A deliberately small reader for the ZIP format emitted by the Windows release packager.
/// It never extracts by path: the caller takes only named client parts and writes literal basenames.
private struct ClientZIP {
    struct Entry {
        let crc: Int
        let range: Range<Int>
        let method: Int
        let expanded: Int
    }

    static let maxFile: Int64 = 128 * 1024 * 1024
    private static let maxExpanded = 1024 * 1024 * 1024
    private let bytes: Data
    let files: [String: Entry]

    init(_ data: Data) throws {
        bytes = data
        let err = ClientUpdater.Failure.unsafeArchive
        guard data.count >= 22 else { throw err }
        let end = data.count - 22, start = max(0, end - 65_535)
        guard let eocd = (start...end).reversed().first(where: {
            (try? data.u32($0)) == 0x06054b50 && (try? data.u16($0 + 20)) == end - $0
        }) else { throw err }
        let count = try data.u16(eocd + 10), centralSize = try data.u32(eocd + 12)
        let central = try data.u32(eocd + 16)
        guard try data.u16(eocd + 4) == 0, try data.u16(eocd + 6) == 0, try data.u16(eocd + 8) == count,
              (1...4096).contains(count), central <= eocd, centralSize == eocd - central else { throw err }
        var at = central, total = 0
        var ranges: [Range<Int>] = [], paths: [String: Bool] = [:], out: [String: Entry] = [:]
        for _ in 0..<count {
            guard at + 46 <= eocd, try data.u32(at) == 0x02014b50 else { throw err }
            let flags = try data.u16(at + 8), method = try data.u16(at + 10)
            let crc = try data.u32(at + 16), packed = try data.u32(at + 20), size = try data.u32(at + 24)
            let n = try data.u16(at + 28), extra = try data.u16(at + 30), comment = try data.u16(at + 32)
            let attrs = try data.u32(at + 38), local = try data.u32(at + 42)
            let next = at + 46 + n + extra + comment
            guard flags & ~0x080e == 0, method == 0 || method == 8, (1...512).contains(n),
                  next <= eocd, try data.u16(at + 34) == 0, local + 30 <= central else { throw err }
            guard Int64(size) <= Self.maxFile, size <= Self.maxExpanded - total else { throw ClientUpdater.Failure.tooLarge }
            total += size
            let nameBytes = data[(at + 46)..<(at + 46 + n)]
            guard let name = String(bytes: nameBytes, encoding: .utf8) else { throw err }
            let isDir = name.hasSuffix("/")
            let clean = isDir ? String(name.dropLast()) : name
            guard !clean.isEmpty, !name.contains("\\"), !name.contains(":"),
                  !name.unicodeScalars.contains(where: { CharacterSet.controlCharacters.contains($0) }) else { throw err }
            let parts = clean.split(separator: "/", omittingEmptySubsequences: false)
            guard parts.count <= 16, parts.allSatisfy({ !$0.isEmpty && $0 != "." && $0 != ".." &&
                !$0.hasSuffix(".") && !$0.hasSuffix(" ") }) else { throw err }
            let key = clean.precomposedStringWithCanonicalMapping.lowercased()
            let kind = (attrs >> 16) & 0xf000
            guard paths[key] == nil, attrs & 0x400 == 0, // Windows reparse points
                  kind == 0 || kind == (isDir ? 0x4000 : 0x8000), !isDir || (size == 0 && crc == 0),
                  method != 0 || size == packed else { throw err }
            paths[key] = isDir
            try Self.extra(data, start: at + 46 + n, count: extra)

            guard try data.u32(local) == 0x04034b50, try data.u16(local + 6) == flags,
                  try data.u16(local + 8) == method, try data.u16(local + 26) == n else { throw err }
            let extraLocal = try data.u16(local + 28)
            let begin = local + 30 + n + extraLocal, finish = begin + packed
            guard finish <= central, data[(local + 30)..<(local + 30 + n)].elementsEqual(nameBytes) else { throw err }
            try Self.extra(data, start: local + 30 + n, count: extraLocal)

            let localCRC = try data.u32(local + 14), localPacked = try data.u32(local + 18)
            let localSize = try data.u32(local + 22)
            var fileEnd = finish
            if flags & 8 != 0 {
                guard (localCRC == 0 || localCRC == crc), (localPacked == 0 || localPacked == packed),
                      (localSize == 0 || localSize == size) else { throw err }
                let marker = try data.u32(finish)
                let p = marker == 0x08074b50 ? finish + 4 : finish
                guard p + 12 <= central, try data.u32(p) == crc, try data.u32(p + 4) == packed,
                      try data.u32(p + 8) == size else { throw err }
                fileEnd = p + 12
            } else {
                guard localCRC == crc, localPacked == packed, localSize == size else { throw err }
            }
            ranges.append(local..<fileEnd)
            if !isDir { out[name] = Entry(crc: crc, range: begin..<finish, method: method, expanded: size) }
            at = next
        }
        guard at == eocd else { throw err }
        let ordered = ranges.sorted { $0.lowerBound < $1.lowerBound }
        guard zip(ordered, ordered.dropFirst()).allSatisfy({ $0.upperBound <= $1.lowerBound }) else { throw err }
        for path in paths.keys {
            var segments = path.split(separator: "/")
            while segments.count > 1 {
                segments.removeLast()
                guard paths[segments.joined(separator: "/")] != false else { throw err }
            }
        }
        files = out
    }

    private static func extra(_ data: Data, start: Int, count: Int) throws {
        var p = start
        while p < start + count {
            guard p + 4 <= start + count else { throw ClientUpdater.Failure.unsafeArchive }
            let kind = try data.u16(p), size = try data.u16(p + 2)
            p += 4 + size
            // No ZIP64, alternate Unicode filenames or Unix link/mode extension.
            guard p <= start + count, kind != 0x0001, kind != 0x7075, kind != 0x756e else {
                throw ClientUpdater.Failure.unsafeArchive
            }
        }
    }

    func extract(_ entry: Entry) throws -> Data {
        let err = ClientUpdater.Failure.unsafeArchive
        guard entry.expanded > 0 else { throw err }
        let output: Data
        if entry.method == 0 {
            output = bytes.subdata(in: entry.range)
        } else {
            var dst = Data(count: entry.expanded)
            var stream = z_stream()
            guard inflateInit2_(&stream, -MAX_WBITS, zlibVersion(), Int32(MemoryLayout<z_stream>.size)) == Z_OK else { throw err }
            defer { inflateEnd(&stream) }
            let result = bytes.withUnsafeBytes { (src: UnsafeRawBufferPointer) in
                dst.withUnsafeMutableBytes { (out: UnsafeMutableRawBufferPointer) in
                    let start = src.bindMemory(to: UInt8.self).baseAddress!.advanced(by: entry.range.lowerBound)
                    stream.next_in = UnsafeMutablePointer(mutating: start)
                    stream.avail_in = uInt(entry.range.count)
                    stream.next_out = out.bindMemory(to: UInt8.self).baseAddress
                    stream.avail_out = uInt(entry.expanded)
                    return inflate(&stream, Z_FINISH)
                }
            }
            guard result == Z_STREAM_END, stream.total_in == entry.range.count, stream.total_out == entry.expanded else { throw err }
            output = dst
        }
        let crc = output.withUnsafeBytes { raw in
            crc32(0, raw.bindMemory(to: UInt8.self).baseAddress, uInt(raw.count))
        }
        guard crc == entry.crc else { throw err }
        return output
    }
}

/// Enforced for the original URL, each redirect, and the response. API requests cannot cross origins.
enum ClientReleaseURL {
    private static let delivery: Set<String> = [
        "objects.githubusercontent.com", "release-assets.githubusercontent.com", "github-releases.githubusercontent.com",
    ]
    static func allowed(_ candidate: URL, from original: URL) -> Bool {
        guard candidate.scheme == "https", candidate.user == nil, candidate.password == nil, candidate.fragment == nil,
              candidate.port == nil || candidate.port == 443, let host = candidate.host else { return false }
        switch (original.host, host) {
        case ("api.github.com", "api.github.com"):
            return candidate == original && candidate.path.hasPrefix("/repos/VI-MP/VI-MP/releases")
        case ("github.com", "github.com"):
            return candidate == original && candidate.path.hasPrefix("/VI-MP/VI-MP/releases/download/")
        case ("github.com", _):
            return delivery.contains(host)
        default: return false
        }
    }
}

private final class ReleaseDownload: NSObject, URLSessionDownloadDelegate, @unchecked Sendable {
    private let original: URL
    private let destination: URL
    private let limit: Int64
    private let lock = NSLock()
    private var completion: CheckedContinuation<Void, Error>?
    private var task: URLSessionDownloadTask?
    private var cancelled = false
    private var result: Result<Void, Error>?

    private init(_ url: URL, to destination: URL, limit: Int64) {
        original = url; self.destination = destination; self.limit = limit
    }

    static func fetch(_ url: URL, to destination: URL, limit: Int64) async throws {
        guard ClientReleaseURL.allowed(url, from: url) else { throw ClientUpdater.Failure.unsafeURL }
        let receiver = ReleaseDownload(url, to: destination, limit: limit)
        try await withTaskCancellationHandler {
            try await withCheckedThrowingContinuation { receiver.start($0) }
        } onCancel: { receiver.cancel() }
    }

    private func start(_ continuation: CheckedContinuation<Void, Error>) {
        let config = URLSessionConfiguration.ephemeral
        config.httpShouldSetCookies = false
        config.urlCache = nil
        config.timeoutIntervalForRequest = 30
        config.timeoutIntervalForResource = 900
        config.httpAdditionalHeaders = ["User-Agent": "VI-MP macOS Launcher"]
        let session = URLSession(configuration: config, delegate: self, delegateQueue: nil)
        var request = URLRequest(url: original, cachePolicy: .reloadIgnoringLocalCacheData)
        if original.host == "api.github.com" { request.setValue("application/vnd.github+json", forHTTPHeaderField: "Accept") }
        let download = session.downloadTask(with: request)
        if lock.withLock({
            guard !cancelled else { return false }
            completion = continuation
            task = download
            download.resume()
            return true
        }) { return }
        session.invalidateAndCancel()
        continuation.resume(throwing: CancellationError())
    }

    private func cancel() {
        lock.withLock { cancelled = true; task?.cancel() }
    }

    func urlSession(_ session: URLSession, task: URLSessionTask, willPerformHTTPRedirection response: HTTPURLResponse,
                    newRequest request: URLRequest, completionHandler: @escaping (URLRequest?) -> Void) {
        guard let url = request.url, ClientReleaseURL.allowed(url, from: original) else {
            lock.withLock { result = .failure(ClientUpdater.Failure.unsafeURL) }
            completionHandler(nil)
            return
        }
        completionHandler(request)
    }

    func urlSession(_ session: URLSession, downloadTask: URLSessionDownloadTask, didWriteData bytesWritten: Int64,
                    totalBytesWritten: Int64, totalBytesExpectedToWrite: Int64) {
        if totalBytesWritten > limit || totalBytesExpectedToWrite > limit {
            lock.withLock { result = .failure(ClientUpdater.Failure.tooLarge) }
            downloadTask.cancel()
        }
    }

    func urlSession(_ session: URLSession, downloadTask: URLSessionDownloadTask, didFinishDownloadingTo location: URL) {
        guard lock.withLock({ result == nil && !cancelled }) else { return }
        let outcome: Result<Void, Error> = Result {
            guard let response = downloadTask.response as? HTTPURLResponse, let url = response.url,
                  ClientReleaseURL.allowed(url, from: original) else { throw ClientUpdater.Failure.unsafeURL }
            guard response.statusCode == 200 else { throw ClientUpdater.Failure.http(response.statusCode) }
            _ = try Disk.fileSize(location, limit: limit)
            try FileManager.default.moveItem(at: location, to: destination)
        }
        lock.withLock { result = outcome }
    }

    func urlSession(_ session: URLSession, task: URLSessionTask, didCompleteWithError error: Error?) {
        let final = lock.withLock {
            let value = (completion, cancelled ? .failure(CancellationError()) : result ?? .failure(error ?? URLError(.badServerResponse)))
            completion = nil; self.task = nil
            return value
        }
        session.finishTasksAndInvalidate()
        final.0?.resume(with: final.1)
    }
}
