//! A key of each player's session, so that the server's file key (seal.rs) never crosses the network in the clear.
//!
//! After WELCOME, a caching client says KIND_HELLO_SEAL with the public half of a fresh X25519 key (RFC 7748), and
//! the server answers with the public half of its own fresh one. Each side mixes the shared secret and both public
//! halves into the session key (`agree`), which no one who only sees the packets can work out. The server then sends
//! its file key wrapped under it (KIND_FILE_KEY_SEALED, `wrap_key`) in place of KIND_FILE_KEY, and a file the client
//! asks for comes sealed under the file key (KIND_FILE_SEALED) in place of whole.
//!
//! Both halves are made again for every join, so the session key is another one for every player and every session:
//! a capture of one player's join, or a session key copied off another player, opens nothing in another session.
//! The file key stays the server's (resources.key): the cache keeps its sealed files from one join to the next and
//! nothing is downloaded again. The server's half is not signed by anything the client knows beforehand, so this
//! stops someone who reads the traffic, not one who sits between the player and the server and rewrites it.
//!
//! client/sessionseal.h does the same in C++; both are tested against RFC 7748's vectors and the same wrapped key.

use crate::seal::chacha20;
use crate::sha256::sha256;

/// The length of a KIND_FILE_KEY_SEALED body: the 32-byte key under the stream, then 16 bytes of its tag.
pub const WRAPPED_LEN: usize = 48;

// ---- X25519 (RFC 7748), field elements as 16 limbs of 16 bits (the layout of TweetNaCl, public domain) ----

type Gf = [i64; 16];

const G121665: Gf = [0xDB41, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0];

/// The base point, u = 9.
pub const BASE: [u8; 32] = {
    let mut b = [0u8; 32];
    b[0] = 9;
    b
};

fn carry(o: &mut Gf) {
    for i in 0..16 {
        o[i] += 1 << 16;
        let c = o[i] >> 16;
        if i < 15 {
            o[i + 1] += c - 1;
        } else {
            o[0] += 38 * (c - 1);
        }
        o[i] -= c * 65536;
    }
}

