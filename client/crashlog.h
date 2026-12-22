// Crashes and hangs of the game, said in our log (crashwatch.h writes them): the part with no game in it
// (crashlog_test.cpp).
//
// - A crash: the exception's code by name. crashwatch.h adds where (module+offset) and the stack.
// - A hang: Watch is fed the time our pass last started (the "beat") by a thread of its own. It says STUCK once the
//   beat is hang_log_ms old, STILL every repeatMs while it stays old, and OVER when a pass runs again.
// - The previous session: previousExcerpt cuts the end of the last session's log, whole lines only, to send it to
//   the same server (logup.h) when that session did not end cleanly and its file origin is known.
//
// Log lines start "crash:", "hang:" and "log:". VI:MP's own.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace crashlog {

// The name of an exception code (winnt.h's names), or nullptr for one not known here.
inline const char* codeName(uint32_t code) {
    switch (code) {
    case 0xC0000005u: return "EXCEPTION_ACCESS_VIOLATION";
    case 0xC0000006u: return "EXCEPTION_IN_PAGE_ERROR";
    case 0xC000001Du: return "EXCEPTION_ILLEGAL_INSTRUCTION";
    case 0xC0000025u: return "EXCEPTION_NONCONTINUABLE_EXCEPTION";
    case 0xC000008Cu: return "EXCEPTION_ARRAY_BOUNDS_EXCEEDED";
    case 0xC000008Du: return "EXCEPTION_FLT_DENORMAL_OPERAND";
    case 0xC000008Eu: return "EXCEPTION_FLT_DIVIDE_BY_ZERO";
    case 0xC0000094u: return "EXCEPTION_INT_DIVIDE_BY_ZERO";
    case 0xC0000095u: return "EXCEPTION_INT_OVERFLOW";
    case 0xC0000096u: return "EXCEPTION_PRIV_INSTRUCTION";
    case 0xC00000FDu: return "EXCEPTION_STACK_OVERFLOW";
    case 0xC0000374u: return "STATUS_HEAP_CORRUPTION";
    case 0xC0000409u: return "STATUS_STACK_BUFFER_OVERRUN";
    case 0xC0000417u: return "STATUS_INVALID_CRUNTIME_PARAMETER";
    case 0x80000003u: return "EXCEPTION_BREAKPOINT";
    case 0x80000002u: return "EXCEPTION_DATATYPE_MISALIGNMENT";
    case 0xE06D7363u: return "a C++ exception nobody caught";
    default: return nullptr;
    }
}

// For EXCEPTION_ACCESS_VIOLATION / IN_PAGE_ERROR: what the first ExceptionInformation says was tried.
inline const char* accessName(uint64_t info0) {
    return info0 == 0 ? "reading" : info0 == 1 ? "writing" : info0 == 8 ? "running code at" : "touching";
}

// The watchdog's view of our pass. beat: when a pass last started (0: none yet).
struct Watch {
    enum Event { NONE, STUCK, STILL, OVER };
    uint64_t hangMs = 5000;     // hang_log_ms (0: off)
    uint64_t repeatMs = 15000;  // a STILL this often while it stays stuck
    bool stuck = false;
    uint64_t stuckBeat = 0;     // the beat it got stuck at
    uint64_t saidAt = 0;        // when STUCK or the last STILL was said
    uint64_t lasted = 0;        // OVER: how long the beat stood (ms)

    Event check(uint64_t now, uint64_t beat) {
        if (!hangMs || !beat) return NONE;
        if (stuck) {
            if (beat != stuckBeat) {
                stuck = false;
                lasted = beat > stuckBeat ? beat - stuckBeat : 0;
                return OVER;
            }
            if (now - saidAt >= repeatMs) {
                saidAt = now;
                return STILL;
            }
            return NONE;
        }
        if (now > beat && now - beat >= hangMs) {
            stuck = true;
            stuckBeat = beat;
            saidAt = now;
            return STUCK;
        }
        return NONE;
    }

