// Vehicle wheels (task 17), derived from Vice Editor by ttolerantss (MIT).
// The pure track calculations are header-only so the self test needs no game.
#pragma once
#include "clip.h"
#include "game.h"

namespace wheels {
constexpr int kMaxWheels = kWheelCountMax;

struct Springs { float up[kMaxWheels][2] = {}; };
inline uint32_t packSpring(float x, float y) {
    auto u = [](float v) { return uint32_t(std::clamp(v, 0.f, 2.f) * 32767.f + 0.5f); };
    return u(x) | (u(y) << 16);
}
inline void unpackSpring(uint32_t bits, float up[2]) {
    up[0] = float(bits & 0xFFFF) / 32767.f;
    up[1] = float(bits >> 16) / 32767.f;
}

// How far the car rolled forward by each place key. A jump of 30 m or more is
// a teleport, not distance driven; backwards travel counts down.
inline std::vector<float> travelOf(const Track& t) {
    std::vector<float> out(t.x.size(), 0.f);
    for (size_t i = 1; i < t.x.size(); ++i) {
        V3 right0, forward0, up0, right1, forward1, up1;
        basisFromQuat(t.x[i - 1].q, right0, forward0, up0);
        basisFromQuat(t.x[i].q, right1, forward1, up1);
        float step = 0.5f * dot(t.x[i].p - t.x[i - 1].p, forward0 + forward1);
        if (std::abs(step) < 30.f) out[i] = out[i - 1] + step;
        else out[i] = out[i - 1];
    }
    return out;
}

// Travel and forward speed at t, interpolated between the two place keys.
inline bool motionAt(const Track& t, const std::vector<float>& travel, float at, float& rolled, float& speed) {
    if (t.x.empty() || travel.size() != t.x.size()) return false;
    if (at < t.x.front().t) {  // a passing car keeps its course before the first look
        V3 right, forward, up;
        basisFromQuat(t.x.front().q, right, forward, up);
        speed = dot(t.vIn, forward);
        rolled = travel.front() + (at - t.x.front().t) * speed;
        return true;
    }
    if (at > t.x.back().t) {   // and after the last one
        V3 right, forward, up;
        basisFromQuat(t.x.back().q, right, forward, up);
        speed = dot(t.vOut, forward);
        rolled = travel.back() + (at - t.x.back().t) * speed;
        return true;
    }
    if (at == t.x.front().t) { rolled = travel.front(); speed = 0.f; return true; }
    if (at == t.x.back().t) { rolled = travel.back(); speed = 0.f; return true; }
    size_t i = size_t(std::upper_bound(t.x.begin(), t.x.end(), at, [](float v, const XKey& k) { return v < k.t; }) - t.x.begin());
    const XKey& a = t.x[i - 1], &b = t.x[i];
    float dt = b.t - a.t, k = dt > 0.f ? std::clamp((at - a.t) / dt, 0.f, 1.f) : 0.f;
    rolled = lerp(travel[i - 1], travel[i], k);
    V3 r0, f0, u0, r1, f1, u1;
    basisFromQuat(a.q, r0, f0, u0);
    basisFromQuat(b.q, r1, f1, u1);
    float step = 0.5f * dot(b.p - a.p, f0 + f1);
    speed = dt > 0.f && std::abs(step) < 30.f ? step / dt : 0.f;
    return true;
}

// The recorded state of each wheel. Angles are unwrapped while recording, so
// interpolation also works through more than one full turn.
inline bool sampleWheel(const Track& t, float at, WheelKey& out) {
    if (t.wheels.empty()) return false;
    auto it = std::upper_bound(t.wheels.begin(), t.wheels.end(), at, [](float v, const WheelKey& k) { return v < k.t; });
    const WheelKey *a, *b;
    if (it == t.wheels.begin()) a = b = &t.wheels.front();
    else if (it == t.wheels.end()) { b = &t.wheels.back(); a = t.wheels.size() > 1 ? &*std::prev(it) : b; }
    else { a = &*std::prev(it); b = &*it; }
    // A long hole means the car was not driven then (or its state was not kept).
    // Do not invent a long wheel spin: fall back to the distance travelled.
    if (std::abs(a->t - at) > 0.3f && std::abs(b->t - at) > 0.3f) return false;
    float dt = b->t - a->t, k = dt > 0.f ? std::clamp((at - a->t) / dt, 0.f, 1.f) : 0.f;
    out = *b;
    out.t = at;
    for (int i = 0; i < kMaxWheels; ++i) {
        out.angle[i] = lerp(a->angle[i], b->angle[i], k);
        out.spin[i] = lerp(a->spin[i], b->spin[i], k);
        if (a->suspension && b->suspension) {
            float x[2], y[2];
            unpackSpring(a->springs[i], x); unpackSpring(b->springs[i], y);
            out.springs[i] = packSpring(lerp(x[0], y[0], k), lerp(x[1], y[1], k));
        } else out.springs[i] = k < 0.5f ? a->springs[i] : b->springs[i];
    }
    out.suspension = a->suspension || b->suspension;
    return true;
}

inline bool sampleSteer(const Track& t, float at, float& value) {
    if (t.steer.empty()) return false;
    auto it = std::upper_bound(t.steer.begin(), t.steer.end(), at, [](float v, const SteerKey& k) { return v < k.t; });
    if (it == t.steer.begin()) { value = t.steer.front().value; return true; }
    if (it == t.steer.end()) { value = t.steer.back().value; return true; }
    const SteerKey& a = *std::prev(it), &b = *it;
    float dt = b.t - a.t;
    value = dt > 0.f ? lerp(a.value, b.value, std::clamp((at - a.t) / dt, 0.f, 1.f)) : b.value;
    return true;
}

// Direct reads/writes of the engine's wheel component, build 1.0.2.1 only.
int read(game::Ent vehicle, float angle[kMaxWheels], float spin[kMaxWheels]);
float radius(game::Ent vehicle);
float width(game::Ent vehicle);
bool setEach(game::Ent vehicle, const float angle[kMaxWheels], const float spin[kMaxWheels]);
bool set(game::Ent vehicle, float travel, float speed);
bool readSprings(game::Ent vehicle, Springs& out);
bool setSprings(game::Ent vehicle, const Springs* want);
float steeringAngle(game::Ent vehicle);
bool steer(game::Ent vehicle, float value);
} // namespace wheels
