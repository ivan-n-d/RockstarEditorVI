// The Photo Studio add-on's game-side picture features (build 111). Ported from
// RockstarEditorOriginal/RockstarEditorVI/studio/src/{white,boards,groups,sirens}.cpp onto our game:: API.
// Pure game-side hooks; the pose, the copies and the cloth feed are untouched (hair and cloth as before).
#include "photostudio.h"
#include "studio.h"
#include "objects.h"
#include "game.h"
#include "MinHook.h"
#include <intrin.h>
using namespace game;

namespace {
constexpr int kCount = 3;  // World, Streets, Vehicles
enum { World = 0, Streets = 1, Vehicles = 2 };
// kMaxProps comes from setup.h (via objects.h): 100, the same limit the Objects port uses
}

// ---- white: the missing white pixel -----------------------------------------------------------------------
namespace white {
constexpr uint32_t kCreate = 0x05204E60, kPack = 0x002E72C0, kDefault = 0x09F361D0, kSlots = 0x0A943AA8;
constexpr uint8_t kCreateIs[16]{0xE9, 0x4B, 0x70, 0x14, 0xFB, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC};
constexpr uint8_t kPackIs[16]{0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x58};
#pragma pack(push, 1)
struct Kind { uint16_t w = 1, h = 1, depth = 1; uint8_t dims = 1, format = 28 /*RGBA8*/, swizzle = 0xFF, flags = 0, mips = 1, rest[3]{}; };
#pragma pack(pop)
static_assert(sizeof(Kind) == 14);
struct Pixels { const void* data; uint64_t size; uint8_t rest[32]{}; };
using CreateFn = uint8_t* (*)(uint64_t name, const Kind*, int, int, const Pixels*, int, bool, const void*, uint64_t, uint64_t);
using PackFn = void (*)(const uint8_t* light, uint8_t* out);
static PackFn g_pack;
static std::atomic<uint32_t> g_from{~0u}, g_to{~0u};
static std::atomic<bool> g_on;
static uint8_t* g_pixel;
static bool g_ok;
static uint32_t slotOf(const uint8_t* texture) {
    __try {
        auto slots = *(const uint8_t**)(base + kSlots);
        auto res = texture ? *(const uint8_t**)(texture + 0x28) : nullptr;
        auto at = res ? *(const uint8_t**)(res + 0x18) : nullptr;
        if (!slots || at < slots || (at - slots) % 32 || (at - slots) / 32 > 0xFFFFF) return ~0u;
        return uint32_t((at - slots) / 32);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return ~0u; }
}
static uint8_t* create() {
    static const uint32_t pixel = ~0u;
    static const Kind kind;
    static const Pixels pixels{&pixel, 4};
    alignas(16) static const uint8_t none[16]{};
    __try {
        return ((CreateFn)(base + kCreate))(0x7C1D5B0E93A6F248, &kind, 0, 2, &pixels, 8, false, none, 0, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
static void hkPack(const uint8_t* light, uint8_t* out) {
    g_pack(light, out);
    if (!g_on.load(std::memory_order_relaxed)) return;
    auto slot = (uint32_t*)(out + 0x74);
    const uint32_t from = g_from.load(std::memory_order_relaxed);
    for (int i = 0; i < 2; i++) if (slot[i] == from) slot[i] = g_to.load(std::memory_order_relaxed);
}
bool install() {
    uint8_t a[16], b[16];
    if (!safeRead(base + kCreate, a, 16) || memcmp(a, kCreateIs, 16) || !safeRead(base + kPack, b, 16) || memcmp(b, kPackIs, 16)) {
        logf("white: not the game version known, left alone");
        return false;
    }
    g_ok = MH_CreateHook(base + kPack, &hkPack, (void**)&g_pack) == MH_OK && MH_EnableHook(base + kPack) == MH_OK;
    if (!g_ok) logf("white: the game's lights can't be reached");
    return g_ok;
}
void apply() {
    static int waits;
    if (!g_ok) return;
    if (!g_pixel) {
        g_pixel = create();
        const uint32_t to = slotOf(g_pixel), from = slotOf(*(uint8_t**)(base + kDefault));
        g_ok = g_pixel && to != ~0u && from != ~0u && to != from;
        logf(g_ok ? "white: a pixel of our own, %u in place of %u" : "white: couldn't be made (%u, %u)", to, from);
        if (!g_ok) return;
        g_from = from; g_to = to;
        waits = 3;
    }
    if (waits && --waits) return;
    g_on = true;
}
void clear() { g_on = false; }
}  // namespace white

// ---- boards: the picture-board crash guard ----------------------------------------------------------------
namespace boards {
struct Board { uint32_t room, count; uint8_t** pictures; uint32_t nameRoom, names; uint64_t* name; };
static_assert(offsetof(Board, pictures) == 8 && offsetof(Board, names) == 0x14 && offsetof(Board, name) == 0x18);
constexpr uint32_t kStep = 0x00CFBF70;
struct Bytes { uint32_t rva; uint8_t b[16]; };
constexpr Bytes kKnown[] = {
    {kStep, {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x83, 0x79, 0x14, 0, 0x0F, 0x84, 0x4F}},
    {0x00CFC0F0, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x28}},
    {0x00CFC260, {0x44, 0x8B, 0x49, 0x04, 0x49, 0x89, 0xD0, 0x45, 0x85, 0xC9, 0x74, 0x73, 0x80, 0x79, 0x29, 0x01}},
    {0x04E34680, {0xB8, 0x11, 0x05, 0, 0, 0x48, 0x8D, 0x15, 0x24, 0xAD, 0xD8, 0x05, 0xC4, 0xE2, 0x78, 0xF7}},
    {0x050385B0, {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x89, 0xCF, 0xE8, 0xA1, 0, 0, 0, 0xB3}},
    {0x04E3EE00, {0x48, 0x8B, 0x05, 0xC1, 0xD4, 0xA8, 0x04, 0x48, 0x85, 0xC0, 0x0F, 0x94, 0xC2, 0x81, 0xE1, 0xFF}},
    {0x002E7220, {0x56, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x89, 0xD6, 0xE8, 0xC3, 0x08, 0xD5, 0xFF, 0x8B, 0x08, 0x48}},
};
template <class F> static F fn(uint32_t rva) { return (F)(base + rva); }
using Step = bool (*)(Board*, uint8_t*, void*, void*, void*, void*);
static Step g_step;
static SRWLOCK g_one = SRWLOCK_INIT;
static std::atomic<int> g_stale, g_caught;
static bool upToDate(const Board* b, const uint8_t* ent) {
    uint8_t* rec = fn<uint8_t* (*)(uint32_t)>(0x04E34680)(*(const uint32_t*)(ent + 0x9C));
    uint8_t* shape = rec ? *(uint8_t**)(rec + 0x10) : nullptr;
    if (!shape || !fn<bool (*)(void*)>(0x050385B0)(shape)) return false;
    const uint32_t set = *(uint32_t*)(shape + 0x48);
    if (!(set & 0x1FFFFFFF) || !fn<bool (*)(uint32_t)>(0x04E3EE00)(set)) return false;
    uint32_t n = 0;
    for (uint32_t i = 0; i < b->names; i++) {
        uint8_t* p = fn<uint8_t* (*)(uint32_t, uint64_t)>(0x002E7220)(set, b->name[i]);
        if (!p) continue;
        if (n >= b->count || b->pictures[n] != p || !*(uint8_t**)(p + 0x28)) return false;
        n++;
    }
    return n == b->count;
}
static bool guarded(Board* b, uint8_t* ent, void* c, void* d, void* e, void* f) {
    __try {
        if (b->names && b->count && !upToDate(b, ent)) { b->count = 0; g_stale++; }
        return g_step(b, ent, c, d, e, f);
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        g_caught++;
        return false;
    }
}
static bool hkStep(Board* b, uint8_t* ent, void* c, void* d, void* e, void* f) {
    AcquireSRWLockExclusive(&g_one);
    bool r = guarded(b, ent, c, d, e, f);
    ReleaseSRWLockExclusive(&g_one);
    return r;
}
bool install() {
    for (auto& k : kKnown) {
        uint8_t now[16];
        if (!safeRead(base + k.rva, now, 16) || memcmp(now, k.b, 16)) { logf("boards: the function at +0x%X is not the one known, no guard", k.rva); return false; }
    }
    bool ok = MH_CreateHook(base + kStep, (void*)&hkStep, (void**)&g_step) == MH_OK && MH_EnableHook(base + kStep) == MH_OK;
    logf(ok ? "boards: guarded" : "boards: could not be guarded");
    return ok;
}
void report() {
    static int stale, caught;
    static double next;
    if (nowSec() < next || (g_stale == stale && g_caught == caught)) return;
    next = nowSec() + 10;
    stale = g_stale; caught = g_caught;
    logf("boards: %d times a list of pictures was out of date and made anew, %d faults caught", stale, caught);
}
}  // namespace boards

// ---- groups: World / Street / Vehicle light dimming -------------------------------------------------------
namespace groups {
struct Place { uint32_t rva; uint8_t b[16]; };
constexpr Place kBrightness{0x00225B60, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0xA8}};
constexpr Place kDescribe{0x0013B5A0, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0xC8}};
constexpr Place kGlow{0x0509EB20, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0x98}};
constexpr Place kFar{0x035CCBE0, {0xC7, 0x05, 0xEA, 0x53, 0x3B, 0x05, 0x00, 0x00, 0x80, 0x3F, 0xC3, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC}};
constexpr uint32_t kCopiesAsk = 0x002A4D9C, kFarMap = 0x08981F9C, kFarVehicles = 0x08981FAC;
using BrightnessFn = uint64_t (*)(const uint8_t* light, float* out, uint64_t, uint64_t);
using DescribeFn = uint64_t (*)(const uint8_t* thing, const uint8_t* owner, void* out, float* brightness, void*, void*);
using GlowFn = uint64_t (*)(const uint8_t* thing, const void* light, uint8_t* out, uint64_t colour, float);
static BrightnessFn g_brightness;
static DescribeFn g_describe;
static GlowFn g_glow;
static void (*g_far)();
static std::atomic<float> g_scale[kCount] = {1, 1, 1};
static std::atomic<bool> g_on;
static std::atomic<const uint8_t*> g_own;
static std::atomic<const uint8_t*> g_kept[kMaxProps];
static std::atomic<int> g_keptCount;
static bool isStreet(const uint8_t* owner, const uint8_t* light) {
    if (owner[0x30] != 4) return false;
    auto model = *(const uint8_t* const*)(owner + 0x20);
    if (!model) return false;
    auto lo = (const float*)(model + 0x30), hi = (const float*)(model + 0x40);
    if (hi[2] < 4 || lo[2] < -1.5f || std::min(hi[0] - lo[0], hi[1] - lo[1]) > 2.5f) return false;
    if (!light) return true;
    float up = *(const float*)(light + 0x78) - *(const float*)(owner + 0x78);
    return up >= 3.5f && up >= hi[2] * .6f && up <= hi[2] + 1;
}
static bool isKept(const uint8_t* owner) {
    if (owner == g_own.load(std::memory_order_relaxed)) return true;
    for (int i = 0, n = g_keptCount.load(std::memory_order_relaxed); i < n; i++) if (g_kept[i].load(std::memory_order_relaxed) == owner) return true;
    return false;
}
static void scale(const uint8_t* owner, const uint8_t* light, float* brightness) {
    __try {
        int g = World;
        if (owner) g = isKept(owner) ? kCount : owner[0x30] == 2 ? Vehicles : isStreet(owner, light) ? Streets : World;
        if (g < kCount) *brightness *= g_scale[g].load(std::memory_order_relaxed);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
static bool on() { return g_on.load(std::memory_order_relaxed); }
static uint64_t hkBrightness(const uint8_t* light, float* out, uint64_t a, uint64_t b) {
    uint64_t r = g_brightness(light, out, a, b);
    if (on()) scale(*(const uint8_t* const*)(light + 0xE8), light, out);
    return r;
}
static uint64_t hkDescribe(const uint8_t* thing, const uint8_t* owner, void* out, float* brightness, void* a, void* b) {
    if (on() && (uintptr_t)_ReturnAddress() == (uintptr_t)base + kCopiesAsk) scale(owner, nullptr, brightness);
    return g_describe(thing, owner, out, brightness, a, b);
}
static uint64_t hkGlow(const uint8_t* thing, const void* light, uint8_t* out, uint64_t colour, float k) {
    uint64_t r = g_glow(thing, light, out, colour, k);
    if (on()) scale(*(const uint8_t* const*)(thing + 0x100), nullptr, (float*)(out + 0xC));
    return r;
}
static void hkFar() {
    g_far();
    if (!on()) return;
    *(float*)(base + kFarMap) *= g_scale[World];
    *(float*)(base + kFarVehicles) *= g_scale[Vehicles];
}
bool install() {
    auto hook = [](const Place& p, void* to, void** was) {
        uint8_t b[16];
        if (!safeRead(base + p.rva, b, 16) || memcmp(b, p.b, 16)) { logf("groups: the function at +0x%X is not the one known", p.rva); return false; }
        MH_STATUS st = MH_CreateHook(base + p.rva, to, was);
        if (st == MH_OK) st = MH_EnableHook(base + p.rva);
        if (st != MH_OK) logf("groups: +0x%X: %s", p.rva, MH_StatusToString(st));
        return st == MH_OK;
    };
    bool ok = hook(kBrightness, (void*)&hkBrightness, (void**)&g_brightness);
    ok &= hook(kDescribe, (void*)&hkDescribe, (void**)&g_describe);
    ok &= hook(kGlow, (void*)&hkGlow, (void**)&g_glow);
    ok &= hook(kFar, (void*)&hkFar, (void**)&g_far);
    if (ok) logf("groups: the world's lights can be dimmed");
    return ok;
}
void apply(float world, float streets, float vehicles, const void* own) {
    g_own = (const uint8_t*)own;
    g_scale[World] = world; g_scale[Streets] = streets; g_scale[Vehicles] = vehicles;
    g_on = world != 1 || streets != 1 || vehicles != 1;
}
void keep(const uint8_t* const* owners, int n) {
    for (int i = 0; i < n && i < kMaxProps; i++) g_kept[i] = owners[i];
    g_keptCount = n < kMaxProps ? n : kMaxProps;
}
void clear() { apply(1, 1, 1, nullptr); }
}  // namespace groups

// ---- sirens: police / ambulance / fire flashing lights ----------------------------------------------------
namespace sirens {
constexpr uint32_t kModes = 0x065462B0;  // the ways to flash, by name: none, then five
constexpr float kDrives = 5;             // metres
struct Car { uintptr_t ent = 0; Ent h; bool flashes = false, drives = false, on = false; };
static std::map<int, Car> g_cars;
static const Clip* g_clip;
static int g_mode = 0;  // 0 auto, 1 all, 2 none
void clear();  // defined below; apply calls it on a clip change
static Ent handleOf(uintptr_t e) { return game::handleIfAny(e); }  // mode 0: a pool walk must not create records (game.cpp's table-overflow trap)
static uint8_t* lightsOf(uintptr_t e) { __try { return ((uint8_t * (*)(uint32_t))(base + 0x4E9DBE0))(*(uint32_t*)(e + 0x9C)); } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; } }
static bool hasMode(const uint8_t* l, uint32_t mode) { __try { return ((bool (*)(uint32_t, uint64_t, uint32_t))(base + 0x3D1DDC0))(*(uint32_t*)(l + 0x6C), *(uint64_t*)(l + 0x70), mode); } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
static bool drives(const Clip& c, int track) {
    if (track < 0 || track >= (int)c.tracks.size()) return false;
    V3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f}, p;
    Quat q;
    for (int i = 0; i < 1200; i++) {
        if (!trackTarget(c, track, i * .5f, p, q)) continue;
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        if (length(hi - lo) > kDrives) return true;
    }
    return false;
}
static void set(Car& c, bool on) {
    if (on) { call(N::VEHICLE_ENGINE, c.h, true, true, false); call(N::VEHICLE_NO_DRIVER, c.h, true); call(N::SIREN_MUTED, c.h, true); }
    call(N::SIREN_SET_NAMED, c.h, on);
    if (!on) call(N::VEHICLE_ENGINE, c.h, false, true, false);
    c.on = on;
}
void apply(int mode, const Clip& c) {
    g_mode = mode;
    if (&c != g_clip) { clear(); g_clip = &c; }
    if (mode == 2) return;  // none
    scene::eachVehicle([&](int track, uintptr_t e) {
        auto [i, fresh] = g_cars.try_emplace(track);
        Car& cc = i->second;
        if (cc.ent != e) {
            const uint8_t* l = lightsOf(e);
            cc = {e, handleOf(e)};
            if (!l) { g_cars.erase(i); return; }
            cc.flashes = hasMode(l, ((uint32_t*)(base + kModes))[1]) && hasMode(l, ((uint32_t*)(base + kModes))[2]);
            cc.drives = cc.flashes && drives(c, track);
            if (cc.flashes && g_cfg.diagnostics) logf("sirens: vehicle %d has them, %s", track, cc.drives ? "drives" : "stands");
        }
        if (!cc.flashes || !cc.h) return;
        const bool want = mode == 1 || (mode == 0 && cc.drives);
        if (want ? !call<bool>(N::SIREN_ON, cc.h) : cc.on) set(cc, want);
    });
}
void clear() {
    for (auto& [t, c] : g_cars) if (c.on && c.h && call<bool>(N::ENTITY_EXISTS, c.h)) set(c, false);
    g_cars.clear();
    g_clip = nullptr;
}
}  // namespace sirens

