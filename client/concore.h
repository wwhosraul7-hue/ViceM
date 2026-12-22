// concore.h: the F8 console without the game: the lines it shows (vimp.log as it is written), its commands' names,
// the words of a line, on/off values, Tab completion and resmon's numbers as text.
//
// console.h draws it and runs the commands (they need the game); concore_test.cpp checks this part.
#pragma once
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "logtree.h"

namespace concore {

inline std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// ---- the lines ------------------------------------------------------------------------------------------
// What a line is, for its colour: plain, a warning, an error, a line we typed (echoed), the console's own answer.
enum Level : uint8_t { INFO, WARN, ERR, TYPED, REPLY };

// A log line's level by its words: "error", "failed", "crash", "uncaught" are errors; "warn", "cannot", "could not",
// "refused" and "denied" warnings.
inline Level levelOf(const std::string& s) {
    const std::string l = lower(s);
    for (const char* w : {"error", "failed", "crash", "exception", "uncaught", "unhandled"})
        if (l.find(w) != std::string::npos) return ERR;
    for (const char* w : {"warn", "cannot", "could not", "refused", "denied", "not found"})
        if (l.find(w) != std::string::npos) return WARN;
    return INFO;
}

inline Level saidLevel(const std::string& s) {
    size_t i = 0;
    char colour = 0;
    while (i < s.size()) {
        if (s[i] == '^' && i + 1 < s.size() && s[i + 1] >= '0' && s[i + 1] <= '9') {
            if (!colour) colour = s[i + 1];
            i += 2;
        } else if (s[i] == ' ' || s[i] == '[' || s[i] == '(') {
            ++i;
        } else {
            break;
        }
    }
    const std::string start = lower(s.substr(i, 16));
    auto with = [&](const char* w) {
        const size_t n = std::strlen(w);
        return start.rfind(w, 0) == 0 && (start.size() == n || !std::isalpha(static_cast<unsigned char>(start[n])));
    };
    for (const char* w : {"error", "fatal", "exception", "script error"})
        if (with(w)) return ERR;
    if (with("warn") || with("warning")) return WARN;
    return colour == '1' ? ERR : colour == '3' ? WARN : INFO;
}

inline std::string withoutColours(const std::string& s) {
    if (s.find('^') == std::string::npos) return s;
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '^' && i + 1 < s.size() && s[i + 1] >= '0' && s[i + 1] <= '9') ++i;
        else out += s[i];
    }
    return out;
}

struct Line {
    uint64_t seq = 0;
    std::string text;
    Level level = INFO;
    bool own = false;
    std::time_t at = 0;
};

// The lines, newest last; any thread may push (logf runs on several), the console reads on the game's.
class Log {
public:
    static constexpr size_t kMaxBytes = 4 * 1024 * 1024;

    explicit Log(size_t max = 2000) : max_(max) {}

    void push(const std::string& text, Level level, bool own = false) {
        const std::time_t at = std::time(nullptr);
        std::lock_guard<std::mutex> lk(mu_);
        lines_.push_back({next_++, text, level, own, at});
        bytes_ += text.size();
        while (lines_.size() > max_ || (bytes_ > kMaxBytes && lines_.size() > 1)) {
            bytes_ -= lines_.front().text.size();
            lines_.pop_front();
        }
    }
    void push(const std::string& text) { push(text, levelOf(text)); }

    std::vector<Line> since(uint64_t seq) const {
        std::lock_guard<std::mutex> lk(mu_);
        size_t from = lines_.size();
        while (from > 0 && lines_[from - 1].seq > seq) --from;
        return {lines_.begin() + static_cast<std::ptrdiff_t>(from), lines_.end()};
    }
    uint64_t first() const {
        std::lock_guard<std::mutex> lk(mu_);
        return lines_.empty() ? next_ : lines_.front().seq;
    }
    size_t size() const {
        std::lock_guard<std::mutex> lk(mu_);
        return lines_.size();
    }
    // The newest line's number (0: none yet): the console scrolls to the end when it grows.
    uint64_t last() const {
        std::lock_guard<std::mutex> lk(mu_);
        return next_ - 1;
    }
    void clear() {
        std::lock_guard<std::mutex> lk(mu_);
        lines_.clear();
        bytes_ = 0;
    }

private:
    mutable std::mutex mu_;
    std::deque<Line> lines_;
    size_t max_, bytes_ = 0;
    uint64_t next_ = 1;
};

