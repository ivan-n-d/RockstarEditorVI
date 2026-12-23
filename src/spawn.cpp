// Making peds, vehicles and objects the way the game's scripts do: an asynchronous create native gives a task object, and
// the entity is in it some frames later. (The engine's direct creators make entities that exist and move but are never drawn.)
// How the task, its type token and its handle work was found by ViceHook and ScriptHook VI (docs/SPAWNING.md), the object's
// cells and task type too; looking for the game's TLS slot instead of assuming one comes from Kerosene.
#include <intrin.h>
#include "game.h"
#include "sites.h"

namespace game {
std::atomic<int> spawnLate{0};  // create tasks that did not finish
namespace {
constexpr uint64_t PED_TASK = 0x50C400F33D4A0D55, VEH_TASK = 0xB160382E3F59FF92, OBJ_TASK = 0x5A67CA801EB43EC7, CREATE_PED = 0x84FAC91ED5FE7B56, CREATE_VEH = 0xE964952958DEF7B3,
    CREATE_OBJ = 0xB5D931480F975EE7, GIVE_TASK = 0x8DD851918FCDCCA4, GIVE_ITEM = 0xF6B90B9A3B4F8493;  // the last two: VI_GIVE_ITEM_TO_PED_ASYNC, as the game's weapon cheats call it
int g_slot = -1;
uint64_t g_lo, g_hi;

uint64_t r64(uint64_t p) { uint64_t v = 0; return p > 0xFFFF && safeRead((void*)p, &v, 8) ? v : 0; }
uint32_t r32(uint64_t p) { uint32_t v = 0; return p > 0xFFFF && safeRead((void*)p, &v, 4) ? v : 0; }
bool inImage(uint64_t p) {
    if (!g_hi) {
        g_lo = (uint64_t)base;
        g_hi = g_lo + r32(g_lo + r32(g_lo + 0x3C) + 0x18 + 0x38);
    }
    return p >= g_lo && p < g_hi;
}
uint64_t block(int slot) { return r64(__readgsqword(0x58) + 8ull * slot); }

uint64_t askProgram(uint64_t f, uint64_t ctx) {
    __try { return ((uint64_t(*)(uint64_t))f)(ctx); } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
uint64_t programVia(int slot) {  // the script program running on this thread
    uint64_t b = block(slot), ctx = b ? r64(b + 0x1478) : 0, vt = ctx ? r64(ctx) : 0;
    if (!inImage(vt)) return 0;
    uint64_t f = r64(vt + 0x20);
    if (!inImage(f)) return 0;
    uint64_t prog = askProgram(f, ctx);
    uint32_t n = prog ? r32(prog + 0x144) : 0;
    return n && n <= 64 && r64(r64(prog + 0x148)) ? prog : 0;
}
uint64_t program() {
    if (g_slot >= 0) return programVia(g_slot);
    for (int i = 0; i < 128; i++)
        if (uint64_t p = programVia(i)) { g_slot = i; logf("script data is in TLS slot %d", i); return p; }
    return 0;
}
uint32_t tokenFor(uint64_t prog, uint64_t type) {
    static std::map<std::pair<uint64_t, uint64_t>, uint32_t> known;
    auto k = known.find({prog, type});
    if (k != known.end()) return k->second;
    uint64_t tab = r64(prog + 0x148);
    uint32_t count = r32(prog + 0x144);
    std::vector<uint8_t> buf(1024 * 136);
    for (uint32_t i = 0; i < count; i++) {
        uint64_t e = tab + 24ull * i, recs = r64(r64(e) + 0x30);
        uint32_t from = r32(e + 0x10), to = r32(e + 0x14);
        if (!recs || to <= from || to - from > 200000) continue;
        for (uint32_t a = from; a < to; a += 1024) {
            uint32_t n = std::min(1024u, to - a);
            if (!safeRead((void*)(recs + 136ull * (a - from)), buf.data(), 136ull * n)) break;
            for (uint32_t t = 0; t < n; t++) {
                uint64_t h;
                memcpy(&h, &buf[136ull * t + 0x10], 8);
                if (h == type) return known[{prog, type}] = a + t;
            }
        }
    }
    return 0;  // not kept: the program may not be fully loaded
}

struct Birth {
    int id;
    Pool pool;
    uint64_t holder[4] = {}, heap = 0;
    double at = 0;
    int state = 0;  // 0 waiting, 1 there, -1 failed
    bool started = false;
    bool dropped = false;
    Ent ent;
    uintptr_t ptr = 0;
    bool give = false;  // an item into a person's inventory, not an entity to make
    bool unpinned = false;  // its task has ended and was let go (only an ended task may be)
    Ent ped;
    uint32_t key = 0;
};
std::vector<std::unique_ptr<Birth>> g_births;
int g_next = 1;

bool helper(uint32_t rva, void* holder, void* task) {
    __try { fn<void (*)(void*, void*)>(rva)(holder, task); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
uint64_t heapNow() { uint64_t b = g_slot >= 0 ? block(g_slot) : 0; return b ? r64(b + 0x1470) : 0; }
uint64_t taskOf(const Birth& b) {  // the collector moves it
    uint64_t slots = r64(b.heap + 0x1610);
    uint32_t stride = r32(b.heap + 0x161C);
    return slots && stride ? r64(slots + uint64_t(((uint32_t)b.holder[0] >> 4) & 0xFFFFFF) * stride) & 0x00FFFFFFFFFFFFFFull : 0;
}
}  // namespace
// The entity a script handle is of: the way the natives find it (the ref lookup game+0x4372D0), kept only while it is a live slot of its
// pool. Not by a walk of the pool with handleOf any more, for objects: handleOf makes a handle for an entity without one, a record in
// the game's table of script attachments, and the walk of some 3,500 objects made as many, twice over, until the game stopped on its
// own trap in that table (2026-12-22, the dev command "obj").
static uintptr_t resolvedOf(const void* handle) {  // apart, under a guard: a walk below needs objects of its own
    __try { return fn<uintptr_t (*)(const void*)>(S_REF_LOOKUP.rva)(handle); } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
uintptr_t pointerOf(Pool p, Ent e) {
    static int known = -1;
    if (known < 0) known = siteOk(S_REF_LOOKUP);
    if (!e.a) return 0;
    if (known) {
        alignas(16) Ent h = e;
        uintptr_t x = resolvedOf(&h);
        uint32_t s;
        if (x && slotOf(p, x, &s)) return x;
    }
    if (p == Pool::Object) return 0;
    for (uintptr_t x : live(p))
        if (handleOf(x) == e) return x;
    return 0;
}

// An item into a person's inventory, as the game's own weapon cheats do (ViceHook's giveWeapon, found by it): the ped,
// a 48-byte request (the key at +0x10, the mode 2 at +0x18: the ped's usual quantity, the amount at +0x1C, the reason
// joaat("Default") at +0x24), the cancel token and the give task's token. The task's result is the item's entity.
static bool startGive(Birth* b) {
    uint64_t prog = program();
    uint32_t token = prog ? tokenFor(prog, GIVE_TASK) : 0;
    if (!token) {
        static bool said;
        if (!said) logf("cannot give items here: %s", prog ? "this script has no give task" : "no script program found");
        said = true;
        return false;
    }
    uint32_t req[12] = {};
    req[4] = b->key, req[6] = 2, req[7] = 0xFFFFFFFF, req[9] = 0xE4DF46D5;
    uint64_t c[10] = {}, ret[16] = {};
    memcpy(c, &b->ped, sizeof(Ent));
    memcpy(&c[2], req, sizeof req);
    c[9] = token;
    alignas(16) uint64_t cells[10];
    memcpy(cells, c, sizeof c);
    if (!callNative(GIVE_ITEM, cells, 10, ret) || !r64(ret[0])) return false;
    b->heap = heapNow();
    if (!helper(S_TASK_PIN.rva, b->holder, (void*)ret[0]) || !(uint32_t)b->holder[0]) { logf("a give task could not be held"); return false; }
    return true;
}

static bool startSpawn(Birth* b, uint64_t model, V3 at, float heading) {
    if (b->give) return startGive(b);
    Pool pool = b->pool;
    uint64_t prog = program();
    uint32_t token = prog ? tokenFor(prog, pool == Pool::Ped ? PED_TASK : pool == Pool::Vehicle ? VEH_TASK : OBJ_TASK) : 0;
    if (!token) {
        static bool said;
        if (!said) logf("cannot create entities here: %s", prog ? "this script has no create task" : "no script program found");
        said = true;
        return false;
    }
    uint64_t c[14] = {model}, ret[16] = {}, native = 0;
    int n = 14;
    if (pool == Pool::Ped) {
        memcpy(&c[1], &at, 12);
        memcpy(&c[3], &heading, 4);
        c[4] = 1; c[6] = 1; c[9] = (uint32_t)-15793149; c[10] = 1;
        native = CREATE_PED;
    } else if (pool == Pool::Vehicle) {
        c[3] = 0xFFFFFFFF00000000ull;
        memcpy(&c[4], &at, 12);
        memcpy(&c[6], &heading, 4);
        c[7] = 0x10100;
        c[10] = 0xBF80000000000000ull;
        native = CREATE_VEH;
    } else {  // 11 cells, as the game's own calls fill them: the model, the place, false, true, (not read), false, false, 0, the cancel token
        memcpy(&c[1], &at, 12);
        c[4] = 1;
        n = 11;
        native = CREATE_OBJ;
    }
    c[n - 1] = token;
    alignas(16) uint64_t cells[14];
    memcpy(cells, c, sizeof c);
    if (!callNative(native, cells, n, ret) || !r64(ret[0])) return false;
    b->heap = heapNow();
    if (!helper(S_TASK_PIN.rva, b->holder, (void*)ret[0]) || !(uint32_t)b->holder[0]) { logf("a create task could not be held"); return false; }
    return true;
}
int beginSpawn(Pool pool, uint64_t model, V3 at, float heading) {
    auto n = std::make_unique<Birth>();
    int id = n->id = g_next++;
    n->pool = pool;
    n->at = nowSec();
    g_births.push_back(std::move(n));
    own([=] {
        for (auto& b : g_births) if (b->id == id) {
            b->at = nowSec();
            b->started = true;
            if (b->dropped || !startSpawn(b.get(), model, at, heading)) b->state = -1;
            return;
        }
    });
    return id;
}
int beginGive(Ent ped, uint32_t key) {
    auto n = std::make_unique<Birth>();
    int id = n->id = g_next++;
    n->give = true;
    n->ped = ped;
    n->key = key;
    n->at = nowSec();
    g_births.push_back(std::move(n));
    own([=] {
        for (auto& b : g_births) if (b->id == id) {
            b->at = nowSec();
            b->started = true;
            if (b->dropped || !startGive(b.get())) b->state = -1;
            return;
        }
    });
    return id;
}
int pollSpawn(int id, uintptr_t* out) {
    for (size_t i = 0; i < g_births.size(); i++) {
        Birth& b = *g_births[i];
        if (b.id != id || b.dropped) continue;
        int s = b.state;
        if (s) { *out = b.ptr; g_births.erase(g_births.begin() + i); }
        return s;
    }
    return -1;
}
void dropSpawn(int id) { for (auto& b : g_births) if (b->id == id) b->dropped = true; }

void serviceSpawns() {
    if (g_births.empty()) return;
    uint64_t heap = heapNow();
    for (size_t i = 0; i < g_births.size();) {
        Birth& b = *g_births[i];
        if (b.started && !b.state && b.heap == heap) {
            uint64_t t = taskOf(b), q[7] = {};
            if (!b.ent && t && safeRead((void*)t, q, sizeof q) && ((q[2] >> 16) & 0xFF) == 5) {  // only a finished task may be let go
                helper(S_TASK_UNPIN.rva, b.holder, nullptr);
                b.unpinned = true;
                if (q[4] || !q[5]) b.state = -1;
                else b.ent = {q[5], q[6]};
            }
            if (b.give) b.state = b.ent ? 1 : 0;  // an item needs no pointer: the task done is the item given
            else if (b.ent && (b.ptr = pointerOf(b.pool, b.ent))) b.state = 1;
        }
        if (!b.state && nowSec() - b.at > 30) { b.state = -1; spawnLate++; logf("a create task did not finish (%s)", b.ent ? "entity not in its pool" : "left held"); }
        if (b.state == -1 && b.started && !b.unpinned && b.heap == heap) {  // given up on, its task still going: watched until it ends, then let go (a give of a weapon the game would not make hung like that, 2026-12-23)
            uint64_t t = taskOf(b), q[7] = {};
            if (t && safeRead((void*)t, q, sizeof q) && ((q[2] >> 16) & 0xFF) == 5) { helper(S_TASK_UNPIN.rva, b.holder, nullptr); b.unpinned = true; }
        }
        if (b.state == -1 && b.unpinned) { g_births.erase(g_births.begin() + i); continue; }  // nothing keeps it: pollSpawn answers -1 for it all the same
        if (b.dropped && b.state) {
            if (b.ptr) deleteEntity(b.ptr, b.pool);
            g_births.erase(g_births.begin() + i);
        } else i++;
    }
}
}  // namespace game
