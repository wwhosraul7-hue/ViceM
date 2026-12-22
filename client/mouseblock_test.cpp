// mouseblock_test: the mouse kept from the game while a page holds the cursor (mouseblock.h), without the game: a raw
// mouse report emptied (motion, buttons, wheel; an absolute one moves nothing), other devices left alone,
// GetRawInputBuffer's array walked within its bounds, the buttons GetAsyncKeyState is asked about, the log line.
#include "mouseblock.h"

#include <cstdio>
#include <cstring>
#include <vector>

static int g_failed = 0, g_checks = 0;
static void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) {
        ++g_failed;
        std::printf("FAILED: %s\n", what);
    }
}

using namespace mouseblock;

static const DWORD kMouseSize = static_cast<DWORD>(offsetof(RAWINPUT, data) + sizeof(RAWMOUSE));
static const DWORD kKeyboardSize = static_cast<DWORD>(offsetof(RAWINPUT, data) + sizeof(RAWKEYBOARD));

static RAWINPUT mouseReport(LONG dx, LONG dy, USHORT flags = 0, USHORT data = 0, USHORT moveFlags = MOUSE_MOVE_RELATIVE) {
    RAWINPUT ri;
    std::memset(&ri, 0, sizeof ri);
    ri.header.dwType = RIM_TYPEMOUSE;
    ri.header.dwSize = kMouseSize;
    ri.data.mouse.usFlags = moveFlags;
    ri.data.mouse.lLastX = dx;
    ri.data.mouse.lLastY = dy;
    ri.data.mouse.usButtonFlags = flags;
    ri.data.mouse.usButtonData = data;
    ri.data.mouse.ulRawButtons = 0x5;
    return ri;
}

static bool emptied(const RAWINPUT& ri) {
    const RAWMOUSE& m = ri.data.mouse;
    return m.lLastX == 0 && m.lLastY == 0 && m.usButtonFlags == 0 && m.usButtonData == 0 && m.ulRawButtons == 0 &&
           !(m.usFlags & MOUSE_MOVE_ABSOLUTE);
}

// GetRawInputBuffer's layout: each report at the next pointer-aligned offset after the one before.
static size_t aligned(size_t at) { return (at + sizeof(void*) - 1) & ~(sizeof(void*) - 1); }