inline std::vector<std::string> words(const std::string& line);

struct Filter {
    std::string text;
    Level level = INFO;

    bool on() const { return level != INFO || text.find_first_not_of(' ') != std::string::npos; }
    bool operator==(const Filter& o) const { return text == o.text && level == o.level; }
};

inline Filter filterOf(const std::string& typed) {
    Filter f;
    const std::vector<std::string> w = words(lower(typed));
    size_t from = 0;
    if (!w.empty() && (w[0] == "errors" || w[0] == "warnings")) {
        f.level = w[0] == "errors" ? ERR : WARN;
        from = 1;
    }
    for (size_t i = from; i < w.size(); ++i) f.text += (f.text.empty() ? "" : " ") + w[i];
    return f;
}

inline size_t charAt(const std::string& s, size_t i, uint32_t& code) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    const size_t n = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
    code = n == 1 ? c : c & (0xFFu >> (n + 1));
    size_t k = 1;
    for (; k < n && i + k < s.size() && (static_cast<unsigned char>(s[i + k]) & 0xC0) == 0x80; ++k)
        code = (code << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
    return k;
}

struct TextRow {
    std::string text;
    bool more = false;
    int node = -1;
    uint32_t depth = 0;
    size_t label = 0;
};

using Advance = std::function<float(uint32_t)>;

inline std::vector<TextRow> wrap(const std::string& s, float first, float rest, const Advance& advance) {
    std::vector<TextRow> out;
    size_t from = 0, space = std::string::npos, i = 0;
    float at = 0, atSpace = 0;
    bool more = false;
    auto row = [&](size_t to) { out.push_back({s.substr(from, to - from), more}); };
    while (i < s.size()) {
        uint32_t c = 0;
        const size_t n = charAt(s, i, c);
        if (c == '\n') {
            row(i);
            more = true;
            from = i += n;
            at = 0;
            space = std::string::npos;
            continue;
        }
        const float w = advance(c);
        if (at + w > (out.empty() ? first : rest) && i > from) {
            const bool here = c == ' ', word = !here && space != std::string::npos && space > from;
            row(word ? space : i);
            from = word ? space + 1 : here ? i + n : i;
            at = word ? at - atSpace : 0;
            space = std::string::npos;
            if (here) i += n;
            continue;
        }
        if (c == ' ') {
            space = i;
            atSpace = at + w;
        }
        at += w;
        i += n;
    }
    if (from < s.size() || out.empty()) row(s.size());
    return out;
}

class View {
public:
    struct Entry {
        Line line;
        std::string low, stamp;
        std::vector<TextRow> rows;
        std::vector<Node> tree;
        bool fits = true, read = false, open = false;
    };
    struct Shown {
        const Entry* entry;
        size_t row;
    };

    void sync(const Log& log) {
        const uint64_t first = log.first();
        while (!entries_.empty() && entries_.front().line.seq < first) entries_.pop_front();
        for (Line& l : log.since(seen_)) {
            seen_ = l.seq;
            Entry e;
            l.text = withoutColours(l.text);
            for (size_t t = l.text.find('\t'); t != std::string::npos; t = l.text.find('\t', t)) l.text.replace(t, 1, "    ");
            l.text.erase(std::remove(l.text.begin(), l.text.end(), '\r'), l.text.end());
            while (!l.text.empty() && l.text.back() == '\n') l.text.pop_back();
            e.low = lower(l.text);
            char b[16] = "";
            std::tm t{};
#ifdef _WIN32
            localtime_s(&t, &l.at);
#else
            localtime_r(&l.at, &t);
#endif
            std::strftime(b, sizeof b, "%H:%M:%S", &t);
            e.stamp = b;
            e.line = std::move(l);
            e.fits = passes(e);
            if (scroll_ > 0 && e.fits) scroll_ += static_cast<int>(laid(e).size());
            entries_.push_back(std::move(e));
        }
        if (picked_ && !find(picked_)) toNone();
    }

