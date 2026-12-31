// Objects of the game put into a clip — ported from the Photo Studio add-on's objects.cpp onto our game:: API.
// They are made by our spawner (spawn.cpp): it loads the model, keeps to the script thread that has to own them, and
// clears them away with the scene. All on the game thread; what the picture thread asks for and gets to know passes
// through g_lock. Host->our rebinds and unverified items: docs/research/objects-port-notes.md.
//
// Pool walks NEVER make handles (game::live + slotOf only); handleOf is for single entities we act on. handleOf in a
// pool walk overflowed the game's script-attachment table and trapped it (game.cpp:174, 2026-12-22).
#include "objects.h"
#include "catalogue.h"
#include "studio.h"  // ed::s (sidecar glue, changed)
#include <MinHook.h>
#include <intrin.h>
#include <unordered_map>
#include <fstream>
using namespace game;

namespace {
// ---- our spawn/entity wrappers (the add-on called the host editor by RVA; every one has a game:: equivalent)
int begin(uint64_t model, V3 at, float heading) { return beginSpawn(Pool::Object, model, at, heading); }  // id >= 1; failure comes via poll
int poll(int birth, uintptr_t* e) { return pollSpawn(birth, e); }  // 0 not yet, 1 there, -1 failed
void dropBirth(int birth) { dropSpawn(birth); }
void destroy(uintptr_t e) { deleteEntity(e, Pool::Object); }  // ours marks as mission entity and deletes in the owner thread
bool alive(Pool p, uintptr_t e, uint32_t* slot) { return e && slotOf(p, e, slot); }  // slot = index | generation bits (game.cpp:163)
bool where(uintptr_t e, V3& at, Quat& q) {
    if (!e) return false;
    alignas(16) V3 p;
    alignas(16) Quat r;
    __try { transformOf(e, p, r); } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    at = p; q = normalize(r);
    return finite3(p) && std::isfinite(q.w);
}
// the game keeps places in squares of 32 m. Scale 1 goes through our setTransform; a scaled prop needs the basis rows
// scaled, which setTransform does not do — reproduce its matrix write (game.cpp setMatrix, vtable+0x170) with scaled
// rows, keeping the fourth lane as setTransform does. [A: fourth-lane scale semantics not verified in game; the add-on
// wrote scaled basis rows through the host's put and that worked on this same game build]
bool put(uintptr_t e, V3 at, Quat q, float scale, bool warp) {
    if (!finite3(at)) return false;
    if (scale == 1) return setTransform(e, at, q, warp);
    struct alignas(32) Mat34 { float r[4], f[4], u[4], p[4]; };
    V3 b[3];
    basisFromQuat(q, b[0], b[1], b[2]);
    for (V3& v : b) v = v * scale;
    int16_t cx = (int16_t)std::trunc(at.x / 32.f), cy = (int16_t)std::trunc(at.y / 32.f);
    V3 rem{at.x - 32.f * cx, at.y - 32.f * cy, at.z};
    Mat34 m;
    __try {
        memcpy(&m, (void*)(e + 0x40), 64);  // keeps the fourth lane
        memcpy(m.r, b, 12); memcpy(m.f, b + 1, 12); memcpy(m.u, b + 2, 12);
        memcpy(m.p, &rem, 12);
        memcpy((char*)m.p + 12, &cx, 2); memcpy((char*)m.p + 14, &cy, 2);
        rd<void (*)(uintptr_t, const void*, uint8_t, uint8_t, uint8_t)>(rd<uintptr_t>(e) + 0x170)(e, &m, 1, 1, warp ? 1 : 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool boxOf(uintptr_t e, V3& lo, V3& hi, uint64_t* model = nullptr) {
    uintptr_t m = 0;
    if (!safeRead((void*)(e + 0x20), &m, 8) || !m || !safeRead((void*)(m + 0x30), &lo, 12) || !safeRead((void*)(m + 0x40), &hi, 12)) return false;
    if (model && !safeRead((void*)(m + 0x60), model, 8)) return false;
    return finite3(lo) && finite3(hi) && hi.x > lo.x && hi.y > lo.y && hi.z >= lo.z && length(hi - lo) < 500;
}

// ---- the game's script-records pool (game-side sites, byte-checked here; sites.h is not touched)
// The game keeps a record for each thing a script made or has asked about, in a pool of a fixed size, and stops for good
// when one is wanted and none is free. The people and cars of a clip need them too. (game+0xCB5900 takes one)
constexpr uint32_t kRecords = 0x7BC4FD8, kRecordsUse = 0xCB594D;
bool records(int& used, int& size) {
    static const uint8_t code[] = {0x48, 0x8B, 0x0D, 0x84, 0xF6, 0xF0, 0x06};
    uint8_t have[sizeof code];
    uintptr_t pool = 0;
    int n[2];  // +0xC the size, +0x10 in use
    if (!base || !safeRead(base + kRecordsUse, have, sizeof have) || memcmp(have, code, sizeof code) ||
        !safeRead(base + kRecords, &pool, 8) || !pool || !safeRead((void*)(pool + 0xC), n, sizeof n) || n[0] <= 0 || n[1] < 0 || n[1] > n[0]) return false;
    size = n[0]; used = n[1];
    return true;
}
// Its size is 400, of which a busy clip alone takes up to 300. The game makes the pool once, as it starts: when we are
// there in time, a larger one.
constexpr uint32_t kPoolMake = 0x16CBE00, kRecordsMade = 0x5B49FD7;
constexpr int kRoom = 2000;
void* (*g_poolMake)(void*, uint32_t, uint32_t);
void* hkPoolMake(void* pool, uint32_t size, uint32_t each) {
    if ((uint8_t*)_ReturnAddress() == base + kRecordsMade && each == 0x78 && size < kRoom) size = kRoom;
    return g_poolMake(pool, size, each);
}
int spare() { int used, size; return records(used, size) ? size - used : 1 << 20; }
bool crowded() {  // no more objects then
    int used, size;
    return records(used, size) && size - used < std::max(100, size / 6);
}

// ---- the fade list (opacity trick)
// The game keeps who is see-through in a list of 96, and the editor fills it with every person and car it makes, all as
// fully visible. That is what they are without it too, so one of those gives up its place when an object needs one.
constexpr uint32_t kFades = 0x765A750, kFadesUse = 0x25F65F4;
struct Fade { uintptr_t ent; int alpha; uint32_t frame; bool once; };
uintptr_t idleFade(uintptr_t mine, bool& in) {
    static const uint8_t code[] = {0x48, 0x8D, 0x05, 0x55, 0x41, 0x06, 0x05};
    uint8_t have[sizeof code];
    uintptr_t idle = 0;
    Fade f[96];
    in = true;
    if (!base || !safeRead(base + kFadesUse, have, sizeof have) || memcmp(have, code, sizeof code) || !safeRead(base + kFades, f, sizeof f)) return 0;
    in = false;
    for (auto& x : f) {
        if (x.ent == mine) in = true;
        else if (x.ent && x.alpha == 255 && !x.once) idle = x.ent;
    }
    return idle;
}
void fade(Ent h, uintptr_t e, float opacity) {
    call(N::SET_ENTITY_ALPHA, h, int(opacity * 255 + .5f), false);
    bool in;
    if (uintptr_t idle = idleFade(e, in); !in && idle) {
        // handleIfAny, not handleOf: the idle one is not ours to make a record for. The editor's actors all have
        // handles already (that is how they got into the fade list), so this finds one. [deviation from the add-on,
        // which made a handle in mode 200; if none is there the reset is skipped rather than a record created]
        Ent ih = handleIfAny(idle);
        if (ih) {
            call(objN::ALPHA_RESET, ih);
            call(N::SET_ENTITY_ALPHA, h, int(opacity * 255 + .5f), false);
        }
    }
}

// ---- what there is
constexpr int kGhost = -1;  // the one being chosen from the list
constexpr double kSettle = .7;  // seconds for its pictures to come in before an export goes on
struct Live {
    uint64_t model = 0;
    uintptr_t ent = 0;
    uint32_t slot = 0;  // index | generation, as slotOf gives it (the add-on kept a separate generation int)
    int birth = -1, tries = 0;
    double asked = 0, retry = 0, born = 0;
    Ent h;
    bool failed = false, busy = false, full = false, fresh = true, shown = false, attached = false;
    float alpha = 1, sight = 0;
    V3 lo, hi, at;       // its box; where it was put last
    Quat q;
    uintptr_t actor = 0;  // what it is attached to, and how
    uint32_t actorSlot = 0;
    Prop how;
};
std::map<int, Live> g_all;
struct Actor { uintptr_t ent = 0; uint32_t slot = 0; double looked = -9; };
std::map<int, Actor> g_actors;
const Clip* g_clip;
unsigned g_frame;
bool g_told;
std::atomic<bool> g_waiting;
std::atomic<double> g_waitFrom;
int g_made;

// passed between the threads, under g_lock
std::map<int, objects::Seen> g_seen;
struct Ask { int id, kind; Ride ride; int target, part; };  // kind 0: down to the ground, 1: rides on something else, 2: was the ghost
std::vector<Ask> g_asks;
struct { uint64_t model = 0; double since = 0, until = 0; bool there = false; V3 at; Quat q; } g_ghost;
objects::Look g_look;

// the placed objects are never dimmed by the light-group hooks: their entity pointers, for the groups port
std::atomic<uintptr_t> g_lamps[kMaxProps];
std::atomic<int> g_nLamps{0};
void keepLamps(const uint8_t* const* owners, int n) {
    n = std::min(n, kMaxProps);
    for (int i = 0; i < n; i++) g_lamps[i].store((uintptr_t)owners[i], std::memory_order_relaxed);
    g_nLamps.store(n, std::memory_order_release);
}

void kill(Live& l) {
    if (l.birth >= 0) dropBirth(l.birth);
    uint32_t s;
    if (l.ent && alive(Pool::Object, l.ent, &s) && s == l.slot) {
        if (l.alpha < 1) call(objN::ALPHA_RESET, l.h);
        destroy(l.ent);
    }
    l = {};
}
// Makes it if it isn't there. True once it can be placed.
bool ensure(Live& l, uint64_t model, V3 at, Quat q) {
    const double now = nowSec();
    if (l.model != model) { kill(l); l.model = model; }
    if (l.ent) {
        uint32_t s;
        if (alive(Pool::Object, l.ent, &s) && s == l.slot) return true;
        l = {};
        l.model = model;  // the game took it away
    }
    if (l.failed || now < l.retry) return false;
    if (l.birth < 0) {
        if ((l.full = crowded())) { l.retry = now + 1; return false; }
        if (!call<bool>(objN::IS_OBJECT, (void*)model)) { l.failed = true; logf("objects: 0x%016llX is not an object of this game", model); return false; }
        l.birth = begin(model, at, eulerFromQuat(q).z * 180 / kPi);
        if (l.birth <= 0) { l.birth = -1; l.retry = now + 1; return false; }
        l.asked = now;
        return false;
    }
    uintptr_t e = 0;
    int r = poll(l.birth, &e);
    if (!r && now - l.asked < 20) return false;
    if (!r) dropBirth(l.birth);
    l.birth = -1;
    uint32_t s = 0;
    if (r <= 0 || !e || !alive(Pool::Object, e, &s)) {
        l.busy = ++l.tries >= 3;  // tried again now and then, but an export doesn't wait for it any more
        l.retry = now + (l.busy ? 5 : .5);
        if (l.tries <= 3) logf("objects: 0x%016llX could not be made (%d)", model, r);
        return false;
    }
    l.ent = e;
    l.slot = s;
    l.born = now;
    l.tries = 0;
    l.busy = false;
    l.h = handleOf(e);  // a single entity we own: making its handle is fine
    call(N::FREEZE_ENTITY, l.h, true);
    call(N::SET_ENTITY_COLLISION, l.h, false, false, false);  // the recorded ones go where they went
    l.fresh = true; l.shown = false; l.alpha = 1; l.sight = 0; l.attached = false;
    if (!boxOf(e, l.lo, l.hi)) l.lo = {-.5f, -.5f, 0}, l.hi = {.5f, .5f, 1};
    return true;
}
void lookOf(Live& l, bool shown, float opacity, float sight) {  // not "look": studio.h has a namespace look (the outfits)
    const bool again = g_frame % 60 == 0;
    if (l.shown != shown || again) call(N::SET_ENTITY_VISIBLE, l.h, shown, false), l.shown = shown;
    if (l.alpha != opacity || (again && opacity < 1)) {
        if (opacity >= 1) call(objN::ALPHA_RESET, l.h);
        else fade(l.h, l.ent, opacity);
        l.alpha = opacity;
    }
    if (l.sight != sight) call(N::SET_ENTITY_LOD_DIST, l.h, int(sight)), l.sight = sight;
}
void place(Live& l, V3 at, Quat q, float scale) {
    if (l.attached) { call(objN::DETACH, l.h, false, false); call(N::FREEZE_ENTITY, l.h, true); l.attached = false; l.fresh = true; }
    put(l.ent, at, q, scale, l.fresh || length(at - l.at) > 3);
    l.at = at; l.q = q; l.fresh = false;
}

// ---- who it moves with
// The recording's own lookup knows a place and a turn about the up axis (trackTarget, yaw-only — attached props must
// not tilt with bodies); the one standing there also leans and has hands.
uintptr_t actorOf(const Clip& c, int i, float t) {
    if (i < 0 || i >= (int)c.tracks.size()) return 0;
    V3 at, p;
    Quat q;
    if (!trackTarget(c, i, t, at, q)) return 0;
    Actor& a = g_actors[i];
    // type 2 (a loose thing) has no skeleton: it is carried by its transform like a vehicle [extension of the add-on,
    // whose clips had only people and vehicles]
    const Pool pool = c.tracks[i].type == 1 ? Pool::Vehicle : c.tracks[i].type == 2 ? Pool::Object : Pool::Ped;
    uint32_t s;
    if (a.ent && alive(pool, a.ent, &s) && s == a.slot && where(a.ent, p, q) && length(p - at) < 1.5f) return a.ent;
    a.ent = 0;
    if (nowSec() - a.looked < .1) return 0;
    a.looked = nowSec();
    float best = 1.5f;
    auto v = live(pool);  // the walk makes no handles
    for (size_t k = 0; k < v.size() && k < 512; k++) {
        uint32_t g;
        if (where(v[k], p, q) && length(p - at) < best && alive(pool, v[k], &g)) { best = length(p - at); a.ent = v[k]; a.slot = g; }
    }
    return a.ent;
}
bool frameNow(const Prop& p, const Clip& c, float t, const CamPose& cam, V3& at, Quat& q, uintptr_t& actor) {
    actor = 0;
    if (!objects::frameOf(p.ride, p.target, c, t, cam, at, q)) return false;
    if (p.ride != Ride::Attached) return true;
    const bool car = p.target >= 0 && p.target < (int)c.tracks.size() && c.tracks[p.target].type != 0;  // vehicle or thing: carried by hand, not by bone
    if (car || p.part) actor = actorOf(c, p.target, t);
    if (car && actor) where(actor, at, q);
    if (car) actor = 0;
    return true;
}
bool hang(Live& l, const Prop& p, uintptr_t actor, uint32_t slot) {  // on a part of a person: the game moves it with their pose
    const Prop& w = l.how;
    V3 a, b;
    Quat q;
    if (l.attached && (!where(actor, a, q) || !where(l.ent, b, q) || length(a - b) > 3 + length(p.pos))) l.attached = false;  // it lost its hold
    if (l.attached && l.actor == actor && l.actorSlot == slot && w.part == p.part && !length(w.pos - p.pos) && w.pitch == p.pitch && w.roll == p.roll && w.yaw == p.yaw) return true;
    Ent who = handleOf(actor);  // single entity
    int bone = call<int>(N::BONE_BY_NAME, who, joaat(kParts[p.part].bone));
    if (!who.a || bone < 0) { if (!g_told) logf("objects: no %s on this person", kParts[p.part].name); g_told = true; return false; }
    const float k = kPi / 180;
    // [A: the ATTACH native's angle convention is assumed to be our eulerFromQuat order (pitch, roll, yaw; Z-Y-X),
    // as the add-on's host kAngles gave it; our ptx work verified that order for the effect natives. Test in game]
    call(objN::ATTACH, l.h, who, bone, p.pos, V3{p.pitch, p.roll, p.yaw} * k, false, false, false, false, 2);
    l.attached = true; l.actor = actor; l.actorSlot = slot; l.how = p;
    return true;
}

// ---- looking around
struct Hit { bool there = false; V3 at, normal{0, 0, 1}; float away = 0; };
Hit ray(V3 from, V3 dir, float far_, int but) {
    Hit r;
    r.away = far_;
    alignas(16) float at[4] = {}, n[4] = {};
    alignas(16) Ent e;
    int hit = 0;
    if (int h = call<int>(objN::PROBE, from, from + dir * far_, -1, Ent{}, 4))
        if (call<int>(objN::PROBE_RESULT, h, (void*)&hit, (void*)at, (void*)n, (void*)&e, false) == 2 && hit) {
            V3 p{at[0], at[1], at[2]}, m{n[0], n[1], n[2]};
            float d = dot(p - from, dir);
            if (finite3(p) && d > 0 && d < far_) { r.there = true; r.at = p; r.away = d; if (length(m) > .5f) r.normal = normalize(m); }
        }
    for (auto& [id, l] : g_all) {  // ours can't be touched: their boxes stand in
        float d = r.away;
        if (id == but || id == kGhost || !l.ent || !l.shown || l.attached || !rayBox(from, dir, l.at, l.q, l.lo, l.hi, d)) continue;
        r = {true, from + dir * d, {0, 0, 1}, d};
    }
    return r;
}
const std::unordered_map<uint64_t, int>& names() {
    static const auto m = [] { std::unordered_map<uint64_t, int> r; for (int i = 0; i < kPropCount; i++) r[modelHash(kProps[i])] = i; return r; }();
    return m;
}
objects::Look lookAhead(V3 from, V3 dir, float far_) {  // the game's own object in the middle of the picture
    objects::Look r;
    float best = far_ + .5f;
    auto v = live(Pool::Object);  // no handles made in the walk
    for (size_t k = 0; k < v.size() && k < 4096; k++) {
        V3 lo, hi, at;
        Quat q;
        uint64_t m;
        float d = best;
        if (!where(v[k], at, q) || length(at - from) > 80 || !boxOf(v[k], lo, hi, &m) || length(hi - lo) > 12 || length(hi - lo) < .05f) continue;
        if (std::any_of(g_all.begin(), g_all.end(), [&](auto& a) { return a.second.ent == v[k]; }) || !rayBox(from, dir, at, q, lo, hi, d)) continue;
        best = d;
        r = {m, "", at, q, lo, hi};
    }
    if (!r.model) return r;
    auto i = names().find(r.model);
    char b[24];
    snprintf(b, sizeof b, "0x%016llX", (unsigned long long)r.model);
    r.name = i != names().end() ? kProps[i->second] : b;
    return r;
}

// ---- the sidecar glue (the add-on's main.cpp load/save/sync/setupOf/changed, against ed::s instead of host globals)
std::atomic<bool> g_have;
std::filesystem::path sidecar() {
    auto& p = ed::s.project;
    return p.file.empty() ? std::filesystem::path() : projectsDir() / (wide(p.file) + L".studio");  // a dot in the name is part of it
}
void load() {
    g_setups.clear();
    auto p = sidecar();
    if (p.empty()) return;  // a new one has none yet
    std::error_code ec;
    if (auto own = p; !std::filesystem::exists(own.replace_extension(L".rproj"), ec)) return;  // left over from a deleted project of this name
    std::ifstream f(p, std::ios::binary);
    if (!f) return;
    std::string text((std::istreambuf_iterator<char>(f)), {});
    g_setups = readSetups(text);
    logf("project \"%s\": studio settings of %zu clips read", utf8(p.stem().wstring()).c_str(), g_setups.size());
}
}  // namespace

namespace objects {
void makeRoom() {  // as soon as the game's code is there, before it builds its pools
    static const uint8_t make[] = {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0xA8},
                         use[] = {0xE8, 0x29, 0x1E, 0xB8, 0xFB, 0x48, 0x8B, 0x4C, 0x24, 0x20};
    uint8_t b[sizeof make];
    uintptr_t pool = 0;
    int used, size;
    if (!base || !safeRead(base + kPoolMake, b, sizeof make) || memcmp(b, make, sizeof make) ||
        !safeRead(base + kRecordsMade - 5, b, sizeof use) || memcmp(b, use, sizeof use) || !safeRead(base + kRecords, &pool, 8)) {
        logf("objects: the game's records are not as expected");
        return;
    }
    if (pool) { logf("objects: the game has made its records already (%d)", records(used, size) ? size : 0); return; }
    bool ok = MH_CreateHook(base + kPoolMake, (void*)&hkPoolMake, (void**)&g_poolMake) == MH_OK && MH_EnableHook(base + kPoolMake) == MH_OK;
    logf(ok ? "objects: more room for the game's records" : "objects: no more room could be made for the game's records");
}
bool install() {  // no host hook any more: the export gate is settling(), asked by scene::complete()
    static const uint8_t rec[] = {0x48, 0x8B, 0x0D, 0x84, 0xF6, 0xF0, 0x06}, fades[] = {0x48, 0x8D, 0x05, 0x55, 0x41, 0x06, 0x05};
    uint8_t b[7];
    bool ok = base && safeRead(base + kRecordsUse, b, sizeof rec) && !memcmp(b, rec, sizeof rec) &&
              safeRead(base + kFadesUse, b, sizeof fades) && !memcmp(b, fades, sizeof fades);
    logf(ok ? "objects: ready, exports wait for them (scene::complete is to ask settling())" : "objects: the game's records/fades are not as expected");
    return ok;
}
bool settling() {  // the export asks this before it takes a frame (the add-on hooked the host's completeness check)
    if (!g_waiting) { g_waitFrom = 0; return false; }
    if (!g_waitFrom) g_waitFrom = nowSec();
    if (nowSec() - g_waitFrom > 25) { logf("objects: not waited for any longer"); g_waiting = false; return false; }
    return true;
}
int lampOwners(const uint8_t** out, int most) {
    int n = std::min(g_nLamps.load(std::memory_order_acquire), most);
    for (int i = 0; i < n; i++) out[i] = (const uint8_t*)g_lamps[i].load(std::memory_order_relaxed);
    return n;
}
void apply(const Entry& e, const Clip& c, float t, const CamPose& cam, bool choosing) {
    std::vector<Prop> props;
    std::vector<Ask> asks;
    uint64_t ghost = 0;
    {
        Lock l(g_lock);
        syncSetups();
        Setup* s = setupOf(e);
        if (!s) return;
        props = s->props;
        asks.swap(g_asks);
        if (choosing && nowSec() < g_ghost.until && nowSec() > g_ghost.since + .15) ghost = g_ghost.model;  // not those one scrolls past
    }
    if (props.empty() && !ghost && !choosing && g_all.empty()) { g_waiting = false; return; }
    if (&c != g_clip) { g_actors.clear(); g_clip = &c; g_told = false; }
    g_frame++;
    for (auto& a : asks)
        if (a.kind == 2 && g_all.count(kGhost)) {  // the one shown stays, as the clip's own
            kill(g_all[a.id]);
            g_all[a.id] = g_all[kGhost];
            g_all.erase(kGhost);
        }
    for (auto i = g_all.begin(); i != g_all.end();) {
        bool wanted = i->first == kGhost ? ghost != 0 : std::any_of(props.begin(), props.end(), [&](auto& p) { return p.id == i->first; });
        if (wanted) { ++i; continue; }
        kill(i->second);
        i = g_all.erase(i);
    }
    std::map<int, Seen> seen;
    std::map<int, Prop> moved;
    bool waiting = false;
    int making = 0, made = 0;
    const uint8_t* lamps[kMaxProps];
    int nLamps = 0;
    for (auto& p : props) {
        V3 fat, at;
        Quat fq, q;
        uintptr_t actor;
        bool there = frameNow(p, c, t, cam, fat, fq, actor);
        Live& l = g_all[p.id];
        for (auto& a : asks) {
            if (a.id != p.id || !there) continue;
            if (l.attached && !where(l.ent, at, q)) continue;
            if (!l.attached) poseOf(p, fat, fq, at, q);
            if (a.kind == 0) {
                float low = lowest(q, l.lo, l.hi, p.scale, {0, 0, 1});
                Hit h = ray({at.x, at.y, at.z + low + .5f}, {0, 0, -1}, 300, p.id);
                if (!h.there) continue;
                at.z = h.at.z - low;
                setPose(p, at, q, fat, fq);
            } else if (a.kind == 1) {
                p.ride = a.ride; p.target = a.target; p.part = a.part;
                if (!(there = frameNow(p, c, t, cam, fat, fq, actor))) continue;
                setPose(p, at, q, fat, fq);
                if (p.part) p.pos = {}, p.pitch = p.roll = p.yaw = 0;  // into the hand; from there it can be moved
            }
            moved[p.id] = p;
        }
        poseOf(p, fat, fq, at, q);
        making += !l.ent && l.birth >= 0;
        const bool on = p.on && there && (!p.timed || (t > p.from - .001f && t < p.until + .001f));
        Seen& s = seen[p.id];
        if ((l.ent || l.birth >= 0 || making < 4) && ensure(l, p.model, at, q)) {
            const bool held = p.part && p.ride == Ride::Attached && p.target >= 0 && p.target < (int)c.tracks.size() && c.tracks[p.target].type == 0;
            const bool hung = !held || (actor && hang(l, p, actor, g_actors[p.target].slot)), shown = on && hung;
            if (held && l.attached) {
                V3 o; Quat oq;
                if (where(l.ent, o, oq)) {
                    fq = normalize(mul(oq, conj(quatFromEuler(V3{p.pitch, p.roll, p.yaw} * (kPi / 180)))));
                    fat = o - rotate(fq, p.pos);
                    l.at = o; l.q = oq;
                }
            } else if (!held) {
                place(l, at, q, p.scale);
            }
            lookOf(l, shown, p.opacity, p.sight);
            if (nLamps < kMaxProps) lamps[nLamps++] = (const uint8_t*)l.ent;
            s = {there && (!held || l.attached), l.lo, l.hi, fat, fq, hung ? there ? "" : "Not here now" : actor ? "Has no such part" : "Not here now"};  // hidden ones can still be moved
        } else {
            s = {there && !l.failed, l.lo, l.hi, fat, fq, l.failed ? "Not in the game" : l.full ? "No room in the game" : l.busy ? "Could not be made" : "Loading..."};
        }
        made += l.ent != 0;
        if (p.on && !l.failed && !l.busy && !l.full && (!l.ent || nowSec() - l.born < kSettle)) waiting = true;
    }
    keepLamps(lamps, nLamps);
    // the one being chosen, where the middle of the picture is
    Look ahead;
    bool ghostThere = false;
    V3 gat; Quat gq;
    if (choosing) {
        const V3 dir = rotate(cam.rot, {0, 1, 0});
        Hit h = ray(cam.pos + dir * .3f, dir, 60, kGhost), g = h;
        if (ghost) {
            Live& l = g_all[kGhost];
            gq = quatFromEuler({0, 0, eulerFromQuat(cam.rot).z});
            const float big = length(l.hi - l.lo);
            if (!g.there || g.away > std::max(12.f, 3 * big)) g = ray(cam.pos + dir * (5 + big) + V3{0, 0, 1}, {0, 0, -1}, 12, kGhost);  // too far off to see: nearer, on the ground
            gat = g.there ? g.at : cam.pos + dir * 6;
            if (ensure(l, ghost, gat, gq)) {
                if (g.there) gat = gat - g.normal * lowest(gq, l.lo, l.hi, 1, g.normal);  // against what it stands on or hangs from
                else gat = gat + dir * (length(l.hi - l.lo) / 2) - rotate(gq, (l.lo + l.hi) * .5f);
                place(l, gat, gq, 1);
                lookOf(l, true, 1, 500);
                ghostThere = true;
            }
            seen[kGhost] = {ghostThere, l.lo, l.hi, gat, gq, l.failed ? "Not in the game" : ghostThere ? "" : l.full ? "No room in the game" : "Loading..."};
        }
        static Look last;
        if (g_frame % 12 == 0) last = lookAhead(cam.pos, dir, h.there ? h.away + .3f : 60);
        ahead = last;
    }
    if (spare() < 40)  // the clip's own things need the last ones: the newest object goes
        if (auto i = std::find_if(props.rbegin(), props.rend(), [](auto& p) { return g_all[p.id].ent != 0; }); i != props.rend()) {
            Live& l = g_all[i->id];
            kill(l);
            l.model = i->model; l.full = true; l.retry = nowSec() + 5;
            logf("objects: the game has no room left, %s is taken out", i->name.c_str());
        }
    if (made != g_made) g_made = made, g_waitFrom = 0;  // it is getting on
    g_waiting = waiting;
    Lock l(g_lock);
    g_seen.swap(seen);
    g_look = ahead;
    if (g_ghost.model == ghost) g_ghost.there = ghostThere, g_ghost.at = gat, g_ghost.q = gq;
    if (!moved.empty())
        if (Setup* s = setupOf(e)) {
            for (auto& p : s->props) if (auto i = moved.find(p.id); i != moved.end()) p = i->second;
            changed();
        }
}
void clear() {
    for (auto& [id, l] : g_all) kill(l);
    g_all.clear();
    g_actors.clear();
    g_waiting = false;
    keepLamps(nullptr, 0);
    Lock l(g_lock);
    g_seen.clear();
    g_ghost = {};
}

// ---- for the page and the guides, under g_lock
Seen seen(int id) { auto i = g_seen.find(id); return i == g_seen.end() ? Seen{} : i->second; }
Seen chosen() { return seen(kGhost); }
Look inView() { return g_look; }
void choose(uint64_t model) {
    if (g_ghost.model != model || nowSec() > g_ghost.until) g_ghost = {model, nowSec()};
    g_ghost.until = nowSec() + .3;
}
void toGround(int id) { g_asks.push_back({id, 0}); }
void setRide(int id, Ride r, int target, int part) { g_asks.push_back({id, 1, r, target, part}); }
Prop add(uint64_t model, const std::string& name, const CamPose& cam) {
    Prop p;
    p.id = newPropId();
    p.model = model;
    p.name = name;
    V3 at = cam.pos + rotate(cam.rot, {0, 6, 0});
    Quat q = quatFromEuler({0, 0, eulerFromQuat(cam.rot).z});
    if (g_ghost.model == model && g_ghost.there) { at = g_ghost.at; q = g_ghost.q; g_asks.push_back({p.id, 2}); g_ghost = {}; }
    else toGround(p.id);
    setPose(p, at, q, {}, {});
    return p;
}

// ---- frames
bool frameOf(Ride ride, int target, const Clip& c, float t, const CamPose& cam, V3& at, Quat& q) {
    at = {}; q = {};
    if (ride == Ride::Camera) { at = cam.pos; q = cam.rot; return true; }
    return ride == Ride::World || trackTarget(c, target, t, at, q);  // yaw-only, as the host's lookup was
}
bool propFrame(const Prop& p, const CamPose& cam, Quat& q, V3& at) {
    at = {}; q = {};
    if (p.ride == Ride::Camera) { at = cam.pos; q = cam.rot; }
    if (p.ride != Ride::Attached) return true;
    auto s = seen(p.id);
    at = s.frameAt; q = s.frame;
    return s.there;
}

// ---- sidecar glue
Setup* setupOf(const Entry& e) {
    auto& es = ed::s.project.entries;
    for (size_t i = 0; i < es.size(); i++)  // the edit screen passes the project's own entry
        if (&es[i] == &e && i < g_setups.size() && g_setups[i].clip == e.clip) return &g_setups[i];
    for (auto& s : g_setups)  // the exporter works on a copy: match by clip and ends [A: two entries of the same clip and ends would be ambiguous]
        if (s.clip == e.clip && std::abs(s.in - e.in) < 1e-3f && std::abs(s.out - e.out) < 1e-3f) return &s;
    return nullptr;
}
void changed() { Lock l(g_lock); ed::s.dirty = true; }
void syncSetups() {  // under g_lock, from either thread
    if (ed::s.screen < ed::kProject) { g_have = false; return; }  // the menus: another project's settings must not stay
    std::vector<Key> now;
    for (auto& e : ed::s.project.entries) now.push_back({e.clip, e.in, e.out});
    if (!g_have) { load(); g_have = true; }
    bool same = now.size() == g_setups.size();
    for (size_t i = 0; same && i < now.size(); i++) same = now[i].clip == g_setups[i].clip && now[i].in == g_setups[i].in && now[i].out == g_setups[i].out;
    if (!same) g_setups = matchSetups(g_setups, now);
}
void saveSetups() {  // under g_lock, after the project itself is saved
    auto p = sidecar();
    if (p.empty()) return;
    bool any = false;
    for (auto& s : g_setups) any |= !s.empty();
    std::error_code ec;
    if (!any && !std::filesystem::exists(p, ec)) return;
    auto tmp = p;
    tmp += L".tmp";
    std::string text = writeSetups(g_setups);
    { std::ofstream f(tmp, std::ios::binary); f << text; if (!f) { logf("the studio settings can't be written"); return; } }
    std::filesystem::rename(tmp, p, ec);
    logf("project \"%s\": studio settings %s", utf8(p.stem().wstring()).c_str(), ec ? "could not be saved" : "saved");
}
void dropSetups() { Lock l(g_lock); g_setups.clear(); g_have = false; }
}  // namespace objects