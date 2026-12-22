// personal.h: the player's own resources from resources.vimp.app (kinds `page` and `theme`, docs/RESOURCES.md),
// read from the `personal` folder the launcher installs them into (VIMP_PERSONAL_DIR, or personal_dir in vimp.ini).
//
// A page is HTML, CSS and JavaScript with no Lua: it is shown over the game like a resource's page (nui.h), but
// in a sandbox of its own (cli/src/nui.rs): it calls no game function, sends nothing to any server, never takes
// the keyboard or the mouse, and loads nothing from the internet. What it gets is a fixed feed of what the player
// already sees (State below, as `message` events): never another player. A server turns pages off with
// `setr vimp_personal 0`; the player with personal_pages=0.
//
// A theme is theme.json: colours for VI:MP's own interface (ui_kit.h's palette). No code at all.
//
// Everything here is plain C++ (no game, no Windows): personal_test.cpp checks it.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace personal {

// ---- a small JSON reader (vimp-resource.json and theme.json) ---------------------------------------------------
struct Json {
    enum Type { NUL, BOOL, NUM, STR, ARR, OBJ } type = NUL;
    bool b = false;
    double n = 0;
    std::string s;
    std::vector<Json> a;
    std::vector<std::pair<std::string, Json>> o;
    const Json* get(const std::string& key) const {
        if (type != OBJ) return nullptr;
        for (auto& [k, v] : o)
            if (k == key) return &v;
        return nullptr;
    }
    std::string str(const std::string& key) const {
        const Json* v = get(key);
        return v && v->type == STR ? v->s : std::string();
    }
};

namespace detail {
struct Reader {
    const std::string& t;
    size_t i = 0;
    int depth = 0;
    void ws() {
        while (i < t.size() && (t[i] == ' ' || t[i] == '\t' || t[i] == '\n' || t[i] == '\r')) ++i;
    }
    bool lit(const char* w) {
        size_t n = std::char_traits<char>::length(w);
        if (t.compare(i, n, w) != 0) return false;
        i += n;
        return true;
    }
    static void utf8(std::string& out, uint32_t c) {
        if (c < 0x80) out += static_cast<char>(c);
        else if (c < 0x800) out += static_cast<char>(0xC0 | (c >> 6)), out += static_cast<char>(0x80 | (c & 0x3F));
        else if (c < 0x10000)
            out += static_cast<char>(0xE0 | (c >> 12)), out += static_cast<char>(0x80 | ((c >> 6) & 0x3F)),
                out += static_cast<char>(0x80 | (c & 0x3F));
        else
            out += static_cast<char>(0xF0 | (c >> 18)), out += static_cast<char>(0x80 | ((c >> 12) & 0x3F)),
                out += static_cast<char>(0x80 | ((c >> 6) & 0x3F)), out += static_cast<char>(0x80 | (c & 0x3F));
    }
    bool hex4(uint32_t& c) {
        if (i + 4 > t.size()) return false;
        c = 0;
        for (int k = 0; k < 4; ++k) {
            char h = t[i++];
            c <<= 4;
            if (h >= '0' && h <= '9') c |= static_cast<uint32_t>(h - '0');
            else if (h >= 'a' && h <= 'f') c |= static_cast<uint32_t>(h - 'a' + 10);
            else if (h >= 'A' && h <= 'F') c |= static_cast<uint32_t>(h - 'A' + 10);
            else return false;
        }
        return true;
    }
    bool string(std::string& out) {
        if (i >= t.size() || t[i] != '"') return false;
        ++i;
        while (i < t.size()) {
            char c = t[i++];
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 0x20) return false;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (i >= t.size()) return false;
            char e = t[i++];
            switch (e) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                uint32_t c1;
                if (!hex4(c1)) return false;
                if (c1 >= 0xD800 && c1 < 0xDC00 && t.compare(i, 2, "\\u") == 0) {
                    i += 2;
                    uint32_t c2;
                    if (!hex4(c2) || c2 < 0xDC00 || c2 > 0xDFFF) return false;
                    c1 = 0x10000 + ((c1 - 0xD800) << 10) + (c2 - 0xDC00);
                }
                utf8(out, c1);
                break;
            }
            default: return false;
            }
        }
        return false;
    }
    bool value(Json& v) {
        if (++depth > 32) return false;
        ws();
        bool ok = valueIn(v);
        --depth;
        return ok;
    }
    bool valueIn(Json& v) {
        if (i >= t.size()) return false;
        char c = t[i];
        if (c == '{') {
            v.type = Json::OBJ;
            ++i;
            ws();
            if (i < t.size() && t[i] == '}') return ++i, true;
            while (true) {
                ws();
                std::string k;
                if (!string(k)) return false;
                ws();
                if (i >= t.size() || t[i++] != ':') return false;
                Json x;
                if (!value(x)) return false;
                v.o.emplace_back(std::move(k), std::move(x));
                ws();
                if (i < t.size() && t[i] == ',') { ++i; continue; }
                if (i < t.size() && t[i] == '}') return ++i, true;
                return false;
            }
        }
        if (c == '[') {
            v.type = Json::ARR;
            ++i;
            ws();
            if (i < t.size() && t[i] == ']') return ++i, true;
            while (true) {
                Json x;
                if (!value(x)) return false;
                v.a.push_back(std::move(x));
                ws();
                if (i < t.size() && t[i] == ',') { ++i; continue; }
                if (i < t.size() && t[i] == ']') return ++i, true;
                return false;
            }
        }
        if (c == '"') return v.type = Json::STR, string(v.s);
        if (lit("true")) return v.type = Json::BOOL, v.b = true, true;
        if (lit("false")) return v.type = Json::BOOL, true;
        if (lit("null")) return true;
        size_t s = i;
        if (i < t.size() && t[i] == '-') ++i;
        while (i < t.size() && ((t[i] >= '0' && t[i] <= '9') || t[i] == '.' || t[i] == 'e' || t[i] == 'E' || t[i] == '+' || t[i] == '-')) ++i;
        if (i == s) return false;
        v.type = Json::NUM;
        v.n = std::atof(t.substr(s, i - s).c_str());
        return true;
    }
};
}  // namespace detail

