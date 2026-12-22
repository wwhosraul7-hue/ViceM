// serverui.h: the parts of VI:MP's own interface a server turns on and off for its players (the server decides).
//
// 1. Resources. Chat, the player list, name tags and player blips are on only while the server runs a resource
//    of that name (or one that says `provide '<name>'`): chat, playerlist, playernames, playerblips. The server
//    says which in the replicated convar vimp_features ("chat,playerblips", or "none"); a player has no switch
//    of their own for them. A server that sends no vimp_features is older than this (or runs no resources at
//    all): everything is on there, as it was.
//
// 2. Convars, for a part the server wants hidden while its resource runs:
//
// A server with an interface of its own (a chat page, its own name tags, a HUD) does not want VI:MP's drawn
// beside it. Replicated convars in its server.cfg say which parts go, for every player while connected,
// whatever their vimp.ini says (a player can still turn off more, never bring one back):
//
//   setr vimp_builtin_ui off     all of the parts below
//   setr vimp_ui_tags off        name tags over the other players
//   setr vimp_ui_players off     the player list (F3)
//   setr vimp_ui_notices off     notices, top left
//   setr vimp_ui_chat off        the text chat: no lines, its key does nothing, no client commands
//   setr vimp_ui_badge off       the connection badge, bottom left
//   setr vimp_ui_drops off       the tag over a weapon on the ground (picking it up stays; a resource can draw
//                                its own from the server's weaponDropped / weaponPickedUp / weaponDropGone)
//   setr vimp_ui_blips off       the blips on the other players
//
// A part's own convar wins over vimp_builtin_ui: `setr vimp_builtin_ui off` with `setr vimp_ui_badge on`
// keeps only the badge (never a part whose resource does not run). The join screen, the connection-lost box and the settings menu are never turned off:
// a player has to see that the game is loading, that the link dropped, and reach their settings.
//
// No game here: serverui_test.cpp runs it.
#pragma once

#include <cctype>
#include <string>

namespace serverui {

// Voice chat has no part here: it is a resource's (voice, pma-voice), HUD included (docs/VOICE.md).
enum Part { kTags, kPlayers, kNotices, kChat, kBadge, kDrops, kBlips, kParts };

inline const char* convarOf(int part) {
    static const char* const names[kParts] = {"vimp_ui_tags",  "vimp_ui_players", "vimp_ui_notices", "vimp_ui_chat",
                                              "vimp_ui_badge", "vimp_ui_drops",   "vimp_ui_blips"};
    return part >= 0 && part < kParts ? names[part] : "";
}
inline const char* labelOf(int part) {
    static const char* const names[kParts] = {"name tags", "player list", "notices", "chat", "badge", "weapon tags",
                                              "player blips"};
    return part >= 0 && part < kParts ? names[part] : "";
}
constexpr const char* kAllConvar = "vimp_builtin_ui";
constexpr const char* kFeaturesConvar = "vimp_features";

// The resource a part needs on the server, or nullptr: always there unless a convar hides it.
inline const char* featureOf(int part) {
    switch (part) {
    case kTags: return "playernames";
    case kPlayers: return "playerlist";
    case kChat: return "chat";
    case kBlips: return "playerblips";
    default: return nullptr;
    }
}

// Whether vimp_features ("chat, playerblips", "none") names `feature`. Empty text: a server that does not say
// (older, or without resources), where every feature is on.
inline bool hasFeature(const std::string& text, const char* feature) {
    bool any = false;
    std::string word;
    auto is = [&] { return word == feature; };
    for (char c : text) {
        if (c == ',' || std::isspace(static_cast<unsigned char>(c))) {
            if (is()) return true;
            word.clear();
            continue;
        }
        any = true;
        word += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return !any || is();
}

// What a convar's text says: 1 on, 0 off, -1 nothing (not set, or a word we do not know: as if not set).
inline int says(const std::string& text) {
    std::string v;
    for (char c : text)
        if (!std::isspace(static_cast<unsigned char>(c))) v += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (v == "off" || v == "0" || v == "false" || v == "no") return 0;
    if (v == "on" || v == "1" || v == "true" || v == "yes") return 1;
    return -1;
}

struct Off {
    bool part[kParts] = {};
    bool any() const {
        for (bool p : part)
            if (p) return true;
        return false;
    }
    bool operator==(const Off& o) const {
        for (int i = 0; i < kParts; ++i)
            if (part[i] != o.part[i]) return false;
        return true;
    }
    bool operator!=(const Off& o) const { return !(*this == o); }
    // "name tags, chat", for the log.
    std::string list() const {
        std::string s;
        for (int i = 0; i < kParts; ++i)
            if (part[i]) s += (s.empty() ? "" : ", ") + std::string(labelOf(i));
        return s;
    }
};

// convar(name) gives the server's replicated value, empty when it set none.
template <typename Convar>
Off read(Convar&& convar) {
    Off o;
    int all = says(convar(kAllConvar));
    const std::string features = convar(kFeaturesConvar);
    for (int i = 0; i < kParts; ++i) {
        int own = says(convar(convarOf(i)));
        o.part[i] = own >= 0 ? own == 0 : all == 0;
        if (const char* f = featureOf(i); f && !hasFeature(features, f)) o.part[i] = true;  // its resource does not run
    }
    return o;
}

}  // namespace serverui