    // While stuck: how long the beat has stood (ms).
    uint64_t standing(uint64_t now) const { return stuck && now > stuckBeat ? now - stuckBeat : 0; }
};

// Local provenance only: one server scope plus the OS identity of the actual log file.
struct LogIdentity {
    uint64_t volume = 0;
    std::array<uint8_t, 16> index{};
    uint64_t created = 0;
};

inline std::string originPrefix(const std::string& scope) {
    return scope.empty() ? std::string() : "VI:MP crash origin 1 " + scope + " ";
}

inline std::string logIdentityLine(LogIdentity file) {
    if (!file.created) return {};
    std::string index;
    bool present = false;
    constexpr char hex[] = "0123456789abcdef";
    for (uint8_t b : file.index) {
        present |= b != 0;
        index += hex[b >> 4];
        index += hex[b & 15];
    }
    if (!present) return {};
    return std::to_string(file.volume) + ":" + index + ":" + std::to_string(file.created) + "\n";
}

inline std::string originLine(const std::string& scope, LogIdentity file) {
    const auto prefix = originPrefix(scope);
    const auto id = logIdentityLine(file);
    return prefix.empty() || id.empty() ? std::string() : prefix + id;
}

// A second, local-only marker line. Intent is not proof of clean shutdown or of joining the new server.
inline std::string switchIntentLine(LogIdentity file) {
    const auto id = logIdentityLine(file);
    return id.empty() ? std::string() : "VI:MP switch intent 1 " + id;
}
inline constexpr char switchCloseMessage[] = "lobby: the game closes for the server picked";

template <typename Read>
inline bool switchWasLast(const std::string& marker, LogIdentity file, Read read) {
    const auto expected = switchIntentLine(file);
    if (expected.empty() || marker != expected) return false;
    const auto tail = read(1024);
    if (tail.empty() || tail.back() != '\n') return false;
    const auto end = tail.size() - 1;
    const auto nl = end > 0 ? tail.rfind('\n', end - 1) : std::string::npos;
    const auto start = nl == std::string::npos ? 0 : nl + 1;
    std::string line = tail.substr(start, end - start);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const auto stamp = line.find("] ");
    return !line.empty() && line.front() == '[' && stamp != std::string::npos &&
           line.compare(stamp + 2, std::string::npos, switchCloseMessage) == 0;
}

inline bool originHasScope(const std::string& marker, const std::string& scope) {
    const auto prefix = originPrefix(scope);
    return !prefix.empty() && marker.compare(0, prefix.size(), prefix) == 0;
}

inline bool mayOpenPrevious(bool joined, bool unclean, bool upload, bool previousUpload,
                            const std::string& marker, const std::string& scope) {
    return joined && unclean && upload && previousUpload && originHasScope(marker, scope);
}

inline bool originMatches(const std::string& marker, const std::string& scope, LogIdentity file) {
    const auto expected = originLine(scope, file);
    return !expected.empty() && marker == expected;
}

// The last `maxBytes` of a log `text` as whole lines (a cut first line is dropped), ending with '\n'.
inline std::string previousExcerpt(const std::string& text, size_t maxBytes) {
    if (text.empty() || maxBytes == 0) return std::string();
    size_t from = 0;
    if (text.size() > maxBytes) {
        from = text.size() - maxBytes;
        if (text[from - 1] != '\n') {
            size_t nl = text.find('\n', from);
            if (nl == std::string::npos) return std::string();  // one line longer than maxBytes
            from = nl + 1;
        }
    }
    std::string out = text.substr(from);
    if (!out.empty() && out.back() != '\n') out += '\n';
    return out;
}

// The reader is lazy: check the exact file and endpoint before it can read any payload.
template <typename Read>
inline std::string readAttributedTail(const std::string& marker, const std::string& scope, LogIdentity file, size_t maxBytes, Read read) {
    if (!maxBytes || !originMatches(marker, scope, file)) return {};
    return previousExcerpt(read(maxBytes), maxBytes);
}

}  // namespace crashlog
