// What lies under a tyre (Vice Editor by ttolerantss, MIT), build 1.0.2.1.
// Only reads the game's material, tyre and vfxwheelinfo records.
#include "dust.h"
#include "sites.h"
#include "wheels.h"
#include <unordered_map>

namespace ground {
using game::Ent;
namespace {
struct Func { uint32_t rva; const Site* site; };
constexpr Func kLooksOf{0x0525A3B0, &S_GROUND_LOOKS}, kEffectsOf{0x00959CB0, &S_GROUND_EFFECTS},
               kTireOf{0x0049B830, &S_GROUND_TIRE}, kRecordFor{0x0032AB30, &S_GROUND_RECORD},
               kWetness{0x050CD320, &S_GROUND_WETNESS};
constexpr uint64_t kMaterialsRva = 0x0A9B33C0u; // -> count +0x18, stride +0x1C, entries +0x20
constexpr size_t kMaterialName = 0x18, kMaterialGroup = 0x40, kLooksEffects = 0x14;
constexpr int kDry = 0, kWet = 2; // 1 and 3: on the rim
using PtrOfPtr = uint8_t* (*)(const void*);
using PtrOfKey = uint8_t* (*)(uint32_t);
using RecordFor = uint8_t* (*)(uint32_t tire, int state, uint32_t group);
using FloatOf = float (*)();
uintptr_t g_base = 0;
bool g_tried = false, g_off = false;
std::unordered_map<uint32_t, uint32_t> g_groups;

// SEH only. The i-th material's name (hashed) and group. 1, 0 = no such entry, -1 = fault.
int materialAt(uint32_t i, uint32_t* count, uint32_t* name, uint32_t* group) {
    __try {
        const uint8_t* t = *reinterpret_cast<uint8_t**>(g_base + kMaterialsRva);
        if (!t) return 0;
        const uint32_t n = *reinterpret_cast<const uint32_t*>(t + 0x18), stride = *reinterpret_cast<const uint32_t*>(t + 0x1C);
        const uint8_t* all = *reinterpret_cast<uint8_t* const*>(t + 0x20);
        if (!all || n > 4096 || stride < kMaterialGroup + 4 || stride > 4096) return 0;
        *count = n;
        if (i >= n) return 0;
        const uint8_t* e = all + size_t(stride) * i;
        const char* s = *reinterpret_cast<const char* const*>(e + kMaterialName);
        *name = s && *s ? dust::joaat(s) : 0;
        *group = *reinterpret_cast<const uint32_t*>(e + kMaterialGroup);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

bool ready() {
    if (g_tried) return g_base && !g_off;
    if (!g_cfg.wheelDust) return false;
    g_tried = true;
    if (!game::siteOk(S_VEHICLE_FROM_HANDLE))
        return false;
    for (const Func* f : {&kLooksOf, &kEffectsOf, &kTireOf, &kRecordFor, &kWetness})
        if (!game::siteOk(*f->site)) {
            logf("dust: this game build differs from 1.0.2.1 at %X; tires throw up no dust in clips", f->rva);
            return false;
        }
    g_base = reinterpret_cast<uintptr_t>(game::base);
    uint32_t count = 1, name = 0, group = 0;
    for (uint32_t i = 0; i < count; ++i) {
        int r = materialAt(i, &count, &name, &group);
        if (r < 0) { g_off = true; break; }
        if (r == 0) break;
        if (name) g_groups[name] = group;
    }
    if (g_groups.empty()) g_off = true;
    logf("dust: %zu ground materials known%s", g_groups.size(), g_off ? "; can't be read, no dust in clips" : "");
    return !g_off;
}

struct Tire { uint32_t kind = 0; float range = 1.f, slip = 1.f, roll = 1.f; };
// SEH only. 1, 0 = the model has none, -1 = fault.
int tireOf(const uint64_t* handle, Tire* out) {
    __try {
        const uint8_t* veh = reinterpret_cast<PtrOfPtr>(g_base + S_VEHICLE_FROM_HANDLE.rva)(handle);
        const uint8_t* looks = veh ? reinterpret_cast<PtrOfPtr>(g_base + kLooksOf.rva)(veh) : nullptr;
        const uint8_t* fx = looks ? reinterpret_cast<PtrOfKey>(g_base + kEffectsOf.rva)(*reinterpret_cast<const uint32_t*>(looks + kLooksEffects)) : nullptr;
        const uint8_t* tire = fx ? reinterpret_cast<PtrOfKey>(g_base + kTireOf.rva)(*reinterpret_cast<const uint32_t*>(fx)) : nullptr;
        if (!tire) return 0;
        out->kind = *reinterpret_cast<const uint32_t*>(tire);
        out->range = *reinterpret_cast<const float*>(tire + 0x04);
        out->slip = *reinterpret_cast<const float*>(tire + 0x08);
        out->roll = *reinterpret_cast<const float*>(tire + 0x0C);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
int recordOf(uint32_t tire, int state, uint32_t group, uint8_t* out) {
    __try {
        const uint8_t* r = reinterpret_cast<RecordFor>(g_base + kRecordFor.rva)(tire, state, group);
        if (!r) return 0;
        memcpy(out, r, dust::kRecord);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
float wetness() {
    __try { return reinterpret_cast<FloatOf>(g_base + kWetness.rva)(); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1.f; }
}
void fault(const char* what) {
    g_off = true;
    logf("dust: reading %s faulted; no more dust for this run", what);
}
} // namespace

bool wet() {
    if (!ready()) return false;
    static ULONGLONG s_next = 0;
    static bool s_wet = false;
    if (GetTickCount64() < s_next) return s_wet;
    s_next = GetTickCount64() + 500;
    float w = wetness();
    if (w < 0.f) { fault("the weather"); return false; }
    if ((w > 0.5f) != s_wet) logf("dust: roads %s (%.2f)", w > 0.5f ? "wet" : "dry", w);
    return s_wet = w > 0.5f;
}

bool under(Ent vehicle, V3 at, dust::Rule& out, uint32_t& material) {
    material = 0;
    if (!vehicle || !ready()) return false;
    alignas(16) uint64_t gz[2] = {}, mat[2] = {}, flags[2] = {};
    if (!game::call<bool>(N::GROUND_MATERIAL, at, true, false, (void*)gz, (void*)mat, (void*)flags)) return false;
    float z = 0.f;
    memcpy(&z, gz, 4); memcpy(&material, mat, 4);
    if (!material || at.z - z > 1.5f) return false; // in the air
    const uint64_t model = game::call<uint64_t>(N::GET_ENTITY_MODEL, vehicle);
    static std::unordered_map<uint64_t, Tire> s_tires;
    auto t = s_tires.find(model);
    if (t == s_tires.end()) {
        Tire n;
        const uint64_t handle[2] = {vehicle.a, vehicle.b};
        if (tireOf(handle, &n) < 0) { fault("a car's tires"); return false; }
        for (float* v : {&n.range, &n.slip, &n.roll}) if (!(*v > 0.f && *v <= 100.f)) *v = 1.f;
        t = s_tires.emplace(model, n).first;
    }
    if (!t->second.kind) return false;
    auto g = g_groups.find(material);
    if (g == g_groups.end()) {
        static int s_logged = 0;
        if (s_logged++ < 5) logf("dust: ground %08X isn't in the game's list", material);
        return false;
    }
    bool rain = wet();
    struct Known { bool ok; dust::Rule r; };
    static std::unordered_map<uint64_t, Known> s_known;
    uint64_t key = (uint64_t(t->second.kind) << 32) ^ (uint64_t(g->second) << 1) ^ uint64_t(rain);
    auto k = s_known.find(key);
    if (k == s_known.end()) {
        uint8_t raw[dust::kRecord];
        Known n{false, {}};
        int r = recordOf(t->second.kind, rain ? kWet : kDry, g->second, raw);
        if (r < 0) { fault("the ground's effects"); return false; }
        n.ok = r == 1 && dust::parse(raw, n.r);
        if (n.ok) {
            n.r.slipRange *= t->second.range; n.r.rollRange *= t->second.range;
            n.r.slipFrom /= t->second.slip; n.r.slipFull /= t->second.slip;
            n.r.rollFrom /= t->second.roll; n.r.rollFull /= t->second.roll;
        }
        logf("dust: ground %08X group %u tire %08X %s: %s, rolling %08X from %.1f m/s, slipping %08X from %.1f m/s, burnout %08X",
             material, g->second, t->second.kind, rain ? "wet" : "dry", n.ok ? "known" : r == 0 ? "nothing" : "not as expected",
             n.r.roll, n.r.rollFrom, n.r.slip, n.r.slipFrom, n.r.burn);
        k = s_known.emplace(key, n).first;
    }
    out = k->second.r;
    return k->second.ok;
}
} // namespace ground
