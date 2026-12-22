// serverkeys_test: serverkeys.h (per-server keys: HMAC-SHA256, the key for a server, what HELLO says). No game, no
// server. The HMAC answers are RFC 4231's test cases 1, 2 and 6.
#include "serverkeys.h"

#include <cstdio>

static int g_fail = 0;
static void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++g_fail;
    }
}

int main() {
    using namespace serverkeys;
    using filecache::hex;
    check(hex(hmac(std::string(20, '\x0b'), "Hi There")) ==
              "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7",
          "RFC 4231 case 1");
    check(hex(hmac("Jefe", "what do ya want for nothing?")) ==
              "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843",
          "RFC 4231 case 2");
    check(hex(hmac(std::string(131, '\xaa'), "Test Using Larger Than Block-Size Key - Hash Key First")) ==
              "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54",
          "RFC 4231 case 6 (a key longer than a block)");

    const std::string secret = "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff";
    std::string a = derive(secret, "play.example.com:7788");
    check(a.size() == 40, "40 hex digits");
    check(a == derive(secret, "  PLAY.example.com:7788 "), "the same server, the same key");
    check(a != derive(secret, "play.example.com:7789"), "another port, another key");
    check(a != derive(secret + "0", "play.example.com:7788"), "another PC, another key");

    check(listed("a.example:1\nplay.example.com:7788\n", "Play.Example.com:7788"), "listed");
    check(!listed("a.example:1\n", "play.example.com:7788"), "not listed");
    check(!listed("\n\n", ""), "an empty line is no server");

    const std::string install = "0123456789abcdef0123456789abcdef01234567";
    Choice off = choose(false, install, secret, "s:1", false, false);
    check(off.key == install && off.serverKey.empty() && off.installKey, "off: as before");
    Choice fresh = choose(true, install, secret, "s:1", false, false);
    check(fresh.key == fresh.serverKey && fresh.key != install && !fresh.installKey, "a new server never gets the install's key");
    Choice known = choose(true, install, secret, "s:1", true, false);
    check(known.key == install && known.serverKey == fresh.serverKey && known.installKey, "played on before: both");
    Choice given = choose(true, install, secret, "s:1", false, true);
    check(given.key == install && given.installKey, "listed in license-servers.txt: both");
    Choice nosecret = choose(true, install, "", "s:1", false, false);
    check(nosecret.key == install && nosecret.serverKey.empty(), "no secret could be made: as before");

    if (g_fail == 0) std::printf("serverkeys_test: all passed\n");
    return g_fail == 0 ? 0 : 1;
}
