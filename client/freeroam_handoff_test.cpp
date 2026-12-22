#include "freeroam_handoff.h"
#include <cstdio>

int main() {
    freeroam::StoryHandoff handoff;
    int restores = 0;
    bool scriptCamRendering = true;  // The opening shot belongs to the story.
    auto restoreGameplay = [&] { ++restores; scriptCamRendering = false; };

    for (int i = 0; i < 60; ++i) handoff.afterScan(0, restoreGameplay);
    if (!scriptCamRendering || restores != 0) {
        std::puts("Disabled the camera before a story thread was ended");
        return 1;
    }

    handoff.afterScan(2, restoreGameplay);  // Two threads ended in the initial scan.
    if (scriptCamRendering || restores != 1) {
        std::puts("The opening shot was not released exactly once");
        return 1;
    }

    scriptCamRendering = true;  // A resource enables its own camera once, not every tick.
    for (int frame = 0; frame < 600; ++frame) {
        handoff.afterScan(2 + frame / 60, restoreGameplay);  // Idle scans and story respawns.
        if (!scriptCamRendering || restores != 1) {
            std::puts("A later scan reset a resource-owned camera");
            return 1;
        }
    }

    freeroam::StoryHandoff nextSession;
    nextSession.afterScan(1, restoreGameplay);
    if (scriptCamRendering || restores != 2) return 1;
    return 0;
}
