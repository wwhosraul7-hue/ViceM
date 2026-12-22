// The F8 console's `profiler` (docs/CONSOLE.md): what each resource's scripts ran, frame by frame, as FiveM's profiler
// records it. No Windows and no Lua in here (profiler_test.cpp); the server's twin is server/src/profiler.rs, which
// writes the same file.
//
// A recording is a list of slices: a frame, a call into a resource ("event [chat:addMessage]"), and inside it the
// scopes its scripts open (ProfilerEnterScope, and one for each thread and event handler). Times are microseconds.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <vector>

namespace prof {

enum Kind : uint8_t { FRAME, RESOURCE, SCOPE };

struct Slice {
    uint64_t at = 0;    // since the recording began
    uint32_t took = 0;
    uint32_t name = 0;  // Recorder::strings
    uint32_t res = 0;
    Kind kind = FRAME;
};

constexpr size_t kOff = SIZE_MAX;           // enter() while nothing records: leave() of it does nothing
constexpr size_t kMaxSlices = 300'000;      // about 30 s of a busy server; the recording stops there
constexpr size_t kMaxNames = 20'000;        // a script may make up scope names without end
constexpr size_t kMaxName = 200;

class Recorder {
public:
    bool on() const { return on_; }
    int framesLeft() const { return left_; }  // 0: until it is stopped
    size_t frames() const { return frames_; }
    size_t calls() const { return slices_.size() - frames_; }
    bool empty() const { return slices_.empty(); }
    const std::vector<Slice>& slices() const { return slices_; }
    const std::string& text(uint32_t id) const { return strings_[id]; }

    // frames: how many to record, 0 until stop(). only: one resource's name, or empty for all.
    void start(int frames, const std::string& only, uint64_t now) {
        *this = Recorder();
        on_ = true;
        left_ = frames;
        only_ = only;
        zero_ = now;
        strings_.push_back("");
    }

    void stop(uint64_t now) {
        if (!on_) return;
        closeTo(0, now);
        endFrame(now);
        on_ = false;
    }

    // A new frame begins. True when that ended the recording (its last frame, or no more room).
    bool frame(uint64_t now) {
        if (!on_) return false;
        closeTo(0, now);
        const bool counted = endFrame(now);
        if ((counted && left_ > 0 && --left_ == 0) || full()) {
            on_ = false;
            return true;
        }
        frameAt_ = now;
        inFrame_ = true;
        return false;
    }
    bool full() const { return slices_.size() >= kMaxSlices; }

    // A call into a resource. What it returns goes to leave(), which also closes the scopes the call left open.
    size_t enter(const std::string& res, const std::string& why, uint64_t now) { return push(RESOURCE, res, why, now, false); }
    // own: the script's (ProfilerEnterScope), not one of its threads or handlers.
    size_t scope(const std::string& res, const std::string& name, bool own, uint64_t now) { return push(SCOPE, res, name, now, own); }
    void leave(size_t depth, uint64_t now) {
        if (on_ && depth != kOff) closeTo(depth, now);
    }
    // ProfilerExitScope: the innermost scope the script opened; never the thread or the call it was opened in.
    void exitScope(uint64_t now) {
        if (on_ && !open_.empty() && open_.back().own) closeTo(open_.size() - 1, now);
    }

