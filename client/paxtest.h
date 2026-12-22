// The passenger bench (dev=1 or VIMP_DEV=1 only): getting in by G, tried N times in a row without a key, for
// tools\test-passenger.ps1 with a bot at the wheel (vimp-bot --scenario car --path park|line|circle).
//
// Lines appended to mods\vimp-paxtest-<name>.txt (read twice a second), one per run:
//   paxtest name=<variant> n=10 warp=0 flags=1 speed=1.0 timeout=10000 wait_driver=0 lock=1 stay=1 phone=1
// Each try: out of any car, put 3 m from the nearest player-driven car's passenger side, 2.5 s to settle, then the
// same way as G (passenger::enterNearest) with those options; enter_lock_door, passenger_stay and disable_phone are
// set for the run and put back after it. A try is:
//   OK      sitting in the seat asked for 5 s in a row;
//   CANCEL  on foot again, not getting in (with the ms, what our code said and the car's speed);
//   WHEEL   at the wheel 1.5 s in a row;
//   EJECT   out of the car after sitting in it;
//   TIMEOUT none of these in timeout + 5 s.
// vimp.log: "paxtest:" lines, one per try and "paxtest: <variant> done k/N" per run.
#pragma once

namespace paxtest {

struct Run {
    std::string name;
    int n = 10;
    passenger::EnterOpts o;
    bool lock = true, stay = true, phone = true;
    int guard = 7;
    int copy = 8;
    int holdMs = 10000;  // OK: this long in our seat with the copy at the wheel
};

struct State {
    std::string file;
    uint64_t readAt = 0, readPos = 0;
    bool said = false;
    std::deque<Run> queue;
    bool on = false;
    Run run;
    int k = 0, ok = 0;
    int phase = 0;  // 0 place, 1 settle, 2 watch
    uint64_t at = 0, fired = 0, seatedAt = 0, wheelAt = 0;
    bool wasIn = false, sawEntering = false;
    float maxSpeed = 0;
    int lastTask = -1;
    uint64_t stillSince = 0, jackSince = 0, wheelLostAt = 0;
    int jackSeen = 0;
    std::string traceWas;
    Vehicle car;
    int seat = -3;
    std::map<std::string, int> tally;
    // the settings the run changes, as they were
    bool lockWas = true, stayWas = true, phoneWas = true;
    int guardWas = 7, copyWas = 0;
    bool gotoOn = false;  // "paxgoto x y z": us there (out of any car), before the bot sets its car beside us
    float gotoAt[3] = {0, 0, 0};
} g;

Run parse(const std::string& line) {
    Run r;
    std::vector<std::string> words;
    for (size_t at = 0; at < line.size();) {
        size_t sp = line.find(' ', at);
        if (sp == std::string::npos) sp = line.size();
        if (sp > at) words.push_back(line.substr(at, sp - at));
        at = sp + 1;
    }
    for (const std::string& w : words) {
        size_t eq = w.find('=');
        if (eq == std::string::npos) continue;
        std::string k = w.substr(0, eq), v = w.substr(eq + 1);
        if (k == "name") r.name = v;
        else if (k == "n") r.n = std::clamp(std::atoi(v.c_str()), 1, 100);
        else if (k == "warp") r.o.warp = v == "1";
        else if (k == "flags") r.o.flags = std::atoi(v.c_str());
        else if (k == "speed") r.o.speed = static_cast<float>(std::atof(v.c_str()));
        else if (k == "timeout") r.o.timeoutMs = std::atoi(v.c_str());
        else if (k == "wait_driver") r.o.waitDriver = v == "1";
        else if (k == "lock") r.lock = v != "0";
        else if (k == "stay") r.stay = v != "0";
        else if (k == "phone") r.phone = v != "0";
        else if (k == "guard") r.guard = std::atoi(v.c_str());
        else if (k == "hold") r.holdMs = std::clamp(std::atoi(v.c_str()), 1000, 60000);
        else if (k == "copy") r.copy = std::atoi(v.c_str());
        else if (k == "warp_above") r.o.warpAbove = static_cast<float>(std::atof(v.c_str()));
    }
    if (r.name.empty()) r.name = "unnamed";
    return r;
}

void readFile(uint64_t now) {
    if (now < g.readAt) return;
    g.readAt = now + 500;
    if (g.file.empty()) {
        std::string who;
        for (char c : g_cfg.name)
            if (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_') who += c;
        g.file = who.empty() ? "vimp-paxtest.txt" : "vimp-paxtest-" + who + ".txt";
    }
    FILE* f = _fsopen((g_dir + g.file).c_str(), "rb", _SH_DENYNO);
    if (!f) return;
    if (!g.said) {
        g.said = true;
        logf("paxtest: reading %s", g.file.c_str());
    }
    _fseeki64(f, 0, SEEK_END);
    uint64_t size = static_cast<uint64_t>(_ftelli64(f));
    if (size < g.readPos) g.readPos = 0;
    std::string text;
    if (size > g.readPos) {
        _fseeki64(f, static_cast<long long>(g.readPos), SEEK_SET);
        text.resize(size - g.readPos);
        text.resize(fread(&text[0], 1, text.size(), f));
    }
    fclose(f);
    size_t end = text.rfind('\n');
    if (end == std::string::npos) return;
    g.readPos += end + 1;
    for (size_t at = 0; at <= end;) {
        size_t nl = text.find('\n', at);
        std::string line = text.substr(at, nl - at);
        at = nl + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF) line.erase(0, 3);
        if (line.rfind("paxgoto ", 0) == 0) {
            if (std::sscanf(line.c_str() + 8, "%f %f %f", &g.gotoAt[0], &g.gotoAt[1], &g.gotoAt[2]) == 3) g.gotoOn = true;
            logf("paxtest: queued: %s", line.c_str());
            continue;
        }
        if (line.rfind("paxtest", 0) != 0) continue;
        g.queue.push_back(parse(line));
        logf("paxtest: queued: %s", line.c_str());
    }
}

// The nearest car another player drives (its copy here), or none.
Vehicle playerCar(Ped me) {
    Vector3 at = ENTITY::GET_ENTITY_COORDS(me, FALSE);
    Vehicle best;
    float bestD = 1e9f;
    for (auto& [net, r] : g_remotes) {
        if (r.kind != ENTITY_VEHICLE || !r.spawned || net >= 0xFF00 || !ENTITY::DOES_ENTITY_EXIST(r.ped)) continue;
        if (!passenger::driverOther(r.ped)) continue;
        Vector3 c = ENTITY::GET_ENTITY_COORDS(r.ped, FALSE);
        float d = (c.x - at.x) * (c.x - at.x) + (c.y - at.y) * (c.y - at.y);
        if (d < bestD) bestD = d, best = r.ped;
    }
    return best;
}

int mySeat(Ped me, Vehicle v) {
    for (int s = -1; s < 8; ++s)
        if (pedInSeat(v, s) == me) return s;
    return -3;
}

void startRun() {
    g.run = g.queue.front();
    g.queue.pop_front();
    g.on = true;
    g.k = g.ok = 0;
    g.phase = 0;
    g.tally.clear();
    g.lockWas = g_cfg.enterLockDoor, g.stayWas = g_cfg.passengerStay, g.phoneWas = g_phoneOff, g.guardWas = passenger::g_guardMode;
    passenger::g_guardMode = g.run.guard;
    g.copyWas = passenger::g_copyMode;
    passenger::g_copyMode = g.run.copy;
    g_cfg.enterLockDoor = g.run.lock;
    g_cfg.passengerStay = g.run.stay;
    g_phoneOff = g.run.phone;
    logf("paxtest: %s: copy %d warp_above %.1f", g.run.name.c_str(), g.run.copy, g.run.o.warpAbove);
    logf("paxtest: %s: guard %d, %d tries, %s flags %d speed %.1f timeout %d wait_driver %d lock %d stay %d phone %d", g.run.name.c_str(), g.run.guard, g.run.n,
         g.run.o.warp ? "warp" : "walk", g.run.o.flags, g.run.o.speed, g.run.o.timeoutMs, (int)g.run.o.waitDriver, (int)g.run.lock,
         (int)g.run.stay, (int)g.run.phone);
}

void endTry(Ped me, uint64_t now, const char* what, const std::string& detail) {
    if (!std::strcmp(what, "OK")) ++g.ok;
    ++g.tally[what];
    float speed = ENTITY::DOES_ENTITY_EXIST(g.car) ? ENTITY::GET_ENTITY_SPEED(g.car) : -1.0f;
    logf("paxtest: %s #%d %s after %llu ms: %s | enter task %d, entering seen %d, our max speed %.1f m/s | car speed %.1f m/s, "
         "driver's copy seated %d, our code: %s | scripts: %s",
         g.run.name.c_str(), g.k + 1, what, (unsigned long long)(now - g.fired), detail.c_str(), g.lastTask, (int)g.sawEntering, g.maxSpeed, speed,
         ENTITY::DOES_ENTITY_EXIST(g.car) ? (int)pedInSeat(g.car, -1).valid() : -1,
         g_enterStopBy && g_enterStopAt >= g.fired ? g_enterStopBy : "nothing", freeroam::intruderText(now).c_str());
    ++g.k;
    g.phase = 0;
    g.at = now + 1000;
    if (g.k >= g.run.n) {
        std::string t;
        for (auto& [w, c] : g.tally) t += (t.empty() ? "" : ", ") + w + " " + std::to_string(c);
        logf("paxtest: %s done %d/%d (%s)", g.run.name.c_str(), g.ok, g.run.n, t.c_str());
        g_cfg.enterLockDoor = g.lockWas, g_cfg.passengerStay = g.stayWas, g_phoneOff = g.phoneWas;
        passenger::g_guardMode = g.guardWas;
        passenger::g_copyMode = g.copyWas;
        g.on = false;
    }
    (void)me;
}

void step(Ped me, uint64_t now) {
    if (!g_cfg.dev || !me.valid()) return;
    readFile(now);
    if (g.gotoOn && !g.on) {
        g.gotoOn = false;
        if (PED::IS_PED_IN_ANY_VEHICLE(me, FALSE, FALSE, FALSE)) TASK::CLEAR_PED_TASKS_IMMEDIATELY(me, FALSE, FALSE);
        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(me, vec(g.gotoAt[0], g.gotoAt[1], g.gotoAt[2]), FALSE, FALSE, FALSE, -1.0f);
        logf("paxtest: moved to %.1f %.1f %.1f", g.gotoAt[0], g.gotoAt[1], g.gotoAt[2]);
    }
    if (!g.on) {
        if (g.queue.empty()) return;
        startRun();
        g.at = now;
    }
    if (now < g.at) return;
    if (g.phase == 0) {  // out of any car, 3 m off the passenger side of the player's car
        Vehicle v = playerCar(me);
        if (!v.valid()) {
            g.at = now + 1000;
            static uint64_t said = 0;
            if (now - said > 10000) said = now, logf("paxtest: no car driven by a player in sight; waiting");
            return;
        }
        if (PED::IS_PED_IN_ANY_VEHICLE(me, FALSE, FALSE, FALSE) || passenger::g.car.valid()) {
            TASK::CLEAR_PED_TASKS_IMMEDIATELY(me, FALSE, FALSE);
            passenger::g.car = Vehicle{};
            passenger::g.pendCar = Vehicle{};
            passenger::g.seat = -3;
            passenger::g.leavingUntil = 0;
            passenger::g.sat = false;
        }
        Vector3 c = ENTITY::GET_ENTITY_COORDS(v, FALSE);
        float h = ENTITY::GET_ENTITY_HEADING(v) * 0.01745329252f;
        // Heading 0 is north, counter-clockwise: the right side is (cos h, sin h).
        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(me, vec(c.x + 3.0f * std::cos(h), c.y + 3.0f * std::sin(h), c.z + 0.5f), FALSE, FALSE, FALSE, -1.0f);
        g.car = v;
        g.phase = 1;
        g.at = now + 2500;
        return;
    }
    if (g.phase == 1) {  // go, the way G goes
        g.fired = now;
        g.seatedAt = g.wheelAt = 0;
        g.wasIn = g.sawEntering = false;
        g.maxSpeed = 0;
        g.lastTask = -1;
        g.stillSince = 0;
        g.traceWas.clear();
        g.jackSince = 0;
        g.jackSeen = 0;
        g.wheelLostAt = 0;
        if (!passenger::enterNearest(me, now, g.run.o)) {
            endTry(me, now, "NOCAR", "enterNearest found no seat");
            return;
        }
        g.car = passenger::g.car;
        g.seat = passenger::g.seat;
        g.phase = 2;
        return;
    }
    // Watching the try.
    if (!ENTITY::DOES_ENTITY_EXIST(g.car)) return endTry(me, now, "EJECT", "the car is gone");
    bool in = PED::IS_PED_IN_VEHICLE(me, g.car, FALSE, FALSE, FALSE);
    int s = in ? mySeat(me, g.car) : -3;
    Vehicle ent;
    int entSeat = -3;
    guardedEntering(me, ent, entSeat);
    bool entering = ent.valid() && ent == g.car;
    bool waiting = passenger::g.pendCar.valid();
    g.sawEntering |= entering;
    // The enter task as scripts see it (GTA V's hash of SCRIPT_TASK_ENTER_VEHICLE): 0 waiting to start, 1 running,
    // 7 finished / none.
    g.lastTask = TASK::GET_SCRIPT_TASK_STATUS(me, 0x950B6492u, FALSE);
    float sp = ENTITY::GET_ENTITY_SPEED(me);
    if (sp > g.maxSpeed) g.maxSpeed = sp;
    if (sp < 0.3f) { if (!g.stillSince) g.stillSince = now; } else g.stillSince = 0;
    // The trace: who sits at the wheel, our seat, doors 0 and 1, whose exit task runs; one line when it changes.
    {
        Entity d = pedInSeat(g.car, -1);
        std::string who = !d.valid() ? "none" : d == me ? "us" : "other";
        Entity copy;
        for (auto& [n, r] : g_remotes)
            if (r.kind == ENTITY_PLAYER && r.spawned && r.vehNet && vehicleFor(r.vehNet) == g.car && r.seat < 0) copy = r.ped;
        if (d.valid() && d == copy) who = "copy";
        bool d0 = false, d1 = false;
        guardedDoorOpen(g.car, 0, d0);
        guardedDoorOpen(g.car, 1, d1);
        char t[240];
        snprintf(t, sizeof t, "wheel %s, rel %d, copy in car %d being jacked %d | us seat %d jacking %d entering %d | doors open %d %d", who.c_str(),
                 copy.valid() ? vh::invoke<int>(0xF1508EDE145A52C5ull, me, copy) : -1,
                 copy.valid() ? (int)PED::IS_PED_IN_VEHICLE(copy, g.car, FALSE, FALSE, FALSE) : -1,
                 copy.valid() ? (int)vh::invoke<BOOL>(0x20E676EC65B6801Dull, copy) : -1, s, (int)vh::invoke<BOOL>(0xE2049E25B51B006Eull, me),
                 (int)entering, (int)d0, (int)d1);
        if (g.traceWas != t) {
            g.traceWas = t;
            // The game's tasks running on us (their indices: which one is the seat shuffle in this build).
            std::string keys;
            for (const char* k : {"INPUT_VEH_SHUFFLE", "INPUT_ENTER", "INPUT_VEH_EXIT", "INPUT_VEH_ACCELERATE", "INPUT_VEH_BRAKE",
                                  "INPUT_VEH_HANDBRAKE", "INPUT_VEH_MOVE_UD", "INPUT_VEH_MOVE_LR", "INPUT_JUMP", "INPUT_SPRINT"}) {
                float v = PAD::GET_CONTROL_NORMAL(0, static_cast<Hash>(joaatName(k)));
                if (v != 0.0f) keys += " " + std::string(k + 6) + "=" + std::to_string(v).substr(0, 4);
            }
            std::string tasks;
            for (int i = 0; i < 700; ++i)
                if (TASK::GET_IS_TASK_ACTIVE(me, i)) tasks += " " + std::to_string(i);
            logf("paxtest: %s #%d +%llu ms: %s | our tasks:%s | controls:%s", g.run.name.c_str(), g.k + 1, (unsigned long long)(now - g.fired), t,
                 tasks.c_str(), keys.empty() ? " none" : keys.c_str());
        }
    }
    // A pull of the driver: IS_PED_JACKING, counted; the copy off the wheel 1 s while we sit fails the try (PULLED).
    bool jacking = in && vh::invoke<bool>(0xE2049E25B51B006Eull, me);
    if (jacking && !g.jackSince) ++g.jackSeen;
    g.jackSince = jacking ? (g.jackSince ? g.jackSince : now) : 0;
    bool copyAtWheel = g.traceWas.rfind("wheel copy", 0) == 0;
    if (in && !copyAtWheel) {
        if (!g.wheelLostAt) g.wheelLostAt = now;
        if (now - g.wheelLostAt >= 1000) return endTry(me, now, "PULLED", "the driver's copy off the wheel 1 s while we sit");
    } else {
        g.wheelLostAt = 0;
    }
    if (in) {
        g.wasIn = true;
        if (s == g.seat) {
            g.wheelAt = 0;
            if (!g.seatedAt) g.seatedAt = now;
            if (now - g.seatedAt >= static_cast<uint64_t>(g.run.holdMs))
                return endTry(me, now, "OK", "in seat " + std::to_string(s) + " " + std::to_string(g.run.holdMs / 1000) + " s, the copy at the wheel (pulls started " +
                                                 std::to_string(g.jackSeen) + ", stopped by the guard " + std::to_string(passenger::g.jackStops) + ")");
        } else {
            g.seatedAt = 0;
            if (s == -1) {
                if (!g.wheelAt) g.wheelAt = now;
                if (now - g.wheelAt >= 1500) return endTry(me, now, "WHEEL", "at the wheel 1.5 s (asked seat " + std::to_string(g.seat) + ")");
            }
        }
    } else if (g.wasIn) {
        return endTry(me, now, "EJECT", "out of the car after sitting in it");
    } else if (!entering && !waiting && !g.run.o.warp && now - g.fired > 400 && (g.lastTask == 7 || g.lastTask < 0) && g.stillSince &&
               now - g.stillSince > 600) {
        return endTry(me, now, "CANCEL", "on foot, not getting in");
    }
    if (now - g.fired > static_cast<uint64_t>(g.run.o.timeoutMs) + static_cast<uint64_t>(g.run.holdMs) + 5000)
        endTry(me, now, "TIMEOUT", entering ? "still getting in" : (in ? "in seat " + std::to_string(s) : "on foot"));
}

}  // namespace paxtest
