#pragma once
#include <cctype>
#include <cstdint>
#include <string>
#include <vector>

namespace concore {

struct Node {
    size_t at = 0, end = 0, key = 0, keyEnd = 0;
    uint32_t depth = 0, index = 0, count = 0, next = 0;
    char kind = 0;
    bool open = false;
};

class TreeReader {
public:
    static constexpr size_t kCut = 1000;
    static constexpr uint32_t kDeep = 32;

    explicit TreeReader(const std::string& s) : s_(s) {}

    std::vector<Node> read() {
        for (size_t i = 0; i < s_.size() && left_ > 0;) {
            const size_t had = nodes_.size();
            size_t end = i;
            if ((s_[i] == '{' || s_[i] == '[') && container(end, 0)) {
                if (real(had)) {
                    i = end;
                    continue;
                }
                nodes_.resize(had);
            }
            ++i;
            --left_;
        }
        return std::move(nodes_);
    }

private:
    bool ended(size_t p) const { return p >= s_.size(); }
    bool cut(size_t p) const { return ended(p) && s_.size() >= kCut; }
    void skip(size_t& p) {
        while (!ended(p) && std::isspace(static_cast<unsigned char>(s_[p]))) ++p, --left_;
    }
    static bool quote(char c) { return c == '"' || c == '\'' || c == '`'; }

    bool quoted(size_t& p) {
        const char q = s_[p++];
        for (; !ended(p); ++p, --left_) {
            if (s_[p] == '\\') ++p;
            else if (s_[p] == q) return ++p, true;
        }
        p = s_.size();
        return cut(p);
    }

    bool name(size_t& p, size_t& from, size_t& to) {
        if (quote(s_[p])) {
            from = p + 1;
            if (!quoted(p)) return false;
            to = ended(p) ? p : p - 1;
        } else {
            from = p;
            while (!ended(p) && (std::isalnum(static_cast<unsigned char>(s_[p])) || s_[p] == '_' || s_[p] == '$' || s_[p] == '-')) ++p, --left_;
            to = p;
            if (from == to) return false;
        }
        skip(p);
        if (ended(p) || s_[p] != ':') return false;
        ++p;
        return true;
    }

    bool scalar(size_t& p) {
        const size_t from = p;
        int deep = 0;
        while (!ended(p) && left_ > 0) {
            const char c = s_[p];
            if (quote(c) && (p == from || deep > 0)) {
                if (!quoted(p)) return false;
                continue;
            }
            if (deep == 0 && (c == ',' || c == '}' || c == ']')) break;
            if (c == '(' || c == '[' || c == '{') ++deep;
            else if ((c == ')' || c == ']' || c == '}') && deep > 0) --deep;
            ++p, --left_;
        }
        if (p == from || left_ <= 0 || (ended(p) && !cut(p))) return false;
        Node n;
        n.at = from;
        n.end = p;
        while (n.end > from && std::isspace(static_cast<unsigned char>(s_[n.end - 1]))) --n.end;
        nodes_.push_back(n);
        nodes_.back().next = static_cast<uint32_t>(nodes_.size());
        return true;
    }

    bool value(size_t& p, uint32_t depth) {
        if (ended(p)) return false;
        const size_t from = p;
        if ((s_[p] == '{' || s_[p] == '[') && container(p, depth)) return true;
        p = from;
        return scalar(p);
    }

    bool container(size_t& i, uint32_t depth) {
        if (depth >= kDeep || left_ <= 0) return false;
        const size_t me = nodes_.size();
        const char close = s_[i] == '{' ? '}' : ']';
        Node n;
        n.at = i;
        n.depth = depth;
        n.kind = s_[i];
        nodes_.push_back(n);
        size_t p = i + 1;
        uint32_t count = 0;
        bool whole = false;
        while (left_ > 0) {
            skip(p);
            if (count && !ended(p) && s_[p] == ',') {
                ++p;
                skip(p);
            } else if (count && !ended(p) && s_[p] != close) {
                break;
            }
            if (ended(p)) {
                whole = count && cut(p);
                break;
            }
            if (s_[p] == close) {
                ++p;
                whole = true;
                break;
            }
            size_t key = p, keyEnd = p;
            if (close == '}' && !name(p, key, keyEnd)) {
                whole = count && cut(p);
                break;
            }
            skip(p);
            const size_t child = nodes_.size();
            if (!value(p, depth + 1)) {
                whole = count && cut(p);
                break;
            }
            Node& c = nodes_[child];
            c.key = key;
            c.keyEnd = keyEnd;
            c.depth = depth + 1;
            c.index = count++;
        }
        if (!whole || (close == ']' && count && !valueLike(nodes_[me + 1]))) {
            nodes_.resize(me);
            return false;
        }
        nodes_[me].end = p;
        nodes_[me].count = count;
        nodes_[me].next = static_cast<uint32_t>(nodes_.size());
        i = p;
        return true;
    }

    bool real(size_t root) const {
        const Node& n = nodes_[root];
        if (n.kind == '{') return n.count > 0;
        return n.count > 1 || (n.count == 1 && nodes_[root + 1].kind);
    }

    bool valueLike(const Node& n) const {
        const char c = s_[n.at];
        if (n.kind || quote(c) || c == '-' || c == '[' || std::isdigit(static_cast<unsigned char>(c))) return true;
        const std::string word = s_.substr(n.at, n.end - n.at);
        return word == "true" || word == "false" || word == "null" || word == "undefined" || word.find('(') != std::string::npos;
    }

    const std::string& s_;
    std::vector<Node> nodes_;
    int64_t left_ = 400000;
};

inline std::vector<Node> readTree(const std::string& s) {
    if (s.find_first_of("{[") == std::string::npos) return {};
    return TreeReader(s).read();
}

inline std::string cutTo(const std::string& s, size_t n) {
    if (s.size() <= n) return s;
    while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
    return s.substr(0, n);
}

inline std::string sized(const Node& n) {
    return std::string(1, n.kind) + std::to_string(n.count) + (n.kind == '{' ? '}' : ']');
}

inline std::string preview(const std::string& s, const std::vector<Node>& t, size_t i, size_t most) {
    const Node& n = t[i];
    std::string whole = s.substr(n.at, n.end - n.at);
    if (!n.kind || (whole.size() <= most && whole.find('\n') == std::string::npos)) return whole;
    std::string out(1, n.kind);
    for (size_t k = i + 1; k < n.next; k = t[k].next) {
        const Node& c = t[k];
        std::string part = c.index ? ", " : "";
        if (n.kind == '{') part += s.substr(c.key, c.keyEnd - c.key) + ": ";
        if (c.kind) {
            part += c.count ? sized(c) : s.substr(c.at, c.end - c.at);
        } else {
            const std::string v = s.substr(c.at, c.end - c.at), v40 = cutTo(v, 40);
            part += v40.size() < v.size() ? v40 + "\xE2\x80\xA6" : v;
        }
        if (out.size() + part.size() > most) {
            out += c.index ? ", \xE2\x80\xA6" : "\xE2\x80\xA6";
            break;
        }
        out += part;
    }
    return out + (n.kind == '{' ? '}' : ']');
}

}
