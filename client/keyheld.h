#pragma once

namespace keyheld {

inline bool steady(bool now, bool& was) {
    const bool r = now && was;
    was = now;
    return r;
}

inline bool down(bool held, bool focused, bool& stale) {
    if (!focused) stale = true;
    else if (!held) stale = false;
    return focused && held && !stale;
}

}
