// Direct wheel-component access (task 17), ported from Vice Editor by
// ttolerantss (MIT). Every guarded read/write is SEH-only; a fault disables
// the affected access for this run instead of risking the game.
#include "wheels.h"
#include "sites.h"

namespace wheels {
using game::Ent;
namespace {
constexpr size_t kComponentId = 0x9C, kWheelCount = 0x94, kWheelArray = 0x98, kWheelState = 0x1188, kWheelAngle = 0x1280,
                 kWheelRadius = 0x1290, kWheelWidth = 0x1298, kStateSpin = 0x14, kSpring = 0x1180, kSpringTravel = 0x30,
                 kSpringUp = 0x80, kTouching = 0xA0;
using VehicleFromHandleFn = uint8_t* (*)(const uint64_t* handle16);
using WheelsOfFn = uint8_t* (*)(uint32_t id);
VehicleFromHandleFn g_vehicleOf = nullptr;
WheelsOfFn g_wheelsOf = nullptr;
bool g_tried = false, g_off = false, g_noSprings = false;

bool ready() {
    if (g_tried) return g_vehicleOf && !g_off;
    if (!g_cfg.recordWheels && !g_cfg.spinWheels && !g_cfg.wheelDust) return false;
    g_tried = true;
    if (!game::siteOk(S_VEHICLE_FROM_HANDLE) || !game::siteOk(S_WHEELS_OF)) {
        logf("wheels: this game build differs from 1.0.2.1; wheels won't turn in clips");
        return false;
    }
    g_vehicleOf = game::fn<VehicleFromHandleFn>(S_VEHICLE_FROM_HANDLE.rva);
    g_wheelsOf = game::fn<WheelsOfFn>(S_WHEELS_OF.rva);
    return true;
}

struct Seen { int count = 0, set = 0; float radius = 0, angle = 0, spin = 0; };
// SEH only: no objects with destructors in here. -1 = fault.
int apply(const uint64_t* handle, float travel, float speed, Seen* seen) {
    __try {
        uint8_t* veh = g_vehicleOf(handle);
        if (!veh) return 0;
        uint8_t* w = g_wheelsOf(*reinterpret_cast<uint32_t*>(veh + kComponentId));
        if (!w) return 0;
        int n = *reinterpret_cast<int*>(w + kWheelCount);
        uint8_t** list = *reinterpret_cast<uint8_t***>(w + kWheelArray);
        if (n < 1 || n > 32 || !list) return 0;
        seen->count = n;
        for (int i = 0; i < n; ++i) {
            uint8_t* wheel = list[i];
            if (!wheel) continue;
            float r = *reinterpret_cast<float*>(wheel + kWheelRadius);
            float* angle = reinterpret_cast<float*>(wheel + kWheelAngle);
            if (!(r > 0.05f && r < 3.0f) || !(fabsf(*angle) < 3.2f)) continue;
            uint8_t* state = *reinterpret_cast<uint8_t**>(wheel + kWheelState);
            if (!seen->set) {
                seen->radius = r; seen->angle = *angle;
                if (state) seen->spin = *reinterpret_cast<float*>(state + kStateSpin);
            }
            *angle = remainderf(-travel / r, 6.28318531f);
            if (state) *reinterpret_cast<float*>(state + kStateSpin) = speed / r;
            ++seen->set;
        }
        return seen->set;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

// Reads (angle null) or writes each wheel. SEH only. -1 = fault.
int each(const uint64_t* handle, const float* angle, float* spin, float* outAngle) {
    __try {
        uint8_t* veh = g_vehicleOf(handle);
        if (!veh) return 0;
        uint8_t* w = g_wheelsOf(*reinterpret_cast<uint32_t*>(veh + kComponentId));
        if (!w) return 0;
        int n = *reinterpret_cast<int*>(w + kWheelCount), done = 0;
        uint8_t** list = *reinterpret_cast<uint8_t***>(w + kWheelArray);
        if (n < 1 || n > 32 || !list) return 0;
        for (int i = 0; i < n && i < kMaxWheels; ++i) {
            uint8_t* wheel = list[i];
            if (!wheel) continue;
            float r = *reinterpret_cast<float*>(wheel + kWheelRadius), *now = reinterpret_cast<float*>(wheel + kWheelAngle);
            if (!(r > 0.05f && r < 3.0f) || !(fabsf(*now) < 3.2f)) continue;
            uint8_t* state = *reinterpret_cast<uint8_t**>(wheel + kWheelState);
            if (!state) continue;
            float* s = reinterpret_cast<float*>(state + kStateSpin);
            if (angle) { *now = remainderf(angle[i], 6.28318531f); *s = spin[i]; }
            else { if (outAngle) outAngle[i] = *now; spin[i] = *s; }
            ++done;
        }
        return done;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

struct SpringSeen { int wheels = 0; float up = 0, travel = 0; int touching = 0; };
// Reads (want null) or writes. SEH only. -1 = fault.
int springs(const uint64_t* handle, const Springs* want, Springs* out, SpringSeen* seen) {
    __try {
        uint8_t* veh = g_vehicleOf(handle);
        uint8_t* w = veh ? g_wheelsOf(*reinterpret_cast<uint32_t*>(veh + kComponentId)) : nullptr;
        if (!w) return 0;
        int n = *reinterpret_cast<int*>(w + kWheelCount), done = 0;
        uint8_t** list = *reinterpret_cast<uint8_t***>(w + kWheelArray);
        if (n < 1 || n > 32 || !list) return 0;
        for (int i = 0; i < n && i < kMaxWheels; ++i) {
            uint8_t* wheel = list[i];
            uint8_t* spring = wheel ? *reinterpret_cast<uint8_t**>(wheel + kSpring) : nullptr;
            if (!spring) continue;
            const float travel = *reinterpret_cast<float*>(spring + kSpringTravel);
            float* up = reinterpret_cast<float*>(wheel + kSpringUp);
            if (!(travel > 0.f && travel < 2.f) || !(up[0] >= 0.f && up[0] < 2.f) || !(up[1] >= 0.f && up[1] < 2.f)) continue;
            if (!done) *seen = {n, up[0], travel, *reinterpret_cast<int*>(wheel + kTouching)};
            for (int k = 0; k < 2; ++k) {
                if (out) out->up[i][k] = up[k];
                if (want) up[k] = want->up[i][k] < travel ? want->up[i][k] : travel;
            }
            ++done;
        }
        return done;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

float sizeOf(const uint64_t* handle, size_t field) {
    __try {
        uint8_t* veh = g_vehicleOf(handle);
        uint8_t* w = veh ? g_wheelsOf(*reinterpret_cast<uint32_t*>(veh + kComponentId)) : nullptr;
        uint8_t** list = w && *reinterpret_cast<int*>(w + kWheelCount) > 0 ? *reinterpret_cast<uint8_t***>(w + kWheelArray) : nullptr;
        if (!list || !list[0]) return 0.f;
        const float r = *reinterpret_cast<float*>(list[0] + field);
        return r > 0.05f && r < 3.0f ? r : 0.f;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0.f; }
}

int eachOf(Ent vehicle, const float* angle, float* spin, float* outAngle) {
    if (!vehicle || !ready()) return 0;
    const uint64_t handle[2] = {vehicle.a, vehicle.b};
    int r = each(handle, angle, spin, outAngle);
    if (r < 0) {
        g_off = true;
        logf("wheels: reading a car's wheels faulted; turned off for this run");
        return 0;
    }
    return r;
}
int springsOf(Ent vehicle, const Springs* want, Springs* out, SpringSeen* seen) {
    if (!vehicle || g_noSprings || !ready()) return 0;
    const uint64_t handle[2] = {vehicle.a, vehicle.b};
    int r = springs(handle, want, out, seen);
    if (r < 0) {
        g_noSprings = true;
        logf("wheels: reading a car's suspension faulted; left alone for this run");
    }
    return r;
}
} // namespace

int read(Ent vehicle, float angle[kMaxWheels], float spin[kMaxWheels]) {
    for (int i = 0; i < kMaxWheels; ++i) angle[i] = spin[i] = 0.f;
    return eachOf(vehicle, nullptr, spin, angle);
}
float radius(Ent vehicle) {
    if (!vehicle || !ready()) return 0.f;
    const uint64_t handle[2] = {vehicle.a, vehicle.b};
    return sizeOf(handle, kWheelRadius);
}
float width(Ent vehicle) {
    float w = 0.f;
    if (vehicle && ready()) {
        const uint64_t handle[2] = {vehicle.a, vehicle.b};
        w = sizeOf(handle, kWheelWidth);
    }
    return w > 0.05f && w < 0.8f ? w : 0.25f;
}
bool setEach(Ent vehicle, const float angle[kMaxWheels], const float spin[kMaxWheels]) {
    if (!g_cfg.spinWheels) return false;
    float s[kMaxWheels];
    for (int i = 0; i < kMaxWheels; ++i) s[i] = spin[i];
    return eachOf(vehicle, angle, s, nullptr) > 0;
}
bool set(Ent vehicle, float travel, float speed) {
    if (!g_cfg.spinWheels || !vehicle || !ready()) return false;
    const uint64_t handle[2] = {vehicle.a, vehicle.b};
    Seen s;
    int r = apply(handle, travel, speed, &s);
    if (r < 0) {
        g_off = true;
        logf("wheels: reading a car's wheels faulted; turned off for this run");
        return false;
    }
    static ULONGLONG s_next = 0;
    if (fabsf(speed) > 1.f && GetTickCount64() >= s_next) {
        s_next = GetTickCount64() + 5000;
        logf("wheels: set %d of %d, radius %.2f, travel %.1f m, speed %.1f m/s (was angle %.2f, spin %.1f)", s.set, s.count,
             s.radius, travel, speed, s.angle, s.spin);
    }
    return r > 0;
}
bool readSprings(Ent vehicle, Springs& out) {
    SpringSeen s;
    if (springsOf(vehicle, nullptr, &out, &s) <= 0) return false;
    static ULONGLONG s_next = 0;
    if (GetTickCount64() >= s_next) {
        s_next = GetTickCount64() + 10000;
        logf("wheels: recording; the first is up %.3f of %.3f m, touching %d", s.up, s.travel, s.touching);
    }
    return true;
}
bool setSprings(Ent vehicle, const Springs* want) {
    if (!g_cfg.spinWheels) return false;
    SpringSeen s;
    static float s_last = -1.f;
    if (springsOf(vehicle, want, nullptr, &s) <= 0) return false;
    static ULONGLONG s_next = 0;
    if (GetTickCount64() >= s_next) {
        s_next = GetTickCount64() + 5000;
        logf("wheels: replaying; the first was up %.3f of %.3f m, touching %d; we last set %.3f, now %.3f", s.up, s.travel,
             s.touching, s_last, want ? want->up[0][0] : -1.f);
    }
    s_last = want ? want->up[0][0] : -1.f;
    return true;
}
float steeringAngle(Ent vehicle) { return vehicle ? game::call<float>(0x44C7D18B3358FD04ull, vehicle) : 0.f; }
bool steer(Ent vehicle, float value) {
    if (!g_cfg.spinWheels || !vehicle) return false;
    game::call<void>(0x1611B03C7B2551EEull, vehicle, value);
    return true;
}
} // namespace wheels
