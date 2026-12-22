// Game files: which program files this game process has, said to a server that asks (server/src/integrity.rs).
//
//   We say HELLO_INTEGRITY after WELCOME; a server that checks its players' games answers the same, and only then
//   do we send KIND_INTEGRITY: every .asi / .dll / .exe in the mods folder (where vimp.asi is, and one folder down),
//   and every module loaded into the game from outside Windows' own folder, each with where it is, its SHA-256 and
//   whether Windows finds a valid signature on it. "Where" is the mods folder, the layer's own folders (its folder
//   with everything under it, and its cache, where larp and its forks keep the game images they load as DLLs), or
//   anywhere else; our HELLO_INTEGRITY says so (kCapLayer), since 0.3.3 only knew the folder of the layer's program. Names go without their folder, so no user name or path is sent.
//   The list is read again every kEveryMs and sent again when it changed (a DLL loaded later).
//
//   This is the honest client telling what is there. A client changed on purpose can say anything: the server's
//   own checks decide what a player may do (docs/SECURITY.md, "Modified clients").
//
// The part above `#ifdef _WIN32` is plain C++ (integrity_test.cpp); the scan below it is Windows.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <string>
#include <tuple>
#include <vector>

#include "filecache.h"

namespace integrity {

constexpr uint8_t KIND_HELLO_INTEGRITY = 53, KIND_INTEGRITY = 54;
constexpr uint8_t kPlaceMods = 1, kPlaceGame = 2, kPlaceOther = 3;      // PLACE_*
constexpr uint8_t kSigned = 1 << 0, kUnread = 1 << 1, kLoaded = 1 << 2;  // FILE_*
constexpr uint8_t kCapLayer = 1 << 0;                                    // INTEGRITY_LAYER, in our HELLO_INTEGRITY
constexpr size_t kMaxFiles = 512, kMaxName = 64;                         // MAX_INTEGRITY_*
constexpr uint64_t kEveryMs = 30000;

struct File {
    uint8_t place = 0;
    uint8_t flags = 0;
    filecache::Hash sha{};
    std::string name;  // no folder, lower case (UTF-8)
};

// SHA-256 of a stream, in pieces (filecache.h hashes a whole buffer).
class Sha256 {
public:
    void update(const uint8_t* p, size_t n) {
        total_ += n;
        while (n > 0) {
            size_t take = std::min(n, sizeof buf_ - have_);
            std::memcpy(buf_ + have_, p, take);
            have_ += take;
            p += take;
            n -= take;
            if (have_ == sizeof buf_) {
                filecache::detail::block(h_, buf_);
                have_ = 0;
            }
        }
    }
    filecache::Hash finish() {
        uint8_t tail[128] = {};
        std::memcpy(tail, buf_, have_);
        tail[have_] = 0x80;
        size_t len = have_ < 56 ? 64 : 128;
        uint64_t bits = total_ * 8;
        for (int i = 0; i < 8; ++i) tail[len - 1 - i] = uint8_t(bits >> (8 * i));
        for (size_t i = 0; i < len; i += 64) filecache::detail::block(h_, tail + i);
        filecache::Hash out{};
        for (int i = 0; i < 8; ++i)
            for (int k = 0; k < 4; ++k) out[4 * i + k] = uint8_t(h_[i] >> (24 - 8 * k));
        return out;
    }

private:
    uint32_t h_[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    uint8_t buf_[64] = {};
    size_t have_ = 0;
    uint64_t total_ = 0;
};

// ASCII lower case and backslashes: enough to compare Windows paths (other letters are compared as they are).
inline std::string normPath(std::string s) {
    for (char& c : s) {
        if (c == '/') c = '\\';
        else if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

// A folder as a prefix to compare with: normalised, with one backslash at its end. Empty stays empty.
inline std::string normDir(std::string s) {
    s = normPath(std::move(s));
    while (!s.empty() && s.back() == '\\') s.pop_back();
    if (!s.empty()) s += '\\';
    return s;
}

inline bool under(const std::string& path, const std::string& dir) {
    return !dir.empty() && path.size() > dir.size() && path.compare(0, dir.size(), dir) == 0;
}

// The file's name without its folder.
inline std::string baseName(const std::string& path) {
    size_t at = path.find_last_of("\\/");
    return at == std::string::npos ? path : path.substr(at + 1);
}

// The layer's own folder, from the folder of its program (normDir): the one above `bin\` or `target\release\`
// (`target\amd\`), else the program's folder itself. larp keeps larp.exe in `bin\` and its mods and cache beside
// `bin\`; VODKA keeps vodka.exe at the top (cli/src/runtime.rs, `root_of`). Never a whole drive.
inline std::string layerRoot(const std::string& exeDir) {
    auto up = [](const std::string& dir) {  // "c:\a\b\" -> "c:\a\"
        size_t at = dir.size() < 2 ? std::string::npos : dir.find_last_of('\\', dir.size() - 2);
        return at == std::string::npos ? std::string() : dir.substr(0, at + 1);
    };
    auto last = [&](const std::string& dir) {  // "c:\a\b\" -> "b"
        std::string parent = up(dir);
        return dir.size() > parent.size() ? dir.substr(parent.size(), dir.size() - parent.size() - 1) : std::string();
    };
    std::string root = exeDir;
    const std::string name = last(exeDir), parent = up(exeDir);
    if (name == "bin") root = parent;
    else if ((name == "release" || name == "amd") && last(parent) == "target") root = up(parent);
    return up(root).empty() ? exeDir : root;  // "c:\" has nothing above it: not a layer's folder
}

// The folders that are the layer's own (each by normDir): its folder, with everything under it, and where it keeps
// the game images it prepares, which it loads as DLLs (`larp-image-<hash>.dll` in `<cache>\images`). The cache is
// the one its variable names (`LARP_CACHE_DIR`..., which the launcher always sets), and where each layer keeps it
// when nothing says so. `env`: a variable's value, empty when it is not set.
template <class Env>
inline std::vector<std::string> layerDirs(const std::string& exeDir, Env&& env) {
    std::vector<std::string> dirs;
    auto add = [&](std::string d) {
        d = normDir(std::move(d));
        // A folder, not a drive: "c:\x\" at least.
        if (d.size() > 3 && d.find('\\') != d.size() - 1 && std::find(dirs.begin(), dirs.end(), d) == dirs.end()) dirs.push_back(std::move(d));
    };
    add(layerRoot(normDir(exeDir)));
    for (const char* var : {"LARP_CACHE_DIR", "VICTORY_CACHE_DIR", "BOGDY_CACHE_DIR", "DARNER_CACHE_DIR"}) add(env(var));
    const std::string local = normDir(env("LOCALAPPDATA"));
    if (!local.empty())
        for (const char* sub : {"larp\\cache", "victory\\cache", "darner\\cache", "bogdy\\cache", "victorybogdy\\bogdy-cache"}) add(local + sub);
    return dirs;
}

// Where a loaded module is (all arguments normalised; the folders by normDir). 0: Windows' own, not reported.
// The mods folder is usually inside the layer's, so it is looked at first. `layer`: layerDirs.
inline uint8_t placeOf(const std::string& path, const std::string& modsDir, const std::vector<std::string>& layer, const std::string& winDir) {
    if (under(path, modsDir)) return kPlaceMods;
    if (under(path, winDir)) return 0;
    for (const std::string& dir : layer)
        if (under(path, dir)) return kPlaceGame;
    return kPlaceOther;
}

// A file of the mods folder that is a program: reported whether it is loaded or not.
inline bool program(const std::string& normName) {
    auto ends = [&](const char* e) {
        size_t n = std::strlen(e);
        return normName.size() > n && normName.compare(normName.size() - n, n, e) == 0;
    };
    return ends(".asi") || ends(".dll") || ends(".exe");
}

// The report in a fixed order (place, name, hash), without doubles, cut to what the wire takes.
inline void tidy(std::vector<File>& files) {
    auto key = [](const File& f) { return std::tie(f.place, f.name, f.sha); };
    std::sort(files.begin(), files.end(), [&](const File& a, const File& b) { return key(a) < key(b); });
    files.erase(std::unique(files.begin(), files.end(), [&](const File& a, const File& b) { return key(a) == key(b); }), files.end());
    if (files.size() > kMaxFiles) files.resize(kMaxFiles);
}

// KIND_INTEGRITY's body (proto/src/blob.rs, integrity): u8 format (1), u16 count, count x (u8 place, u8 flags,
// 32 bytes SHA-256, u8 name length, name).
inline std::vector<uint8_t> encode(const std::vector<File>& files) {
    size_t count = std::min(files.size(), kMaxFiles);
    std::vector<uint8_t> v;
    v.reserve(3 + count * 48);
    v.push_back(1);
    v.push_back(static_cast<uint8_t>(count & 0xFF));
    v.push_back(static_cast<uint8_t>(count >> 8));
    for (size_t i = 0; i < count; ++i) {
        const File& f = files[i];
        size_t n = std::min(f.name.size(), kMaxName);
        while (n > 0 && n < f.name.size() && (static_cast<uint8_t>(f.name[n]) & 0xC0) == 0x80) --n;  // not inside a character
        v.push_back(f.place);
        v.push_back(f.flags);
        v.insert(v.end(), f.sha.begin(), f.sha.end());
        v.push_back(static_cast<uint8_t>(n));
        v.insert(v.end(), f.name.begin(), f.name.begin() + static_cast<std::ptrdiff_t>(n));
    }
    return v;
}

}  // namespace integrity

#ifdef _WIN32
#include <windows.h>

#include <softpub.h>
#include <tlhelp32.h>
#include <wintrust.h>

#include <atomic>
#include <map>
#include <mutex>
#include <thread>

#pragma comment(lib, "wintrust")

namespace integrity {

inline std::string utf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n > 0 ? n : 0), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

inline std::wstring lowerW(std::wstring w) {
    if (!w.empty()) CharLowerBuffW(w.data(), static_cast<DWORD>(w.size()));
    return w;
}

// The file's SHA-256, read with every share so a file in use is still read. False: it could not be read.
inline bool hashFile(const std::wstring& path, filecache::Hash& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    Sha256 sha;
    std::vector<uint8_t> buf(1 << 16);
    bool ok = true;
    for (;;) {
        DWORD got = 0;
        if (!ReadFile(h, buf.data(), static_cast<DWORD>(buf.size()), &got, nullptr)) {
            ok = false;
            break;
        }
        if (got == 0) break;
        sha.update(buf.data(), got);
    }
    CloseHandle(h);
    if (ok) out = sha.finish();
    return ok;
}

// Whether Windows finds a valid Authenticode signature in the file (no network: no revocation check).
inline bool signedFile(const std::wstring& path) {
    WINTRUST_FILE_INFO file{};
    file.cbStruct = sizeof file;
    file.pcwszFilePath = path.c_str();
    WINTRUST_DATA data{};
    data.cbStruct = sizeof data;
    data.dwUIChoice = WTD_UI_NONE;
    data.fdwRevocationChecks = WTD_REVOKE_NONE;
    data.dwUnionChoice = WTD_CHOICE_FILE;
    data.pFile = &file;
    data.dwStateAction = WTD_STATEACTION_VERIFY;
    data.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL | WTD_REVOCATION_CHECK_NONE;
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    LONG r = WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &data);
    data.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &data);
    return r == ERROR_SUCCESS;
}

// A file already hashed, by its path, size and time of writing: a file that did not change is not read again.
struct Seen {
    uint64_t size = 0, written = 0;
    bool read = false, signedOk = false;
    filecache::Hash sha{};
};

class Scanner {
public:
    // `modsDir`: this plugin's folder. Everything else is asked of Windows.
    std::vector<File> scan(const std::wstring& modsDir) {
        wchar_t buf[MAX_PATH * 2];
        std::wstring gameDir, winDir;
        DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
        if (n > 0 && n < std::size(buf)) {
            gameDir.assign(buf, n);
            gameDir.erase(gameDir.find_last_of(L"\\/") + 1);
        }
        UINT w = GetWindowsDirectoryW(buf, static_cast<UINT>(std::size(buf)));
        if (w > 0 && w < std::size(buf)) winDir.assign(buf, w);
        const std::string mods = normDir(utf8(lowerW(modsDir))), win = normDir(utf8(lowerW(winDir)));
        const std::vector<std::string> layer = layerDirs(utf8(lowerW(gameDir)), [](const char* var) {
            wchar_t name[64], value[MAX_PATH * 2];
            size_t len = 0;
            for (; var[len] && len + 1 < std::size(name); ++len) name[len] = static_cast<wchar_t>(var[len]);
            name[len] = 0;
            DWORD got = GetEnvironmentVariableW(name, value, static_cast<DWORD>(std::size(value)));
            return got > 0 && got < std::size(value) ? utf8(lowerW(std::wstring(value, got))) : std::string();
        });

        std::map<std::wstring, File> found;  // by lower-case path
        // The programs of the mods folder, and of the folders in it.
        listPrograms(modsDir, true, found);
        // The modules of this process.
        HANDLE snap = INVALID_HANDLE_VALUE;
        for (int tries = 0; tries < 8 && snap == INVALID_HANDLE_VALUE; ++tries) {
            snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, 0);
            if (snap == INVALID_HANDLE_VALUE && GetLastError() != ERROR_BAD_LENGTH) break;  // BAD_LENGTH: try again
        }
        if (snap != INVALID_HANDLE_VALUE) {
            MODULEENTRY32W me{};
            me.dwSize = sizeof me;
            for (BOOL ok = Module32FirstW(snap, &me); ok; ok = Module32NextW(snap, &me)) {
                std::wstring path = me.szExePath;
                std::wstring low = lowerW(path);
                uint8_t place = placeOf(normPath(utf8(low)), mods, layer, win);
                if (place == 0) continue;
                File& f = found[low];
                if (f.name.empty()) fill(f, path, low);
                f.place = place;
                f.flags |= kLoaded;
            }
            CloseHandle(snap);
        }
        std::vector<File> out;
        out.reserve(found.size());
        for (auto& kv : found) out.push_back(std::move(kv.second));
        tidy(out);
        return out;
    }

private:
    std::map<std::wstring, Seen> seen_;