inline bool parseJson(const std::string& text, Json& out) {
    detail::Reader r{text};
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF && static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF)
        r.i = 3;  // a byte order mark (Notepad)
    out = Json{};
    if (!r.value(out)) return false;
    r.ws();
    return r.i == text.size();
}

// ---- what a folder may hold (the hub's rules, vimp-resources/src/package.js) ---------------------------------
// The resource's id: 2 to 48 of a-z 0-9 - _, starting with a letter or a digit.
inline bool validName(const std::string& s) {
    if (s.size() < 2 || s.size() > 48) return false;
    for (size_t k = 0; k < s.size(); ++k) {
        char c = s[k];
        bool alnum = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (!alnum && (k == 0 || (c != '-' && c != '_'))) return false;
    }
    return true;
}

inline std::string extension(const std::string& path) {
    size_t slash = path.find_last_of('/'), dot = path.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return std::string();
    std::string e = path.substr(dot + 1);
    for (char& c : e) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    return e;
}

inline bool oneOf(const std::string& e, std::initializer_list<const char*> list) {
    for (const char* x : list)
        if (e == x) return true;
    return false;
}
inline bool pageFileOk(const std::string& path) {
    return oneOf(extension(path), {"html", "htm", "css", "js", "mjs", "json", "png", "jpg", "jpeg", "webp", "gif", "svg", "ttf",
                                   "otf", "woff", "woff2", "ogg", "mp3", "wav", "txt", "md"});
}
inline bool themeFileOk(const std::string& path) {
    return oneOf(extension(path), {"json", "png", "jpg", "jpeg", "webp", "svg", "ttf", "otf", "woff", "woff2", "txt", "md"});
}

// A path inside the folder, '/' between its parts: relative, no "." or ".." part, nothing a URL or a Windows path
// reads another way, at most 200 characters and 12 levels (the hub's limits).
inline bool validPath(const std::string& p) {
    if (p.empty() || p.size() > 200 || p[0] == '/') return false;
    int levels = 1;
    size_t start = 0;
    while (true) {
        size_t end = p.find('/', start);
        std::string part = p.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (part.empty() || part == "." || part == "..") return false;
        for (unsigned char c : part)
            if (c < 0x20 || c == 0x7F || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|' ||
                c == '%' || c == '#')
                return false;
        if (end == std::string::npos) break;
        start = end + 1;
        if (++levels > 12) return false;
    }
    return true;
}

