#pragma once
#include "chatedit.h"
#include "concore.h"
#include "ui_kit.h"

#include <map>

namespace consoleview {

struct Panel {
    concore::View* view = nullptr;
    const chatedit::Line* entry = nullptr;
    bool finding = false;
    std::vector<std::string> fit;
    std::string flash;
    uint64_t lastEdit = 0;
};

inline float advance(uint32_t c) {
    static std::map<uint32_t, float> wide;
    static float plain[128];
    static float size = 0;
    const float px = std::round(kit::u(16));
    if (size != px) {
        size = px;
        wide.clear();
        for (float& w : plain) w = 0;
    }
    float& w = c < 128 ? plain[c] : wide[c];
    if (w <= 0) {
        std::string s;
        if (c < 0x80) s += static_cast<char>(c);
        else if (c < 0x800) s += {static_cast<char>(0xC0 | (c >> 6)), static_cast<char>(0x80 | (c & 0x3F))};
        else if (c < 0x10000) s += {static_cast<char>(0xE0 | (c >> 12)), static_cast<char>(0x80 | ((c >> 6) & 0x3F)), static_cast<char>(0x80 | (c & 0x3F))};
        else s += {static_cast<char>(0xF0 | (c >> 18)), static_cast<char>(0x80 | ((c >> 12) & 0x3F)), static_cast<char>(0x80 | ((c >> 6) & 0x3F)), static_cast<char>(0x80 | (c & 0x3F))};
        std::string ten;
        for (int i = 0; i < 10; ++i) ten += s;
        w = std::max(0.1f, kit::plainMeasure(ten, px) / 10.0f);
    }
    return w;
}

inline float widthOf(const std::string& s, size_t from, size_t to) {
    float w = 0;
    for (size_t i = from; i < to && i < s.size();) {
        uint32_t c = 0;
        i += concore::charAt(s, i, c);
        w += advance(c);
    }
    return w;
}

struct Place {
    float x, y, w, h, top, barY, barH, rowH, textX, stampW;
    size_t rows;
};

inline Place place() {
    using namespace kit;
    Place p{};
    p.x = u(16), p.y = u(16), p.w = W - u(32), p.h = std::round(H * 0.44f);
    p.rowH = u(21), p.barH = u(36);
    p.top = p.y + u(34) + u(10);
    p.barY = p.y + p.h - p.barH - u(8);
    p.rows = static_cast<size_t>(std::max(1, static_cast<int>((p.barY - p.top - u(6)) / p.rowH)));
    p.stampW = plainMeasure("00:00:00", std::round(u(14))) + u(20);
    p.textX = p.x + u(16) + p.stampW;
    return p;
}

inline void layout(concore::View& v, const Place& p) {
    const float room = std::max(kit::u(80), p.x + p.w - kit::u(16) - p.textX);
    v.layout(room, room - kit::u(14), kit::u(18), advance);
}

inline uint32_t colourOf(const concore::Line& l, bool more) {
    using namespace kit;
    if (l.level == concore::TYPED) return kAqua;
    if (l.level == concore::REPLY) return kSand;
    if (more) return kMist;
    return l.level == concore::ERR ? kDanger : l.level == concore::WARN ? kWarn : kMist;
}

inline uint32_t valueColour(const concore::Line& l, const concore::Node& n) {
    const char c = n.at < l.text.size() ? l.text[n.at] : 0;
    return n.kind ? kit::kMist : c == '"' || c == '\'' || c == '`' ? kit::kOk : kit::kAqua;
}

inline void arrow(float x, float y, float h, bool open) {
    using namespace kit;
    const float d = u(4), cy = std::round(y + h / 2);
    for (float i = 0; i < d; i += 1) {
        if (open) rect(x - d + i, cy - d / 2 + i, 2 * (d - i), 1, kSand, 1);
        else rect(x - d / 2 + i, cy - d + i, 1, 2 * (d - i), kSand, 1);
    }
}

inline void draw(Panel& v, uint64_t now) {
    using namespace kit;
    const Place p = place();
    const float x = p.x, y = p.y, w = p.w, rowH = p.rowH, barH = p.barH, barY = p.barY;
    const float px = std::round(u(16)), stampPx = std::round(u(14));
    rect(x, y, w, p.h, kNight0, 0.93f);
    // The head: the name, and what the keys do.
    float hx = x + u(14) + text("CONSOLE", x + u(14), y + u(8), u(18), BLACK_IT, kSand, 1, 0, false, 40) + u(16);
    const concore::Filter& f = v.view->filter();
    if (f.on()) {
        std::string what = f.level == concore::ERR ? "ERRORS" : f.level == concore::WARN ? "WARNINGS + ERRORS" : "";
        if (!v.view->wanted().empty()) what += (what.empty() ? "\"" : " \"") + f.text + "\"";
        what += " · " + std::to_string(v.view->found()) + (v.view->found() == 1 ? " LINE" : " LINES");
        text(what, hx, y + u(11), u(13), XBOLD, kSun, 1, 0, false, 60);
    }
    const concore::View::Fold fold = v.view->pickedFold();
    const char* keys = v.finding                          ? "TYPE TO FILTER · ENTER KEEPS IT · ESC SHOWS EVERY LINE"
                       : fold == concore::View::CLOSED ? "ENTER OPENS IT · CTRL+C COPIES · CTRL+UP/DOWN PICKS ANOTHER"
                       : fold == concore::View::OPEN   ? "ENTER CLOSES IT · CTRL+C COPIES · CTRL+UP/DOWN PICKS ANOTHER"
                       : v.view->picked()              ? "CTRL+C COPIES THE LINE · CTRL+UP/DOWN PICKS ANOTHER"
                                                       : "CTRL+F FILTER · CTRL+E ERRORS · CTRL+UP PICK A LINE · PGUP/PGDN SCROLL · F8 CLOSES";
    text(v.flash.empty() ? keys : v.flash.c_str(), x + w - u(14), y + u(11), u(13), v.flash.empty() ? SEMI : XBOLD, v.flash.empty() ? kMist2 : kSun, 1,
         2, false, 100);
    stripe(x, y + u(34), w * 0.25f, u(3), 1);

    // The lines, newest at the bottom.
    const std::vector<concore::View::Shown> rows = v.view->shown(p.rows);
    float ly = barY - u(6) - rowH * static_cast<float>(rows.size());
    for (const auto& s : rows) {
        const concore::Line& l = s.entry->line;
        const concore::TextRow& r = s.entry->rows[s.row];
        const float tx = p.textX + (r.node >= 0 ? u(18) * static_cast<float>(r.depth + 1) : s.row ? u(14) : 0.0f);
        const bool picked = v.view->picked(s);
        if (picked) rect(x + u(8), ly, w - u(16), rowH, kNight2, 1);
        if (picked || l.level == concore::ERR || l.level == concore::WARN)
            rect(x + u(8), ly, u(3), rowH, picked ? kFlamingo : l.level == concore::ERR ? kDanger : kWarn, 1);
        for (const std::string& word : v.view->wanted()) {
            const std::string low = concore::lower(r.text);
            for (size_t at = low.find(word); at != std::string::npos; at = low.find(word, at + word.size()))
                rect(tx + widthOf(r.text, 0, at), ly + u(1), widthOf(r.text, at, at + word.size()), rowH - u(2), kSun, 0.28f);
        }
        if (!s.row) plain(s.entry->stamp, x + u(16), ly + u(1), stampPx, kMist2, 1);
        const concore::Node* node = r.node < 0 ? nullptr : &s.entry->tree[static_cast<size_t>(r.node)];
        const concore::View::Fold own = node ? concore::View::foldOf(*node) : concore::View::foldOf(*s.entry);
        if (own != concore::View::FLAT && (node ? r.label > 0 || node->depth == 0 : !s.row)) arrow(tx - u(9), ly, rowH, own == concore::View::OPEN);
        if (node) {
            const std::string label = r.text.substr(0, r.label);
            plain(label, tx, ly, px, kSand, 1);
            plain(r.text.substr(r.label), tx + widthOf(r.text, 0, r.label), ly, px, valueColour(l, *node), 1);
        } else {
            plain(r.text, tx, ly, px, colourOf(l, r.more), 1);
        }
        ly += rowH;
    }
    if (v.view->scrolled() > 0) {
        char b[48];
        snprintf(b, sizeof b, "%d ROWS BELOW · PGDN", v.view->scrolled());
        text(b, x + w - u(14), barY - u(24), u(13), XBOLD, kSun, 1, 2, false, 100);
    }

    // The entry line.
    rect(x + u(8), barY, w - u(16), barH, kNight2, 1);
    rect(x + u(8), barY, u(3), barH, v.finding ? kSun : kAqua, 1);
    const float tx = x + u(24), ty = barY + (barH - px * 1.25f) / 2;
    float ex = tx + u(18);
    if (v.finding) ex = tx + plain("filter", tx, ty, px, kSun, 1) + u(12);
    else plain(">", tx, ty, px, kAqua, 1);
    const std::string& e = v.entry->text;
    float room = x + w - u(24) - ex;
    // The names that fit the first word, on the right.
    if (!v.finding && !v.fit.empty()) {
        std::string hint;
        for (size_t i = 0; i < v.fit.size() && i < 8; ++i) hint += (i ? "  " : "") + v.fit[i];
        if (v.fit.size() > 8) hint += "  +" + std::to_string(v.fit.size() - 8);
        const float hw = plainMeasure(hint, stampPx);
        plain(hint, x + w - u(24) - hw, barY + (barH - u(14) * 1.25f) / 2, stampPx, kMist2, 1);
        room -= hw + u(16);
    }
    // The text, its end in view when it is longer than the bar.
    const chatedit::Line& line = *v.entry;
    size_t from = 0;
    while (from < line.cur && plainMeasure(e.substr(from, line.cur - from), px) > room) from = chatedit::nextChar(e, from);
    auto at = [&](size_t i) { i = std::max(i, from); return ex + plainMeasure(e.substr(from, i - from), px); };
    if (line.hasSel()) {
        const float a0 = at(line.selLo()), a1 = at(line.selHi());
        rect(a0, barY + u(7), a1 - a0, barH - u(14), kAqua, 0.42f);
    }
    std::string shown = e.substr(from);
    while (!shown.empty() && plainMeasure(shown, px) > room) shown.resize(chatedit::prevChar(shown, shown.size()));
    plain(shown, ex, ty, px, kSand, 1);
    if (now - v.lastEdit < 600 || (now / 530) % 2 == 0) rect(std::round(at(line.cur)), barY + u(8), u(2), barH - u(16), v.finding ? kSun : kAqua, 1);
}

}
