#pragma once
#include <cstdint>
#include <cstdlib>
#include <map>
#include <string>
#include <utility>

namespace scripterror {

constexpr size_t kMaxMessage = 1024, kMaxStack = 4096;

struct Info {
    std::string message, file, stack;
    int line = 0;
};

inline std::string cut(std::string s, size_t max) {
    if (s.size() <= max) return s;
    while (max > 0 && (static_cast<unsigned char>(s[max]) & 0xC0) == 0x80) --max;
    s.resize(max);
    return s;
}

inline bool digits(const std::string& s, size_t from, size_t to) {
    if (from >= to || to - from > 9) return false;
    for (size_t i = from; i < to; ++i)
        if (s[i] < '0' || s[i] > '9') return false;
    return true;
}

inline bool ours(const std::string& file) {
    return file.find('/') != std::string::npos && file.find_first_of("<>") == std::string::npos &&
           file.rfind("vimp/prelude", 0) != 0 && file.rfind("vimp/js_", 0) != 0;
}

inline std::string resourcePath(std::string file) {
    const std::string page = "https://cfx-nui-";
    if (file.rfind(page, 0) == 0) file.erase(0, page.size());
    return file.substr(0, file.find_first_of("?#"));
}

inline bool position(std::string at, std::string& file, int& line) {
    size_t colon = at.rfind(':');
    if (colon == std::string::npos || !digits(at, colon + 1, at.size())) return false;
    const size_t before = at.rfind(':', colon - 1);
    if (colon > 0 && before != std::string::npos && digits(at, before + 1, colon)) {
        at.resize(colon);
        colon = before;
    }
    const std::string f = resourcePath(at.substr(0, colon));
    if (!ours(f)) return false;
    file = f;
    line = std::atoi(at.c_str() + colon + 1);
    return true;
}

inline bool atStart(const std::string& s, std::string& file, int& line, size_t& end) {
    for (size_t sep = s.find(": "); sep != std::string::npos; sep = s.find(": ", sep + 2)) {
        const size_t colon = s.rfind(':', sep ? sep - 1 : 0);
        if (colon == std::string::npos || colon == 0 || colon >= sep || !digits(s, colon + 1, sep)) continue;
        size_t from = s.rfind(": ", colon);
        from = from == std::string::npos ? 0 : from + 2;
        const std::string at = s.substr(from, colon - from);
        if (at.find('/') == std::string::npos) continue;
        file = at;
        line = std::atoi(s.c_str() + colon + 1);
        end = sep + 2;
        return true;
    }
    return false;
}

inline bool inFrame(std::string s, std::string& file, int& line) {
    s.erase(0, s.find_first_not_of(" \t"));
    if (s.rfind("at ", 0) == 0) {
        const size_t dotnet = s.rfind(":line ");
        if (dotnet != std::string::npos) {
            const size_t in = s.rfind(" in ", dotnet);
            if (in == std::string::npos || !digits(s, dotnet + 6, s.size())) return false;
            file = s.substr(in + 4, dotnet - in - 4);
            line = std::atoi(s.c_str() + dotnet + 6);
            return true;
        }
        const size_t open = s.rfind('(');
        if (open != std::string::npos && s.back() == ')') return position(s.substr(open + 1, s.size() - open - 2), file, line);
        return position(s.substr(3), file, line);
    }
    const size_t end = s.find(": in ");
    return end != std::string::npos && position(s.substr(0, end), file, line);
}

inline Info parse(std::string text) {
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
    Info i;
    i.stack = cut(text, kMaxStack);
    std::string first = text.substr(0, text.find('\n'));
    if (!first.empty() && first.back() == '\r') first.pop_back();
    size_t end = 0;
    if (atStart(first, i.file, i.line, end)) {
        first.erase(0, end);
    } else if (const size_t at = first.rfind(" @ "); at != std::string::npos && position(first.substr(at + 3), i.file, i.line)) {
        first.resize(at);
    }
    i.message = cut(first, kMaxMessage);
    if (ours(i.file)) return i;
    i.file.clear();
    i.line = 0;
    for (size_t nl = text.find('\n'); nl != std::string::npos;) {
        const size_t next = text.find('\n', nl + 1);
        std::string frame = text.substr(nl + 1, next == std::string::npos ? next : next - nl - 1);
        if (!frame.empty() && frame.back() == '\r') frame.pop_back();
        if (inFrame(frame, i.file, i.line)) break;
        nl = next;
    }
    return i;
}

inline std::string runtimeOf(const std::string& told, const std::string& file) {
    if (told != "lua" || file.size() < 3) return told;
    const std::string end = file.substr(file.size() - 3);
    return end == ".js" ? "js" : end == ".cs" ? "cs" : told;
}

inline void packInt(std::string& o, uint32_t v) {
    o.push_back('\xce');
    for (int s = 24; s >= 0; s -= 8) o.push_back(static_cast<char>(v >> s));
}

inline void packStr(std::string& o, const std::string& s) {
    o.push_back('\xda');
    o.push_back(static_cast<char>(s.size() >> 8));
    o.push_back(static_cast<char>(s.size()));
    o += s;
}

inline std::string pack(const std::string& resource, const std::string& runtime, const Info& i, int count) {
    const bool placed = !i.file.empty();
    std::string o = placed ? "\x91\x87" : "\x91\x85";
    const std::pair<const char*, const std::string*> texts[] = {
        {"resource", &resource}, {"runtime", &runtime}, {"message", &i.message}, {"stack", &i.stack}};
    for (const auto& [key, value] : texts) {
        packStr(o, key);
        packStr(o, *value);
    }
    packStr(o, "count");
    packInt(o, static_cast<uint32_t>(count));
    if (placed) {
        packStr(o, "file");
        packStr(o, i.file);
        packStr(o, "line");
        packInt(o, static_cast<uint32_t>(i.line));
    }
    return o;
}

class Gate {
public:
    static constexpr uint64_t kSameMs = 10000, kWindowMs = 2000;
    static constexpr int kPerWindow = 10;
    static constexpr size_t kKept = 64;

    int pass(const std::string& key, uint64_t now) {
        auto it = seen_.find(key);
        if (it != seen_.end() && now - it->second.at < kSameMs) {
            ++it->second.held;
            return 0;
        }
        if (now - window_ >= kWindowMs) {
            window_ = now;
            told_ = 0;
        }
        if (told_ >= kPerWindow) {
            if (it != seen_.end()) ++it->second.held;
            return 0;
        }
        ++told_;
        if (it == seen_.end()) {
            if (seen_.size() >= kKept) forgetOldest();
            it = seen_.emplace(key, Seen{}).first;
        }
        const int count = it->second.held + 1;
        it->second.at = now;
        it->second.held = 0;
        return count;
    }

    void hide(const std::string& key, bool on) {
        if (auto it = seen_.find(key); it != seen_.end()) it->second.hidden = on;
    }

    bool hidden(const std::string& key) const {
        auto it = seen_.find(key);
        return it != seen_.end() && it->second.hidden;
    }

    void clear() {
        seen_.clear();
        window_ = 0;
        told_ = 0;
    }

private:
    struct Seen {
        uint64_t at = 0;
        int held = 0;
        bool hidden = false;
    };

    void forgetOldest() {
        auto old = seen_.begin();
        for (auto it = seen_.begin(); it != seen_.end(); ++it)
            if (it->second.at < old->second.at) old = it;
        seen_.erase(old);
    }

    std::map<std::string, Seen> seen_;
    uint64_t window_ = 0;
    int told_ = 0;
};

}
