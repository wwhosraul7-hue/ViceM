#include "nui_surface_generation.h"

#include <cstdio>

#ifdef _WIN32
#include <windows.h>
#include <string>
#endif

int main() {
    using namespace nuisurf;
    int failures = 0;
    const auto check = [&](bool ok, const char* what) {
        if (!ok) { std::fprintf(stderr, "FAILED: %s\n", what); ++failures; }
    };
    MissingSurface missing;
    check(currentSurface(1, 1), "first image may be read");
    check(missing.retry(true, 100), "resize removed section 2 before the reader opened it");
    check(!currentSurface(2, 1), "do not render the old image during resize");
    check(missing.retry(true, 400), "another obsolete generation still has time");
    missing.mapped(); // generation 4 is live before the deadline
    check(currentSurface(4, 4), "the reader takes the newest image without falling back");
    check(missing.retry(true, 850), "mapping success starts a fresh recovery window on a future resize");
    check(!missing.retry(false, 851), "a non-missing failure is always immediate");
    check(missing.retry(true, 1599), "rapid missing generations can't reset the grace window");
    check(!missing.retry(true, 1600), "a persistent missing mapping falls back at the deadline");
    check(!currentSurface(0, 0), "no announcement cannot be rendered");
#ifdef _WIN32
    // Real Windows kernel objects, no game/window/GPU. A named mapping disappears once its owner
    // closes the last handle, even when an announcement naming it was already queued.
    const auto prefix = L"Local\\vimp-nui-resize-test-" + std::to_wstring(GetCurrentProcessId()) + L"-";
    const auto oldName = prefix + L"2", newName = prefix + L"3";
    HANDLE oldWriter = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 4096, oldName.c_str());
    check(oldWriter != nullptr, "old writer created a mapping before its announcement");
    if (oldWriter) CloseHandle(oldWriter);
    HANDLE oldReader = OpenFileMappingW(FILE_MAP_READ, FALSE, oldName.c_str());
    const DWORD error = oldReader ? ERROR_SUCCESS : GetLastError();
    check(error == ERROR_FILE_NOT_FOUND, "queued obsolete announcement really maps to ERROR_FILE_NOT_FOUND");
    if (oldReader) CloseHandle(oldReader);
    MissingSurface resize;
    check(resize.retry(error == ERROR_FILE_NOT_FOUND, 1000), "render skips the retired mapping without falling back");
    HANDLE newWriter = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 4096, newName.c_str());
    HANDLE newReader = OpenFileMappingW(FILE_MAP_READ, FALSE, newName.c_str());
    check(newWriter && newReader, "the next announcement maps the fresh section");
    if (newReader) {
        resize.mapped();
        CloseHandle(newReader);
    }
    if (newWriter) CloseHandle(newWriter);
    check(resize.retry(true, 1000 + MissingSurface::kGraceMs), "successful reopen clears the old deadline");
#endif
    return failures ? 1 : 0;
}
