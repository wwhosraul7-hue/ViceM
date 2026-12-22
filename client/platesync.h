// Included from vimp.cpp after the vehicle and traffic tables. All engine calls run on the game thread.
#pragma once

namespace platesync {

struct Car {
    Vehicle vehicle{};
    std::string confirmed, wanted, sent;
    uint16_t version = 0;
    bool pinned = false, superseded = false, readFailed = false;
    uint64_t checkAt = 0, sentAt = 0, seen = 0;
    unsigned tries = 0, sends = 0;
};

struct State {
    bool active = false;
    std::unordered_map<uint16_t, Car> cars;
    uint64_t next = 0, report = 0;
    unsigned sent = 0, received = 0, applied = 0, errors = 0;
};
State state;

void ready() { state.active = true; }
void reset() { state = {}; }
void forget(uint16_t net) { state.cars.erase(net); }
bool ours(uint16_t net) {
    auto owner = g_netOwner.find(net);
    return owner != g_netOwner.end() && owner->second == g_myId;
}

void onNode(uint16_t net, uint16_t version, const std::vector<uint8_t>& data) {
    if (!state.active || !net || !g_netOwner.count(net)) return;
    if (data.size() < 2 || data.size() > 9 || data[0] > 1) { ++state.errors; return; }
    std::string text(data.begin() + 1, data.end());
    if (!plate::normalize(text) || !std::equal(text.begin(), text.end(), data.begin() + 1)) { ++state.errors; return; }
    Car& c = state.cars[net];
    // A replay of the current revision must not discard an edit queued since its first delivery.
    if (!c.confirmed.empty() && (version == c.version || static_cast<uint16_t>(version - c.version) >= 0x8000)) return;
    // A timed-out proposal and its replacement compete for the same revision. If the
    // first won, the latest edit still needs to go out on the following revision.
    const bool echo = !c.sent.empty() && version == static_cast<uint16_t>(c.version + 1)
        && (c.sent == text || c.superseded);
    if (data[0] || !ours(net) || !echo || c.wanted == text) c.wanted.clear();
    c.sent.clear();
    c.superseded = false;
    c.sends = c.tries = 0;
    c.version = version;
    c.pinned = data[0] == 1;
    c.confirmed = text;
    c.checkAt = 0;
    ++state.received;
}

bool script(Vehicle v, const std::string& text, std::string& actual, bool& pending) {
    std::string why;
    if (text.empty()) return localplate::set(v, {}, why, actual, pending);
    bool shared = false;
    uint16_t net = sharedVehicleNet(v, shared);
    if (net && !ours(net)) return false;
    auto it = state.cars.find(net);
    if (it != state.cars.end() && it->second.pinned) return false;
    if (!localplate::set(v, text, why, actual, pending)) {
        if (!pending) logf("plate: local write failed: %s", why.c_str());
        return false;
    }
    // Before CLAIM the plate stays on the local vehicle. Read it when that exact car gets its network id.
    if (net && state.active) {
        Car& c = state.cars[net];
        c.wanted = text;
        c.readFailed = false;
        c.tries = 0;
    }
    return true;
}

void propose(uint16_t net, Car& c, uint64_t now) {
    if (c.sent.empty() && c.wanted == c.confirmed) c.wanted.clear();
    if (c.wanted.empty() || (!c.sent.empty() && now - c.sentAt < 2000)) return;
    // REL already retries lost packets. Limit retries for a proposal discarded by the server's flood guard.
    if (c.sends >= 3) {
        c.superseded = c.sent != c.wanted;
        c.sent.clear();
        c.sends = 0;
        ++state.errors;
        if (!c.superseded) {
            c.wanted.clear();
            c.checkAt = now + (c.confirmed.empty() ? 30000 : 0);
            return;
        }
    }
    Item it;
    it.kind = ITEM_NODE;
    it.net = net;
    it.node = NODE_PLATE;
    it.version = static_cast<uint16_t>(c.version + 1);
    if (c.sent.empty()) c.sent = c.wanted;
    it.data.push_back(0);
    it.data.insert(it.data.end(), c.sent.begin(), c.sent.end());
    g_relSend.push(it);
    c.sentAt = now;
    ++c.sends;
    ++state.sent;
}

void visit(uint16_t net, Vehicle v, uint64_t now, unsigned& budget) {
    if (!net || !v.valid()) return;
    const bool owner = ours(net);
    if (!owner && !state.cars.count(net)) return;
    Car& c = state.cars[net];
    c.seen = now;
    if (!owner && !c.wanted.empty()) {
        c.sent.clear();
        c.wanted.clear();
        c.superseded = false;
        c.sends = 0;
        c.checkAt = 0;
    }
    if (c.vehicle != v) {
        c.vehicle = v;
        c.readFailed = false;
        c.checkAt = 0;
        c.tries = 0;
    }
    if (owner && !c.wanted.empty()) propose(net, c, now);
    if (now < c.checkAt || !budget || !c.wanted.empty() || (!owner && c.confirmed.empty())) return;
    --budget;
    std::string why, have;
    bool pending = false;
    const bool read = localplate::set(v, {}, why, have, pending);
    bool ok = read;
    if (read) c.readFailed = false;
    if (ok && c.confirmed.empty()) {
        // Only the owner seeds a new vehicle. A subsequent driver inherits the agreed text.
        if (plate::normalize(have)) {
            c.wanted = have;
            propose(net, c, now);
        } else ok = false;
    } else if (ok && have != c.confirmed) {
        ok = localplate::set(v, c.confirmed, why, have, pending);
        if (ok) ++state.applied;
    }
    if (ok) {
        c.tries = 0;
        c.checkAt = now + 10000;
    } else if (pending && ++c.tries < 12) {
        c.checkAt = now + 250;
    } else {
        // A plateless model or unsupported build can stay unreadable for the
        // entire session. Count the outage once, but always count a failed write.
        if (!c.readFailed) ++state.errors;
        c.readFailed = !read;
        c.tries = 0;
        c.checkAt = now + 30000;
    }
}

// A paint preset can recreate the plate visual after the copy has already spawned.
void afterPreset(uint16_t net, uint64_t now) {
    auto it = state.cars.find(net);
    if (it != state.cars.end()) it->second.checkAt = now + 500;
}

void step(uint64_t now) {
    if (!state.active || now < state.next) return;
    state.next = now + 100;
    unsigned budget = 8;
    for (const auto& [_, mv] : g_myVehicles) visit(mv.net, mv.veh, now, budget);
    for (const auto& [_, sv] : trafficsync::g.mine) visit(sv.net, sv.ref, now, budget);
    for (const auto& [net, rm] : g_remotes)
        if (rm.kind == ENTITY_VEHICLE && !rm.left && rm.spawned) visit(net, rm.ped, now, budget);
    // A local release need not echo GONE. Keep an unspawned copy's node until its model is ready.
    for (auto it = state.cars.begin(); it != state.cars.end();) {
        if (it->second.seen != now && !g_remotes.count(it->first)) it = state.cars.erase(it);
        else ++it;
    }
    if (now >= state.report) {
        logf("plates: %zu tracked, sent %u, received %u, applied %u, errors %u", state.cars.size(),
             state.sent, state.received, state.applied, state.errors);
        state.report = now + 60000;
    }
}
}  // namespace platesync
