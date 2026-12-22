#pragma once
// syscursor.h: Windows' own cursor for a resource page, while the game hides and pins it.
//
// The game's layer steers the camera with raw input: it clips Windows' cursor to one pixel in the middle of the window
// and sets no cursor there. A page could then only get an arrow drawn in the game's frame: it moved at the game's frame
// rate and had a size of its own. While a page holds the cursor, vimp.asi gives Windows' back instead: the clip is
// lifted, the arrow is the user's, and Windows moves it whatever the game's frame rate. What the game asks of the cursor
// meanwhile (SetCursor, ShowCursor, SetCursorPos, ClipCursor, through its modules' imports) is kept, and done when the
// page lets go. The camera reads raw input, which none of this changes (mouseblock.h keeps that).
//
// Where this cannot work (the game hides the cursor some other way), nui_surface.cpp still draws its own arrow.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <atomic>

namespace syscursor {

// user32's functions, as a table: the test has its own.
struct Api {
    decltype(&::SetCursor) setCursor = nullptr;
    decltype(&::GetCursor) getCursor = nullptr;
    decltype(&::ShowCursor) showCursor = nullptr;
    decltype(&::SetCursorPos) setCursorPos = nullptr;
    decltype(&::ClipCursor) clipCursor = nullptr;
    decltype(&::GetClipCursor) getClipCursor = nullptr;
};

// What the game has asked of the cursor while a page has it. enter() and leave() run on the thread of the game's window:
// SetCursor and ShowCursor count per thread.
class Hold {
public:
    bool held() const { return held_.load(std::memory_order_acquire); }

    // `screen`: the whole desktop, the clip of a cursor nobody clips. `keepIn`: where the cursor must stay (a game that
    // fills its monitor), null for nowhere. Returns whether the game was hiding or pinning the cursor: it is then in
    // the middle, and the caller may put it where the page had it.
    bool enter(const Api& api, HCURSOR arrow, const RECT& screen, const RECT* keepIn) {
        if (held()) return false;
        AcquireSRWLockExclusive(&lock_);
        thread_ = GetCurrentThreadId();
        arrow_ = arrow;
        RECT r{};
        clipped_ = api.getClipCursor(&r) && !(r.left <= screen.left && r.top <= screen.top && r.right >= screen.right &&
                                              r.bottom >= screen.bottom);
        clip_ = r;
        cursor_ = api.getCursor();
        raised_ = 0;
        int count = api.showCursor(TRUE);
        ++raised_;
        while (count < 0 && raised_ < 64) count = api.showCursor(TRUE), ++raised_;
        if (count > 0) api.showCursor(FALSE), --raised_;  // it was shown already
        const bool hidden = !cursor_ || raised_ > 0 || (clipped_ && r.right - r.left <= 2 && r.bottom - r.top <= 2);
        held_.store(true, std::memory_order_release);
        ReleaseSRWLockExclusive(&lock_);
        api.clipCursor(keepIn);
        api.setCursor(arrow);
        return hidden;
    }

    // `inFront`: the game is the program in use. Behind another one the clip is not the game's to set: it asks again when
    // it comes back.
    void leave(const Api& api, bool inFront) {
        if (!held()) return;
        AcquireSRWLockExclusive(&lock_);
        held_.store(false, std::memory_order_release);
        const bool clipped = clipped_;
        const RECT clip = clip_;
        ReleaseSRWLockExclusive(&lock_);
        if (GetCurrentThreadId() == thread_) {
            for (; raised_ > 0; --raised_) api.showCursor(FALSE);
            for (; raised_ < 0; ++raised_) api.showCursor(TRUE);
            api.setCursor(cursor_);
        }
        if (inFront) api.clipCursor(clipped ? &clip : nullptr);
    }

    // The arrow again after Windows or the game changed it, on a mouse move over the window.
    void refresh(const Api& api) const {
        if (held() && GetCurrentThreadId() == thread_) api.setCursor(arrow_);
    }

    // The game's calls.
    HCURSOR setCursor(const Api& api, HCURSOR c) {
        if (!held() || GetCurrentThreadId() != thread_) return api.setCursor(c);
        const HCURSOR before = cursor_;
        cursor_ = c;
        api.setCursor(arrow_);
        return before;
    }
    int showCursor(const Api& api, BOOL show) {
        if (!held() || GetCurrentThreadId() != thread_) return api.showCursor(show);
        raised_ += show ? -1 : 1;
        const int count = api.showCursor(TRUE);  // read it: there is no other way
        api.showCursor(FALSE);
        return count - 1 - raised_;
    }
    BOOL setCursorPos(const Api& api, int x, int y) { return held() ? TRUE : api.setCursorPos(x, y); }
    BOOL clipCursor(const Api& api, const RECT* r) {
        AcquireSRWLockExclusive(&lock_);
        const bool keep = held();
        if (keep) {
            clipped_ = r != nullptr;
            if (r) clip_ = *r;
        }
        ReleaseSRWLockExclusive(&lock_);
        return keep ? TRUE : api.clipCursor(r);
    }

private:
    std::atomic<bool> held_{false};
    SRWLOCK lock_ = SRWLOCK_INIT;  // the clip: any thread of the game can ask for one
    DWORD thread_ = 0;
    HCURSOR arrow_ = nullptr, cursor_ = nullptr;
    int raised_ = 0;  // how many ShowCursor(TRUE) of ours the game's count is owed back
    bool clipped_ = false;
    RECT clip_{};
};

// ---- syscursor.cpp: the game's modules ---------------------------------------------------------------------------
void init(void (*log)(const char*));
// Every frame, on the game's thread, as mouseblock::step (two threads must not write the import tables at once).
void step(uint64_t now);
// On the thread of the game's window, for each message it takes: gives the page Windows' cursor, or the game its own.
// `x`, `y`: where the page had it, in real pixels of the client area; used when the game had it hidden.
void sync(bool want, HWND game, int x, int y);
void refresh();
bool held();
// Unloading: the cursor and the imports back to the game.
void restore();

}  // namespace syscursor
