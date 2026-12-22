#pragma once
// importhook.h: whether an entry of a module's import table is one our filters (mouseblock.cpp, keyfilter in phone.h)
// point at themselves.
//
// It is when it still holds user32's function. It also is when it holds the hook of an older vimp.asi: ViceHook loads a
// fresh copy of each plugin when it reloads them, and the old copy stays in the process while a thread of its own
// runs (the CRT's threads hold a reference to their module), so its DLL_PROCESS_DETACH never puts the imports back.
// Its hooks then go on answering for state nobody updates: the mouse stayed the game's under a page or the F8 console
// for the rest of the session.
#include <windows.h>

#include <cstdint>
#include <cstring>
#include <cwchar>

namespace importhook {

inline bool isClientName(const wchar_t* path) {
    const wchar_t* name = wcsrchr(path, L'\\');
    return _wcsicmp(name ? name + 1 : path, L"vimp.asi") == 0;
}

inline bool isClient(HMODULE m) {
    wchar_t path[MAX_PATH] = {};
    return GetModuleFileNameW(m, path, MAX_PATH) && isClientName(path);
}

// Whether the address is in a vimp.asi that is not `self`.
inline bool inOlderClient(ULONG_PTR at, HMODULE self) {
    HMODULE m = nullptr;
    return at && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                    reinterpret_cast<LPCWSTR>(at), &m) && m != self && isClient(m);
}

// The name the entry was imported by; null by ordinal, or when the module keeps no name table.
inline const char* importName(const uint8_t* base, const IMAGE_IMPORT_DESCRIPTOR& d, const IMAGE_THUNK_DATA* entry) {
    if (!d.OriginalFirstThunk) return nullptr;
    const auto* first = reinterpret_cast<const IMAGE_THUNK_DATA*>(base + d.FirstThunk);
    const auto* name = reinterpret_cast<const IMAGE_THUNK_DATA*>(base + d.OriginalFirstThunk) + (entry - first);
    if (!name->u1.AddressOfData || IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal)) return nullptr;
    return reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + name->u1.AddressOfData)->Name;
}

// `real`: user32's function, `fn` its name. Call it inside the caller's __try.
inline bool takes(const uint8_t* base, const IMAGE_IMPORT_DESCRIPTOR& d, const IMAGE_THUNK_DATA* entry, ULONG_PTR real,
                  const char* fn, HMODULE self) {
    if (entry->u1.Function == real) return true;
    const char* name = importName(base, d, entry);
    return name && std::strcmp(name, fn) == 0 && inOlderClient(entry->u1.Function, self);
}

}  // namespace importhook
