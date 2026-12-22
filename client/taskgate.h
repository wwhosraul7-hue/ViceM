// No new task order for a remote copy that cannot take one: dead or dying, ragdolling, falling or getting
// up. A missing answer proves nothing, so a condition that cannot be read blocks too (the order waits one frame).
// Ported from sixm (https://github.com/traidy2222/sixm), mods/sixm/src/ped_task_gate.rs, GPL-3.0-or-later,
// Copyright (c) the SixM contributors; changed: written in C++, with a way to let a fall through while a jump plays.
// No game here (taskgate_test.exe); vimp.cpp reads the game's answers (drive()).
#pragma once

namespace taskgate {

enum Cond { DEAD = 0, RAGDOLL, FALLING, GETTING_UP, kConds };
constexpr int kYes = 1, kNo = 0, kUnreadable = -1;

// `ask(cond)` answers kYes, kNo or kUnreadable. Returns why the copy cannot be given an order, or nullptr. The checks
// run in this order and stop at the first that blocks. `fallOk`: a fall is not a reason (a jump is playing).
template <class Ask>
const char* block(Ask ask, bool fallOk = false) {
    static const char* const why[kConds] = {"dead or dying", "ragdoll", "falling", "getting up"};
    for (int c = 0; c < kConds; ++c) {
        if (c == FALLING && fallOk) continue;
        int a = ask(static_cast<Cond>(c));
        if (a == kUnreadable) return "unreadable";
        if (a == kYes) return why[c];
    }
    return nullptr;
}

}  // namespace taskgate
