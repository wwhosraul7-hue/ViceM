// The resource cache on disk: the server's client files, kept by their SHA-256 (cli/src/rescache.rs fills it from
// the launcher before the game starts; the game adds what it downloads). A server that knows it (blob KIND_FILE_REF,
// after our KIND_HELLO_CACHE) sends each file's hash; a file found here is taken without a download, the rest are
// asked for (KIND_FILE_WANT). A cached file is taken only when its bytes give its hash back.
//
// A server with a key (KIND_FILE_KEY, or KIND_FILE_KEY_SEALED under the session's key: sessionseal.h) seals its files for the cache (proto/src/seal.rs): the hashes are those of the
// sealed files, and a file is opened in memory only. A file the server sends whole is sealed here before it is kept,
// to the same bytes the server would give (the nonce is the plain file's hash).
//
// Layout, the same as the launcher's: <dir>\<first two hex digits>\<64 hex digits>. Std only (no game), so
// filecache_test.cpp runs anywhere.
#pragma once

#include <array>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

namespace filecache {

using Hash = std::array<uint8_t, 32>;

// ---- SHA-256 (FIPS 180-4) ----
namespace detail {
inline uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

inline void block(uint32_t h[8], const uint8_t* b) {
    static const uint32_t K[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
        0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
        0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
        0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
        0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
        0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t w[64];
    for (int i = 0; i < 16; ++i)
        w[i] = (uint32_t(b[4 * i]) << 24) | (uint32_t(b[4 * i + 1]) << 16) | (uint32_t(b[4 * i + 2]) << 8) | uint32_t(b[4 * i + 3]);
    for (int i = 16; i < 64; ++i) {
        uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], bb = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; ++i) {
        uint32_t t1 = hh + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & bb) ^ (a & c) ^ (bb & c));
        hh = g; g = f; f = e; e = d + t1; d = c; c = bb; bb = a; a = t1 + t2;
    }
    h[0] += a; h[1] += bb; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
}
}  // namespace detail

inline Hash sha256(const void* data, size_t n) {
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    const uint8_t* p = static_cast<const uint8_t*>(data);
    size_t full = n / 64 * 64;
    for (size_t i = 0; i < full; i += 64) detail::block(h, p + i);
    uint8_t tail[128] = {};
    size_t rest = n - full;
    for (size_t i = 0; i < rest; ++i) tail[i] = p[full + i];
    tail[rest] = 0x80;
    size_t len = rest < 56 ? 64 : 128;
    uint64_t bits = uint64_t(n) * 8;
    for (int i = 0; i < 8; ++i) tail[len - 1 - i] = uint8_t(bits >> (8 * i));
    for (size_t i = 0; i < len; i += 64) detail::block(h, tail + i);
    Hash out{};
    for (int i = 0; i < 8; ++i)
        for (int k = 0; k < 4; ++k) out[4 * i + k] = uint8_t(h[i] >> (24 - 8 * k));
    return out;
}

inline Hash sha256(const std::string& s) { return sha256(s.data(), s.size()); }

inline std::string hex(const Hash& h) {
    static const char* d = "0123456789abcdef";
    std::string s;
    s.reserve(64);
    for (uint8_t b : h) {
        s += d[b >> 4];
        s += d[b & 15];
    }
    return s;
}

// ---- sealed files: ChaCha20 (RFC 8439) under the server's key, as proto/src/seal.rs ----
using Key = std::array<uint8_t, 32>;

namespace detail {
inline uint32_t rotl(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }
inline void quarter(uint32_t s[16], int a, int b, int c, int d) {
    s[a] += s[b]; s[d] = rotl(s[d] ^ s[a], 16);
    s[c] += s[d]; s[b] = rotl(s[b] ^ s[c], 12);
    s[a] += s[b]; s[d] = rotl(s[d] ^ s[a], 8);
    s[c] += s[d]; s[b] = rotl(s[b] ^ s[c], 7);
}
inline uint32_t le(const uint8_t* b) { return uint32_t(b[0]) | (uint32_t(b[1]) << 8) | (uint32_t(b[2]) << 16) | (uint32_t(b[3]) << 24); }
}  // namespace detail