// vimp-resource.json, as far as the client needs it.
struct Meta {
    std::string name, kind, title, version, page;
};
// Empty: fine. Otherwise why the folder is left out.
inline std::string readMeta(const std::string& text, const std::string& folder, Meta& m) {
    Json j;
    if (!parseJson(text, j) || j.type != Json::OBJ) return "vimp-resource.json is not a JSON object";
    m.name = j.str("name");
    m.kind = j.str("kind");
    m.title = j.str("title");
    m.version = j.str("version");
    m.page = j.str("page");
    if (m.name != folder) return "its name (" + m.name + ") is not its folder's";
    if (!validName(m.name)) return "not a resource name";
    if (m.kind != "page" && m.kind != "theme") return "kind " + (m.kind.empty() ? std::string("(none)") : m.kind) + " is not personal";
    if (m.kind == "page") {
        if (!validPath(m.page)) return "its page (" + m.page + ") is not a file path";
        std::string e = extension(m.page);
        if (e != "html" && e != "htm") return "its page (" + m.page + ") is not an .html file";
    }
    return std::string();
}

// ---- reading the folder ------------------------------------------------------------------------------------
// How much of a page goes to the page window (it is all in memory there): the hub's own limits are larger, but a
// page over these is not a HUD.
constexpr size_t kMaxFiles = 2000, kMaxFileBytes = 16u << 20, kMaxPageBytes = 32u << 20, kMaxAllBytes = 64u << 20;

struct Page {
    Meta meta;
    std::map<std::string, std::string> files;  // path in the folder ('/') -> bytes
    size_t bytes = 0;
};
struct Theme {
    Meta meta;
    std::string json;      // theme.json
    int64_t installed = 0; // when vimp-resource.json was written (the newest theme wins when vimp.ini names none)
};
struct Found {
    std::vector<Page> pages;
    std::vector<Theme> themes;
    std::vector<std::string> skipped;  // "name: why", for the log
};

inline bool readFile(const std::filesystem::path& p, std::string& out, size_t max) {
    std::error_code ec;
    auto size = std::filesystem::file_size(p, ec);
    if (ec || size > max) return false;
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    out.assign(static_cast<size_t>(size), '\0');
    if (size) f.read(out.data(), static_cast<std::streamsize>(size));
    return static_cast<bool>(f) || size == 0;
}

// Every page and theme in `dir` (one folder each). `pages`: read the pages' files too (not when they are off).
inline Found scan(const std::filesystem::path& dir, bool pages) {
    namespace fs = std::filesystem;
    Found out;
    std::error_code ec;
    if (dir.empty() || !fs::is_directory(dir, ec)) return out;
    std::vector<fs::path> folders;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_directory(ec) && !it->is_symlink(ec)) folders.push_back(it->path());
    std::sort(folders.begin(), folders.end());
    size_t all = 0;
    for (const fs::path& f : folders) {
        std::string folder = f.filename().u8string();
        if (!validName(folder)) continue;  // not a resource's name: not ours to show or to name in the log
        std::string text;
        if (!readFile(f / "vimp-resource.json", text, 64 * 1024)) {
            out.skipped.push_back(folder + ": no vimp-resource.json");
            continue;
        }
        Meta m;
        std::string why = readMeta(text, folder, m);
        if (!why.empty()) {
            out.skipped.push_back(folder + ": " + why);
            continue;
        }
        if (m.kind == "theme") {
            Theme t;
            t.meta = m;
            if (!readFile(f / "theme.json", t.json, 256 * 1024)) {
                out.skipped.push_back(folder + ": no theme.json");
                continue;
            }
            auto w = fs::last_write_time(f / "vimp-resource.json", ec);
            t.installed = ec ? 0 : static_cast<int64_t>(w.time_since_epoch().count());
            out.themes.push_back(std::move(t));
            continue;
        }
        if (!pages) continue;
        Page p;
        p.meta = m;
        bool bad = false;
        for (fs::recursive_directory_iterator it(f, fs::directory_options::none, ec), end; !ec && it != end; it.increment(ec)) {
            if (it->is_symlink(ec)) {
                if (it->is_directory(ec)) it.disable_recursion_pending();
                continue;  // links are never followed (the hub refuses them anyway)
            }
            if (it->is_directory(ec)) continue;
            std::string rel = fs::relative(it->path(), f, ec).generic_u8string();
            if (ec || !validPath(rel) || !pageFileOk(rel)) continue;  // vimp-resource.json goes too: it is .json
            if (p.files.size() >= kMaxFiles) { bad = true; why = "more than 2000 files"; break; }
            std::string bytes;
            if (!readFile(it->path(), bytes, kMaxFileBytes)) { bad = true; why = rel + " is over 16 MB or unreadable"; break; }
            p.bytes += bytes.size();
            if (p.bytes > kMaxPageBytes) { bad = true; why = "over 32 MB"; break; }
            p.files.emplace(rel, std::move(bytes));
        }
        if (!bad && !p.files.count(m.page)) bad = true, why = "its page " + m.page + " is not there";
        if (!bad && all + p.bytes > kMaxAllBytes) bad = true, why = "the pages together are over 64 MB";
        if (bad) {
            out.skipped.push_back(folder + ": " + why);
            continue;
        }
        all += p.bytes;
        out.pages.push_back(std::move(p));
    }
    return out;
}

