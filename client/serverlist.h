// serverlist.h: the in-game server list (F2 > Servers, lobby.h) as text, no game: what `vimp servers --public --tsv`
// prints read into rows, put in the order they are shown, and the command line that starts the game on one.
//
// A line is one server, its fields split by tabs: group (saved or public), label, address, online (1/0), name,
// players, max players, ping in ms, same protocol (1/0), password (1/0), official (1/0). A line that is not that is
// skipped; fields an older vimp.exe does not print count as 0.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace serverlist {

struct Server {
    std::string group;  // "saved" or "public"
    std::string label, addr, name;
    bool online = false, same = false, locked = false, official = false;
    int players = 0, max = 0, ping = 0;
};

inline std::vector<std::string> split(const std::string& line, char sep) {
    std::vector<std::string> out;
    size_t at = 0;
    while (true) {
        size_t next = line.find(sep, at);
        out.push_back(line.substr(at, next == std::string::npos ? std::string::npos : next - at));
        if (next == std::string::npos) break;
        at = next + 1;
    }
    return out;
}

inline std::vector<Server> parse(const std::string& text) {
    std::vector<Server> out;
    for (std::string line : split(text, '\n')) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::vector<std::string> f = split(line, '\t');
        if (f.size() < 3 || (f[0] != "saved" && f[0] != "public") || f[2].empty()) continue;
        f.resize(11);
        auto num = [](const std::string& s) { return std::max(0, std::atoi(s.c_str())); };
        Server s;
        s.group = f[0];
        s.label = f[1];
        s.addr = f[2];
        s.online = f[3] == "1";
        s.name = f[4];
        s.players = num(f[5]);
        s.max = num(f[6]);
        s.ping = num(f[7]);
        s.same = f[8] == "1";
        s.locked = f[9] == "1";
        s.official = f[10] == "1";
        out.push_back(std::move(s));
    }
    return out;
}

// What the row says: the server's own name when it answered, else the label it is saved or listed under.
inline std::string title(const Server& s) { return s.online && !s.name.empty() ? s.name : (s.label.empty() ? s.addr : s.label); }

// The value on the right of the row.
inline std::string value(const Server& s) {
    if (!s.online) return "offline";
    std::string v = std::to_string(s.players) + "/" + std::to_string(s.max) + " · " + std::to_string(s.ping) + " ms";
    if (s.locked) v += " · password";
    if (!s.same) v += " · other version";
    return v;
}

// Saved servers first, as saved; then the public ones: official first, then the ones that answer, the fullest first.
inline void order(std::vector<Server>& v) {
    std::stable_sort(v.begin(), v.end(), [](const Server& a, const Server& b) {
        if (a.group != b.group) return a.group == "saved";
        if (a.group == "saved") return false;
        if (a.official != b.official) return a.official;
        if (a.online != b.online) return a.online;
        return a.players > b.players;
    });
}

// One argument for a Windows command line (CommandLineToArgvW's rules): quoted, quotes and the backslashes before
// them doubled.
inline std::wstring quoteArg(const std::wstring& a) {
    std::wstring out = L"\"";
    size_t slashes = 0;
    for (wchar_t c : a) {
        if (c == L'\\') {
            ++slashes;
            continue;
        }
        if (c == L'"') {
            out.append(slashes * 2 + 1, L'\\');
            out += L'"';
        } else {
            out.append(slashes, L'\\');
            out += c;
        }
        slashes = 0;
    }
    out.append(slashes * 2, L'\\');
    out += L'"';
    return out;
}

// `"<vimp.exe>" play "<addr>" --larp "<the layer's program>" --after-pid <pid>`: the game closes itself, and this
// vimp.exe starts it again on that server (cli/src/main.rs, cmd_play).
inline std::wstring playCommand(const std::wstring& vimpExe, const std::wstring& addr, const std::wstring& layerExe, uint32_t pid) {
    std::wstring c = quoteArg(vimpExe) + L" play " + quoteArg(addr);
    if (!layerExe.empty()) c += L" --larp " + quoteArg(layerExe);
    c += L" --after-pid " + std::to_wstring(pid);
    return c;
}

// `"<vimp.exe>" servers --public --tsv`.
inline std::wstring listCommand(const std::wstring& vimpExe) { return quoteArg(vimpExe) + L" servers --public --tsv"; }

}  // namespace serverlist
