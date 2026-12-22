// chatcmd.h: the chat's commands ("/help", "/players", "/time 14:30"), without the game.
//
// What each command is called and does, the words of a line, coordinates and clock times, the commands a server
// lists in its info.json ("vimpChat"), completion with Tab and /me lines. vimp.cpp runs the commands (they need
// the game's natives); chatcmd_test.cpp checks this part.
#pragma once
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

namespace chatcmd {

enum Where { LOCAL, SERVER, DEBUG };

struct Spec {
    const char* name;  // without the "/"
    const char* args;  // "" when it takes none
    const char* what;
    Where where;
};

// Ours, run in this game. The server's are listed below so /help can say what they do; which of them a server has
// comes from its info.json. A server command with the name of one of ours goes to the server (it wins).
inline const std::vector<Spec>& specs() {
    static const std::vector<Spec> s = {
        {"help", "[command]", "the commands and how to use them", LOCAL},
        {"clear", "", "empties your chat (only yours)", LOCAL},
        {"me", "<action>", "says what you do: * Name waves", LOCAL},
        {"players", "", "who is in the server, with ids and distances", LOCAL},
        {"id", "", "your id and name in this server", LOCAL},
        {"pos", "", "where you are (copied to the clipboard)", LOCAL},
        {"time", "[hh[:mm] | day | night]", "the clock, or set it (only in your game)", LOCAL},
        {"kill", "", "your character dies (to respawn)", LOCAL},
        {"ping", "", "your ping to the server", LOCAL},
        {"fps", "", "frames a second; again: a counter on screen, on or off", LOCAL},
        // The server's (server/src/pvp.rs, admin.rs).
        {"passive", "[status]", "passive mode: nobody can hurt you, you hurt nobody", SERVER},
        {"pvp", "[status]", "back to PvP", SERVER},
        {"team", "<1-8 | 0>", "join a team (0: none)", SERVER},
        {"kick", "<id> [reason]", "admins: puts a player out", SERVER},
        {"ban", "<id> [reason]", "admins: bans a player", SERVER},
        {"unban", "<name>", "admins: takes a ban away", SERVER},
        {"banlist", "", "admins: the bans", SERVER},
        // Ours, for tests: only with debug=1 in vimp.ini, and only with the "/" (vimp.ini.example says more).
        {"ents", "", "the remote players and cars, and marks over them", DEBUG},
        {"mark", "<text>", "a line in vimp.log with the time and where you are", DEBUG},
        {"clearworld", "[peds | cars]", "the game's own people and cars within 150 m go", DEBUG},
        {"tasks", "", "the tasks of your character, in the log", DEBUG},
        {"scripts", "[kill <name>]", "the game scripts that run", DEBUG},
        {"controls", "", "15 s of control numbers, in the log", DEBUG},
    };
    return s;
}

inline const Spec* find(const std::string& name) {
    for (const Spec& s : specs())
        if (name == s.name) return &s;
    return nullptr;
}

inline std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// "/Help me" -> "help"; "" for a line that is not a command (no "/" first, or only "/").
inline std::string word(const std::string& line) {
    if (line.empty() || line[0] != '/') return "";
    size_t end = line.find(' ', 1);
    return lower(line.substr(1, end == std::string::npos ? std::string::npos : end - 1));
}

// What follows the command and its spaces: "/me waves  hi" -> "waves  hi".
inline std::string rest(const std::string& line) {
    size_t sp = line.find(' ');
    if (sp == std::string::npos) return "";
    size_t at = line.find_first_not_of(' ', sp);
    return at == std::string::npos ? "" : line.substr(at);
}

// The words after the command (spaces and commas part them).
inline std::vector<std::string> args(const std::string& line) {
    std::vector<std::string> out;
    std::string r = rest(line), cur;
    for (char c : r) {
        if (c == ' ' || c == ',') {
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

// "14", "14:30", "7:05", "day" (12:00), "night" (0:00), "dawn" (6:00), "dusk" (19:00).
inline bool clock(const std::string& raw, int& h, int& m) {
    std::string s = lower(raw);
    struct Named { const char* n; int h; };
    static const Named named[] = {{"day", 12}, {"noon", 12}, {"night", 0}, {"midnight", 0}, {"dawn", 6}, {"dusk", 19},
                                  {"dia", 12}, {"noche", 0}, {"amanecer", 6}, {"atardecer", 19}};
    for (const Named& n : named)
        if (s == n.n) { h = n.h; m = 0; return true; }
    size_t colon = s.find(':');
    std::string hs = s.substr(0, colon), ms = colon == std::string::npos ? "0" : s.substr(colon + 1);
    if (hs.empty() || hs.size() > 2 || ms.empty() || ms.size() > 2) return false;
    for (char c : hs + ms)
        if (!std::isdigit(static_cast<unsigned char>(c))) return false;
    h = std::atoi(hs.c_str());
    m = std::atoi(ms.c_str());
    return h >= 0 && h <= 23 && m >= 0 && m <= 59;
}

// What a server says about its chat in info.json (server/src/http.rs):
//   "vimpChat":{"commands":["passive","pvp","team"]}
// false: it says nothing (an older server); then every command we do not run goes to it, as before.
struct ServerChat {
    bool listed = false;
    bool fallback = false;
    std::vector<std::string> commands;
};

inline ServerChat serverChat(const std::string& json) {
    ServerChat out;
    size_t at = json.find("\"vimpChat\"");
    if (at == std::string::npos) return out;
    size_t open = json.find('{', at), close = open == std::string::npos ? open : json.find('}', open);
    if (close == std::string::npos) return out;
    std::string obj = json.substr(open, close - open + 1);
    out.listed = true;
    size_t cap = obj.find("\"commandFallback\"");
    if (cap != std::string::npos) {
        size_t colon = obj.find_first_not_of(" \r\n\t", cap + sizeof("\"commandFallback\"") - 1);
        if (colon != std::string::npos && obj[colon] == ':') {
            size_t value = obj.find_first_not_of(" \r\n\t", colon + 1);
            out.fallback = value != std::string::npos && obj.compare(value, 4, "true") == 0 &&
                           value + 4 < obj.size() && std::string(",} \r\n\t").find(obj[value + 4]) != std::string::npos;
        }
    }
    size_t c = obj.find("\"commands\"");
    if (c != std::string::npos) {
        size_t lb = obj.find('[', c), rb = lb == std::string::npos ? lb : obj.find(']', lb);
        if (rb != std::string::npos) {
            std::string list = obj.substr(lb + 1, rb - lb - 1), cur;
            bool in = false;
            for (char ch : list) {
                if (ch == '"') {
                    if (in && !cur.empty() && cur.size() <= 32) out.commands.push_back(lower(cur));
                    cur.clear();
                    in = !in;
                } else if (in && ch != '\\') {
                    cur += ch;
                }
            }
        }
    }
    return out;
}

inline bool has(const std::vector<std::string>& v, const std::string& w) {
    for (const std::string& s : v)
        if (s == w) return true;
    return false;
}

// Where a "/word" line goes.
enum Route {
    RUN_HERE,      // one of ours (LOCAL)
    TO_SERVER,     // the server's, or a server that does not list its commands
    UNKNOWN,       // a server that lists its commands, and this is none of them nor ours
    TO_FALLBACK,   // a server that explicitly handles an unknown command for the sender only
};

inline Route route(const std::string& w, const ServerChat& srv) {
    // /me is a chat line the others' clients draw as an action: it goes to the server as it is.
    if (w == "me") return TO_SERVER;
    if (srv.listed && has(srv.commands, w)) return TO_SERVER;  // the server's wins
    const Spec* s = find(w);
    if (s && s->where == LOCAL) return RUN_HERE;
    if (!srv.listed) return TO_SERVER;
    return srv.fallback ? TO_FALLBACK : UNKNOWN;
}

// KIND_EVENT header (u16 LE name length + name). This command's body is UTF-8, not a script-event payload.
inline std::vector<uint8_t> fallbackRequest(const std::string& line) {
    const std::string event = "__vimp_internal:chatFallback";
    std::vector<uint8_t> body{static_cast<uint8_t>(event.size()), 0};
    body.insert(body.end(), event.begin(), event.end());
    body.insert(body.end(), line.begin(), line.end());
    return body;
}

// The commands that start with `prefix` (no "/"), ours then the server's, each once, for the list over the entry
// line and for Tab. Our DEBUG ones are left out unless `debug`.
struct Match { std::string name, args, what; bool server; };

inline std::vector<Match> matches(const std::string& prefix, const ServerChat& srv, bool debug) {
    std::vector<Match> out;
    std::string p = lower(prefix);
    auto add = [&](const std::string& n, const char* a, const char* w, bool server) {
        if (n.rfind(p, 0) != 0) return;
        for (const Match& m : out)
            if (m.name == n) return;
        out.push_back({n, a, w, server});
    };
    for (const Spec& s : specs()) {
        if (s.where == LOCAL && !(srv.listed && has(srv.commands, s.name))) add(s.name, s.args, s.what, false);
        if (s.where == DEBUG && debug) add(s.name, s.args, s.what, false);
    }
    for (const std::string& c : srv.commands) {
        const Spec* s = find(c);
        add(c, s ? s->args : "", s ? s->what : "a command of the server", true);
    }
    if (!srv.listed)  // an older server: its usual commands, as a guess
        for (const Spec& s : specs())
            if (s.where == SERVER) add(s.name, s.args, s.what, true);
    return out;
}

// What Tab makes of `line` ("/pl" -> "/players "): the one command that fits, with a space; else the longest start
// all the ones that fit share. `line` unchanged when there is nothing to add.
inline std::string complete(const std::string& line, const std::vector<Match>& fit) {
    if (line.empty() || line[0] != '/' || line.find(' ') != std::string::npos || fit.empty()) return line;
    if (fit.size() == 1) return "/" + fit[0].name + " ";
    std::string common = fit[0].name;
    for (const Match& m : fit) {
        size_t n = 0;
        while (n < common.size() && n < m.name.size() && common[n] == m.name[n]) ++n;
        common.resize(n);
    }
    return common.size() + 1 > line.size() ? "/" + common : line;
}

// "/me waves" from a player: the action ("waves"), else "".
inline std::string meAction(const std::string& body) {
    if (body.size() < 5 || lower(body.substr(0, 4)) != "/me ") return "";
    size_t at = body.find_first_not_of(' ', 4);
    return at == std::string::npos ? "" : body.substr(at);
}

}  // namespace chatcmd
