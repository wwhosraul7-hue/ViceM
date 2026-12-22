// Per-server keys (server_keys in vimp.ini, on by default; docs/SERVER-KEYS.md). The install's key (license.key) has been said in
// HELLO to every server, so any server could keep it and be this player on another. With server_keys on, each server
// gets a key of its own instead: HMAC-SHA256 of the server's address under a secret that never leaves this PC
// (server-keys.key beside license.key), cut to 40 hex digits. A server can do nothing with it anywhere else, and
// the secret cannot be worked out from it.
//
// A server this PC played on before already has the install's key, and knows the player by it. There the game
// says the install's key as before and its server key at the end of HELLO; a server that knows per-server keys
// links the two once (server/src/keys.rs), and the player keeps their license. A server new to this PC is never
// told the install's key: it gets only the server key, in the install key's place and at the end, so an older
// server knows the player by it too. "Played on before": the launcher's history from before per-server keys
// (VIMP_KNOWN_SERVER), or license-servers.txt, every server this game has said the install's key to.
//
// Std only (no game), so serverkeys_test.cpp runs anywhere.
#pragma once

#include "filecache.h"

#include <cctype>
#include <string>

namespace serverkeys {

// HMAC-SHA256 (RFC 2104) on filecache.h's SHA-256.
inline filecache::Hash hmac(const std::string& key, const std::string& msg) {
    std::string k = key.size() > 64 ? std::string(reinterpret_cast<const char*>(filecache::sha256(key).data()), 32) : key;
    k.resize(64, '\0');
    std::string inner(64, '\0'), outer(64, '\0');
    for (size_t i = 0; i < 64; ++i) {
        inner[i] = static_cast<char>(k[i] ^ 0x36);
        outer[i] = static_cast<char>(k[i] ^ 0x5c);
    }
    filecache::Hash ih = filecache::sha256(inner + msg);
    return filecache::sha256(outer + std::string(reinterpret_cast<const char*>(ih.data()), ih.size()));
}

// The address as the launcher passes it, blanks off and in lower case: the same server, the same key.
inline std::string normalize(const std::string& server) {
    size_t a = 0, b = server.size();
    while (a < b && std::isspace(static_cast<unsigned char>(server[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(server[b - 1]))) --b;
    std::string s = server.substr(a, b - a);
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// The key for one server: 40 hex digits (what a key in HELLO may be: 16 to 64 letters and digits).
inline std::string derive(const std::string& secret, const std::string& server) {
    return filecache::hex(hmac(secret, "vimp-server-key:" + normalize(server))).substr(0, 40);
}

// Whether `server` is a line of license-servers.txt.
inline bool listed(const std::string& text, const std::string& server) {
    std::string want = normalize(server);
    size_t at = 0;
    while (at <= text.size()) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        if (normalize(text.substr(at, nl - at)) == want && !want.empty()) return true;
        at = nl + 1;
    }
    return false;
}

// What HELLO says: `key` where the install's key always was, `serverKey` at the end (empty: nothing there), and
// whether the install's key was said (then the server goes into license-servers.txt).
struct Choice {
    std::string key;
    std::string serverKey;
    bool installKey = false;
};

// on: server_keys (on unless 0). secret: server-keys.key (empty: none could be made, so as before). known: the launcher says
// this PC played there before per-server keys; given: license-servers.txt lists it.
inline Choice choose(bool on, const std::string& installKey, const std::string& secret, const std::string& server,
                     bool known, bool given) {
    Choice c;
    if (!on || secret.empty()) {
        c.key = installKey;
        c.installKey = !installKey.empty();
        return c;
    }
    c.serverKey = derive(secret, server);
    if ((known || given) && !installKey.empty()) {
        c.key = installKey;
        c.installKey = true;
    } else {
        c.key = c.serverKey;
    }
    return c;
}

}  // namespace serverkeys
