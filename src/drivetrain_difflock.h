// Differential lock. Ties the spin of the wheels on a locked axle (and, with
// the centre lock, the two axles) together during the game's vehicle step.
// Uses the same physics site as ESC, after the drive and brake increments are
// accumulated. Wheel order is FL, FR, RL, RR. Only driven wheels are tied.
// Momentum is conserved: each group shares one linear wheel speed and one
// drive increment, weighted by wheel inertia over radius squared.
#pragma once
#include "drivetrain_wheelread.h"
#include <algorithm>
#include <atomic>
#include <cmath>

namespace drive::difflock {
enum Mode { Off, Rear, Front, Axles, Center, All };
struct Options {
    int mode = Off;      // what is locked
    int last = Rear;     // restored by the toggle key
    int strength = 100;  // 100 = solid lock, lower = limited slip
    int maxSpeed = 0;    // km/h; 0 = no limit
};
inline Options config;
void change();
const char* status();
constexpr unsigned front = 1, rear = 2, center = 4;
inline unsigned bits(int mode) {
    switch (mode) {
    case Rear: return rear;
    case Front: return front;
    case Axles: return front | rear;
    case Center: return center;
    case All: return front | rear | center;
    default: return 0;
    }
}
struct Request {
    uintptr_t box = 0, motor = 0;
    uint32_t entity = 0;
    unsigned bits = 0;
    uint64_t stamp = 0;
    int strength = 100;
    bool valid(uint64_t now) const {
        return bits && bits < 8 && entity && strength >= 1 && strength <= 100 &&
               wheeldata::ptr(box) && wheeldata::ptr(motor) && stamp && now >= stamp && now - stamp <= 85;
    }
};
struct Mailbox {
    std::atomic_flag busy = ATOMIC_FLAG_INIT;
    std::atomic<bool> enabled{false};
    std::atomic<bool> failed{false};
    std::atomic<unsigned> seen{0};
    std::atomic<uint64_t> last{0};
    Request pending{};
    void cancel() {
        enabled.store(false);
        seen.store(0);
        last.store(0);
    }
    void submit(Request r) {
        if (!r.valid(r.stamp) || failed.load()) return cancel();
        if (busy.test_and_set(std::memory_order_acquire)) return;
        pending = r;
        enabled.store(true);
        busy.clear(std::memory_order_release);
    }
    bool take(Request& r) {
        if (!enabled.load() || busy.test_and_set(std::memory_order_acquire)) return false;
        r = pending;
        busy.clear(std::memory_order_release);
        return enabled.load();
    }
    // Groups the physics step actually tied together recently.
    unsigned active(uint64_t now) const {
        const auto t = last.load();
        return enabled.load() && t && now >= t && now - t <= 180 ? seen.load() : 0;
    }
};
inline Mailbox channel;

struct Wheel {
    uintptr_t p = 0;
    float omega = 0, drive = 0, radius = 0, mass = 0;
    bool driven = false;
};
// Read the four wheels of the vehicle in this physics context.
inline bool read(uintptr_t context, const Request& r, Wheel (&w)[4]) {
    using namespace wheeldata;
    if (!ptr(context)) return false;
    const auto body = get<uintptr_t>(context, 16);
    if (!ptr(body) || get<uintptr_t>(body, 0x2a8) != r.box || get<uintptr_t>(body, 0x2a0) != r.motor) return false;
    const auto fixed = get<uintptr_t>(context, 8);
    if (!ptr(fixed) || get<int>(fixed, 0x64) != 4) return false;
    for (unsigned i = 0; i < 4; ++i) {
        const auto info = get<uintptr_t>(fixed, 0x2e8 + 8*i);
        const auto p = get<uintptr_t>(body, 0x1270 + 8*i);
        if (!ptr(info) || !ptr(p) || get<uintptr_t>(info, 0x1188) != p) return false;
        for (unsigned j = 0; j < i; ++j) if (w[j].p == p) return false;
        const float radius = get<float>(info, 0x1290), inertia = get<float>(p, 0);
        if (!(radius > .05f && radius < 4.f && inertia > .00001f && inertia < 1.e6f)) return false;
        w[i] = {p, get<float>(p, 0x14), get<float>(p, 0xc), radius, inertia / (radius*radius),
                (get<uint8_t>(info, 0x1198) & 0x10) && get<float>(p, 8) > 0};
        if (!(std::abs(w[i].omega) < 5000.f && std::abs(w[i].drive) < 5000.f)) return false;
    }
    return true;
}
// Move the wheels' linear speeds (and drive increments) toward their shared,
// momentum-weighted value. k = 1 ties them completely.
inline void tie(Wheel (&w)[4], unsigned group, float k) {
    float m = 0, v = 0, u = 0;
    for (unsigned i = 0; i < 4; ++i) if (group & (1u << i)) {
        m += w[i].mass;
        v += w[i].mass * w[i].omega * w[i].radius;
        u += w[i].mass * w[i].drive * w[i].radius;
    }
    if (!(m > 0)) return;
    v /= m; u /= m;
    for (unsigned i = 0; i < 4; ++i) if (group & (1u << i)) {
        w[i].omega += k * (v / w[i].radius - w[i].omega);
        w[i].drive += k * (u / w[i].radius - w[i].drive);
    }
}
// Centre lock: shift each axle as a whole so both axle means match. The
// left/right difference within an axle is kept (open axles).
inline void tieAxles(Wheel (&w)[4], float k) {
    float m[2]{}, v[2]{}, u[2]{};
    for (unsigned i = 0; i < 4; ++i) {
        m[i/2] += w[i].mass;
        v[i/2] += w[i].mass * w[i].omega * w[i].radius;
        u[i/2] += w[i].mass * w[i].drive * w[i].radius;
    }
    if (!(m[0] > 0 && m[1] > 0)) return;
    const float vc = (v[0] + v[1]) / (m[0] + m[1]), uc = (u[0] + u[1]) / (m[0] + m[1]);
    for (unsigned i = 0; i < 4; ++i) {
        const unsigned a = i/2;
        w[i].omega += k * (vc - v[a]/m[a]) / w[i].radius;
        w[i].drive += k * (uc - u[a]/m[a]) / w[i].radius;
    }
}
// Wheels ESC is correcting this step are left alone, and so is any group
// that holds one of them. Returns the groups that were tied.
inline unsigned apply(uintptr_t context, const Request& r, uint64_t now, unsigned escWheels = 0) {
    if (!r.valid(now)) return 0;
    Wheel w[4]{};
    if (!read(context, r, w)) return 0;
    const float k = r.strength * .01f;
    const bool frontDriven = w[0].driven && w[1].driven, rearDriven = w[2].driven && w[3].driven;
    unsigned done = 0;
    if ((r.bits & center) && frontDriven && rearDriven && !escWheels) {
        tieAxles(w, k);
        done |= center;
    }
    if ((r.bits & front) && frontDriven && !(escWheels & 3u)) { tie(w, 3u, k); done |= front; }
    if ((r.bits & rear) && rearDriven && !(escWheels & 12u)) { tie(w, 12u, k); done |= rear; }
    if (!done) return 0;
    for (auto& x : w)
        if (!(std::isfinite(x.omega) && std::isfinite(x.drive) && std::abs(x.omega) < 5000.f && std::abs(x.drive) < 5000.f))
            return 0;
    for (auto& x : w) {
        if (x.omega != wheeldata::get<float>(x.p, 0x14)) *reinterpret_cast<float*>(x.p + 0x14) = x.omega;
        if (x.drive != wheeldata::get<float>(x.p, 0xc)) *reinterpret_cast<float*>(x.p + 0xc) = x.drive;
    }
    return done;
}
} // namespace drive::difflock