    void layout(float first, float rest, float indent, Advance advance) {
        advance_ = std::move(advance);
        if (first == first_ && rest == rest_ && indent == indent_) return;
        first_ = first;
        rest_ = rest;
        indent_ = indent;
        for (Entry& e : entries_) e.rows.clear();
    }

    void filter(const Filter& f) {
        if (f == filter_) return;
        filter_ = f;
        words_ = words(lower(f.text));
        since_ = seen_;
        for (Entry& e : entries_) e.fits = passes(e);
        scroll_ = 0;
        if (const Entry* p = find(picked_); p && !p->fits) toNone();
    }
    const Filter& filter() const { return filter_; }
    const std::vector<std::string>& wanted() const { return words_; }
    size_t found() const {
        size_t n = 0;
        for (const Entry& e : entries_) n += e.fits;
        return n;
    }

    void scroll(int by) { scroll_ = std::max(0, scroll_ + by); }
    int scrolled() const { return scroll_; }
    void toEnd() {
        scroll_ = 0;
        toNone();
    }

    std::vector<Shown> shown(size_t n) {
        std::vector<Shown> out;
        size_t below = 0;
        for (size_t i = entries_.size(); i-- > 0 && out.size() < n;) {
            Entry& e = entries_[i];
            if (!e.fits) continue;
            for (size_t r = laid(e).size(); r-- > 0 && out.size() < n;)
                if (below++ >= static_cast<size_t>(scroll_)) out.push_back({&e, r});
        }
        if (out.size() < n && scroll_ > 0) {
            scroll_ = below > n ? static_cast<int>(below - n) : 0;
            return shown(n);
        }
        std::reverse(out.begin(), out.end());
        return out;
    }

    void pick(int older, size_t n) {
        for (; older > 0; --older) step(-1);
        for (; older < 0; ++older) step(1);
        reveal(n);
    }
    uint64_t picked() const { return picked_; }
    bool picked(const Shown& s) const { return s.entry->line.seq == picked_ && s.entry->rows[s.row].node == node_; }
    std::string pickedText() const {
        const Entry* e = find(picked_);
        if (!e) return {};
        if (node_ < 0) return e->line.text;
        const Node& n = e->tree[static_cast<size_t>(node_)];
        const std::string s = e->line.text.substr(n.at, n.end - n.at);
        const bool plain = s.size() > 1 && (s[0] == '"' || s[0] == '\'') && s.back() == s[0] && s.find('\\') == std::string::npos;
        return plain ? s.substr(1, s.size() - 2) : s;
    }

    enum Fold { FLAT, CLOSED, OPEN };
    Fold pickedFold() const {
        const Entry* e = find(picked_);
        return !e ? FLAT : node_ < 0 ? foldOf(*e) : foldOf(e->tree[static_cast<size_t>(node_)]);
    }
    static Fold foldOf(const Entry& e) { return e.tree.empty() ? FLAT : e.open ? OPEN : CLOSED; }
    static Fold foldOf(const Node& n) { return !n.kind || !n.count ? FLAT : n.open ? OPEN : CLOSED; }

    void turn(size_t n) {
        Entry* e = const_cast<Entry*>(find(picked_));
        if (!e || pickedFold() == FLAT) return;
        bool& open = node_ < 0 ? e->open : e->tree[static_cast<size_t>(node_)].open;
        open = !open;
        e->rows.clear();
        reveal(n);
    }

private:
    void toNone() {
        picked_ = 0;
        node_ = -1;
    }

