// integrity_test: integrity.h (the report of the game's program files), no game.
#ifdef _WIN32
#include <windows.h>  // first, as in vimp.cpp
#endif

#include "integrity.h"

#include <cstdio>

static int g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_fail;
}

int main() {
    using namespace integrity;
    {
        // SHA-256 in pieces is SHA-256 of the whole (filecache.h), across the block boundaries.
        std::string data;
        for (int i = 0; i < 1000; ++i) data.push_back(static_cast<char>(i * 7));
        bool same = true;
        for (size_t len : {size_t(0), size_t(1), size_t(55), size_t(56), size_t(63), size_t(64), size_t(65), size_t(119), size_t(120), size_t(1000)}) {
            for (size_t piece : {size_t(1), size_t(7), size_t(64), size_t(300)}) {
                Sha256 s;
                for (size_t at = 0; at < len; at += piece)
                    s.update(reinterpret_cast<const uint8_t*>(data.data()) + at, std::min(piece, len - at));
                same = same && s.finish() == filecache::sha256(data.data(), len);
            }
        }
        check(same, "SHA-256 in pieces is that of the whole");
        Sha256 abc;
        abc.update(reinterpret_cast<const uint8_t*>("abc"), 3);
        check(filecache::hex(abc.finish()) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "SHA-256 of abc");
    }
    {
        const std::string mods = normDir("C:\\Vodka\\vodka-win64\\Mods"), game = normDir("C:/Vodka/vodka-win64/"), win = normDir("C:\\WINDOWS");
        check(mods == "c:\\vodka\\vodka-win64\\mods\\" && game == "c:\\vodka\\vodka-win64\\", "folders are normalised");
        const std::vector<std::string> layer{game};
        auto place = [&](const char* p) { return placeOf(normPath(p), mods, layer, win); };
        check(place("C:\\Vodka\\vodka-win64\\mods\\vimp.asi") == kPlaceMods, "a module of mods");
        check(place("C:\\Vodka\\vodka-win64\\mods\\more\\x.dll") == kPlaceMods, "and of a folder in mods");
        check(place("C:\\Vodka\\vodka-win64\\xinput1_4.dll") == kPlaceGame, "the loader, beside the game's exe");
        check(place("C:\\Windows\\System32\\xinput1_4.dll") == 0, "Windows' own is not reported");
        check(place("C:\\Windows\\WinSxS\\x\\comctl32.dll") == 0, "anywhere under Windows");
        check(place("C:\\WindowsApps\\x.dll") == kPlaceOther, "a folder that only starts like Windows is not Windows");
        check(place("C:\\Vodka\\vodka-win64\\fsr\\x.dll") == kPlaceGame, "a folder under the layer's is the layer's");
        check(place("C:\\Vodka\\vodka-win64-other\\x.dll") == kPlaceOther, "a folder that only starts like the layer's is not");
        check(place("D:\\cheats\\inject.dll") == kPlaceOther, "elsewhere");
        check(placeOf("d:\\x.dll", "", {}, "") == kPlaceOther, "no folders known: elsewhere");
        check(program("trainer.asi") && program("a.dll") && program("x.exe") && !program("vimp.ini") && !program("vimp.log") && !program(".dll"),
              "programs by their ending");
        check(baseName("c:\\a\\b.dll") == "b.dll" && baseName("b.dll") == "b.dll", "the name without its folder");
    }
    {
        // The layer's folder from its program's.
        check(layerRoot(normDir("C:\\Larp\\bin")) == "c:\\larp\\", "larp: above bin");
        check(layerRoot(normDir("C:\\Vodka\\vodka-win64")) == "c:\\vodka\\vodka-win64\\", "VODKA: the program's folder");
        check(layerRoot(normDir("D:\\src\\larp\\target\\release")) == "d:\\src\\larp\\", "built from source: above target\\release");
        check(layerRoot(normDir("D:\\src\\bogdy\\target\\amd")) == "d:\\src\\bogdy\\", "and above target\\amd");
        check(layerRoot(normDir("D:\\games\\release")) == "d:\\games\\release\\", "a release folder without target is itself");
        check(layerRoot(normDir("C:\\bin")) == "c:\\bin\\", "never a whole drive");
        check(layerRoot("") == "", "nothing known stays nothing");
    }
    {
        // Each build as it is on a player's PC: the files a game of VI:MP loads there, and where the report puts
        // them. What 0.3.3 got wrong: larp and its forks load the game images they prepare as DLLs from their
        // cache, and their own DLLs from folders under their own (bin\D3D12, fsr, dlss), which is not the folder of
        // the program. A build is one row here; the server's side of the same builds is in server/src/integrity.rs.
        struct Var { const char* name; const char* value; };
        struct At { const char* path; uint8_t place; };
        struct Build {
            const char* name;
            const char* exeDir;
            const char* mods;
            std::vector<Var> env;
            std::vector<At> files;
        };
        const char* local = "C:\\Users\\ana\\AppData\\Local";
        const std::vector<Build> builds{
            {"larp (larpCity's release: bin\\larp.exe, started by VI:MP)", "C:\\Larp\\bin", "C:\\Larp\\mods",
             {{"LARP_CACHE_DIR", "C:\\Larp\\cache"}, {"LOCALAPPDATA", local}},
             {{"C:\\Larp\\bin\\larp.exe", kPlaceGame},
              {"C:\\Larp\\bin\\msvcp140.dll", kPlaceGame},
              {"C:\\Larp\\bin\\D3D12\\D3D12Core.dll", kPlaceGame},
              {"C:\\Larp\\bin\\fsr\\amd_fidelityfx_upscaler_dx12.dll", kPlaceGame},
              {"C:\\Larp\\bin\\dlss\\nvngx_dlss.dll", kPlaceGame},
              {"C:\\Larp\\cache\\images\\larp-image-b99f876b74d4a77f.dll", kPlaceGame},
              {"C:\\Larp\\mods\\ViceHook.dll", kPlaceMods},
              {"C:\\Larp\\mods\\vimp.asi", kPlaceMods},
              {"C:\\Larp\\mods\\americasm.asi", kPlaceMods},
              {"C:\\Windows\\System32\\xinput1_4.dll", 0},
              {"C:\\Program Files\\Overlay\\overlay64.dll", kPlaceOther},
              {"D:\\cheats\\inject.dll", kPlaceOther}}},
            {"larp with its cache where larp keeps it by default", "D:\\Games\\larp\\bin", "D:\\Games\\larp\\mods",
             {{"LOCALAPPDATA", local}},
             {{"D:\\Games\\larp\\bin\\larp.exe", kPlaceGame},
              {"C:\\Users\\ana\\AppData\\Local\\larp\\cache\\images\\larp-image-b99f876b74d4a77f.dll", kPlaceGame},
              {"C:\\Users\\ana\\AppData\\Local\\larp\\mods\\x.dll", kPlaceOther},
              {"C:\\Users\\ana\\AppData\\Local\\Temp\\inject.dll", kPlaceOther},
              {"D:\\Games\\larp\\mods\\vimp.asi", kPlaceMods}}},
            {"VODKA (vodka.exe alone in its folder, the cache of its launcher)", "C:\\Vodka\\vodka-win64", "C:\\Vodka\\vodka-win64\\mods",
             {{"LARP_CACHE_DIR", "C:\\Users\\ana\\AppData\\Roaming\\app.skuza.vodka\\cache"}, {"LOCALAPPDATA", local}},
             {{"C:\\Vodka\\vodka-win64\\vodka.exe", kPlaceGame},
              {"C:\\Vodka\\vodka-win64\\SDL3.dll", kPlaceGame},
              {"C:\\Vodka\\vodka-win64\\mfg\\x.dll", kPlaceGame},
              {"C:\\Vodka\\vodka-win64\\streamline\\sl.interposer.dll", kPlaceGame},
              {"C:\\Users\\ana\\AppData\\Roaming\\app.skuza.vodka\\cache\\images\\larp-image-b99f876b74d4a77f.dll", kPlaceGame},
              {"C:\\Users\\ana\\AppData\\Roaming\\app.skuza.vodka\\x.dll", kPlaceOther},
              {"C:\\Vodka\\vodka-win64\\mods\\vimp.asi", kPlaceMods},
              {"C:\\Vodka\\vodka-win64\\mods\\ViceHook.dll", kPlaceMods}}},
            {"VIctory (the loader beside victory.exe, its cache under LOCALAPPDATA)", "C:\\VIctory", "C:\\VIctory\\mods",
             {{"VICTORY_CACHE_DIR", "C:\\Users\\ana\\AppData\\Local\\victory\\cache"}, {"LOCALAPPDATA", local}},
             {{"C:\\VIctory\\victory.exe", kPlaceGame},
              {"C:\\VIctory\\xinput1_4.dll", kPlaceGame},
              {"C:\\Users\\ana\\AppData\\Local\\victory\\cache\\images\\victory-image-b99f876b74d4a77f.dll", kPlaceGame},
              {"C:\\VIctory\\mods\\vimp.asi", kPlaceMods}}},
        };
        const std::string win = normDir("C:\\Windows");
        for (const Build& b : builds) {
            auto env = [&](const char* var) {
                for (const Var& v : b.env)
                    if (std::strcmp(v.name, var) == 0) return std::string(v.value);
                return std::string();
            };
            const std::vector<std::string> layer = layerDirs(b.exeDir, env);
            for (const At& f : b.files) {
                uint8_t got = placeOf(normPath(f.path), normDir(b.mods), layer, win);
                if (got != f.place) std::printf("     %s: place %d, expected %d\n", f.path, got, f.place);
                check(got == f.place, (std::string(b.name) + ": " + baseName(f.path)).c_str());
            }
        }
        // A cache variable that names a drive, or nothing, gives nothing away.
        auto drive = [](const char* var) { return std::string(std::strcmp(var, "LARP_CACHE_DIR") == 0 ? "D:\\" : ""); };
        check(layerDirs("C:\\Larp\\bin", drive) == std::vector<std::string>{"c:\\larp\\"}, "a drive is not a cache");
    }
    {
        File a;
        a.place = kPlaceMods;
        a.flags = kLoaded;
        a.sha.fill(7);
        a.name = "vimp.asi";
        File b;
        b.place = kPlaceOther;
        b.flags = kLoaded | kSigned;
        b.sha.fill(9);
        b.name = "overlay64.dll";
        std::vector<File> files{b, a, a};
        tidy(files);
        check(files.size() == 2 && files[0].name == "vimp.asi", "sorted, without doubles");
        std::vector<uint8_t> v = encode(files);
        // As the server reads it (proto/src/blob.rs, integrity_round_trip).
        check(v.size() == 3 + (35 + 8) + (35 + 13), "the size");
        check(v[0] == 1 && v[1] == 2 && v[2] == 0, "format 1, two files");
        check(v[3] == kPlaceMods && v[4] == kLoaded && v[5] == 7 && v[36] == 7 && v[37] == 8 && v[38] == 'v', "the first file's layout");
        check(v[46] == kPlaceOther && v[47] == (kLoaded | kSigned), "the second file follows");
        File longName = a;
        longName.name = std::string(62, 'a') + "\xC3\xA9\xC3\xA9";  // 66 bytes: cut before the second accent, not inside it
        std::vector<uint8_t> l = encode({longName});
        check(l[37] == 64 && l.size() == 3 + 35 + 64, "a long name is cut at a character");
        longName.name = std::string(63, 'a') + "\xC3\xA9";
        l = encode({longName});
        check(l[37] == 63, "not inside a character");
        std::vector<File> many(600, a);
        for (size_t i = 0; i < many.size(); ++i) many[i].name = "f" + std::to_string(i) + ".dll";
        tidy(many);
        std::vector<uint8_t> m = encode(many);
        check(many.size() == kMaxFiles && m[1] == 0 && m[2] == 2, "at most 512 files");
    }
    std::printf(g_fail ? "%d FAILED\n" : "all ok\n", g_fail);
    return g_fail ? 1 : 0;
}
