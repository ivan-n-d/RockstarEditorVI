// Explosions: recorded from the engine's own "add an explosion" (the executable, build 1.0.2.1: game+0x1C581A0, called from 21 places,
// among them the cores of ADD_EXPLOSION, ADD_OWNED_EXPLOSION and ADD_EXPLOSION_WITH_USER_VFX, and by projectiles and vehicles), and made
// again on playback by ADD_EXPLOSION. The engine's record of one (0x140 bytes; the way ADD_EXPLOSION's core fills it, game+0x593BE00 and
// the first part game+0x1C58060): the type at +0x00, the place at +0x10, the radius at +0x3C, another distance at +0x48, two flags at
// +0x54 and +0x55. ADD_EXPLOSION(place, type, radius, flag, flag, distance) fills the same for a new one.
#include "studio.h"
#include "sites.h"
#include "MinHook.h"
#include <mutex>

namespace fx {
using namespace game;

using Add = uint64_t (__fastcall*)(void*, uint8_t, uint32_t);
static Add g_orig = nullptr;
static std::mutex g_mutex;
static std::vector<Caught> g_caught;  // of this moment: the recorder takes them each tick
static bool g_want = false;           // the recorder is on
static std::atomic<uint32_t> g_seen{0};

static bool readRecord(Caught& c, const void* params, uint32_t owner) {  // apart, under a guard: nothing here may stop the game
    __try {
        c.t = nowSec();
        memcpy(&c.type, (const uint8_t*)params, 4);
        memcpy(&c.p, (const uint8_t*)params + 0x10, 12);
        memcpy(&c.radius, (const uint8_t*)params + 0x3C, 4);
        memcpy(&c.reach, (const uint8_t*)params + 0x48, 4);
        c.a = ((const uint8_t*)params)[0x54];
        c.b = ((const uint8_t*)params)[0x55];
        c.flag137 = ((const uint8_t*)params)[0x137];
        c.owner = owner;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
static void __fastcall hkAdd(void* params, uint8_t a, uint32_t b) {
    Caught c{};
    bool got = readRecord(c, params, b);  // under its own guard, with no lock held
    {
        std::lock_guard<std::mutex> l(g_mutex);
        if (got && g_want && g_caught.size() < 4096) g_caught.push_back(c);
    }
    g_seen.fetch_add(1, std::memory_order_relaxed);
    static std::atomic<double> lastLog{0};  // each one in the log, recording or not: what the engine adds, and from where
    double last = lastLog.load(std::memory_order_relaxed);
    if (got && c.t - last > 0.2 && lastLog.compare_exchange_strong(last, c.t))
        logf("explosion seen: kind %d at %.1f %.1f %.1f, radius %.1f, reach %.1f, flags %u %u (+0x137: %u, the call's third: %u), %s", c.type, c.p.x, c.p.y, c.p.z, c.radius, c.reach,
             c.a, c.b, c.flag137, c.owner, g_want ? "kept for the recording" : "not recording");
    g_orig(params, a, b);  // its result in rax goes back as it came
}

bool install() {  // the worker thread that bound the natives
    if (!siteOk(S_EXPLOSION_ADD)) { logf("explosions: the engine's add is not that of build 1.0.2.1: none are recorded"); return false; }
    void* t = base + S_EXPLOSION_ADD.rva;
    MH_STATUS s = MH_CreateHook(t, (void*)&hkAdd, (void**)&g_orig);
    if (s == MH_OK) s = MH_EnableHook(t);
    logf("explosion hook: %s", MH_StatusToString(s));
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
uint32_t seen() { return g_seen.load(std::memory_order_relaxed); }

// What is exploding now, by the game's own list: read in the executable (build 1.0.2.1) in the core of IS_EXPLOSION_IN_SPHERE,
// game+0x25499C0, which goes through the 32 places at game+0x7645500 under the manager's lock; each a pointer to an explosion, its
// kind at +0x00 and its place at +0x60. Every explosion is in it, whatever way it was made: a grenade's never came through the hook
// (seen in game, 2026-12-22: a car's did). Read without the lock, each guarded.
static bool readListed(Caught& c, const void* explosion) {
    __try {
        c.t = nowSec();
        memcpy(&c.type, (const uint8_t*)explosion, 4);
        memcpy(&c.p, (const uint8_t*)explosion + 0x60, 12);
        c.radius = 1.f;  // as the game's own scripts ask for one: ADD_EXPLOSION(place, kind, 1.0, true, true, -1.0)
        c.a = 1;  // as the ones were that showed: the second flag 0 (with it 1 none was seen: eight kinds by hand, a grenade's on playback)
        c.b = 0;
        c.reach = -1.f;
        c.listed = true;
        return c.type >= 0 && finite3(c.p);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void watch(std::vector<Caught>& out) {
    static int known = -1;
    if (known < 0) known = siteOk(S_EXPLOSION_LIST);
    if (!known) return;
    static uintptr_t was[kExplosions] = {};
    for (int i = 0; i < kExplosions; i++) {
        uintptr_t p = 0;
        if (!safeRead((void*)((uintptr_t)base + 0x7645500 + 8 * i), &p, 8)) p = 0;
        if (p && p != was[i] && out.size() < 4096) {
            Caught c{};
            if (readListed(c, (const void*)p)) out.push_back(c);
        }
        was[i] = p;
    }
}
}  // namespace fx