    void reveal(size_t n) {
        if (!picked_) return;
        const int room = static_cast<int>(n);
        int below = 0;
        for (size_t i = entries_.size(); i-- > 0;) {
            Entry& e = entries_[i];
            if (!e.fits) continue;
            const std::vector<TextRow>& rows = laid(e);
            if (e.line.seq != picked_) {
                below += static_cast<int>(rows.size());
                continue;
            }
            size_t last = rows.size();
            while (last > 0 && rows[last - 1].node != node_) --last;
            size_t first = last;
            while (first > 0 && rows[first - 1].node == node_) --first;
            const int top = below + static_cast<int>(rows.size() - first), low = below + static_cast<int>(rows.size() - last);
            if (top > scroll_ + room) scroll_ = top - room;
            else if (low < scroll_) scroll_ = top - low > room ? top - room : low;
            return;
        }
    }

    const std::vector<TextRow>& laid(Entry& e) {
        if (!e.rows.empty()) return e.rows;
        const std::string& s = e.line.text;
        if (!e.read) {
            e.read = true;
            if (!e.line.own) e.tree = readTree(s);
        }
        if (e.tree.empty()) return e.rows = wrap(s, first_, rest_, advance_);
        std::string head;
        size_t from = 0, roots = 0;
        for (size_t i = 0; i < e.tree.size(); i = e.tree[i].next, ++roots) {
            head.append(s, from, e.tree[i].at - from);
            head += preview(s, e.tree, i, 160);
            from = e.tree[i].end;
        }
        head.append(s, from, std::string::npos);
        e.rows = wrap(head, first_, rest_, advance_);
        if (!e.open) return e.rows;
        const uint32_t base = roots > 1 ? 0 : 1;
        if (base) e.tree[0].open = true;
        for (size_t i = base; i < e.tree.size();) {
            const Node& n = e.tree[i];
            std::string label;
            if (n.depth) label = (n.key == n.keyEnd ? std::to_string(n.index) : s.substr(n.key, n.keyEnd - n.key)) + ": ";
            const uint32_t depth = n.depth - base;
            const float room = std::max(rest_ / 4, rest_ - indent_ * static_cast<float>(depth + 1));
            std::vector<TextRow> rows = wrap(label + (n.open ? sized(n) : preview(s, e.tree, i, 100)), room, room, advance_);
            for (size_t r = 0; r < rows.size(); ++r) {
                rows[r].node = static_cast<int>(i);
                rows[r].depth = depth;
                rows[r].label = r ? 0 : std::min(label.size(), rows[r].text.size());
                e.rows.push_back(std::move(rows[r]));
            }
            i = n.open ? i + 1 : n.next;
        }
        return e.rows;
    }
    bool passes(const Entry& e) const {
        if (!filter_.on() || (e.line.own && e.line.seq > since_)) return true;
        if (filter_.level == ERR && e.line.level != ERR) return false;
        if (filter_.level == WARN && e.line.level != ERR && e.line.level != WARN) return false;
        for (const std::string& w : words_)
            if (e.low.find(w) == std::string::npos) return false;
        return true;
    }
    const Entry* find(uint64_t seq) const {
        if (!seq || entries_.empty() || seq < entries_.front().line.seq) return nullptr;
        const size_t i = static_cast<size_t>(seq - entries_.front().line.seq);
        return i < entries_.size() ? &entries_[i] : nullptr;
    }
    bool stepInside(int newer) {
        Entry* e = const_cast<Entry*>(find(picked_));
        if (!e || !e->open) return false;
        const std::vector<TextRow>& rows = laid(*e);
        int older = -1, after = -2;
        for (const TextRow& r : rows) {
            if (r.node < node_) older = r.node;
            else if (r.node > node_ && after == -2) after = r.node;
        }
        if (newer < 0 ? node_ < 0 : after == -2) return false;
        node_ = newer < 0 ? older : after;
        return true;
    }
    void step(int newer) {
        if (entries_.empty() || stepInside(newer)) return;
        const uint64_t first = entries_.front().line.seq;
        int64_t i = picked_ ? static_cast<int64_t>(picked_ - first) + newer : newer < 0 ? static_cast<int64_t>(entries_.size()) - 1 : -1;
        while (i >= 0 && i < static_cast<int64_t>(entries_.size()) && !entries_[static_cast<size_t>(i)].fits) i += newer;
        if (i >= static_cast<int64_t>(entries_.size()) || (i < 0 && !picked_)) {
            toNone();
        } else if (i >= 0) {
            Entry& e = entries_[static_cast<size_t>(i)];
            picked_ = e.line.seq;
            node_ = newer < 0 ? laid(e).back().node : -1;
        }
    }