    void fill(File& f, const std::wstring& path, const std::wstring& low) {
        f.name = baseName(utf8(low));
        WIN32_FILE_ATTRIBUTE_DATA at{};
        uint64_t size = 0, written = 0;
        if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &at)) {
            size = (uint64_t(at.nFileSizeHigh) << 32) | at.nFileSizeLow;
            written = (uint64_t(at.ftLastWriteTime.dwHighDateTime) << 32) | at.ftLastWriteTime.dwLowDateTime;
        }
        Seen& s = seen_[low];
        if (!s.read || s.size != size || s.written != written) {
            s = Seen{};
            s.size = size;
            s.written = written;
            s.read = hashFile(path, s.sha);
            s.signedOk = s.read && signedFile(path);
        }
        f.sha = s.read ? s.sha : filecache::Hash{};
        f.flags = static_cast<uint8_t>((s.read ? 0 : kUnread) | (s.signedOk ? kSigned : 0));
    }

    void listPrograms(const std::wstring& dir, bool deeper, std::map<std::wstring, File>& found) {
        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileW((dir + L"*").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) return;
        do {
            std::wstring name = fd.cFileName;
            if (name == L"." || name == L"..") continue;
            std::wstring path = dir + name;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (deeper) listPrograms(path + L"\\", false, found);
                continue;
            }
            std::wstring low = lowerW(path);
            if (!program(utf8(low))) continue;
            File& f = found[low];
            if (f.name.empty()) fill(f, path, low);
            f.place = kPlaceMods;
        } while (FindNextFileW(h, &fd) && found.size() < kMaxFiles);
        FindClose(h);
    }
};