    // Chrome's trace format, with every '<' escaped so that it can stand inside a page's <script>.
    std::string json(const char* side) const {
        std::string out = "{\"displayTimeUnit\":\"ms\",\"otherData\":{\"app\":\"VI:MP\",\"side\":\"";
        out += side;
        out += "\",\"frames\":" + std::to_string(frames_) + "},\"traceEvents\":[";
        out += "{\"name\":\"process_name\",\"ph\":\"M\",\"pid\":1,\"tid\":1,\"args\":{\"name\":\"VI:MP ";
        out += side;
        out += "\"}},{\"name\":\"thread_name\",\"ph\":\"M\",\"pid\":1,\"tid\":1,\"args\":{\"name\":\"Frames\"}}"
               ",{\"name\":\"thread_name\",\"ph\":\"M\",\"pid\":1,\"tid\":2,\"args\":{\"name\":\"Resources\"}}";
        out.reserve(out.size() + slices_.size() * 130);
        // In the order they began: the outer one first, as a viewer wants them.
        std::vector<uint32_t> order(slices_.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = static_cast<uint32_t>(i);
        std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) {
            const Slice &x = slices_[a], &y = slices_[b];
            if (x.at != y.at) return x.at < y.at;
            return x.took != y.took ? x.took > y.took : a > b;  // a slice is written when it ends: the outer one later
        });
        size_t n = 0;
        for (uint32_t i : order) {
            const Slice& s = slices_[i];
            out += ",{\"name\":\"";
            if (s.kind == FRAME) {
                out += "frame " + std::to_string(++n);
            } else {
                escape(out, strings_[s.name]);
                if (s.kind == RESOURCE) {
                    out += " (";
                    escape(out, strings_[s.res]);
                    out += ")";
                }
            }
            out += s.kind == FRAME ? "\",\"cat\":\"frame\"" : s.kind == RESOURCE ? "\",\"cat\":\"resource\"" : "\",\"cat\":\"scope\"";
            out += ",\"ph\":\"X\",\"pid\":1,\"tid\":";
            out += s.kind == FRAME ? "1" : "2";
            out += ",\"ts\":" + std::to_string(s.at) + ",\"dur\":" + std::to_string(s.took);
            if (s.kind != FRAME) {
                out += ",\"args\":{\"resource\":\"";
                escape(out, strings_[s.res]);
                out += "\"}";
            }
            out += "}";
        }
        return out + "]}";
    }

private:
    struct Open {
        uint64_t at;
        uint32_t name, res;
        Kind kind;
        bool kept;
        bool own;  // ProfilerEnterScope's: only these does ProfilerExitScope end
    };

    size_t push(Kind kind, const std::string& res, const std::string& name, uint64_t now, bool own) {
        if (!on_) return kOff;
        const bool kept = inFrame_ && !full() && (only_.empty() || only_ == res);
        open_.push_back({now, kept ? id(name) : 0, kept ? id(res) : 0, kind, kept, own});
        return open_.size() - 1;
    }
    void closeTo(size_t depth, uint64_t now) {
        while (open_.size() > depth) {
            const Open o = open_.back();
            open_.pop_back();
            if (o.kept) add(o.at, now, o.name, o.res, o.kind);
        }
    }
    bool endFrame(uint64_t now) {
        if (!inFrame_) return false;
        inFrame_ = false;
        ++frames_;
        add(frameAt_, now, 0, 0, FRAME);
        return true;
    }
    void add(uint64_t from, uint64_t to, uint32_t name, uint32_t res, Kind kind) {
        slices_.push_back({from - zero_, static_cast<uint32_t>(to > from ? to - from : 0), name, res, kind});
    }
    uint32_t id(const std::string& s) {
        std::string t = s.substr(0, kMaxName);
        auto f = ids_.find(t);
        if (f == ids_.end() && strings_.size() >= kMaxNames) f = ids_.find(t = "(more names)");  // added once
        if (f != ids_.end()) return f->second;
        strings_.push_back(t);
        return ids_[t] = static_cast<uint32_t>(strings_.size() - 1);
    }
    // For a JSON string: what is not plain ASCII (or is '<') as \u00xx, a byte that belongs to valid UTF-8 as it is.
    static void escape(std::string& out, const std::string& s) {
        for (size_t i = 0; i < s.size(); ++i) {
            const unsigned char c = static_cast<unsigned char>(s[i]);
            if (c == '"' || c == '\\') {
                out += '\\';
                out += static_cast<char>(c);
            } else if (c < 0x20 || c == '<' || c == 0x7f) {
                char b[8];
                snprintf(b, sizeof b, "\\u%04x", c);
                out += b;
            } else if (c < 0x80) {
                out += static_cast<char>(c);
            } else {
                const size_t n = utf8(s, i);
                if (!n) {
                    out += '?';
                    continue;
                }
                out.append(s, i, n);
                i += n - 1;
            }
        }
    }
    // The length of the UTF-8 character at i, 0 if it is none.
    static size_t utf8(const std::string& s, size_t i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const size_t n = c >= 0xc2 && c < 0xe0 ? 2 : c >= 0xe0 && c < 0xf0 ? 3 : c >= 0xf0 && c < 0xf5 ? 4 : 0;
        if (!n || i + n > s.size()) return 0;
        for (size_t k = 1; k < n; ++k)
            if ((static_cast<unsigned char>(s[i + k]) & 0xc0) != 0x80) return 0;
        return n;
    }

