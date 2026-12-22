#pragma once

namespace freeroam {

// TERMINATE_THREAD can run again whenever the story restarts. Restoring gameplay
// cameras is global, not scoped to that thread: only do it on the first handoff.
struct StoryHandoff {
    template <class Restore>
    void afterScan(int totalEnded, Restore restore) {
        if (done || totalEnded == 0) return;
        done = true;
        restore();
    }

private:
    bool done = false;
};

}  // namespace freeroam