// ---- themes ------------------------------------------------------------------------------------------------
// The colours a theme may set: ui_kit.h's palette, by the names in theme.json's "colors".
inline const std::vector<std::pair<const char*, const char*>>& colourNames() {
    static const std::vector<std::pair<const char*, const char*>> v = {
        {"night0", "the darkest background"}, {"night2", "panels"},        {"flamingo", "the main accent"},
        {"sunset", "the second accent"},      {"aqua", "highlights"},      {"sun", "gold, the badge"},
        {"sand", "text"},                     {"mist", "quiet text"},      {"mist2", "quieter text, lines"},
        {"ok", "good (health, ping)"},        {"warn", "careful"},         {"danger", "bad"},
    };
    return v;
}

// "#RRGGBB" or "RRGGBB" (or "#RGB") as 0xRRGGBB; false for anything else.
inline bool parseColour(const std::string& s, uint32_t& out) {
    std::string h = !s.empty() && s[0] == '#' ? s.substr(1) : s;
    if (h.size() == 3) h = std::string{h[0], h[0], h[1], h[1], h[2], h[2]};
    if (h.size() != 6) return false;
    uint32_t v = 0;
    for (char c : h) {
        v <<= 4;
        if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
        else return false;
    }
    out = v;
    return true;
}

// theme.json's colours: {"colors": {"flamingo": "#FF4F8B", ...}}. Unknown names and bad values go to `problems`.
inline std::map<std::string, uint32_t> themeColours(const std::string& text, std::vector<std::string>& problems) {
    std::map<std::string, uint32_t> out;
    Json j;
    if (!parseJson(text, j) || j.type != Json::OBJ) {
        problems.push_back("theme.json is not a JSON object");
        return out;
    }
    const Json* c = j.get("colors");
    if (!c) c = j.get("colours");
    if (!c || c->type != Json::OBJ) {
        problems.push_back("theme.json has no \"colors\" object");
        return out;
    }
    for (auto& [k, v] : c->o) {
        bool known = false;
        for (auto& [name, what] : colourNames()) known = known || k == name;
        uint32_t rgb = 0;
        if (!known) problems.push_back("unknown colour " + k);
        else if (v.type != Json::STR || !parseColour(v.s, rgb)) problems.push_back(k + ": not a #RRGGBB colour");
        else out[k] = rgb;
    }
    return out;
}

// Which theme: vimp.ini's `theme` (a name, or none/off), else the one installed last. -1: none.
inline int pickTheme(const std::vector<Theme>& themes, const std::string& wanted) {
    if (wanted == "none" || wanted == "off" || wanted == "0") return -1;
    if (!wanted.empty()) {
        for (size_t k = 0; k < themes.size(); ++k)
            if (themes[k].meta.name == wanted) return static_cast<int>(k);
        return -1;
    }
    int best = -1;
    for (size_t k = 0; k < themes.size(); ++k)
        if (best < 0 || themes[k].installed > themes[static_cast<size_t>(best)].installed) best = static_cast<int>(k);
    return best;
}

