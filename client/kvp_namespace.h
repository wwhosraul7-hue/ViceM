// The local persistence namespace for server resources. Does not touch the launcher, the wire,
// or legacy files that don't identify the server that wrote them.
#pragma once

#include "script_guard.h"
#include "serverkeys.h"

namespace kvp_namespace {

inline std::filesystem::path file(const std::filesystem::path& base, const std::string& endpoint, const std::string& resource) {
    if (!script_guard::validResourceName(resource)) return {};
    const std::string server = serverkeys::normalize(endpoint);
    if (server.empty()) return {};
    std::string label = "vimp-client-kvp-v2:" + server;
    label.push_back('\0');
    label += resource;
    auto candidate = base / ("vimp-kvp-v2-" + filecache::hex(filecache::sha256(label)) + ".txt");
    return script_guard::pathInside(base, candidate) ? candidate : std::filesystem::path();
}

}  // namespace kvp_namespace
