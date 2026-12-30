// Wheel dust rules (Vice Editor by ttolerantss, MIT). Pure parsing and maths;
// ground.cpp reads the game's records and dust.cpp keeps the effects running.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include "common.h"
namespace game { struct Ent; }

namespace dust {
constexpr size_t kRecord = 228;
struct Rule {
    uint32_t slip = 0, roll = 0, burn = 0;
    float slipRange = 0, slipFrom = 0, slipFull = 0;
    float speedFrom = 0, speedFull = 0;
    float rollRange = 0, rollFrom = 0, rollFull = 0;
    float camFrom = 0, camFull = 0;
};
inline bool parse(const uint8_t* p, Rule& r) {
    auto u = [&](size_t o) { uint32_t v; std::memcpy(&v, p + o, 4); return v; };
    auto f = [&](size_t o) { float v; std::memcpy(&v, p + o, 4); return v; };
    r = Rule{u(0x04), u(0x48), u(0x6C), f(0x08), f(0x0C), f(0x10), f(0x14), f(0x18),
             f(0x4C), f(0x50), f(0x54), f(0x58), f(0x5C)};
    for (float v : {r.slipRange, r.slipFrom, r.slipFull, r.speedFrom, r.speedFull,
                    r.rollRange, r.rollFrom, r.rollFull, r.camFrom, r.camFull})
        if (!(v >= 0.f && v <= 10000.f)) return false;
    return r.slipFull > r.slipFrom && r.rollFull > r.rollFrom && r.slipRange > 0.f && r.rollRange > 0.f;
}
inline float unit(float v) { return v < 0.f ? 0.f : v > 1.f ? 1.f : v; }
inline float band(float v, float from, float to) { return unit((v - from) / (to - from)); }
inline float part(float v, float from, float to) { return to > from ? band(v, from, to) : v >= to ? 1.f : 0.f; }
inline bool on(bool was, float v, float from) { return v >= (was ? from * 0.8f : from) && v > 0.05f; }
inline float heading(float right, float ahead) {
    return right * right + ahead * ahead < 1e-4f ? 0.f : atan2f(-right, ahead) * 57.29578f;
}
inline void sliding(float right, float ahead, float radPerS, float radius, float out[2]) {
    out[0] = right; out[1] = ahead - radPerS * radius;
}
struct Way { float a, b; };
inline Way way(bool bike, float right, float ahead) {
    const float n = sqrtf(right * right + ahead * ahead), d = n > 0.01f ? -ahead / n : 0.f;
    if (!bike) return {0.f, fmaxf(0.f, d)};
    return {unit(1.f - d), fabsf(d)};
}
inline float camAngle(const Rule& r, float dx, float dy, float dz) {
    const float n = sqrtf(dx * dx + dy * dy + dz * dz);
    return n > 0.01f ? part(-dz / n, r.camFrom, r.camFull) : 0.f;
}
inline float size(float radius) { return fminf(radius, 0.5f); }
inline uint32_t joaat(const char* s) {
    uint32_t h = 0;
    for (; *s; ++s) {
        char c = *s;
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        h += uint8_t(c); h += h << 10; h ^= h >> 6;
    }
    h += h << 3; h ^= h >> 11; h += h << 15;
    return h;
}

struct Fx { int handle = 0; uint32_t name = 0; int tries = 0; double next = 0; };
struct Wheel {
    V3 at;
    bool looked = false, known = false;
    Rule rule;
    Fx fx[2]; // rolling and slipping
};
struct State {
    int spots = -1; // -1 not looked for yet, 0 no wheel bones, 2 a bike, 4 a car
    V3 spot[4];
    Wheel wheel[4];
};
void update(game::Ent vehicle, State& state, V3 place, Quat turn, V3 velocity, const float* spin, bool playing);
void clear(State& state);
} // namespace dust
