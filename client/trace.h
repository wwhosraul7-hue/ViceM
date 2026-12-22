// trace.h — one JSONL channel for logs, dev telemetry and sync snapshots (see docs/TRACE.md).
#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace trace {

enum class Level { Error = 0, Warn = 1, Info = 2, Debug = 3 };

using ServerClockFn = bool (*)(uint32_t& outServerMs);

struct Options {
    bool enabled = false;
    std::string file;       // full path to *.trace.jsonl
    bool legacyLog = true;  // mirror human lines into vimp.log
    Level minLevel = Level::Info;
    int snapshotHz = 0;  // sync.snapshot events; 0 = off
    bool csvCompat = false;
};

// Called once after vimp.ini is read (after log= is known). Rotates the previous trace file like vimp.log.
void configure(const Options& opt, const std::string& logBaseName);

void setServerClock(ServerClockFn fn);

bool enabled();
bool csvCompat();
bool skipsLegacyLog();  // trace on with trace_legacy_log=0: logf writes the JSONL only, no vimp.log line

// Returns false when this bucket is over its per-minute limit (emit trace.dropped separately).
bool rateOk(uint64_t wallMs, const char* bucket);

void emitDropped(uint64_t wallMs, const char* bucket, int count);

void emit(Level level, const char* cat, const char* type, const char* msg, const char* dataJsonObject = nullptr);

// Parses "category: rest" from a logf line and emits type=log.
void onLogLine(const char* line);

// High-frequency samples (always emitted when trace is on; use rateOk in callers if needed).
void samplePose(uint64_t wallMs, uint64_t srvMs, bool haveSrv, const char* dataJsonObject);
void sampleVista(uint64_t wallMs, const char* dataJsonObject);
void autotestTramo(int part, const char* partName, uint64_t wallMs);

bool snapshotDue(uint64_t wallMs);
void markSnapshot(uint64_t wallMs);

}  // namespace trace