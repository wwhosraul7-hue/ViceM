// personal_test: personal.h (the player's own pages and themes: the folder, the theme's colours, the feed), no game.
#include "personal.h"

#include <cstdio>
#include <fstream>

static int g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_fail;
}

namespace fs = std::filesystem;
static void put(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

int main() {
    using namespace personal;
    {
        Json j;
        check(parseJson("\xEF\xBB\xBF{\"a\": [1, -2.5e1, true, null], \"b\": {\"c\": \"x\\u00e9\\n\"}}", j), "JSON with a BOM, arrays, numbers");
        check(j.get("a") && j.get("a")->a.size() == 4 && j.get("a")->a[1].n == -25, "array values");
        check(j.get("b") && j.get("b")->str("c") == "x\xC3\xA9\n", "escapes and \\u to UTF-8");
        check(!parseJson("{\"a\":1,}", j) && !parseJson("{\"a\":1} x", j) && !parseJson("\"a\nb\"", j), "bad JSON is refused");
        std::string deep(40, '[');
        check(!parseJson(deep + std::string(40, ']'), j), "too deep is refused");
    }
    check(validName("my-hud") && validName("a1") && !validName("a") && !validName("-a") && !validName("My") && !validName("a.b") &&
              !validName(std::string(49, 'a')),
          "resource names");
    check(validPath("html/index.html") && !validPath("../x") && !validPath("a//b") && !validPath("/a") && !validPath("a\\b") &&
              !validPath("c:x") && !validPath("a%2e") && !validPath(std::string(201, 'a')),
          "file paths");
    check(pageFileOk("a/B.HTML") && pageFileOk("x.woff2") && !pageFileOk("client.lua") && !pageFileOk("x.exe") && !pageFileOk("noext"),
          "what a page may hold");
    check(themeFileOk("theme.json") && themeFileOk("bg.png") && !themeFileOk("a.js") && !themeFileOk("a.html"), "what a theme may hold");
    {
        Meta m;
        check(readMeta("{\"name\":\"my-hud\",\"kind\":\"page\",\"page\":\"html/index.html\",\"version\":\"1.0.0\"}", "my-hud", m).empty(),
              "a page's vimp-resource.json");
        check(!readMeta("{\"name\":\"other\",\"kind\":\"page\",\"page\":\"i.html\"}", "my-hud", m).empty(), "its name must be its folder's");
        check(!readMeta("{\"name\":\"my-hud\",\"kind\":\"server\"}", "my-hud", m).empty(), "a server resource is not personal");
        check(!readMeta("{\"name\":\"my-hud\",\"kind\":\"page\",\"page\":\"../x.html\"}", "my-hud", m).empty(), "a page outside its folder");
        check(!readMeta("{\"name\":\"my-hud\",\"kind\":\"page\",\"page\":\"x.js\"}", "my-hud", m).empty(), "a page must be .html");
    }
    {
        uint32_t c = 0;
        check(parseColour("#FF4F8B", c) && c == 0xFF4F8B && parseColour("0b0914", c) && c == 0x0B0914 && parseColour("#fa0", c) &&
                  c == 0xFFAA00,
              "colours");
        check(!parseColour("#FF4F8", c) && !parseColour("red", c) && !parseColour("#GG0000", c), "bad colours");
        std::vector<std::string> problems;
        auto m = themeColours("{\"colors\":{\"flamingo\":\"#00FF00\",\"sand\":\"#fff\",\"nope\":\"#000000\",\"aqua\":3}}", problems);
        check(m.size() == 2 && m["flamingo"] == 0x00FF00 && m["sand"] == 0xFFFFFF, "a theme's known colours");
        check(problems.size() == 2, "unknown names and bad values are said");
    }
    {
        std::vector<Theme> t(2);
        t[0].meta.name = "old", t[0].installed = 1;
        t[1].meta.name = "new", t[1].installed = 2;
        check(pickTheme(t, "") == 1 && pickTheme(t, "old") == 0 && pickTheme(t, "none") == -1 && pickTheme(t, "gone") == -1, "which theme");
    }
    check(std::fabs(headingDegrees(1.5707963f) - 90.0f) < 0.01f && std::fabs(headingDegrees(-1.5707963f) - 270.0f) < 0.01f &&
              headingDegrees(0.0f) == 0.0f && headingDegrees(6.2831853f) == 0.0f && headingDegrees(std::nanf("")) == 0.0f,
          "headings: the game's radians become degrees 0 to 360");
    check(joaat("am_clear") == joaat("AM_CLEAR") && weatherName(joaat("am_rain")) == "am_rain" && weatherName(123).empty(), "weather names");
    {
        State s;
        s.health = 150, s.maxHealth = 200, s.speed = 10, s.inVehicle = true, s.driver = true, s.engine = 1000, s.body = 950.4f;
        s.heading = 90, s.camHeading = 180.5f;
        s.hour = 7, s.minute = 5, s.weatherHash = joaat("am_sunny"), s.voiceOn = true, s.voiceRange = 15;
        std::string j = stateJson(s);
        Json parsed;
        check(parseJson(j, parsed), "the feed is JSON");
        check(parsed.str("type") == "vimp:state" && parsed.get("kmh")->n == 36 && parsed.get("vehicle")->get("body")->n == 950 &&
                  parsed.str("weather") == "am_sunny" && parsed.get("voice")->str("mode") == "ptt" &&
                  parsed.get("heading")->n == 90 && parsed.get("camHeading")->n == 180.5,
              "the feed's values");
        check(j.find("players") == std::string::npos && j.find("remote") == std::string::npos, "nothing about other players");
        s.inVehicle = false;
        s.x = std::nanf("");
        check(parseJson(stateJson(s), parsed) && parsed.get("vehicle")->type == Json::NUL, "on foot, and a NaN stays JSON");
    }
    {
        fs::path dir = fs::temp_directory_path() / "vimp-personal-test";
        fs::remove_all(dir);
        put(dir / "my-hud" / "vimp-resource.json", "{\"name\":\"my-hud\",\"kind\":\"page\",\"page\":\"html/index.html\",\"version\":\"1.0.0\"}");
        put(dir / "my-hud" / "html" / "index.html", "<html></html>");
        put(dir / "my-hud" / "html" / "app.js", "1");
        put(dir / "my-hud" / "client.lua", "print(1)");
        put(dir / "my-hud" / "README.md", "hi");
        put(dir / "blue" / "vimp-resource.json", "{\"name\":\"blue\",\"kind\":\"theme\",\"version\":\"1.0.0\"}");
        put(dir / "blue" / "theme.json", "{\"colors\":{\"flamingo\":\"#3366FF\"}}");
        put(dir / "nopage" / "vimp-resource.json", "{\"name\":\"nopage\",\"kind\":\"page\",\"page\":\"index.html\"}");
        put(dir / "srv" / "vimp-resource.json", "{\"name\":\"srv\",\"kind\":\"server\"}");
        put(dir / "hub-backups" / "x" / "y.txt", "z");
        Found f = scan(dir, true);
        check(f.pages.size() == 1 && f.pages[0].meta.name == "my-hud", "the page is found");
        check(f.pages.size() == 1 && f.pages[0].files.count("html/app.js") && f.pages[0].files.count("vimp-resource.json") &&
                  !f.pages[0].files.count("client.lua"),
              "its files, never Lua");
        check(f.themes.size() == 1 && f.themes[0].json.find("3366FF") != std::string::npos, "the theme is found");
        check(f.skipped.size() == 3, "a page without its file, a server resource and a folder with no vimp-resource.json are left out (and said)");
        check(scan(dir, false).pages.empty() && scan(dir, false).themes.size() == 1, "themes only, when pages are off");
        check(scan(dir / "none", true).pages.empty(), "no folder: nothing");
        fs::remove_all(dir);
    }
    std::printf(g_fail ? "%d FAILED\n" : "all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