    std::deque<Entry> entries_;
    Filter filter_;
    std::vector<std::string> words_;
    Advance advance_ = [](uint32_t) { return 1.0f; };
    float first_ = 100, rest_ = 100, indent_ = 1;
    uint64_t seen_ = 0, since_ = 0, picked_ = 0;
    int scroll_ = 0, node_ = -1;
};

// ---- the commands ---------------------------------------------------------------------------------------
enum Kind {
    BUILTIN,  // the console's own
    SETTING,  // a setting of this game: the name alone says its value (an on/off one turns over), with a value sets it
    TEST,     // the test commands that were the chat's: only with debug on
    CHAT,     // the chat's own commands (chatcmd.h): run as if typed there with the "/"
};

struct Spec {
    const char* name;
    const char* args;
    const char* what;
    Kind kind;
};

// The console's own commands and the test ones. The settings and the chat's commands are added by console.h, which
// knows them.
inline const std::vector<Spec>& specs() {
    static const std::vector<Spec> s = {
        {"help", "[command]", "the commands and how to use them", BUILTIN},
        {"clear", "", "empties the console", BUILTIN},
        {"voicemute", "<id>", "silence this player only for you until they leave", BUILTIN},
        {"voiceunmute", "<id>", "hear this player again (local only)", BUILTIN},
        {"filter", "[errors | warnings] [text]", "only the lines with these words; alone: every line (Ctrl+F, Ctrl+E)", BUILTIN},
        {"resmon", "[0 | 1]", "what each resource takes: this game's, and the server's for its admins", BUILTIN},
        {"profiler", "record <frames> | nui [seconds] | view | help", "records script or in-frame NUI compositor performance", BUILTIN},
        {"nui_devtools", "", "opens WebView2 DevTools for active resource pages (NUI)", BUILTIN},
        {"nui_gpu_diagnostics", "arm | status | off", "local one-shot device-loss diagnostics for the in-frame NUI compositor", BUILTIN},
        {"settings", "", "the settings you can change here and their values", BUILTIN},
        {"cmdlist", "", "every command: the console's, the chat's, the resources' and the server's", BUILTIN},
        {"say", "<text>", "a chat line, or a server command with /", BUILTIN},
        {"quit", "", "closes the game", BUILTIN},
        {"ents", "", "the remote players and cars, and marks over them", TEST},
        {"mark", "<text>", "a line in vimp.log with the time and where you are", TEST},
        {"clearworld", "[peds | cars]", "the game's own people and cars within 150 m go", TEST},
        {"tasks", "", "the tasks of your character, in the log", TEST},
        {"scripts", "[kill <name>]", "the game scripts that run", TEST},
        {"controls", "", "15 s of control numbers, in the log", TEST},
    };
    return s;
}

inline const Spec* find(const std::string& name) {
    for (const Spec& s : specs())
        if (name == s.name) return &s;
    return nullptr;
}

// The words of a line, split at spaces; "a  b" is two.
inline std::vector<std::string> words(const std::string& line) {
    std::vector<std::string> out;
    std::string w;
    for (char c : line) {
        if (c == ' ' || c == '\t') {
            if (!w.empty()) out.push_back(w), w.clear();
        } else {
            w += c;
        }
    }
    if (!w.empty()) out.push_back(w);
    return out;
}

