// trace.cpp — JSONL event bus for VI:MP client diagnostics.
#include "trace.h"

#include <Windows.h>

#include <cstdio>
#include <cstring>
#include <map>
#include <string>

namespace trace {
namespace {

Options g_opt;
ServerClockFn g_serverClock = nullptr;
FILE* g_out = nullptr;
uint64_t g_seq = 0;
uint64_t g_lastSnapshot = ~0ull;
uint64_t g_snapshotInterval = 0;

struct Bucket {
    uint64_t start = 0;
    int n = 0;
    int dropped = 0;
};
std::map<std::string, Bucket> g_buckets;

void appendEscaped(std::string& out, const char* s) {
    out.push_back('"');
    for (; s && *s; ++s) {
        const unsigned char c = static_cast<unsigned char>(*s);
        if (c == '"' || c == '\\') {
            out.push_back('\\');
            out.push_back(static_cast<char>(c));
        } else if (c == '\n')
            out.append("\\n");
        else if (c == '\r')
            out.append("\\r");
        else if (c == '\t')
            out.append("\\t");
        else if (c < 32) {
            char b[8];
            std::snprintf(b, sizeof b, "\\u%04x", c);
            out += b;
        } else
            out.push_back(static_cast<char>(c));
    }
    out.push_back('"');
}

const char* levelName(Level l) {
    switch (l) {
        case Level::Error:
            return "error";
        case Level::Warn:
            return "warn";
        case Level::Debug:
            return "debug";
        default:
            return "info";
    }
}

void serverMs(uint64_t& wall, uint64_t& srv, bool& haveSrv) {
    wall = GetTickCount64();
    uint32_t s = 0;
    haveSrv = g_serverClock && g_serverClock(s);
    srv = haveSrv ? s : 0;
}

void writeEvent(Level level, const char* cat, const char* type, const char* msg, const char* dataJson) {
    if (!g_opt.enabled || !g_out || level > g_opt.minLevel) return;
    uint64_t wall = 0, srv = 0;
    bool haveSrv = false;
    serverMs(wall, srv, haveSrv);

    std::string line;
    line.reserve(512 + (dataJson ? std::strlen(dataJson) : 0));
    line += "{\"v\":1,\"seq\":";
    line += std::to_string(++g_seq);
    line += ",\"t_wall_ms\":";
    line += std::to_string(wall);
    if (haveSrv) {
        line += ",\"t_srv_ms\":";
        line += std::to_string(srv);
        line += ",\"clock\":\"synced\"";
    } else {
        line += ",\"clock\":\"local\"";
    }
    line += ",\"level\":\"";
    line += levelName(level);
    line += "\",\"cat\":";
    appendEscaped(line, cat ? cat : "misc");
    line += ",\"type\":";
    appendEscaped(line, type ? type : "event");
    line += ",\"msg\":";
    appendEscaped(line, msg ? msg : "");
    if (dataJson && dataJson[0] == '{') {
        line += ",\"data\":";
        line += dataJson;
    }
    line += "}\n";
    std::fwrite(line.data(), 1, line.size(), g_out);
    std::fflush(g_out);
}

void parseCategory(const char* line, char* catOut, size_t catLen) {
    catOut[0] = 0;
    if (!line) return;
    const char* colon = std::strstr(line, ":");
    if (!colon || colon == line) {
        std::strncpy(catOut, "log", catLen - 1);
        return;
    }
    size_t n = static_cast<size_t>(colon - line);
    if (n >= catLen) n = catLen - 1;
    std::memcpy(catOut, line, n);
    catOut[n] = 0;
    // trim trailing space on category (shouldn't happen)
    while (n > 0 && catOut[n - 1] == ' ') catOut[--n] = 0;
}

void rotatePrevious(const std::string& base) {
    if (base.empty() || g_opt.file.empty()) return;
    const std::string prev = g_opt.file.substr(0, g_opt.file.find_last_of("\\/") + 1) + base + "-anterior.trace.jsonl";
    if (GetFileAttributesA(g_opt.file.c_str()) != INVALID_FILE_ATTRIBUTES)
        MoveFileExA(g_opt.file.c_str(), prev.c_str(), MOVEFILE_REPLACE_EXISTING);
}

}  // namespace

void configure(const Options& opt, const std::string& logBaseName) {
    if (g_out) {
        std::fclose(g_out);
        g_out = nullptr;
    }
    g_opt = opt;
    g_seq = 0;
    g_buckets.clear();
    g_lastSnapshot = ~0ull;
    g_snapshotInterval = opt.snapshotHz > 0 ? static_cast<uint64_t>(1000 / opt.snapshotHz) : 0;
    if (g_snapshotInterval == 0 && opt.snapshotHz > 0) g_snapshotInterval = 1;

    if (!g_opt.enabled || g_opt.file.empty()) return;
    rotatePrevious(logBaseName);
    g_out = _fsopen(g_opt.file.c_str(), "w", _SH_DENYNO);
    if (g_out) emit(Level::Info, "trace", "trace.start", "trace channel open", "{\"channel\":1}");
}

void setServerClock(ServerClockFn fn) { g_serverClock = fn; }

bool enabled() { return g_opt.enabled && g_out != nullptr; }

bool csvCompat() { return g_opt.csvCompat; }

bool skipsLegacyLog() { return g_opt.enabled && !g_opt.legacyLog; }

bool rateOk(uint64_t wallMs, const char* bucket) {
    if (!bucket) return true;
    Bucket& b = g_buckets[bucket];
    if (!b.start || wallMs - b.start >= 60000) {
        if (b.dropped > 0) emitDropped(wallMs, bucket, b.dropped);
        b.start = wallMs;
        b.n = 0;
        b.dropped = 0;
    }
    if (b.n >= 30) {
        ++b.dropped;
        return false;
    }
    ++b.n;
    return true;
}

void emitDropped(uint64_t wallMs, const char* bucket, int count) {
    char data[128];
    std::snprintf(data, sizeof data, "{\"bucket\":\"%s\",\"dropped\":%d,\"t_wall_ms\":%llu}", bucket ? bucket : "?", count,
                  (unsigned long long)wallMs);
    emit(Level::Warn, "trace", "trace.dropped", "events suppressed by rate limit", data);
}

void emit(Level level, const char* cat, const char* type, const char* msg, const char* dataJson) {
    writeEvent(level, cat, type, msg, dataJson);
}

void onLogLine(const char* line) {
    if (!line || !g_opt.enabled || !g_out) return;
    char cat[64];
    parseCategory(line, cat, sizeof cat);
    writeEvent(Level::Info, cat, "log", line, nullptr);
}

void samplePose(uint64_t wallMs, uint64_t srvMs, bool haveSrv, const char* dataJsonObject) {
    if (!g_opt.enabled || !g_out) return;
    (void)wallMs;
    char hdr[64];
    if (haveSrv)
        std::snprintf(hdr, sizeof hdr, "pose sample @srv %llu", (unsigned long long)srvMs);
    else
        std::snprintf(hdr, sizeof hdr, "pose sample");
    writeEvent(Level::Debug, "dev", "sample.pose", hdr, dataJsonObject);
}

void sampleVista(uint64_t wallMs, const char* dataJsonObject) {
    if (!g_opt.enabled || !g_out) return;
    (void)wallMs;
    writeEvent(Level::Debug, "dev", "sample.vista", "vista track row", dataJsonObject);
}

void autotestTramo(int part, const char* partName, uint64_t wallMs) {
    if (!g_opt.enabled || !g_out) return;
    char data[256];
    std::snprintf(data, sizeof data, "{\"part\":%d,\"name\":", part);
    std::string d = data;
    d += '"';
    if (partName) {
        for (const char* p = partName; *p; ++p) {
            if (*p == '"' || *p == '\\') d.push_back('\\');
            d.push_back(*p);
        }
    }
    d += "\"";
    std::snprintf(data, sizeof data, ",\"t_wall_ms\":%llu}", (unsigned long long)wallMs);
    d += data;
    writeEvent(Level::Info, "dev", "autotest.tramo", "autotest segment marker", d.c_str());
}

bool snapshotDue(uint64_t wallMs) {
    if (!g_opt.enabled || g_snapshotInterval == 0) return false;
    if (g_lastSnapshot == ~0ull) return true;
    return wallMs >= g_lastSnapshot && wallMs - g_lastSnapshot >= g_snapshotInterval;
}

void markSnapshot(uint64_t wallMs) { g_lastSnapshot = wallMs; }

}  // namespace trace