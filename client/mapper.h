// Maps of resources: props placed from a file (`map 'maps/plaza.rmp'` in fxmanifest.lua), made and removed by distance
// on each client, as a ymap is in FiveM. Every player loads the same file, so every player sees the same props; a
// prop of a map is local to each game and is not synced.
//
// Two formats are read:
//  - `.rmp` (GTA6 Mapper's export, "MAPLOADER_WORLD 1" to "3" on its first line), one entry a line:
//      A <id> <model key> x y z heading type name                  add (type 0 a prop; 1, a vehicle, is left out)
//      P <id> <model key> x y z heading 0 name collision damageable lod   a prop with its settings (versions 2, 3)
//      H <id> name x y z radius                                     hide the game's own object of that name there
//      R <id> name x y z radius <model key|0> x y z heading 0 name  hide it and put another (0: the same model)
//    Headings are degrees; a model key is the game's 64-bit key in decimal, a name is hashed (name64).
//  - IMZ Map Editor's XML (`<IMZMap>`): <Item kind="prop" key="0x..." x y z pitch roll yaw frozen collision visible
//    invincible/> and <Hide key="0x..." x y z radius/>; angles in degrees.
// Both are read here from scratch (std only, so mapper_test.cpp runs anywhere); the game side is the Game class
// vimp.cpp gives Runtime::tick.
#pragma once

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace mapper {

// What the client keeps of every map, at most.
constexpr size_t kMaxItemsPerMap = 16384;
constexpr size_t kMaxItemsTotal = 65536;
constexpr size_t kMaxFileBytes = 8u << 20;

struct Item {
    uint64_t model = 0;
    float pos[3] = {};
    float rot[3] = {};  // pitch, roll, yaw (degrees)
    bool frozen = true, collision = true, visible = true, invincible = true;
    int lod = 0;  // 0: the model's own draw distance
};

struct Hide {
    uint64_t model = 0;
    float pos[3] = {};
    float radius = 0.5f;
};

struct Map {
    std::vector<Item> items;
    std::vector<Hide> hides;
    size_t vehicles = 0;  // vehicles and people the file places: left out
    std::string error;    // set when the file could not be read
};

// The game's 64-bit key of a model name: the first 64 bits of MurmurHash3 x64 128 (seed 0) of the name in lower case.
inline uint64_t name64(std::string_view name) {
    auto rotl = [](uint64_t x, int r) { return (x << r) | (x >> (64 - r)); };
    auto fmix = [](uint64_t k) {
        k ^= k >> 33;
        k *= 0xff51afd7ed558ccdull;
        k ^= k >> 33;
        k *= 0xc4ceb9fe1a85ec53ull;
        k ^= k >> 33;
        return k;
    };
    std::string s(name);
    for (auto& c : s) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
    const auto* data = reinterpret_cast<const uint8_t*>(s.data());
    const size_t len = s.size(), nblocks = len / 16;
    const uint64_t c1 = 0x87c37b91114253d5ull, c2 = 0x4cf5ad432745937full;
    uint64_t h1 = 0, h2 = 0;
    auto load = [&](size_t at, size_t n) {
        uint64_t v = 0;
        for (size_t i = 0; i < n; ++i) v |= uint64_t(data[at + i]) << (8 * i);
        return v;
    };
    for (size_t i = 0; i < nblocks; ++i) {
        uint64_t k1 = load(i * 16, 8), k2 = load(i * 16 + 8, 8);
        k1 *= c1; k1 = rotl(k1, 31); k1 *= c2; h1 ^= k1;
        h1 = rotl(h1, 27); h1 += h2; h1 = h1 * 5 + 0x52dce729;
        k2 *= c2; k2 = rotl(k2, 33); k2 *= c1; h2 ^= k2;
        h2 = rotl(h2, 31); h2 += h1; h2 = h2 * 5 + 0x38495ab5;
    }
    const size_t tail = nblocks * 16, rest = len & 15;
    if (rest > 8) {
        uint64_t k2 = load(tail + 8, rest - 8);
        k2 *= c2; k2 = rotl(k2, 33); k2 *= c1; h2 ^= k2;
    }
    if (rest > 0) {
        uint64_t k1 = load(tail, rest < 8 ? rest : 8);
        k1 *= c1; k1 = rotl(k1, 31); k1 *= c2; h1 ^= k1;
    }
    h1 ^= len; h2 ^= len;
    h1 += h2; h2 += h1;
    h1 = fmix(h1); h2 = fmix(h2);
    h1 += h2;
    return h1;
}

namespace detail {
inline bool finite3(const float p[3]) {
    for (int i = 0; i < 3; ++i)
        if (!std::isfinite(p[i]) || std::fabs(p[i]) > 20000.f) return false;
    return true;
}
inline bool num(const std::string& s, float& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    out = std::strtof(s.c_str(), &end);
    return end && end != s.c_str() && end == s.c_str() + s.size() && std::isfinite(out);
}
inline bool key(const std::string& s, uint64_t& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    const bool hex = s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
    const char* begin = hex ? s.c_str() + 2 : s.c_str();
    errno = 0;
    out = std::strtoull(begin, &end, hex ? 16 : 10);
    return end && end != begin && end == s.c_str() + s.size() && errno != ERANGE;
}
inline bool integer(const std::string& s, int& out) {
    char* end = nullptr;
    errno = 0;
    const long value = std::strtol(s.c_str(), &end, 10);
    if (!end || end == s.c_str() || end != s.c_str() + s.size() || errno == ERANGE ||
        value < std::numeric_limits<int>::min() || value > std::numeric_limits<int>::max()) return false;
    out = static_cast<int>(value);
    return true;
}
inline bool token(const std::string& s) {
    if (s.empty() || s.size() > 96) return false;
    for (char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
    return true;
}
inline std::vector<std::string> words(const std::string& line) {
    std::vector<std::string> w;
    size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t' || line[i] == '\r')) ++i;
        size_t j = i;
        while (j < line.size() && line[j] != ' ' && line[j] != '\t' && line[j] != '\r') ++j;
        if (j > i) w.push_back(line.substr(i, j - i));
        i = j;
    }
    return w;
}
}  // namespace detail

// Optional diagnostics for the offline map inspector. The game parser can leave this unset
// (no diagnostic vector allocations or messages beyond its existing log).
struct RmpIssue {
    size_t line;
    std::string_view code;
};
struct RmpDiagnostics {
    static constexpr size_t kMaxReported = 48;
    int version = 0;
    size_t issueCount = 0;
    std::vector<RmpIssue> issues;

    void add(size_t line, std::string_view code) {
        ++issueCount;
        if (issues.size() < kMaxReported) issues.push_back({line, code});
    }
};

// A `.rmp` file. Lines it cannot read are skipped and counted in `error` (the rest of the map still loads).
inline Map parseRmp(const std::string& text, RmpDiagnostics* diag = nullptr) {
    Map m;
    if (diag) *diag = {};
    if (text.size() > kMaxFileBytes) {
        m.error = "file over 8 MB";
        if (diag) diag->add(0, "size_limit");
        return m;
    }
    size_t at = 0, lineNo = 0, bad = 0;
    int version = 0;
    while (at <= text.size()) {
        size_t nl = text.find('\n', at);
        std::string line = text.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
        at = nl == std::string::npos ? text.size() + 1 : nl + 1;
        ++lineNo;
        auto w = detail::words(line);
        if (w.empty() || w[0][0] == '#') continue;
        if (version == 0) {
            if (w.size() == 2 && w[0] == "MAPLOADER_WORLD" && (w[1] == "1" || w[1] == "2" || w[1] == "3")) {
                version = w[1][0] - '0';
                if (diag) diag->version = version;
                continue;
            }
            m.error = "not a GTA6 Mapper file (no MAPLOADER_WORLD line)";
            if (diag) diag->add(lineNo, "header");
            return m;
        }
        if (m.items.size() + m.hides.size() >= kMaxItemsPerMap) {
            m.error = "too many entries: the rest are left out";
            if (diag) diag->add(lineNo, "entry_limit");
            break;
        }
        const std::string& kind = w[0];
        auto spawnAt = [&](size_t i, Item& it, int& type, bool allowZero) {
            // <key> x y z heading type name
            if (w.size() < i + 7) return false;
            float h = 0;
            if (!detail::key(w[i], it.model) || (!it.model && !allowZero)) return false;
            if (!detail::num(w[i + 1], it.pos[0]) || !detail::num(w[i + 2], it.pos[1]) || !detail::num(w[i + 3], it.pos[2])) return false;
            if (!detail::num(w[i + 4], h) || std::fabs(h) > 360000.f) return false;
            if (!detail::integer(w[i + 5], type) || (type != 0 && type != 1) ||
                !detail::token(w[i + 6]) || !detail::finite3(it.pos)) return false;
            it.rot[2] = h;
            return true;
        };
        bool ok = false;
        if (kind == "A" || (kind == "P" && version >= 2)) {
            Item it;
            int type = 0;
            ok = w.size() >= 2 && spawnAt(2, it, type, false);
            if (ok && kind == "P") {
                ok = w.size() == 12 && type == 0;
                if (ok) {
                    int col = 0, dmg = 0, lod = 0;
                    ok = detail::integer(w[9], col) && detail::integer(w[10], dmg) && detail::integer(w[11], lod) &&
                         (col == 0 || col == 1) && (dmg == 0 || dmg == 1) && lod >= 30 && lod <= 155;
                    it.collision = col == 1;
                    it.invincible = dmg == 0;
                    it.lod = lod;
                }
            } else if (ok) {
                ok = w.size() == 9;
            }
            if (ok) {
                if (type == 1) ++m.vehicles;
                else m.items.push_back(it);
            }
        } else if (kind == "H" || kind == "R") {
            Hide h;
            ok = w.size() >= 7 && detail::token(w[2]) && detail::num(w[3], h.pos[0]) && detail::num(w[4], h.pos[1]) &&
                 detail::num(w[5], h.pos[2]) && detail::num(w[6], h.radius) && h.radius >= 0.2f && h.radius <= 0.9f &&
                 detail::finite3(h.pos);
            if (ok) h.model = name64(w[2]);
            if (ok && kind == "H") ok = w.size() == 7;
            if (ok && kind == "R") {
                Item it;
                int type = 0;
                ok = w.size() == 14 && spawnAt(7, it, type, true) && type == 0;
                if (ok && !it.model) it.model = h.model;
                if (ok && m.items.size() + m.hides.size() + 2 > kMaxItemsPerMap) {
                    m.error = "too many entries: the rest are left out";
                    if (diag) diag->add(lineNo, "entry_limit");
                    break;
                }
                if (ok) m.items.push_back(it);
            }
            if (ok) m.hides.push_back(h);
        }
        if (!ok) {
            ++bad;
            if (diag) diag->add(lineNo, kind == "A" ? "invalid_add" :
                kind == "P" ? (version < 2 ? "prop_requires_v2_or_v3" : "invalid_prop") :
                kind == "H" ? "invalid_hide" : kind == "R" ? "invalid_replace" : "unknown_row");
        }
    }
    if (version == 0 && m.error.empty()) {
        m.error = "empty file";
        if (diag) diag->add(0, "empty");
    }
    if (bad && m.error.empty()) m.error = std::to_string(bad) + " line(s) not read";
    return m;
}

namespace detail {
// The value of attribute `name` in an XML tag's text, unescaped for the few entities a number or name can hold.
inline bool attr(const std::string& tag, const char* name, std::string& out) {
    const std::string pat = std::string(" ") + name + "=\"";
    size_t p = tag.find(pat);
    if (p == std::string::npos) return false;
    p += pat.size();
    size_t e = tag.find('"', p);
    if (e == std::string::npos) return false;
    out = tag.substr(p, e - p);
    return true;
}
inline bool boolAttr(const std::string& tag, const char* name, bool def) {
    std::string v;
    if (!attr(tag, name, v)) return def;
    return v == "1" || v == "true";
}
}  // namespace detail

// IMZ Map Editor's XML.
inline Map parseImz(const std::string& text) {
    Map m;
    if (text.size() > kMaxFileBytes) { m.error = "file over 8 MB"; return m; }
    if (text.find("<IMZMap") == std::string::npos) { m.error = "not an IMZ Map Editor file (no <IMZMap>)"; return m; }
    size_t at = 0, bad = 0;
    while ((at = text.find('<', at)) != std::string::npos) {
        size_t end = text.find('>', at);
        if (end == std::string::npos) break;
        std::string tag = text.substr(at, end - at + 1);
        at = end + 1;
        const bool isItem = tag.rfind("<Item ", 0) == 0, isHide = tag.rfind("<Hide ", 0) == 0;
        if (!isItem && !isHide) continue;
        if (m.items.size() + m.hides.size() >= kMaxItemsPerMap) { m.error = "too many entries: the rest are left out"; break; }
        std::string k, x, y, z;
        float p[3];
        uint64_t model = 0;
        bool ok = detail::attr(tag, "key", k) && detail::key(k, model) && model && detail::attr(tag, "x", x) && detail::attr(tag, "y", y) &&
                  detail::attr(tag, "z", z) && detail::num(x, p[0]) && detail::num(y, p[1]) && detail::num(z, p[2]) && detail::finite3(p);
        if (!ok) { ++bad; continue; }
        if (isHide) {
            Hide h;
            h.model = model;
            std::memcpy(h.pos, p, sizeof p);
            std::string r;
            if (detail::attr(tag, "radius", r)) detail::num(r, h.radius);
            h.radius = std::clamp(h.radius, 0.2f, 5.0f);
            m.hides.push_back(h);
            continue;
        }
        std::string kind;
        detail::attr(tag, "kind", kind);
        if (kind != "prop") { ++m.vehicles; continue; }
        Item it;
        it.model = model;
        std::memcpy(it.pos, p, sizeof p);
        const char* rn[3] = {"pitch", "roll", "yaw"};
        for (int i = 0; i < 3; ++i) {
            std::string v;
            if (detail::attr(tag, rn[i], v) && !detail::num(v, it.rot[i])) it.rot[i] = 0;
        }
        it.frozen = detail::boolAttr(tag, "frozen", true);
        it.collision = detail::boolAttr(tag, "collision", true);
        it.visible = detail::boolAttr(tag, "visible", true);
        it.invincible = detail::boolAttr(tag, "invincible", true);
        m.items.push_back(it);
    }
    if (bad && m.error.empty()) m.error = std::to_string(bad) + " entries not read";
    return m;
}

// Either format, by what the file holds.
inline Map parse(const std::string& path, const std::string& text) {
    auto ends = [&](const char* e) {
        size_t n = std::strlen(e);
        if (path.size() < n) return false;
        for (size_t i = 0; i < n; ++i)
            if (std::tolower(static_cast<unsigned char>(path[path.size() - n + i])) != e[i]) return false;
        return true;
    };
    if (ends(".xml") || text.find("<IMZMap") != std::string::npos) return parseImz(text);
    if (ends(".rmp") || text.find("MAPLOADER_WORLD") != std::string::npos) return parseRmp(text);
    Map m;
    m.error = "unknown map format (.rmp or IMZ .xml)";
    return m;
}

// ---- making and removing by distance ----------------------------------------------------------------------------

struct Handle {
    uint64_t a = 0, b = 0;
    bool valid() const { return a || b; }
};

struct Settings {
    float enter = 150.f, leave = 200.f;       // props
    float hideEnter = 80.f, hideLeave = 130.f;  // hides of the game's own objects
    size_t maxLive = 400;                     // props made at once, every map together
    size_t maxHides = 64;
    unsigned opsPerTick = 4;                  // makes and removes a tick
};

struct Counters {
    uint64_t made = 0, removed = 0, failed = 0, loading = 0, hidden = 0, restored = 0, displaced = 0;
};

// The maps loaded, and which of their props are in the game now. `Game` gives:
//   int create(const Item&, Handle&)  (1 made; 0 not yet, the model is loading: asked again soon; -1 refused: asked
//   again much later), void remove(Handle&), bool exists(const Handle&), void hide(const Hide&),
//   void restore(const Hide&).
// The game's create waits frames on its fiber, and other fibers run meanwhile: a load or unload that comes during a
// tick is kept and done at the start of the next one.
class Runtime {
public:
    Settings set;
    Counters count;

    // Loads (or loads again) a resource's map file. False, with `why`, if it holds nothing to place.
    bool load(const std::string& res, const std::string& file, Map map, std::string* why = nullptr) {
        if (inTick_) {
            if (map.items.empty() && map.hides.empty()) {
                if (why) *why = map.error.empty() ? "nothing to place" : map.error;
                return false;
            }
            later_.push_back({true, res, file, std::move(map)});
            return true;
        }
        unload(res, file);
        if (map.items.empty() && map.hides.empty()) {
            if (why) *why = map.error.empty() ? "nothing to place" : map.error;
            return false;
        }
        size_t total = 0;
        for (auto& s : sets_) total += s.items.size();
        if (total + map.items.size() > kMaxItemsTotal) {
            if (why) *why = "over " + std::to_string(kMaxItemsTotal) + " props in all the maps";
            return false;
        }
        Set s;
        s.res = res;
        s.file = file;
        for (auto& it : map.items) s.items.push_back({it, {}, 0});
        for (auto& h : map.hides) s.hides.push_back({h, false});
        sets_.push_back(std::move(s));
        return true;
    }

    // Takes a resource's maps out (all of them when `file` is empty): their props go over the next ticks.
    void unload(const std::string& res, const std::string& file = {}) {
        if (inTick_) {
            later_.push_back({false, res, file, {}});
            return;
        }
        for (auto it = sets_.begin(); it != sets_.end();) {
            if (it->res == res && (file.empty() || it->file == file)) {
                for (auto& l : it->items)
                    if (l.made.valid()) gone_.push_back(l.made);
                for (auto& h : it->hides)
                    if (h.on) unhide_.push_back(h.hide);
                it = sets_.erase(it);
            } else {
                ++it;
            }
        }
    }

    size_t maps() const { return sets_.size(); }
    size_t items() const {
        size_t n = 0;
        for (auto& s : sets_) n += s.items.size();
        return n;
    }
    size_t live() const {
        size_t n = gone_.size();
        for (auto& s : sets_)
            for (auto& l : s.items) n += l.made.valid() ? 1 : 0;
        return n;
    }

    // One step, from where the player is. `on` false: everything goes (and nothing is made).
    template <class Game>
    void tick(Game& g, const float me[3], bool on = true) {
        if (inTick_) return;
        auto later = std::move(later_);
        later_.clear();
        for (auto& op : later) {
            if (op.load) load(op.res, op.file, std::move(op.map));
            else unload(op.res, op.file);
        }
        inTick_ = true;
        step(g, me, on);
        inTick_ = false;
    }

    // Loads and unloads kept for the next tick.
    size_t waiting() const { return later_.size(); }

private:
    template <class Game>
    void step(Game& g, const float me[3], bool on) {
        ++cycle_;
        unsigned ops = 0;
        // What was unloaded goes first.
        while (!unhide_.empty() && ops < set.opsPerTick) {
            g.restore(unhide_.back());
            unhide_.pop_back();
            ++count.restored;
            ++ops;
        }
        while (!gone_.empty() && ops < set.opsPerTick) {
            g.remove(gone_.back());
            gone_.pop_back();
            ++count.removed;
            ++ops;
        }
        if (ops >= set.opsPerTick) return;
        // Hides: in close, out further away.
        size_t hidden = 0;
        for (auto& s : sets_)
            for (auto& h : s.hides) hidden += h.on ? 1 : 0;
        for (auto& s : sets_) {
            for (auto& h : s.hides) {
                if (ops >= set.opsPerTick) return;
                const float d = dist2(me, h.hide.pos);
                if (h.on && (!on || d > set.hideLeave * set.hideLeave)) {
                    g.restore(h.hide);
                    h.on = false;
                    --hidden;
                    ++count.restored;
                    ++ops;
                } else if (!h.on && on && d < set.hideEnter * set.hideEnter && hidden < set.maxHides) {
                    g.hide(h.hide);
                    h.on = true;
                    ++hidden;
                    ++count.hidden;
                    ++ops;
                }
            }
        }
        // Props that left (or were removed by the game): out.
        std::vector<Cand> want, have;
        size_t live = 0;
        for (auto& s : sets_) {
            for (auto& l : s.items) {
                const float d = dist2(me, l.item.pos);
                if (l.made.valid() && !g.exists(l.made)) l.made = {};
                if (l.made.valid()) {
                    if (!on || d > set.leave * set.leave) {
                        if (ops < set.opsPerTick) {
                            g.remove(l.made);
                            l.made = {};
                            ++count.removed;
                            ++ops;
                        } else {
                            ++live;
                        }
                    } else {
                        ++live;
                        have.push_back({d, &l});
                    }
                } else if (on && d < set.enter * set.enter && l.retryAt <= cycle_) {
                    want.push_back({d, &l});
                }
            }
        }
        if (want.empty() || ops >= set.opsPerTick) return;
        std::sort(want.begin(), want.end(), [](const Cand& a, const Cand& b) { return a.d < b.d; });
        std::sort(have.begin(), have.end(), [](const Cand& a, const Cand& b) { return a.d > b.d; });
        size_t farthest = 0;
        for (auto& c : want) {
            if (ops >= set.opsPerTick) break;
            if (live >= set.maxLive) {
                // Full: a near prop takes the place of the furthest one, if that one is at least 10 m further.
                if (farthest >= have.size() || std::sqrt(have[farthest].d) < std::sqrt(c.d) + 10.f) break;
                g.remove(have[farthest].l->made);
                have[farthest].l->made = {};
                ++farthest;
                --live;
                ++count.removed;
                ++count.displaced;
                ++ops;
                if (ops >= set.opsPerTick) break;
            }
            Handle h;
            ++ops;
            const int r = g.create(c.l->item, h);
            if (r > 0 && h.valid()) {
                c.l->made = h;
                ++live;
                ++count.made;
            } else if (r == 0) {
                c.l->retryAt = cycle_ + 10;
                ++count.loading;
            } else {
                c.l->retryAt = cycle_ + 600;
                ++count.failed;
            }
        }
    }

    struct Live {
        Item item;
        Handle made;
        uint64_t retryAt = 0;
    };
    struct HideState {
        Hide hide;
        bool on = false;
    };
    struct Set {
        std::string res, file;
        std::vector<Live> items;
        std::vector<HideState> hides;
    };
    struct Cand {
        float d;
        Live* l;
    };
    static float dist2(const float a[3], const float b[3]) {
        const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
        return x * x + y * y + z * z;
    }
    struct Later {
        bool load;
        std::string res, file;
        Map map;
    };
    std::vector<Set> sets_;
    std::vector<Later> later_;
    bool inTick_ = false;
    std::vector<Handle> gone_;
    std::vector<Hide> unhide_;
    uint64_t cycle_ = 0;
};

}  // namespace mapper
