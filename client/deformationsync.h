// Included by vimp.cpp after the vehicle and traffic tables. All game access runs on the script thread.
#pragma once
namespace deformationsync {
struct Car {
    uint16_t epoch = 0;
    uint32_t version = 0;
    uint64_t model = 0, nextRead = 0, nextApply = 0, retryAt = 0, lastSeen = 0;
    Vehicle vehicle{};
    std::string confirmed, observed, wanted, sent;
    unsigned failures = 0, attempts = 0;
    bool apply = false, settling = false;
};

struct State {
    bool requested = false, active = false;
    std::map<uint16_t, Car> cars;
    uint64_t nextStep = 0, nextSend = 0, report = 0;
    uint16_t cursor = 0;
    unsigned sent = 0, received = 0, applied = 0, errors = 0;
};
State state;

bool ours(uint16_t net) {
    auto it = g_netOwner.find(net);
    return g_myId > 0 && it != g_netOwner.end() && it->second == g_myId;
}

void reset() { state = {}; }

void hello() {
    reset();
    if (!deformationgeo::available()) return;
    state.requested = true;
    sendBlob(KIND_HELLO_DEFORMATION, {});
}

// ENTITY declarations may precede the handshake reply. GONE invalidates all pending work.
void introduce(uint16_t net, bool vehicle) {
    state.cars.erase(net);
    if (state.requested && vehicle && net) state.cars.try_emplace(net);
}

void appearance(uint16_t net, uint64_t model) {
    auto it = state.cars.find(net);
    if (it == state.cars.end()) return;
    Car& c = it->second;
    if (c.model && c.model != model) {
        const uint16_t epoch = c.epoch;
        c = {};
        c.epoch = epoch;
    }
    c.model = model;
}

void invalidate(uint16_t net, uint64_t now) {
    auto it = state.cars.find(net);
    if (it == state.cars.end() || it->second.confirmed.empty()) return;
    Car& c = it->second;
    c.apply = true;
    c.nextApply = now + 500;
    c.failures = 0;
}

void handover(uint16_t net, uint16_t epoch, uint64_t now) {
    auto it = state.cars.find(net);
    if (it == state.cars.end() || it->second.epoch == epoch) return;
    Car& c = it->second;
    // A passenger's local physics can drift long after the first restore. On taking ownership,
    // restore the last confirmed geometry before publishing any local changes.
    if (ours(net) && !c.confirmed.empty()) {
        c.apply = true;
        c.nextApply = now;
        c.failures = 0;
    } else if (!c.wanted.empty() || !c.sent.empty()) invalidate(net, now);
    c.sent.clear();
    c.wanted.clear();
    c.attempts = 0;
    c.retryAt = 0;
    c.epoch = epoch;
    c.nextRead = now + 500;
}

uint32_t nextVersion(uint32_t version) { return version == UINT32_MAX ? 1 : version + 1; }

void receive(uint8_t kind, const std::vector<uint8_t>& body) {
    if (kind == KIND_HELLO_DEFORMATION) {
        if (state.requested && body.empty()) state.active = true;
        return;
    }
    if (!state.active || kind != KIND_DEFORMATION || body.size() < 32 || body.size() > kMaxDeformation) return;
    uint16_t net, epoch;
    uint32_t revision;
    uint64_t model;
    std::memcpy(&net, body.data(), 2);
    std::memcpy(&epoch, body.data() + 2, 2);
    std::memcpy(&revision, body.data() + 4, 4);
    std::memcpy(&model, body.data() + 16, 8);
    auto it = state.cars.find(net);
    if (it == state.cars.end() || !revision) return;
    Car& c = it->second;
    if (epoch != c.epoch || (c.model && c.model != model) ||
        (c.version && static_cast<int32_t>(revision - c.version) <= 0)) return;
    std::string packet(reinterpret_cast<const char*>(body.data() + 8), body.size() - 8);
    deformationgeo::Shape decoded;
    if (deformationgeo::decode(packet.data(), packet.size(), model, decoded)) {
        ++state.errors;
        return;
    }
    const bool echo = ours(net) && revision == nextVersion(c.version) && c.sent == packet;
    c.version = revision;
    c.model = model;
    c.confirmed = std::move(packet);
    c.sent.clear();
    c.attempts = 0;
    c.retryAt = 0;
    if (!echo || c.wanted == c.confirmed) c.wanted.clear();
    if (!echo) {
        c.apply = true;
        c.nextApply = 0;
        c.failures = 0;
    }
    ++state.received;
}

// Never transmit an unchanged pristine car. A transition back to pristine is an explicit revision.
void schedule(Car& c, const std::string& packet) {
    if (c.sent.empty() && (packet == c.confirmed || (packet.size() == 24 && c.confirmed.empty())))
        c.wanted.clear();
    else c.wanted = packet;
}

bool propose(uint16_t net, Car& c, uint64_t now) {
    if (!ours(net) || c.apply || c.wanted.empty() || now < c.retryAt || g_relSend.pending.size() >= 128) return false;
    // REL already resends lost fragments. Retry the same revision if a report raced its first pose/model.
    if (c.sent.empty()) c.sent = c.wanted;
    sendBlob(KIND_DEFORMATION, deformation(net, c.epoch, nextVersion(c.version), c.sent));
    c.retryAt = now + (c.attempts++ < 2 ? 2000 : 10000);
    ++state.sent;
    state.nextSend = now + 125;
    return true;
}

const char* set(Entity vehicle, const char* data, size_t size) {
    bool shared = false;
    const uint16_t net = sharedVehicleNet(vehicle, shared);
    if (net && !ours(net)) return "not vehicle owner";
    if (const char* error = deformationgeo::restore(vehicle, data, size)) return error;
    // Vehicles restored before their first CLAIM are sampled normally after they get a network ID.
    auto it = state.cars.find(net);
    if (it != state.cars.end()) {
        Car& c = it->second;
        c.vehicle = vehicle;
        c.apply = false;
        c.settling = true;
        c.nextRead = nowMs() + 350;
        schedule(c, std::string(data, size));
    }
    return nullptr;
}

void failure(Car& c, const char* reason) {
    if (!c.failures++) logf("deformation: %s", reason);
    ++state.errors;
}

void sample(Car& c, uint64_t now, uint64_t interval) {
    std::string packet;
    if (const char* error = deformationgeo::capture(c.vehicle, packet)) {
        failure(c, error);
        c.nextRead = now + 3000;
        return;
    }
    // Model-space points can move during the first physics steps. Use that result as a local baseline
    // so ownership changes do not feed a slightly different copy back to the server on each handover.
    if (!c.settling && packet != c.observed) schedule(c, packet);
    c.settling = false;
    c.observed = std::move(packet);
    c.nextRead = now + interval;
    c.failures = 0;
}

void leaving(uint16_t net, uint64_t now) {
    if (!state.active || !ours(net)) return;
    auto it = state.cars.find(net);
    if (it == state.cars.end()) return;
    Car& c = it->second;
    if (!c.vehicle.valid() || c.apply) return;
    if (!c.settling) sample(c, now, 2000);
    propose(net, c, now);  // Queue before the seat release can hand the vehicle to its next owner.
}

void visit(uint16_t net, Vehicle v, bool local, uint64_t now, unsigned& budget) {
    auto it = state.cars.find(net);
    if (it == state.cars.end() || !v.valid()) return;
    Car& c = it->second;
    c.lastSeen = now;
    if (v != c.vehicle) {
        c.vehicle = v;
        c.observed.clear();
        c.failures = 0;
        c.settling = false;
        c.apply = !c.confirmed.empty();
        c.nextApply = now + 350;
        c.nextRead = now;
    }
    if (!budget) return;
    if (c.apply) {
        if (now < c.nextApply) return;
        --budget;
        if (const char* error = deformationgeo::restore(v, c.confirmed.data(), c.confirmed.size())) {
            failure(c, error);
            if (error == deformationgeo::kIncompatibleTopology) {
                // Only the live model can validate its group layout. Keep the revision so the
                // owner can replace the rejected shape, even if its own body is pristine.
                c.apply = false;
                c.settling = false;
                c.observed.clear();
                c.nextRead = now;
                return;
            }
            c.nextApply = now + (c.failures < 6 ? 300 : 10000);
            return;
        }
        ++state.applied;
        c.apply = false;
        c.settling = true;
        c.failures = 0;
        c.nextRead = now + 350;
        return;
    }
    if (now < c.nextRead || (!c.settling && !(local && ours(net)))) return;
    --budget;
    sample(c, now, g_sentVeh > 0 && (g_sentVeh >> 8) == net ? 250 : 2500);
}

void step(uint64_t now) {
    if (!state.active || now < state.nextStep) return;
    state.nextStep = now + 75;
    unsigned budget = 4;
    for (const auto& [_, mv] : g_myVehicles) visit(mv.net, mv.veh, true, now, budget);
    for (const auto& [_, sv] : trafficsync::g.mine) visit(sv.net, sv.ref, true, now, budget);
    for (const auto& [net, rm] : g_remotes)
        if (rm.kind == ENTITY_VEHICLE && !rm.left && rm.spawned) visit(net, rm.ped, false, now, budget);
    for (auto it = state.cars.begin(); it != state.cars.end();) {
        // Local releases do not necessarily receive GONE. A remote's model can still be loading.
        if (it->second.lastSeen != now && !g_remotes.count(it->first)) it = state.cars.erase(it);
        else ++it;
    }
    if (now >= state.nextSend) {
        auto it = state.cars.upper_bound(state.cursor);
        for (size_t i = 0; i < state.cars.size(); ++i, ++it) {
            if (it == state.cars.end()) it = state.cars.begin();
            if (propose(it->first, it->second, now)) {
                state.cursor = it->first;
                break;
            }
        }
    }
    if (now >= state.report) {
        logf("deformation: %zu tracked, sent %u, received %u, applied %u, errors %u", state.cars.size(),
             state.sent, state.received, state.applied, state.errors);
        state.report = now + 60000;
    }
}
}  // namespace deformationsync