int main() {
    {  // a relative report: the motion is counted and taken out
        Held h;
        RAWINPUT ri = mouseReport(-12, 30);
        check(scrub(ri, h, R_RAW_DATA), "a mouse report is the mouse's");
        check(emptied(ri), "its motion, buttons and wheel are gone");
        check(h.motion == 42, "|dx| + |dy| counted");
        check(h.reports[R_RAW_DATA] == 1 && h.reports[R_RAW_BUFFER] == 0, "counted under its route");
        check(h.buttons == 0 && h.wheel == 0, "no button, no wheel");
        check(h.any(), "something was held back");
    }
    {  // an absolute report (a tablet, a remote desktop): moves nothing, no jump to the corner
        Held h;
        RAWINPUT ri = mouseReport(32768, 32768, 0, 0, MOUSE_MOVE_ABSOLUTE | MOUSE_VIRTUAL_DESKTOP);
        check(scrub(ri, h, R_RAW_DATA), "an absolute report is the mouse's too");
        check(emptied(ri), "it becomes a relative one of zero");
        check(!(ri.data.mouse.usFlags & MOUSE_VIRTUAL_DESKTOP), "the virtual desktop flag goes with it");
        check(h.motion == 0, "a position is not counted as motion");
    }
    {  // buttons and the wheel
        Held h;
        RAWINPUT ri = mouseReport(0, 0, RI_MOUSE_LEFT_BUTTON_DOWN | RI_MOUSE_RIGHT_BUTTON_UP);
        scrub(ri, h, R_RAW_DATA);
        check(h.buttons == 2, "a left down and a right up: two changes");
        check(emptied(ri), "the clicks are gone");
        RAWINPUT wheel = mouseReport(0, 0, RI_MOUSE_WHEEL, static_cast<USHORT>(2 * WHEEL_DELTA));
        scrub(wheel, h, R_RAW_DATA);
        check(h.buttons == 2, "the wheel is not a button");
        check(h.wheel == 2, "two notches");
        RAWINPUT fine = mouseReport(0, 0, RI_MOUSE_WHEEL, 30);
        scrub(fine, h, R_RAW_DATA);
        check(h.wheel == 3, "a precise wheel's step below a notch counts as one");
        RAWINPUT back = mouseReport(0, 0, RI_MOUSE_HWHEEL, static_cast<USHORT>(-WHEEL_DELTA));
        scrub(back, h, R_RAW_DATA);
        check(h.wheel == 4, "a horizontal notch the other way");
        check(emptied(back), "the wheel is gone");
        check(buttonChanges(RI_MOUSE_BUTTON_4_DOWN | RI_MOUSE_BUTTON_5_UP | RI_MOUSE_WHEEL) == 2, "buttons 4 and 5");
    }
    {  // another device is left alone
        Held h;
        RAWINPUT ri;
        std::memset(&ri, 0, sizeof ri);
        ri.header.dwType = RIM_TYPEKEYBOARD;
        ri.data.keyboard.VKey = 'W';
        check(!scrub(ri, h, R_RAW_DATA), "a keyboard report is not the mouse's");
        check(ri.data.keyboard.VKey == 'W', "and stays as it was");
        check(!h.any(), "nothing counted");
    }
    {  // GetRawInputData's answer
        Held h;
        RAWINPUT ri = mouseReport(5, 5);
        check(!scrubData(nullptr, kMouseSize, h), "no buffer (a size query)");
        check(!scrubData(&ri, static_cast<UINT>(-1), h), "an error");
        check(!scrubData(&ri, sizeof(RAWINPUTHEADER), h), "only a header (RID_HEADER)");
        check(ri.data.mouse.lLastX == 5, "left alone then");
        check(scrubData(&ri, kMouseSize, h) && emptied(ri), "a whole report is emptied");
    }
    {  // GetRawInputBuffer's array: a mouse, a keyboard, a mouse
        std::vector<uint8_t> buf(256, 0);
        size_t at = 0;
        std::vector<size_t> starts;
        auto put = [&](const void* r, DWORD size) {
            at = aligned(at);
            starts.push_back(at);
            std::memcpy(buf.data() + at, r, size);
            at += size;
        };
        RAWINPUT a = mouseReport(10, 0, RI_MOUSE_LEFT_BUTTON_DOWN);
        RAWINPUT k;
        std::memset(&k, 0, sizeof k);
        k.header.dwType = RIM_TYPEKEYBOARD;
        k.header.dwSize = kKeyboardSize;
        k.data.keyboard.VKey = 'A';
        RAWINPUT b = mouseReport(0, -7);
        put(&a, kMouseSize);
        put(&k, kKeyboardSize);
        put(&b, kMouseSize);
        const UINT bytes = static_cast<UINT>(at);

        std::vector<uint8_t> copy = buf;
        Held look;
        check(scrubBuffer(copy.data(), 3, bytes, look, false) == 2, "two mouse reports found");
        check(copy == buf && !look.any(), "only looked at: nothing changed or counted");

        Held h;
        check(scrubBuffer(buf.data(), 3, bytes, h) == 2, "two mouse reports emptied");
        RAWINPUT r0, r1, r2;
        std::memcpy(&r0, buf.data() + starts[0], kMouseSize);
        std::memcpy(&r1, buf.data() + starts[1], kKeyboardSize);
        std::memcpy(&r2, buf.data() + starts[2], kMouseSize);
        check(emptied(r0) && emptied(r2), "both mice are empty");
        check(r1.data.keyboard.VKey == 'A', "the keyboard between them is untouched");
        check(h.reports[R_RAW_BUFFER] == 2 && h.reports[R_RAW_DATA] == 0, "counted under GetRawInputBuffer");
        check(h.motion == 17 && h.buttons == 1, "their motion and click counted");
    }
    {  // GetRawInputBuffer: never past the buffer, nor past a report whose size makes no sense
        std::vector<uint8_t> buf(128, 0);
        RAWINPUT a = mouseReport(3, 3);
        std::memcpy(buf.data(), &a, kMouseSize);
        Held h;
        check(scrubBuffer(buf.data(), 5, kMouseSize, h) == 1, "a count larger than the buffer: stops at its end");
        RAWINPUT bad = mouseReport(9, 9);
        bad.header.dwSize = 4096;
        std::memcpy(buf.data(), &bad, kMouseSize);
        check(scrubBuffer(buf.data(), 1, 128, h) == 0, "a size past the buffer: left alone");
        bad.header.dwSize = 2;
        std::memcpy(buf.data(), &bad, kMouseSize);
        check(scrubBuffer(buf.data(), 1, 128, h) == 0, "a size below a header: left alone");
        check(scrubBuffer(nullptr, 1, 128, h) == 0, "no buffer");
        check(scrubBuffer(buf.data(), static_cast<UINT>(-1), 128, h) == 0, "an error");
        RAWINPUT shortOne = mouseReport(1, 1);
        shortOne.header.dwSize = sizeof(RAWINPUTHEADER) + 4;
        std::memcpy(buf.data(), &shortOne, kMouseSize);
        check(scrubBuffer(buf.data(), 1, 128, h) == 0, "a mouse report too short for RAWMOUSE: left alone");
    }
    {  // the buttons GetAsyncKeyState is asked about
        check(isMouseButtonVk(VK_LBUTTON) && isMouseButtonVk(VK_RBUTTON) && isMouseButtonVk(VK_MBUTTON) &&
                  isMouseButtonVk(VK_XBUTTON1) && isMouseButtonVk(VK_XBUTTON2),
              "the five mouse buttons");
        check(!isMouseButtonVk(VK_CANCEL) && !isMouseButtonVk('W') && !isMouseButtonVk(0), "not Ctrl+Break, keys or 0");
    }
    {  // why, and the log line
        check(reason(true, "lcore-rpchat") == "a page holds the cursor", "a page with the cursor comes first");
        check(reason(false, "lcore-rpchat") == "SetGameMouseBlocked by lcore-rpchat", "else the resource");
        check(reason(false, "").empty(), "none: the mouse is the game's");
        Held h;
        h.reports[R_RAW_DATA] = 312;
        h.reports[R_BUTTON_POLL] = 12;
        h.motion = 1840;
        h.buttons = 3;
        const std::string line = summary(h, 4200, "a page holds the cursor");
        check(line.find("4.2 s (a page holds the cursor)") != std::string::npos, "how long, and why");
        check(line.find("312 raw report(s) through GetRawInputData") != std::string::npos, "the route and its count");
        check(line.find("motion 1840 counts, 3 button change(s)") != std::string::npos, "what was in them");
        check(line.find("12 button poll(s) through GetAsyncKeyState") != std::string::npos, "the polls");
        const std::string none = summary(Held{}, 3000, "a page holds the cursor");
        check(none.find("read nothing") != std::string::npos, "nothing read");
        check(none.find("another way") != std::string::npos, "for a second or more: the game reads it another way");
        check(none.find("did not move") != std::string::npos, "or, first, the mouse did not move");
        check(summary(Held{}, 300, "x").find("another way") == std::string::npos, "not for a quick click");
        Held sum;
        sum.add(h);
        sum.add(h);
        check(sum.reports[R_RAW_DATA] == 624 && sum.motion == 3680, "periods add up");
    }
    std::printf("mouseblock_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