// What follows the first word and its spaces: "say  hola a todos" -> "hola a todos".
inline std::string rest(const std::string& line) {
    size_t i = 0;
    while (i < line.size() && line[i] == ' ') ++i;
    while (i < line.size() && line[i] != ' ') ++i;
    while (i < line.size() && line[i] == ' ') ++i;
    return line.substr(i);
}

// "1", "on", "true", "yes" -> 1; "0", "off", "false", "no" -> 0; anything else -1.
inline int onOff(const std::string& v) {
    const std::string l = lower(v);
    if (l == "1" || l == "on" || l == "true" || l == "yes") return 1;
    if (l == "0" || l == "off" || l == "false" || l == "no") return 0;
    return -1;
}

// The names in `all` that start with `typed` (case ignored), each once, in order.
inline std::vector<std::string> matches(const std::string& typed, const std::vector<std::string>& all) {
    const std::string t = lower(typed);
    std::vector<std::string> out;
    for (const std::string& n : all)
        if (n.compare(0, t.size(), t) == 0 && std::find(out.begin(), out.end(), n) == out.end()) out.push_back(n);
    std::sort(out.begin(), out.end());
    return out;
}

// What all of `names` start with (Tab with several that fit goes that far).
inline std::string shared(const std::vector<std::string>& names) {
    if (names.empty()) return "";
    std::string p = names[0];
    for (const std::string& n : names) {
        size_t i = 0;
        while (i < p.size() && i < n.size() && p[i] == n[i]) ++i;
        p.resize(i);
    }
    return p;
}

// ---- resmon ---------------------------------------------------------------------------------------------
struct Row {
    std::string name;
    float ms = 0;      // client: ms per frame; server: ms per second
    float peakMs = 0;  // the longest call in the last second
    uint32_t kb = 0;   // the memory of its Lua
};

// The busiest first; the same busy, by name.
inline void sortRows(std::vector<Row>& rows) {
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
        if (a.ms != b.ms) return a.ms > b.ms;
        return a.name < b.name;
    });
}

// "312 KiB", "1.4 MiB".
inline std::string memText(uint32_t kb) {
    char b[32];
    if (kb < 1024) snprintf(b, sizeof b, "%u KiB", kb);
    else snprintf(b, sizeof b, "%.1f MiB", kb / 1024.0);
    return b;
}

// "0.42 ms", "<0.01 ms", "0 ms" for none at all.
inline std::string msText(float ms) {
    char b[32];
    if (ms <= 0) return "0 ms";
    if (ms < 0.01f) return "<0.01 ms";
    snprintf(b, sizeof b, "%.2f ms", ms);
    return b;
}

// A KIND_RESMON from the server (proto/src/blob.rs `resmon`): u8 status, u16 count, then per resource: u16 length and
// the name, f32 ms per second, f32 peak ms, u32 KiB (little endian). False if it is cut short or has bytes left over.
inline bool readResmon(const uint8_t* b, size_t n, uint8_t& status, std::vector<Row>& rows) {
    rows.clear();
    if (n < 3) return false;
    status = b[0];
    size_t count = b[1] | (b[2] << 8), at = 3;
    auto f32 = [&](size_t o) { float v; std::memcpy(&v, b + o, 4); return v; };
    for (size_t i = 0; i < count; ++i) {
        if (at + 2 > n) return false;
        size_t len = b[at] | (b[at + 1] << 8);
        if (at + 2 + len + 12 > n) return false;
        Row r;
        r.name.assign(reinterpret_cast<const char*>(b + at + 2), len);
        at += 2 + len;
        r.ms = f32(at);
        r.peakMs = f32(at + 4);
        std::memcpy(&r.kb, b + at + 8, 4);
        at += 12;
        rows.push_back(std::move(r));
    }
    return at == n;
}

}  // namespace concore
