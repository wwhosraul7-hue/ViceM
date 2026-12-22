// A key of each session, so that the server's file key never crosses the network in the clear (proto/src/session.rs
// does the same in Rust; read it for the why). Before KIND_HELLO_CACHE we say KIND_HELLO_SEAL with the public half
// of a fresh X25519 key (RFC 7748); the server answers with its own, and both work out the session key (`agree`).
// The file key then comes wrapped under it (KIND_FILE_KEY_SEALED, `unwrapKey`), and the files we ask for come sealed
// (KIND_FILE_SEALED). Std only (no game), so sessionseal_test.cpp runs anywhere.
#pragma once

#include "filecache.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <string>

namespace sessionseal {

using Bytes32 = std::array<uint8_t, 32>;
constexpr size_t kWrappedLen = 48;

// ---- X25519, field elements as 16 limbs of 16 bits (the layout of TweetNaCl, public domain) ----
namespace detail {
using Gf = std::array<int64_t, 16>;

inline void carry(Gf& o) {
    for (int i = 0; i < 16; ++i) {
        o[i] += int64_t(1) << 16;
        int64_t c = o[i] >> 16;
        if (i < 15) o[i + 1] += c - 1;
        else o[0] += 38 * (c - 1);
        o[i] -= c * 65536;
    }
}

inline void swap(Gf& p, Gf& q, int64_t b) {
    int64_t c = ~(b - 1);
    for (int i = 0; i < 16; ++i) {
        int64_t t = c & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}

inline Bytes32 pack(const Gf& n) {
    Gf t = n, m{};
    carry(t);
    carry(t);
    carry(t);
    for (int j = 0; j < 2; ++j) {
        m[0] = t[0] - 0xffed;
        for (int i = 1; i < 15; ++i) {
            m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
            m[i - 1] &= 0xffff;
        }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        int64_t b = (m[15] >> 16) & 1;
        m[14] &= 0xffff;
        swap(t, m, 1 - b);
    }
    Bytes32 o{};
    for (int i = 0; i < 16; ++i) {
        o[2 * i] = uint8_t(t[i] & 0xff);
        o[2 * i + 1] = uint8_t((t[i] >> 8) & 0xff);
    }
    return o;
}

inline Gf unpack(const Bytes32& n) {
    Gf o{};
    for (int i = 0; i < 16; ++i) o[i] = int64_t(n[2 * i]) + (int64_t(n[2 * i + 1]) << 8);
    o[15] &= 0x7fff;
    return o;
}

inline Gf add(const Gf& a, const Gf& b) {
    Gf o;
    for (int i = 0; i < 16; ++i) o[i] = a[i] + b[i];
    return o;
}

inline Gf sub(const Gf& a, const Gf& b) {
    Gf o;
    for (int i = 0; i < 16; ++i) o[i] = a[i] - b[i];
    return o;
}

inline Gf mul(const Gf& a, const Gf& b) {
    int64_t t[31] = {};
    for (int i = 0; i < 16; ++i)
        for (int j = 0; j < 16; ++j) t[i + j] += a[i] * b[j];
    for (int i = 0; i < 15; ++i) t[i] += 38 * t[i + 16];
    Gf o;
    for (int i = 0; i < 16; ++i) o[i] = t[i];
    carry(o);
    carry(o);
    return o;
}

inline Gf inverse(const Gf& i) {
    Gf c = i;
    for (int a = 253; a >= 0; --a) {
        c = mul(c, c);
        if (a != 2 && a != 4) c = mul(c, i);
    }
    return c;
}
}  // namespace detail

// X25519: the scalar (clamped here) times the point u.
inline Bytes32 x25519(const Bytes32& scalar, const Bytes32& u) {
    using namespace detail;
    Bytes32 z = scalar;
    z[31] = uint8_t((z[31] & 127) | 64);
    z[0] &= 248;
    const Gf x = unpack(u), k121665 = {0xDB41, 1};
    Gf a{}, b = x, c{}, d{};
    a[0] = d[0] = 1;
    for (int i = 254; i >= 0; --i) {
        int64_t r = (z[i >> 3] >> (i & 7)) & 1;
        swap(a, b, r);
        swap(c, d, r);
        Gf e = add(a, c);
        a = sub(a, c);
        c = add(b, d);
        b = sub(b, d);
        d = mul(e, e);
        Gf f = mul(a, a);
        a = mul(c, a);
        c = mul(b, e);
        e = add(a, c);
        a = sub(a, c);
        b = mul(a, a);
        c = sub(d, f);
        a = mul(c, k121665);
        a = add(a, d);
        c = mul(c, a);
        a = mul(d, f);
        d = mul(b, x);
        b = mul(e, e);
        swap(a, b, r);
        swap(c, d, r);
    }
    return pack(mul(a, inverse(c)));
}

// The public half of a secret key.
inline Bytes32 publicKey(const Bytes32& secret) {
    Bytes32 base{};
    base[0] = 9;
    return x25519(secret, base);
}

// HMAC-SHA256 (RFC 2104).
inline Bytes32 hmac(const void* key, size_t keyLen, const void* msg, size_t msgLen) {
    uint8_t k[64] = {};
    if (keyLen > 64) {
        Bytes32 h = filecache::sha256(key, keyLen);
        std::memcpy(k, h.data(), 32);
    } else if (keyLen) {
        std::memcpy(k, key, keyLen);
    }
    std::string in(64 + msgLen, '\0'), out(96, '\0');
    for (int i = 0; i < 64; ++i) {
        in[i] = char(k[i] ^ 0x36);
        out[i] = char(k[i] ^ 0x5c);
    }
    if (msgLen) std::memcpy(&in[64], msg, msgLen);
    Bytes32 ih = filecache::sha256(in);
    std::memcpy(&out[64], ih.data(), 32);
    return filecache::sha256(out);
}

// The session key: our secret half, the server's public half, both public halves as (ours, the server's). False
// when the server's half gives no secret (all zeros).
inline bool agree(const Bytes32& secret, const Bytes32& peer, const Bytes32& clientPub, const Bytes32& serverPub, Bytes32& out) {
    Bytes32 shared = x25519(secret, peer);
    uint8_t any = 0;
    for (uint8_t b : shared) any |= b;
    if (!any) return false;
    uint8_t m[96];
    std::memcpy(m, shared.data(), 32);
    std::memcpy(m + 32, clientPub.data(), 32);
    std::memcpy(m + 64, serverPub.data(), 32);
    static const char label[] = "VI:MP session 1";
    out = hmac(label, sizeof label - 1, m, sizeof m);
    return true;
}

// A wrapped file key (KIND_FILE_KEY_SEALED) opened under the session key; false if it is not one under it.
inline bool unwrapKey(const Bytes32& session, const uint8_t* wrapped, size_t n, filecache::Key& out) {
    if (n != kWrappedLen) return false;
    static const char ls[] = "file key stream", lt[] = "file key tag";
    Bytes32 stream = hmac(session.data(), 32, ls, sizeof ls - 1), tagKey = hmac(session.data(), 32, lt, sizeof lt - 1);
    Bytes32 tag = hmac(tagKey.data(), 32, wrapped, 32);
    uint8_t diff = 0;
    for (int i = 0; i < 16; ++i) diff |= uint8_t(tag[i] ^ wrapped[32 + i]);
    if (diff) return false;
    filecache::Key k;
    std::memcpy(k.data(), wrapped, 32);
    const uint8_t nonce[12] = {};
    filecache::chacha20(stream, nonce, 1, k.data(), 32);
    out = k;
    return true;
}

}  // namespace sessionseal