// The scan runs on a thread of its own (hashing the game's modules takes a moment the first time); the game's
// thread only takes a finished report that differs from the last one it took.
struct Worker {
    std::atomic<bool> wanted{false};   // a server asked: scan now and every kEveryMs
    std::atomic<bool> started{false};
    std::mutex lock;
    std::vector<uint8_t> ready;        // a report not taken yet (empty: none)
    std::vector<uint8_t> last;         // the last one handed over, on the worker's side
    size_t files = 0;                  // how many files `ready` names
    std::atomic<bool> again{false};    // a new server: hand the report over even if it did not change
};

inline Worker& worker() {
    static Worker w;
    return w;
}

// Starts the thread once. `self`: this plugin (its folder is the mods folder). `alive`: false when it unloads.
inline void start(HMODULE self, const std::atomic<bool>* alive) {
    Worker& w = worker();
    if (w.started.exchange(true)) return;
    wchar_t buf[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(self, buf, static_cast<DWORD>(std::size(buf)));
    if (n == 0 || n >= std::size(buf)) return;
    std::wstring modsDir(buf, n);
    modsDir.erase(modsDir.find_last_of(L"\\/") + 1);
    std::thread([modsDir, alive] {
        Worker& wk = worker();
        Scanner scanner;
        uint64_t next = 0;
        while (alive->load()) {
            Sleep(250);
            if (!wk.wanted.load()) continue;
            uint64_t now = GetTickCount64();
            bool again = wk.again.exchange(false);
            if (!again && now < next) continue;
            next = now + kEveryMs;
            std::vector<File> files = scanner.scan(modsDir);
            std::vector<uint8_t> body = encode(files);
            std::lock_guard<std::mutex> g(wk.lock);
            if (again || body != wk.last) {
                wk.last = body;
                wk.ready = std::move(body);
                wk.files = files.size();
            }
        }
    }).detach();
}

// A server answered HELLO_INTEGRITY: report now, whatever was said to the last server.
inline void ask() {
    Worker& w = worker();
    w.again.store(true);
    w.wanted.store(true);
}

// The connection is gone: no more scans until a server asks.
inline void stop() {
    Worker& w = worker();
    w.wanted.store(false);
    std::lock_guard<std::mutex> g(w.lock);
    w.ready.clear();
}

// A report to send, if one is ready. `files`: how many it names.
inline bool take(std::vector<uint8_t>& body, size_t& files) {
    Worker& w = worker();
    std::lock_guard<std::mutex> g(w.lock);
    if (w.ready.empty() || !w.wanted.load()) return false;
    body = std::move(w.ready);
    w.ready.clear();
    files = w.files;
    return true;
}

}  // namespace integrity
#endif  // _WIN32
