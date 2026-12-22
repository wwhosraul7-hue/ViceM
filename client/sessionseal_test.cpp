// sessionseal_test: sessionseal.h (X25519, HMAC-SHA256, the session key and the wrapped file key), no game, no
// server. RFC 7748's and RFC 4231's vectors, and the same session key and wrapped key as proto/src/session.rs.
#include "sessionseal.h"

#include <cstdio>
#include <string>

static int g_fail = 0;
static void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++g_fail;
    }
}

static sessionseal::Bytes32 h32(const char* s) {
    sessionseal::Bytes32 b{};
    for (int i = 0; i < 32; ++i) b[i] = uint8_t(std::stoi(std::string(s + 2 * i, 2), nullptr, 16));
    return b;
}

int main() {
    using namespace sessionseal;
    using filecache::hex;
    check(hex(x25519(h32("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4"),
                     h32("e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c"))) ==
              "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552",
          "x25519: RFC 7748 5.2, first");
    check(hex(x25519(h32("4b66e9d4d1b4673c5ad22691957d6af5c11b6421e0ea01d42ca4169e7918ba0d"),
                     h32("e5210f12786811d3f4b7959d0538ae2c31dbe7106fc03c3efc4cd549c715a493"))) ==
              "95cbde9476e8907d7aade45cb4b873f88b595a68799fa152e6f8f7647aac7957",
          "x25519: RFC 7748 5.2, second");
    {
        Bytes32 k{}, u{};
        k[0] = u[0] = 9;
        for (int i = 0; i < 1000; ++i) {
            Bytes32 next = x25519(k, u);
            u = k;
            k = next;
            if (i == 0) check(hex(k) == "422c8e7a6227d7bca1350b3e2bb7279f7897b87bb6854b783c60e80311ae3079", "x25519: once");
        }
        check(hex(k) == "684cf59ba83309552800ef566f2f4d3c1c3887c49360e3875f2eb94d99532c51", "x25519: 1000 times");
    }
    Bytes32 a = h32("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a");
    Bytes32 b = h32("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb");
    check(hex(publicKey(a)) == "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a", "x25519: RFC 7748 6.1, Alice");
    check(hex(x25519(b, publicKey(a))) == "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742",
          "x25519: RFC 7748 6.1, shared");

    uint8_t k1[20], k6[131];
    std::memset(k1, 0x0b, sizeof k1);
    std::memset(k6, 0xaa, sizeof k6);
    check(hex(hmac(k1, sizeof k1, "Hi There", 8)) == "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7",
          "hmac: RFC 4231 case 1");
    const char* m6 = "Test Using Larger Than Block-Size Key - Hash Key First";
    check(hex(hmac(k6, sizeof k6, m6, std::strlen(m6))) == "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54",
          "hmac: RFC 4231 case 6");

    // The same session and wrapped key as proto/src/session.rs (wrap_matches_the_game).
    Bytes32 cs{}, ss{};
    cs.fill(1);
    ss.fill(2);
    Bytes32 cp = publicKey(cs), sp = publicKey(ss), s{}, s2{};
    check(agree(cs, sp, cp, sp, s) && hex(s) == "725c85585e7e547513b09ad41aeef762c772c6310a7d9cd8ce98de916adc66f6", "the session key");
    check(agree(ss, cp, cp, sp, s2) && s2 == s, "the server works out the same");
    Bytes32 w1 = h32("95cb0f48f848f51cb480fb1c2092f41a6bd71542126e898f97581a7c2351fde5");
    uint8_t wrapped[48];
    std::memcpy(wrapped, w1.data(), 32);
    const uint8_t tag[16] = {0xe9, 0x03, 0xe4, 0x4a, 0x8b, 0x4c, 0x74, 0x46, 0x80, 0x5f, 0xf9, 0xba, 0x32, 0x4b, 0x54, 0xe7};
    std::memcpy(wrapped + 32, tag, 16);
    check(hex(filecache::sha256(wrapped, 48)) == "90ae0afc5b95dd3084ae132b0be4d9e9954cad0d8890d3ae719d7b965b429c27", "the wrapped key's bytes");
    filecache::Key fk{}, nine{};
    nine.fill(9);
    check(unwrapKey(s, wrapped, 48, fk) && fk == nine, "the file key comes back");
    check(!unwrapKey(s, wrapped, 47, fk), "too short");
    wrapped[3] ^= 1;
    check(!unwrapKey(s, wrapped, 48, fk), "a changed byte");
    wrapped[3] ^= 1;
    Bytes32 other{};
    other.fill(3);
    check(agree(other, sp, publicKey(other), sp, s2) && s2 != s && !unwrapKey(s2, wrapped, 48, fk), "another session opens nothing");
    Bytes32 zero{};
    check(!agree(cs, zero, cp, zero, s2), "a point that gives no secret");

    if (g_fail) return 1;
    std::printf("sessionseal_test: ok\n");
    return 0;
}
