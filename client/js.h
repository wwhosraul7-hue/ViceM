#pragma once
#include <string>

namespace js {

struct Env {
    bool (*lua)(const std::string& res, const std::string& op, const std::string& a, const std::string& b,
                const std::string& payload, std::string& out) = nullptr;
    void (*print)(const std::string& res, const std::string& line) = nullptr;
    void (*error)(const std::string& res, const std::string& e) = nullptr;
    void (*log)(const std::string& line) = nullptr;
};

#ifdef VIMP_JS

bool init(const std::string& dir, const Env& env, std::string& why);
bool ready();
std::string version();
std::string start(const std::string& res);
std::string run(const std::string& res, const std::string& file, const std::string& src);
void stop(const std::string& res);
bool ref(const std::string& res, const std::string& id, const std::string& src, const std::string& payload,
         std::string& out);
void tick(const std::string& res);

#else

inline bool init(const std::string&, const Env&, std::string& why) {
    why = "this vimp.asi was built without it (VIMP_JS)";
    return false;
}
inline bool ready() { return false; }
inline std::string version() { return {}; }
inline std::string start(const std::string&) { return "JavaScript is not in this vimp.asi"; }
inline std::string run(const std::string&, const std::string&, const std::string&) { return "JavaScript is not in this vimp.asi"; }
inline void stop(const std::string&) {}
inline bool ref(const std::string&, const std::string&, const std::string&, const std::string&, std::string& out) {
    out = "JavaScript is not in this vimp.asi";
    return false;
}
inline void tick(const std::string&) {}

#endif

}