// ---- the feed --------------------------------------------------------------------------------------------
// The game's hash of a name (joaat), lowercase.
inline uint32_t joaat(const char* s) {
    uint32_t h = 0;
    for (; *s; ++s) {
        char c = *s >= 'A' && *s <= 'Z' ? static_cast<char>(*s - 'A' + 'a') : *s;
        h += static_cast<unsigned char>(c);
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    h += h << 15;
    return h;
}

// The weather's id (SET_WEATHER_TYPE's names, the trainer's list) from its hash; "" when not one of them.
inline std::string weatherName(uint32_t hash) {
    static const char* const kNames[] = {
        "am_highpressure", "am_highpressure_cool", "am_clear", "am_clear_cool", "am_sunny", "am_scattered_clouds", "am_clouds",
        "am_mixed", "am_mixed_heavy", "am_overcast_light", "am_overcast_bright", "am_overcast", "am_haze", "am_haze_cool",
        "am_veryhaze", "am_misty", "am_patchymist", "am_fog", "am_veryfoggy", "am_seafog", "am_drizzle", "am_shower",
        "am_heavyshowera", "am_heavyshowerb", "am_rain", "am_heavyrain", "am_convection", "am_thunder", "am_thunder_lightning",
        "am_thunder_storm", "am_tropical_storm", "am_hurricane", "sandstorm", "highpressure", "sunny", "misty", "fog", "clouds",
        "overcastdark", "drizzle", "rain", "thunder", "thunderstorm", "hurricane", "shower"};
    for (const char* n : kNames)
        if (joaat(n) == hash) return n;
    return std::string();
}

// What a page is told, ten times a second: only what the player already sees on their own screen.
struct State {
    bool alive = true;
    int health = 0, maxHealth = 0;
    float x = 0, y = 0, z = 0;
    float heading = 0;           // the character's, in degrees 0 to 360, the game's way (90 is west, as in GTA V)
    float camHeading = 0;        // the camera's, the same way: where the player looks (what a compass shows)
    float speed = 0;             // metres a second, on foot or in a vehicle
    bool inVehicle = false, driver = false;
    float engine = -1, body = -1;  // the vehicle's health, 0 to 1000 (-1: on foot)
    int hour = 0, minute = 0;
    uint32_t weatherHash = 0;
    bool voiceOn = false, talking = false;
    std::string voiceMode = "ptt";
    float voiceRange = 0;
    bool paused = false;
};

// A heading for the feed: this build gives angles in radians; pages get degrees, 0 to 360 (as documented).
inline float headingDegrees(float radians) {
    if (!std::isfinite(radians)) return 0.0f;
    float d = std::fmod(radians * 57.2957795f, 360.0f);
    if (d < 0) d += 360.0f;
    return d >= 359.95f ? 0.0f : d;  // so it never prints as 360.0
}

inline std::string jsonNumber(double v, int decimals) {
    if (!std::isfinite(v)) return "0";
    char b[48];
    std::snprintf(b, sizeof b, "%.*f", decimals, v);
    return b;
}

inline std::string stateJson(const State& s) {
    std::string w = weatherName(s.weatherHash);
    std::string o = "{\"type\":\"vimp:state\",\"version\":1";
    o += ",\"alive\":" + std::string(s.alive ? "true" : "false");
    o += ",\"health\":" + std::to_string(s.health) + ",\"maxHealth\":" + std::to_string(s.maxHealth);
    o += ",\"position\":[" + jsonNumber(s.x, 2) + "," + jsonNumber(s.y, 2) + "," + jsonNumber(s.z, 2) + "]";
    o += ",\"heading\":" + jsonNumber(s.heading, 1) + ",\"camHeading\":" + jsonNumber(s.camHeading, 1);
    o += ",\"speed\":" + jsonNumber(s.speed, 2) + ",\"kmh\":" + jsonNumber(s.speed * 3.6, 0) + ",\"mph\":" + jsonNumber(s.speed * 2.236936, 0);
    o += ",\"vehicle\":";
    if (s.inVehicle)
        o += "{\"driver\":" + std::string(s.driver ? "true" : "false") + ",\"engine\":" + jsonNumber(s.engine, 0) +
             ",\"body\":" + jsonNumber(s.body, 0) + "}";
    else
        o += "null";
    o += ",\"time\":{\"hour\":" + std::to_string(s.hour) + ",\"minute\":" + std::to_string(s.minute) + "}";
    o += ",\"weather\":" + (w.empty() ? std::string("null") : "\"" + w + "\"") + ",\"weatherHash\":" + std::to_string(s.weatherHash);
    o += ",\"voice\":{\"on\":" + std::string(s.voiceOn ? "true" : "false") + ",\"talking\":" + (s.talking ? "true" : "false") +
         ",\"mode\":\"" + s.voiceMode + "\",\"range\":" + jsonNumber(s.voiceRange, 1) + "}";
    o += ",\"paused\":" + std::string(s.paused ? "true" : "false") + "}";
    return o;
}

}  // namespace personal