// XORs `data` with the ChaCha20 stream of (key, nonce), the block counter from `counter`.
inline void chacha20(const Key& key, const uint8_t nonce[12], uint32_t counter, uint8_t* data, size_t n) {
    uint32_t init[16] = {0x61707865, 0x3320646e, 0x79622d32, 0x6b206574};
    for (int i = 0; i < 8; ++i) init[4 + i] = detail::le(key.data() + 4 * i);
    for (int i = 0; i < 3; ++i) init[13 + i] = detail::le(nonce + 4 * i);
    for (size_t off = 0; off < n; off += 64, ++counter) {
        uint32_t s[16];
        init[12] = counter;
        for (int i = 0; i < 16; ++i) s[i] = init[i];
        for (int r = 0; r < 10; ++r) {
            detail::quarter(s, 0, 4, 8, 12); detail::quarter(s, 1, 5, 9, 13);
            detail::quarter(s, 2, 6, 10, 14); detail::quarter(s, 3, 7, 11, 15);
            detail::quarter(s, 0, 5, 10, 15); detail::quarter(s, 1, 6, 11, 12);
            detail::quarter(s, 2, 7, 8, 13); detail::quarter(s, 3, 4, 9, 14);
        }
        for (size_t i = 0; i < 64 && off + i < n; ++i) data[off + i] ^= uint8_t((s[i / 4] + init[i / 4]) >> (8 * (i % 4)));
    }
}

constexpr char kSealMagic[4] = {'V', 'M', 'S', '1'};

// A plain file, sealed: the magic, a 12-byte nonce (the first 12 bytes of its SHA-256), the stream-XORed bytes.
inline std::string seal(const Key& key, const std::string& plain) {
    Hash h = sha256(plain);
    std::string out(kSealMagic, 4);
    out.append(reinterpret_cast<const char*>(h.data()), 12);
    out += plain;
    chacha20(key, h.data(), 1, reinterpret_cast<uint8_t*>(&out[16]), plain.size());
    return out;
}

// A sealed file, opened into `plain`; false if it is not one or not under this key.
inline bool open(const Key& key, const std::string& sealed, std::string& plain) {
    if (sealed.size() < 16 || sealed.compare(0, 4, kSealMagic, 4) != 0) return false;
    std::string p = sealed.substr(16);
    const uint8_t* nonce = reinterpret_cast<const uint8_t*>(sealed.data() + 4);
    chacha20(key, nonce, 1, reinterpret_cast<uint8_t*>(&p[0]), p.size());
    Hash h = sha256(p);
    for (int i = 0; i < 12; ++i)
        if (h[i] != nonce[i]) return false;
    plain.swap(p);
    return true;
}

// Where a file of hash `h` is kept under `dir`.
inline std::filesystem::path pathOf(const std::filesystem::path& dir, const Hash& h) {
    std::string x = hex(h);
    return dir / x.substr(0, 2) / x;
}

// The cached file of hash `h` and `size` bytes into `out`: false when it is not there, or not whole and right (then
// it is removed, so the download that follows puts a good one in its place).
inline bool read(const std::filesystem::path& dir, const Hash& h, size_t size, std::string& out) {
    if (dir.empty()) return false;
    std::error_code ec;
    auto p = pathOf(dir, h);
    auto n = std::filesystem::file_size(p, ec);
    if (ec) return false;
    if (n != size) {
        std::filesystem::remove(p, ec);
        return false;
    }
    std::ifstream f(p, std::ios::binary);
    std::string b(size, '\0');
    if (!f || (size && !f.read(&b[0], static_cast<std::streamsize>(size)))) return false;
    if (sha256(b) != h) {
        f.close();
        std::filesystem::remove(p, ec);
        return false;
    }
    out.swap(b);
    return true;
}

// Keeps `bytes` under their hash (a file the server sent whole). Written to a temporary name and then renamed, so a
// game that closes halfway never leaves a cut file under a good name. False if it could not be written.
inline bool write(const std::filesystem::path& dir, const std::string& bytes) {
    if (dir.empty()) return false;
    std::error_code ec;
    Hash h = sha256(bytes);
    auto p = pathOf(dir, h);
    if (std::filesystem::file_size(p, ec) == bytes.size() && !ec) return true;  // there already (the launcher's)
    std::filesystem::create_directories(p.parent_path(), ec);
    auto tmp = p;
    tmp += ".game";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!f) {
            f.close();
            std::filesystem::remove(tmp, ec);
            return false;
        }
    }
    std::filesystem::rename(tmp, p, ec);
    if (ec) {
        std::error_code ec2;
        std::filesystem::remove(tmp, ec2);
        return std::filesystem::exists(p, ec2);
    }
    return true;
}

}  // namespace filecache
