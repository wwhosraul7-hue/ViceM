// filecache_test: filecache.h (the resource cache: SHA-256, where a file goes, reading back only a right file).
// No game, no server. The hashes are FIPS 180-4's examples; the launcher's (cli/src/rescache.rs) use the same layout.
#include "filecache.h"

#include <cstdio>
#include <cstdlib>

static int g_fail = 0;
static void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++g_fail;
    }
}

int main() {
    using namespace filecache;
    namespace fs = std::filesystem;
    check(hex(sha256("")) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "sha256 of nothing");
    check(hex(sha256("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "sha256 of abc");
    check(hex(sha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")) ==
              "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1",
          "sha256 of 56 bytes (two padding blocks)");
    check(hex(sha256(std::string(1000000, 'a'))) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0",
          "sha256 of a million a");

    {
        // RFC 8439, 2.4.2.
        Key key;
        for (int i = 0; i < 32; ++i) key[i] = uint8_t(i);
        const uint8_t nonce[12] = {0, 0, 0, 0, 0, 0, 0, 0x4a, 0, 0, 0, 0};
        std::string t = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";
        chacha20(key, nonce, 1, reinterpret_cast<uint8_t*>(&t[0]), t.size());
        check(uint8_t(t[0]) == 0x6e && uint8_t(t[1]) == 0x2e && uint8_t(t[63]) == 0xd8 && uint8_t(t[64]) == 0x07 &&
                  uint8_t(t[t.size() - 1]) == 0x4d,
              "chacha20: the RFC's example");
        Key k{};
        k.fill(7);
        std::string plain = "RegisterCommand('x', function() end)";
        std::string s = seal(k, plain), back;
        check(s.find("Register") == std::string::npos, "sealed: nothing of it shows");
        check(open(k, s, back) && back == plain, "sealed: opens");
        Key other{};
        other.fill(8);
        check(!open(other, s, back), "sealed: not with another key");
        // The bytes proto/src/seal.rs gives for the same file and key (seal_matches_the_game in its tests).
        check(hex(sha256(seal(k, "print(1)"))) == "a1d7b0195eae3ae0978968309ca22da50dcf4ccf71f1b4a32ebbb6cfaaf71713", "sealed: the same bytes as the server");
    }

    fs::path dir = fs::temp_directory_path() / "vimp-filecache-test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    const std::string body = "print('hi')";
    Hash h = sha256(body);
    check(pathOf(dir, h) == dir / hex(h).substr(0, 2) / hex(h), "layout: two hex digits, then the hash");
    std::string out;
    check(!read(dir, h, body.size(), out), "nothing cached yet");
    check(write(dir, body), "written");
    check(read(dir, h, body.size(), out) && out == body, "read back");
    check(write(dir, body), "written again (already there)");
    // A file whose bytes changed is not taken, and is removed.
    {
        std::ofstream f(pathOf(dir, h), std::ios::binary | std::ios::trunc);
        f << "print('ho')";
    }
    out.clear();
    check(!read(dir, h, body.size(), out) && out.empty(), "a changed file is not taken");
    check(!fs::exists(pathOf(dir, h)), "and is removed");
    // A file of another size: the same.
    write(dir, body);
    check(!read(dir, h, body.size() + 1, out), "wrong size not taken");
    check(!read("", h, body.size(), out) && !write("", body), "no cache folder: nothing");
    fs::remove_all(dir, ec);
    if (g_fail) return 1;
    std::printf("filecache_test: ok\n");
    return 0;
}