    bool on_ = false, inFrame_ = false;
    int left_ = 0;
    size_t frames_ = 0;
    uint64_t zero_ = 0, frameAt_ = 0;
    std::string only_;
    std::vector<Open> open_;
    std::vector<Slice> slices_;
    std::vector<std::string> strings_;
    std::unordered_map<std::string, uint32_t> ids_;
};

// What a `profiler ...` line asks for, its words as typed ("profiler" the first).
struct Ask {
    enum What { HELP, STATUS, START, NUI, STOP, SAVE, VIEW, BAD } what = HELP;
    int frames = 0;         // START: 0 until stopped
    int seconds = 0;        // NUI: a bounded local compositor capture
    std::string resource;   // START: only this one
    std::string file;       // SAVE, VIEW (empty: the recording in memory)
    std::string bad;        // BAD: what to say
};

// A number of frames: 1 to 100000, else 0.
inline int frameCount(const std::string& s) {
    if (s.empty() || s.size() > 6 || s.find_first_not_of("0123456789") != std::string::npos) return 0;
    const int n = std::atoi(s.c_str());
    return n <= 100'000 ? n : 0;
}

// A file name of ours, with no folder: letters, digits, '-', '_' and '.', and .json at the end. Empty if it is not one.
inline std::string fileName(std::string s) {
    if (s.size() > 5 && s.compare(s.size() - 5, 5, ".json") == 0) s.resize(s.size() - 5);
    if (s.empty() || s.size() > 60 || s[0] == '.') return "";
    for (char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.')) return "";
    return s + ".json";
}

inline Ask parse(const std::vector<std::string>& w) {
    Ask a;
    std::string c = w.size() > 1 ? w[1] : "help";
    std::transform(c.begin(), c.end(), c.begin(), [](unsigned char x) { return static_cast<char>(tolower(x)); });
    const std::string arg = w.size() > 2 ? w[2] : "";
    auto bad = [&](const std::string& why) {
        a.what = Ask::BAD;
        a.bad = why;
        return a;
    };
    if (c == "help") return a;
    if (c == "status") {
        a.what = Ask::STATUS;
        return a;
    }
    if (c == "record" || c == "resource") {
        if (arg == "stop" && w.size() == 3) {
            a.what = Ask::STOP;
            return a;
        }
        a.what = Ask::START;
        const std::string count = c == "record" ? arg : (w.size() > 3 ? w[3] : "start");
        if (c == "resource") a.resource = arg;
        a.frames = frameCount(count);
        if (arg.empty() || (count != "start" && !a.frames))
            return bad(c == "record" ? "profiler record start | <frames> | stop" : "profiler resource <name> [frames] | stop");
        return a;
    }
    if (c == "nui") {
        a.seconds = w.size() == 2 ? 10 : frameCount(arg);
        if (w.size() > 3 || !a.seconds || a.seconds > 60) return bad("profiler nui [seconds]: 1 to 60, default 10");
        a.what = Ask::NUI;
        return a;
    }
    if (c == "save" || c == "savejson") {
        a.what = Ask::SAVE;
        a.file = fileName(arg);
        return a.file.empty() ? bad("profiler save <name>: letters, digits, - and _") : a;
    }
    if (c == "view") {
        a.what = Ask::VIEW;
        if (!arg.empty() && (a.file = fileName(arg)).empty()) return bad("profiler view [name]: a name profiler save gave");
        return a;
    }
    return bad("profiler " + c + " is not one of its commands: see profiler help");
}

inline const std::vector<std::string>& help() {
    static const std::vector<std::string> h = {
        "profiler record <frames>: records what every resource's scripts run in so many frames",
        "profiler record start: records until profiler record stop",
        "profiler resource <name> [frames]: records only that resource",
        "profiler nui [seconds]: records the Windows in-frame compositor (default 10; no page content)",
        "profiler status: whether it records, and what it holds",
        "profiler view [name]: opens the recording, or a saved one, in your browser",
        "profiler save <name>: keeps it as name.json, which ui.perfetto.dev and chrome://tracing open too",
    };
    return h;
}

// The viewer's page (server/src/profiler.html) with `json` in it. A saved file is made safe for a <script> again.
inline std::string page(std::string html, std::string json) {
    for (size_t i = 0; (i = json.find('<', i)) != std::string::npos; i += 6) json.replace(i, 1, "\\u003c");
    const std::string mark = "/*TRACE*/null";
    const size_t at = html.find(mark);
    if (at != std::string::npos) html.replace(at, mark.size(), json);
    return html;
}

}  // namespace prof
