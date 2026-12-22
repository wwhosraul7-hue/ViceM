#pragma once
#include <string>

namespace cs {

struct Env {
    bool (*lua)(const std::string& res, const std::string& op, const std::string& a, const std::string& b,
                const std::string& payload, std::string& out) = nullptr;
    bool (*file)(const std::string& res, const std::string& name, std::string& out) = nullptr;
    void (*print)(const std::string& res, const std::string& line) = nullptr;
    void (*error)(const std::string& res, const std::string& e) = nullptr;
    void (*log)(const std::string& line) = nullptr;
    std::string dotnet;
};

#ifdef VIMP_CSHARP

bool init(const std::string& dir, const Env& env, std::string& why);
bool ready();
std::string version();
std::string start(const std::string& res);
std::string load(const std::string& res, const std::string& file, const std::string& bytes);
void stop(const std::string& res);
bool ref(const std::string& res, const std::string& id, const std::string& src, const std::string& payload,
         std::string& out);
void tick(const std::string& res);

#else

inline bool init(const std::string&, const Env&, std::string& why) {
    why = "this vimp.asi was built without it (VIMP_CSHARP)";
    return false;
}
inline bool ready() { return false; }
inline std::string version() { return {}; }
inline std::string start(const std::string&) { return "C# is not in this vimp.asi"; }
inline std::string load(const std::string&, const std::string&, const std::string&) { return "C# is not in this vimp.asi"; }
inline void stop(const std::string&) {}
inline bool ref(const std::string&, const std::string&, const std::string&, const std::string&, std::string& out) {
    out = "C# is not in this vimp.asi";
    return false;
}
inline void tick(const std::string&) {}

#endif

}
