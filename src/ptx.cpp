// Particle effects (blood, impacts, muzzle flashes, fire, smoke; research\ptfx.md): every effect the engine starts, by whatever way
// (scripts' natives, weapons, impacts, explosions), ends in one function of the title image, "start this rule" (build 1.0.2.1:
// game+0xB6C9D0, called from 217 places), which is hooked here. The rule it is given (0x10A0 bytes) holds what is needed to make the
// effect again: the effect's definition (the hash of its name at +0x230, its class at +0x50), its place and turn in the world
// (+0x210.., made inside the start), the scale (+0x35C), the seed (+0x2A0), and what it is on (+0x400: 1 an entity, 2 a place; the
// entity's id at +0x424). While a recording runs each one that starts is copied; the recorder keeps those near the camera as the clip's
// effects (FxKey), and on playback scene.cpp starts them again by the natives.
#include "studio.h"
#include "sites.h"
#include "MinHook.h"
#include <bit>
#include <mutex>
#include <unordered_map>

namespace ptx {
using namespace game;

using Start = void (__fastcall*)(void*);
static Start g_orig = nullptr;
static std::mutex g_mutex;
static std::vector<Caught> g_caught;  // of this moment: the recorder takes them each tick
static bool g_want = false;           // the recorder is on
static std::atomic<uint32_t> g_seen{0};
static std::atomic<bool> g_log{false};

// The engine's pool of rules: the objects at game+0xA92EA38 (511 of 0x10A0 bytes) and its header at game+0xA92EA20, with the map of
// each place's generation (u16) at +0 and the bitmap of the places taken at +0x440 (read in the executable in 0x4E98420 and 0x7B8090).
constexpr uint32_t kObjects = 0xA92EA38, kHeader = 0xA92EA20, kRule = 0x10A0;
constexpr uint32_t kRules = 511;
// The assets of effects that are loaded: 4 x 64 places, "registered" at game+0x7BBBC00 less "unregistered" at game+0x7BBBC20, the
// hash of each one's name at game+0x7BBBC40 (+8, 4 bytes a place), the asset at game+0x7BBC048 (+8, 8 bytes a place); an asset's
// +0x28 is its list of effects: the sorted names at +0x20, how many (u16) at +0x28, the definitions at +0x30 (0x2983BD0, 0x55B39D0).
constexpr uint32_t kRegistered = 0x7BBBC00, kUnregistered = 0x7BBBC20, kNames = 0x7BBBC40, kAssets = 0x7BBC048;

template <class T> static T peek(uintptr_t p, T none) { T v; return safeRead((void*)p, &v, sizeof v) ? v : none; }

static bool copy(Caught& c, void* rule) {  // apart, under a guard: nothing here may stop the game
    __try {
        uintptr_t r = (uintptr_t)rule;
        c.t = nowSec();
        c.rule = r;
        uintptr_t objs = rd<uintptr_t>((uintptr_t)base + kObjects);
        if (objs && r >= objs && r < objs + kRule * kRules && (r - objs) % kRule == 0) {
            uintptr_t hdr = rd<uintptr_t>((uintptr_t)base + kHeader);
            uint32_t i = uint32_t((r - objs) / kRule);
            c.slot = (uint16_t)i;
            if (hdr) c.gen = rd<uint16_t>(hdr + 2 * i);
        }
        c.def = rd<uintptr_t>(r);
        if (!c.def) return false;
        c.effect = rd<uint32_t>(c.def + 0x230);
        c.cls = rd<int32_t>(c.def + 0x50);
        memcpy(c.m, (const void*)(r + 0x210), 12);
        memcpy(c.m + 3, (const void*)(r + 0x220), 12);
        memcpy(c.m + 6, (const void*)(r + 0x230), 12);
        memcpy(&c.p, (const void*)(r + 0x240), 12);
        c.scale = rd<float>(r + 0x35C);
        c.axis = rd<uint8_t>(r + 0x388);
        c.attached = rd<uint8_t>(r + 0x400);
        c.entity = rd<uint32_t>(r + 0x424);
        c.seed = rd<uint32_t>(r + 0x2A0);
        if (!c.effect || !finite3(c.p) || !std::isfinite(c.scale)) return false;
        for (float v : c.m) if (!std::isfinite(v)) return false;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
static void __fastcall hkStart(void* rule) {
    g_orig(rule);  // first: only once it has run is the rule complete (the place in the world is made in it)
    Caught c{};
    bool got = copy(c, rule);  // under its own guard, with no lock held
    g_seen.fetch_add(1, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> l(g_mutex);
        if (got && g_want && g_caught.size() < 8192) g_caught.push_back(c);
    }
    static std::atomic<double> lastLog{0};  // told in the log by the dev command "ptx", at most 20 a second: what the engine starts
    double last = lastLog.load(std::memory_order_relaxed);
    if (got && g_log.load(std::memory_order_relaxed) && c.t - last > 0.05 && lastLog.compare_exchange_strong(last, c.t))
        logf("effect %08X (class %d) starts at %.1f %.1f %.1f, scale %.2f, %s, seed %u, %s", c.effect, c.cls, c.p.x, c.p.y, c.p.z, c.scale,
             c.attached == 1 ? "on an entity" : c.attached == 2 ? "at a place" : "on nothing in particular", c.seed, g_want ? "kept for the recording" : "not recording");
}

bool install() {  // the worker thread that bound the natives
    if (!siteOk(S_PTFX_START)) { logf("effects: the engine's start is not that of build 1.0.2.1: none are recorded"); return false; }
    void* t = base + S_PTFX_START.rva;
    MH_STATUS s = MH_CreateHook(t, (void*)&hkStart, (void**)&g_orig);
    if (s == MH_OK) s = MH_EnableHook(t);
    logf("effect hook: %s", MH_StatusToString(s));
    return s == MH_OK;
}
void record(bool on) {
    std::lock_guard<std::mutex> l(g_mutex);
    g_want = on;
    g_caught.clear();
}
void take(std::vector<Caught>& out) {
    std::lock_guard<std::mutex> l(g_mutex);
    out.insert(out.end(), g_caught.begin(), g_caught.end());
    g_caught.clear();
}
void logging(bool on) {
    g_log = on;
    logf("effects are %s told as they start (%u went through the hook since the game started)", on ? "" : "not", seen());
}

// Whether the engine still has that rule: the place is taken, by the generation it was made in, and holds the same effect still. A rule
// of a place the mod could not tell (slot 0xFFFF) is taken as living: better one made again that stays than one cut off.
bool alive(const Caught& c) {
    if (!c.rule) return false;
    if (c.slot == 0xFFFF) return true;
    uintptr_t objs = peek<uintptr_t>((uintptr_t)base + kObjects, 0), hdr = peek<uintptr_t>((uintptr_t)base + kHeader, 0);
    if (!objs || !hdr || c.rule < objs || (c.rule - objs) % kRule) return true;
    uint32_t i = uint32_t((c.rule - objs) / kRule);
    if (i >= kRules || i != c.slot) return true;
    uint64_t taken = peek<uint64_t>(hdr + 0x440 + 8 * (i >> 6), 0);
    if (!(taken >> (i & 63) & 1) || peek<uint16_t>(hdr + 2 * i, 0) != c.gen) return false;
    return peek<uintptr_t>(c.rule, 0) == c.def;
}

// Every asset loaded, with its effects' definitions. Each read apart: the list may change while it is walked. The two arrays are
// the engine's own, at those addresses (0x2983BD0 reads them as `mov rax, [r8 + place*8 + 8]` with r8 the address itself).
template <class F> static void walk(F f) {
    uintptr_t objs = (uintptr_t)base + kAssets, names = (uintptr_t)base + kNames;
    if (!objs || !names) return;
    for (uint32_t q = 0; q < 4; q++) {
        uint64_t on = peek<uint64_t>((uintptr_t)base + kRegistered + 8 * q, 0) & ~peek<uint64_t>((uintptr_t)base + kUnregistered + 8 * q, 0);
        while (on) {
            uint32_t slot = 64 * q + std::countr_zero(on);
            on &= on - 1;
            uint32_t hash = peek<uint32_t>(names + 8 + 4 * slot, 0);
            uintptr_t asset = peek<uintptr_t>(objs + 8 + 8 * slot, 0), list = asset ? peek<uintptr_t>(asset + 0x28, 0) : 0;
            if (!hash || !list) continue;
            uint32_t n = peek<uint16_t>(list + 0x28, 0);
            uintptr_t defs = peek<uintptr_t>(list + 0x30, 0);
            if (defs) f(slot, hash, defs, std::min(n, 8192u));
        }
    }
}

static std::unordered_map<uintptr_t, std::pair<uint32_t, uint32_t>> g_assets;  // definition -> (its name, its asset): of those loaded when it was made
static double g_assetsAt = -1e9;
uint32_t assetOf(uintptr_t def, uint32_t effect) {  // the tick thread
    if (!def) return 0;
    auto it = g_assets.find(def);
    if (it != g_assets.end() && it->second.first == effect) return it->second.second;
    if (nowSec() - g_assetsAt < 1.0) return 0;  // not among those loaded when the list was made: asked again in a second (assets come and go)
    g_assetsAt = nowSec();
    g_assets.clear();
    walk([&](uint32_t, uint32_t hash, uintptr_t defs, uint32_t n) {
        for (uint32_t k = 0; k < n; k++) {
            uintptr_t d = peek<uintptr_t>(defs + 8 * k, 0);
            uint32_t name = d ? peek<uint32_t>(d + 0x230, 0) : 0;
            if (d && name) g_assets.emplace(d, std::pair<uint32_t, uint32_t>{name, hash});
        }
    });
    it = g_assets.find(def);
    return it != g_assets.end() && it->second.first == effect ? it->second.second : 0;
}

void list() {  // the dev command "ptxlist"
    uint32_t assets = 0, effects = 0;
    walk([&](uint32_t slot, uint32_t hash, uintptr_t, uint32_t n) {
        assets++;
        effects += n;
        logf("effect asset %3u: %08X, %u effects", slot, hash, n);
    });
    logf("effects' assets loaded: %u, with %u effects between them; %u effects went through the hook since the game started", assets, effects, seen());
}

void one(uint32_t effect, uint32_t asset) {  // the dev command "ptxone": as playback does it, 8 m before the camera
    V3 cp = call<V3>(N::FINAL_CAM_COORD), cr = call<V3>(N::FINAL_CAM_ROT, 2);
    V3 p = cp + rotate(quatFromEuler(cr), {0, 1, 0}) * 8.f;
    if (asset) {
        bool loaded = call<bool>(N::PTF_ASSET_LOADED, asset);
        call(N::PTF_ASSET_REQUEST, asset);
        logf("effect asset %08X: %s", asset, loaded ? "loaded" : "not loaded, asked for");
        if (!loaded) return;
        call(N::PTF_USE_ASSET, asset);  // for the next start only
    }
    uint32_t use = asset ? asset : kAnyAsset;  // a name that is not zero is all the start needs of it
    if (!asset) call(N::PTF_USE_ASSET, use);
    int h = call<int>(N::PTF_AT_PLACE_KEYED, effect, p, V3{}, 1.f, false, false, false, 0, 0);
    logf("effect %08X: the keyed family's handle %d (%s)", effect, h, h > 0 && call<bool>(N::PTF_EXISTS, h) ? "the game has it" : "none given: not of that family, or not found");
    static std::vector<int> tried;  // the command's handles: the oldest let go of after eight, and told whether the game still had it
    if (h > 0) {
        tried.push_back(h);
        if (tried.size() > 8) {
            int old = tried.front();
            tried.erase(tried.begin());
            logf("the oldest handle of the command (%d): the game %s; let go of it", old, call<bool>(N::PTF_EXISTS, old) ? "still has it" : "has let go of it by itself");
            call(N::PTF_REMOVE, old, false);
        }
    }
    call(N::PTF_USE_ASSET, use);
    call(N::PTF_AT_PLACE, effect, p, V3{}, 1.f, false, false, false, 0, 0);
    logf("effect %08X asked for 8 m before the camera by the other family too (the one it is not of refuses it)", effect);
}
uint32_t seen() { return g_seen.load(std::memory_order_relaxed); }

// The dev command "ptxeuler": the natives that start an effect take three angles, and what the engine makes of them was not
// read off the function (it works in lanes). So it is asked: with one angle at a time, then with all three, on a buffer of
// zeros large enough for a rule. The log has the three rows each time: which axis each angle turns about, and in what order
// the turns are multiplied, is read off them; a recorded turn (FxKey::m) is given back as angles in that order.
static bool callTurn(void* rule, float* angles) {
    __try {
        fn<void (*)(void*, float*)>(S_PTFX_TURN.rva)(rule, angles);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void turnProbe() {
    if (!siteOk(S_PTFX_TURN)) return;
    static alignas(16) uint8_t rule[0x240];
    static alignas(16) float angles[4];
    auto one = [&](float x, float y, float z) {
        memset(rule, 0, sizeof rule);
        angles[0] = x, angles[1] = y, angles[2] = z, angles[3] = 0;
        if (!callTurn(rule, angles)) { logf("turn probe: the engine's function faulted"); return; }
        const float* m = (const float*)(rule + 0x1D0);
        logf("turn probe, angles (%.2f %.2f %.2f): rows %.3f %.3f %.3f | %.3f %.3f %.3f | %.3f %.3f %.3f ; at +0x200: %.3f %.3f %.3f %.3f", x, y, z, m[0], m[1], m[2], m[4], m[5], m[6], m[8], m[9], m[10], m[12], m[13], m[14], m[15]);
    };
    const float a = 0.6f;
    one(0, 0, 0);
    one(a, 0, 0);
    one(0, a, 0);
    one(0, 0, a);
    one(a, 0.3f, 0);
    one(a, 0, 0.3f);
    one(0, a, 0.3f);
    one(a, -0.4f, 0.9f);
}
}  // namespace ptx
