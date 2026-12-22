// chatedit.h: the chat's entry line as a text field, without the game: a cursor, a selection, words, a history.
//
// The text is UTF-8; every position is a byte offset on a character's first byte. ui.h feeds it the keys
// (Left/Right, Home/End, Ctrl for words, Shift to select, Ctrl+A, Backspace/Delete, Up/Down for the lines sent
// before) and the clipboard; ui_kit.h draws it. chatedit_test.cpp checks it.
#pragma once
#include <cstddef>
#include <string>
#include <vector>

namespace chatedit {

constexpr size_t kNone = static_cast<size_t>(-1);

inline bool cont(unsigned char c) { return (c & 0xC0) == 0x80; }

// Characters (not bytes) in `s`.
inline size_t count(const std::string& s) {
    size_t n = 0;
    for (unsigned char c : s) n += !cont(c);
    return n;
}

// The character before / after byte offset `i`.
inline size_t prevChar(const std::string& s, size_t i) {
    if (i == 0) return 0;
    --i;
    while (i > 0 && cont(static_cast<unsigned char>(s[i]))) --i;
    return i;
}
inline size_t nextChar(const std::string& s, size_t i) {
    if (i >= s.size()) return s.size();
    ++i;
    while (i < s.size() && cont(static_cast<unsigned char>(s[i]))) ++i;
    return i;
}

// A word is a run of anything but spaces. Ctrl+Left: to the start of this word (or the one before);
// Ctrl+Right: past the end of this word (or the next one), as text fields do.
inline size_t prevWord(const std::string& s, size_t i) {
    while (i > 0 && s[prevChar(s, i)] == ' ') i = prevChar(s, i);
    while (i > 0 && s[prevChar(s, i)] != ' ') i = prevChar(s, i);
    return i;
}
inline size_t nextWord(const std::string& s, size_t i) {
    while (i < s.size() && s[i] == ' ') i = nextChar(s, i);
    while (i < s.size() && s[i] != ' ') i = nextChar(s, i);
    return i;
}

// Pasted text made one line: newlines and tabs become spaces, other control characters and a broken UTF-8 tail go.
inline std::string clean(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(in[i]);
        if (c == '\r') {
            if (i + 1 < in.size() && in[i + 1] == '\n') continue;
            c = ' ';
        }
        if (c == '\n' || c == '\t') c = ' ';
        if (c < 0x20 || c == 0x7F) continue;
        out += static_cast<char>(c);
    }
    // A last character cut in the middle (a lead byte without all its continuation bytes).
    size_t at = out.size();
    while (at > 0 && cont(static_cast<unsigned char>(out[at - 1]))) --at;
    if (at > 0) {
        unsigned char lead = static_cast<unsigned char>(out[at - 1]);
        size_t want = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
        if (out.size() - (at - 1) < want) out.resize(at - 1);
    }
    return out;
}

struct Line {
    std::string text;
    size_t cur = 0;        // the cursor
    size_t anchor = kNone; // where the selection began (kNone: nothing selected)

    bool hasSel() const { return anchor != kNone && anchor != cur; }
    size_t selLo() const { return hasSel() ? (anchor < cur ? anchor : cur) : cur; }
    size_t selHi() const { return hasSel() ? (anchor < cur ? cur : anchor) : cur; }
    std::string selected() const { return hasSel() ? text.substr(selLo(), selHi() - selLo()) : std::string(); }

    void clear() { text.clear(); cur = 0; anchor = kNone; }
    void set(const std::string& s) { text = s; cur = text.size(); anchor = kNone; }

    // Moves the cursor to `to`; with `shift` the selection grows from where it was, without it, it goes.
    void moveTo(size_t to, bool shift) {
        if (shift) {
            if (anchor == kNone) anchor = cur;
        } else {
            anchor = kNone;
        }
        cur = to > text.size() ? text.size() : to;
        if (anchor == cur) anchor = kNone;
    }
    void left(bool shift, bool word) {
        // Left without Shift over a selection: to its start, as text fields do.
        if (!shift && hasSel() && !word) { moveTo(selLo(), false); return; }
        moveTo(word ? prevWord(text, cur) : prevChar(text, cur), shift);
    }
    void right(bool shift, bool word) {
        if (!shift && hasSel() && !word) { moveTo(selHi(), false); return; }
        moveTo(word ? nextWord(text, cur) : nextChar(text, cur), shift);
    }
    void home(bool shift) { moveTo(0, shift); }
    void end(bool shift) { moveTo(text.size(), shift); }
    void selectAll() {
        if (text.empty()) return;
        anchor = 0;
        cur = text.size();
    }

    // Takes the selection out; false if there was none.
    bool eraseSel() {
        if (!hasSel()) { anchor = kNone; return false; }
        size_t lo = selLo(), hi = selHi();
        text.erase(lo, hi - lo);
        cur = lo;
        anchor = kNone;
        return true;
    }
    void backspace(bool word) {
        if (eraseSel()) return;
        size_t from = word ? prevWord(text, cur) : prevChar(text, cur);
        text.erase(from, cur - from);
        cur = from;
    }
    void del(bool word) {
        if (eraseSel()) return;
        size_t to = word ? nextWord(text, cur) : nextChar(text, cur);
        text.erase(cur, to - cur);
    }

    // Puts `s` (made one line) in place of the selection, at most `maxChars` characters in all; the characters
    // that do not fit are left out. Returns how many went in.
    size_t insert(const std::string& raw, size_t maxChars) {
        eraseSel();
        std::string s = clean(raw);
        size_t have = count(text), n = 0, end = 0;
        while (end < s.size() && have + n < maxChars) {
            end = nextChar(s, end);
            ++n;
        }
        text.insert(cur, s, 0, end);
        cur += end;
        return n;
    }
};

// The lines sent before, newest last. Up goes back through them, Down forward, and past the newest the line that
// was being written comes back.
struct History {
    std::vector<std::string> items;
    size_t max = 50;
    size_t at = kNone;     // the one shown now (kNone: the line being written)
    std::string draft;     // that line, kept while we look back

    void push(const std::string& s) {
        at = kNone;
        draft.clear();
        if (s.empty()) return;
        if (!items.empty() && items.back() == s) return;  // the same line twice in a row: once
        items.push_back(s);
        if (items.size() > max) items.erase(items.begin());
    }
    bool up(Line& l) {
        if (items.empty()) return false;
        if (at == kNone) { draft = l.text; at = items.size() - 1; }
        else if (at == 0) return false;
        else --at;
        l.set(items[at]);
        return true;
    }
    bool down(Line& l) {
        if (at == kNone) return false;
        if (at + 1 < items.size()) { ++at; l.set(items[at]); }
        else { at = kNone; l.set(draft); draft.clear(); }
        return true;
    }
    void reset() { at = kNone; draft.clear(); }
};

}  // namespace chatedit