// ---- the public surface -----------------------------------------------------------------------------------
namespace photostudio {
static float g_world = 1, g_streets = 1, g_vehicles = 1;
static int g_police = 0;
static bool g_installed = false;
bool install() {
    if (!known) return false;
    bool w = white::install();
    bool b = boards::install();
    bool g = groups::install();
    g_installed = w || b || g;  // sirens needs no hook of its own (natives + the engine's light component)
    logf("photo studio: white %d, boards %d, groups %d, sirens ready", (int)w, (int)b, (int)g);
    return g_installed;
}
void apply(const Clip& c, float t, const CamPose& cam) {
    white::apply();
    groups::apply(g_world, g_streets, g_vehicles, nullptr);
    const uint8_t* lamps[kMaxProps];  // build 111: the objects the user placed are never dimmed (they may be lamps)
    groups::keep(lamps, objects::lampOwners(lamps, kMaxProps));
    sirens::apply(g_police, c);
}
void clear() {
    white::clear();
    groups::clear();
    sirens::clear();
}
void report() { boards::report(); }
void setDim(float world, float streets, float vehicles) {
    g_world = std::clamp(world, 0.f, 1.f); g_streets = std::clamp(streets, 0.f, 1.f); g_vehicles = std::clamp(vehicles, 0.f, 1.f);
}
void setPolice(int mode) { g_police = std::clamp(mode, 0, 2); }
float dimWorld() { return g_world; } float dimStreets() { return g_streets; } float dimVehicles() { return g_vehicles; } int police() { return g_police; }
}  // namespace photostudio