/// Swaps p and q when b is 1, leaves them when it is 0, without a branch.
fn swap(p: &mut Gf, q: &mut Gf, b: i64) {
    let c = !(b - 1);
    for i in 0..16 {
        let t = c & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}

fn pack(n: &Gf) -> [u8; 32] {
    let mut t = *n;
    carry(&mut t);
    carry(&mut t);
    carry(&mut t);
    for _ in 0..2 {
        let mut m: Gf = [0; 16];
        m[0] = t[0] - 0xffed;
        for i in 1..15 {
            m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
            m[i - 1] &= 0xffff;
        }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        let b = (m[15] >> 16) & 1;
        m[14] &= 0xffff;
        swap(&mut t, &mut m, 1 - b);
    }
    let mut o = [0u8; 32];
    for i in 0..16 {
        o[2 * i] = (t[i] & 0xff) as u8;
        o[2 * i + 1] = (t[i] >> 8) as u8;
    }
    o
}

fn unpack(n: &[u8; 32]) -> Gf {
    let mut o: Gf = [0; 16];
    for i in 0..16 {
        o[i] = n[2 * i] as i64 + ((n[2 * i + 1] as i64) << 8);
    }
    o[15] &= 0x7fff;
    o
}

fn add(a: &Gf, b: &Gf) -> Gf {
    core::array::from_fn(|i| a[i] + b[i])
}

fn sub(a: &Gf, b: &Gf) -> Gf {
    core::array::from_fn(|i| a[i] - b[i])
}

fn mul(a: &Gf, b: &Gf) -> Gf {
    let mut t = [0i64; 31];
    for i in 0..16 {
        for j in 0..16 {
            t[i + j] += a[i] * b[j];
        }
    }
    for i in 0..15 {
        t[i] += 38 * t[i + 16];
    }
    let mut o: Gf = core::array::from_fn(|i| t[i]);
    carry(&mut o);
    carry(&mut o);
    o
}

fn inverse(i: &Gf) -> Gf {
    let mut c = *i;
    for a in (0..=253).rev() {
        c = mul(&c, &c);
        if a != 2 && a != 4 {
            c = mul(&c, i);
        }
    }
    c
}

/// X25519: the scalar (clamped here) times the point u.
pub fn x25519(scalar: &[u8; 32], u: &[u8; 32]) -> [u8; 32] {
    let mut z = *scalar;
    z[31] = (z[31] & 127) | 64;
    z[0] &= 248;
    let x = unpack(u);
    let mut a: Gf = [0; 16];
    let mut b = x;
    let mut c: Gf = [0; 16];
    let mut d: Gf = [0; 16];
    a[0] = 1;
    d[0] = 1;
    for i in (0..=254).rev() {
        let r = ((z[i >> 3] >> (i & 7)) & 1) as i64;
        swap(&mut a, &mut b, r);
        swap(&mut c, &mut d, r);
        let mut e = add(&a, &c);
        a = sub(&a, &c);
        c = add(&b, &d);
        b = sub(&b, &d);
        d = mul(&e, &e);
        let f = mul(&a, &a);
        a = mul(&c, &a);
        c = mul(&b, &e);
        e = add(&a, &c);
        a = sub(&a, &c);
        b = mul(&a, &a);
        c = sub(&d, &f);
        a = mul(&c, &G121665);
        a = add(&a, &d);
        c = mul(&c, &a);
        a = mul(&d, &f);
        d = mul(&b, &x);
        b = mul(&e, &e);
        swap(&mut a, &mut b, r);
        swap(&mut c, &mut d, r);
    }
    pack(&mul(&a, &inverse(&c)))
}

/// The public half of a secret X25519 key.
pub fn public_key(secret: &[u8; 32]) -> [u8; 32] {
    x25519(secret, &BASE)
}

// ---- keys made of the shared secret ----

/// HMAC-SHA256 (RFC 2104).
pub fn hmac_sha256(key: &[u8], msg: &[u8]) -> [u8; 32] {
    let mut k = [0u8; 64];
    if key.len() > 64 {
        k[..32].copy_from_slice(&sha256(key));
    } else {
        k[..key.len()].copy_from_slice(key);
    }
    let mut inner = Vec::with_capacity(64 + msg.len());
    inner.extend(k.iter().map(|b| b ^ 0x36));
    inner.extend_from_slice(msg);
    let mut outer = Vec::with_capacity(96);
    outer.extend(k.iter().map(|b| b ^ 0x5c));
    outer.extend_from_slice(&sha256(&inner));
    sha256(&outer)
}

/// The session key both sides work out: our secret half, the other side's public half, and both public halves in
/// the order (client, server). None when the other half is a point that gives no secret (all zeros).
pub fn agree(secret: &[u8; 32], peer: &[u8; 32], client_pub: &[u8; 32], server_pub: &[u8; 32]) -> Option<[u8; 32]> {
    let shared = x25519(secret, peer);
    if shared.iter().all(|&b| b == 0) {
        return None;
    }
    let mut m = Vec::with_capacity(96);
    m.extend_from_slice(&shared);
    m.extend_from_slice(client_pub);
    m.extend_from_slice(server_pub);
    Some(hmac_sha256(b"VI:MP session 1", &m))
}

fn subkeys(session: &[u8; 32]) -> ([u8; 32], [u8; 32]) {
    (hmac_sha256(session, b"file key stream"), hmac_sha256(session, b"file key tag"))
}

/// The file key under the session key: the key XORed with a ChaCha20 stream, then 16 bytes of an HMAC of it.
pub fn wrap_key(session: &[u8; 32], file_key: &[u8; 32]) -> [u8; WRAPPED_LEN] {
    let (stream, tag) = subkeys(session);
    let mut out = [0u8; WRAPPED_LEN];
    out[..32].copy_from_slice(file_key);
    chacha20(&stream, &[0; 12], 1, &mut out[..32]);
    let t = hmac_sha256(&tag, &out[..32]);
    out[32..].copy_from_slice(&t[..16]);
    out
}

/// A wrapped file key, opened; None if it is not one, or not under this session key.
pub fn unwrap_key(session: &[u8; 32], wrapped: &[u8]) -> Option<[u8; 32]> {
    if wrapped.len() != WRAPPED_LEN {
        return None;
    }
    let (stream, tag) = subkeys(session);
    let t = hmac_sha256(&tag, &wrapped[..32]);
    if t[..16].iter().zip(&wrapped[32..]).fold(0u8, |d, (a, b)| d | (a ^ b)) != 0 {
        return None;
    }
    let mut k: [u8; 32] = wrapped[..32].try_into().ok()?;
    chacha20(&stream, &[0; 12], 1, &mut k);
    Some(k)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::sha256::{from_hex, hex};

    fn h(s: &str) -> [u8; 32] {
        from_hex(s).unwrap()
    }

    #[test]
    fn rfc_7748_section_5_2() {
        assert_eq!(
            hex(&x25519(
                &h("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4"),
                &h("e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c")
            )),
            "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552"
        );
        assert_eq!(
            hex(&x25519(
                &h("4b66e9d4d1b4673c5ad22691957d6af5c11b6421e0ea01d42ca4169e7918ba0d"),
                &h("e5210f12786811d3f4b7959d0538ae2c31dbe7106fc03c3efc4cd549c715a493")
            )),
            "95cbde9476e8907d7aade45cb4b873f88b595a68799fa152e6f8f7647aac7957"
        );
    }

    #[test]
    fn rfc_7748_section_5_2_iterated() {
        let (mut k, mut u) = (BASE, BASE);
        let one = x25519(&k, &u);
        assert_eq!(hex(&one), "422c8e7a6227d7bca1350b3e2bb7279f7897b87bb6854b783c60e80311ae3079");
        (u, k) = (k, one);
        for _ in 1..1000 {
            let next = x25519(&k, &u);
            (u, k) = (k, next);
        }
        assert_eq!(hex(&k), "684cf59ba83309552800ef566f2f4d3c1c3887c49360e3875f2eb94d99532c51");
    }

    #[test]
    fn rfc_7748_section_6_1() {
        let a = h("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a");
        let b = h("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb");
        assert_eq!(hex(&public_key(&a)), "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a");
        assert_eq!(hex(&public_key(&b)), "de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f");
        let shared = "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742";
        assert_eq!(hex(&x25519(&a, &public_key(&b))), shared);
        assert_eq!(hex(&x25519(&b, &public_key(&a))), shared);
    }

    #[test]
    fn hmac_rfc_4231_cases_1_and_6() {
        assert_eq!(
            hex(&hmac_sha256(&[0x0b; 20], b"Hi There")),
            "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7"
        );
        assert_eq!(
            hex(&hmac_sha256(&[0xaa; 131], b"Test Using Larger Than Block-Size Key - Hash Key First")),
            "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54"
        );
    }

    #[test]
    fn both_sides_agree_and_the_key_comes_back() {
        let (cs, ss) = ([1u8; 32], [2u8; 32]);
        let (cp, sp) = (public_key(&cs), public_key(&ss));
        let k1 = agree(&cs, &sp, &cp, &sp).unwrap();
        assert_eq!(Some(k1), agree(&ss, &cp, &cp, &sp));
        let file_key = [9u8; 32];
        let w = wrap_key(&k1, &file_key);
        assert!(!w.windows(4).any(|x| x == [9; 4]), "the key does not show");
        assert_eq!(unwrap_key(&k1, &w), Some(file_key));
        // Another session (new halves) does not open it, nor does a changed byte.
        let other = agree(&[3u8; 32], &sp, &public_key(&[3u8; 32]), &sp).unwrap();
        assert_ne!(other, k1);
        assert_eq!(unwrap_key(&other, &w), None);
        let mut bad = w;
        bad[5] ^= 1;
        assert_eq!(unwrap_key(&k1, &bad), None);
        assert_eq!(unwrap_key(&k1, &w[..47]), None);
        // A point that gives no secret.
        assert_eq!(agree(&cs, &[0; 32], &cp, &[0; 32]), None);
    }

    #[test]
    fn wrap_matches_the_game() {
        // client/sessionseal_test.cpp checks the same bytes.
        let (cs, ss) = ([1u8; 32], [2u8; 32]);
        let (cp, sp) = (public_key(&cs), public_key(&ss));
        let s = agree(&cs, &sp, &cp, &sp).unwrap();
        let w = wrap_key(&s, &[9u8; 32]);
        assert_eq!(hex(&s), SESSION_1_2);
        assert_eq!(hex(&sha256(&w)), WRAPPED_1_2_9);
    }

    const SESSION_1_2: &str = "725c85585e7e547513b09ad41aeef762c772c6310a7d9cd8ce98de916adc66f6";
    const WRAPPED_1_2_9: &str = "90ae0afc5b95dd3084ae132b0be4d9e9954cad0d8890d3ae719d7b965b429c27";
}
