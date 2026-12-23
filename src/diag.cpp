// For the one who develops the mod. The object pool (how much there is, what moves), what the people nearest the camera
// hold (asked for by hand: while a recording runs this asks the game nothing, it only reads memory), what the game
// counts against a script (it stops a script's spawns at what it owns, 120 peds and 98 vehicles on this build by
// ViceHook's findings), whether an object can be made, and a vehicle's doors. All of it goes to the log.
#include "studio.h"
#include "sites.h"
#include "MinHook.h"
#include <algorithm>
#include <fstream>
#include <mutex>
#include <thread>
#include <map>
#include <unordered_map>

namespace diag {
using namespace game;
const char* doorState(Ent vehicle, int door);  // "fully open", "broken", "not fully open"

bool inView(V3 cam, Quat rot, float fov, V3 p) {
    V3 d = p - cam;
    float dist = length(d);
    if (dist < 0.5f) return true;
    d = d * (1.f / dist);
    float f = dot(d, rotate(rot, {0, 1, 0}));
    if (f < 0.05f) return false;
    float aspect = render::backH.load() > 0 ? (float)render::backW.load() / render::backH.load() : 16.f / 9.f;
    float h = std::tan(fov * 0.8f * kPi / 360.f), v = h / aspect;  // well inside the picture: whether the game's figure is the wide or the high field of view is not known
    return std::abs(dot(d, rotate(rot, {1, 0, 0}))) < f * h && std::abs(dot(d, rotate(rot, {0, 0, 1}))) < f * v;
}

namespace {
constexpr uint32_t kUnarmed = 0x5595784F;  // what GET_CURRENT_PED_WEAPON names an empty hand
struct Seen { uint32_t slot; V3 p; };
struct Try {
    int state = 0;  // 1 it is being made, 2 it is there, 3 DELETE_OBJECT asked
    uint64_t key = 0;
    int id = 0;
    uintptr_t e = 0;
    uint32_t slot = 0;
    Ent h;  // the handle the create task gave: what the game is asked by (several slots may answer to it)
    double at = 0, born = 0, look = 0;
    V3 p;
};
struct DoorTry {  // a door opened by hand, then shut again
    int state = 0, n = 0;  // 1 opening, 2 open, 3 shut again
    Ent vehicle;
    double at = 0;
};
std::unordered_map<uintptr_t, Seen> g_was;       // the objects around the camera at the last look
std::map<uintptr_t, uint64_t> g_close, g_moved;  // since a report was asked for: the objects seen near, and those that moved
std::map<uintptr_t, std::string> g_held;         // and what was held, per person
double g_end = 0, g_lastLook = 0, g_lastLine = 0;
Try g_try;
DoorTry g_door;

std::string hex(uint64_t k) {
    char b[32];
    snprintf(b, sizeof b, "%016llX", (unsigned long long)k);
    return b;
}

std::string tally(const std::map<uintptr_t, uint64_t>& m, int most) {  // "key x count", the most first
    std::map<uint64_t, int> n;
    for (auto& [e, k] : m) n[k]++;
    std::vector<std::pair<int, uint64_t>> v;
    for (auto& [k, c] : n) v.push_back({c, k});
    std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
    std::string s;
    char b[64];
    for (size_t i = 0; i < v.size() && (int)i < most; i++) {
        snprintf(b, sizeof b, "%s%s x%d", i ? ", " : "", hex(v[i].second).c_str(), v[i].first);
        s += b;
    }
    if (v.size() > (size_t)most) { snprintf(b, sizeof b, ", and %zu more models", v.size() - most); s += b; }
    return s.empty() ? "none" : s;
}

// The vehicle the player is in: the nearest one, whose box the player is in (as scene::enter finds it)
Ent vehicleOf(uintptr_t ped) {
    Ent h = handleOf(ped);
    if (!h || !call<bool>(N::IS_IN_VEHICLE, h, false, false, false)) return {};
    V3 p;
    Quat q;
    transformOf(ped, p, q);
    Ent best;
    float d = 4;
    for (uintptr_t v : live(Pool::Vehicle)) {
        V3 vp;
        Quat vq;
        transformOf(v, vp, vq);
        float dv = length(vp - p);
        if (dv < d) { d = dv; best = handleOf(v); }
    }
    return best;
}

struct Hand { uint32_t key = 0; };  // GET_CURRENT_PED_WEAPON: the only one of the three that leaves what is held where it is
Hand hand(uintptr_t ped) {
    Hand r;
    Ent h = handleOf(ped);
    if (!h) return r;
    uint64_t out[2] = {};
    call<bool>(N::CURRENT_PED_WEAPON, h, (void*)out, 0, false);
    r.key = (uint32_t)out[0];
    return r;
}

// The people nearest the camera and what they hold, each by one line. GET_WEAPON_OBJECT_FROM_PED is not asked: it makes
// a body let go of what it holds (seen in game, 2026-12-22: hand2 did, hand1 did not), and so does nothing look for
// handles of held objects any more.
std::map<uintptr_t, std::string> handLines(V3 around) {
    struct Close { uintptr_t p; float d; };
    std::vector<Close> close;
    for (uintptr_t e : live(Pool::Ped)) {
        V3 p;
        Quat q;
        transformOf(e, p, q);
        float d = length(p - around);
        if (d < g_cfg.radius + 20) close.push_back({e, d});
    }
    std::sort(close.begin(), close.end(), [](const Close& a, const Close& b) { return a.d < b.d; });
    if (close.size() > 8) close.resize(8);
    std::map<uintptr_t, std::string> out;
    for (auto& n : close) {
        Hand h = hand(n.p);
        char b[160];
        if (h.key && h.key != kUnarmed) snprintf(b, sizeof b, "%.0f m away, in its hand 0x%08X", n.d, h.key);
        else snprintf(b, sizeof b, "%.0f m away, %s", n.d, h.key == kUnarmed ? "unarmed" : "nothing told");
        out[n.p] = b;
    }
    return out;
}

struct PoolNow { int total, around, moved; };
PoolNow look(V3 around) {  // the object pool, and which of those around moved since the last look
    PoolNow n{0, 0, 0};
    std::unordered_map<uintptr_t, Seen> now;
    for (uintptr_t e : live(Pool::Object)) {
        uint32_t slot;
        if (!slotOf(Pool::Object, e, &slot)) continue;
        n.total++;
        V3 p;
        Quat q;
        transformOf(e, p, q);
        if (length(p - around) > g_cfg.radius + 5) continue;
        n.around++;
        now[e] = {slot, p};
        auto i = g_was.find(e);
        bool moved = i != g_was.end() && i->second.slot == slot && length(p - i->second.p) > 0.05f;
        n.moved += moved;
        if (g_end) {
            g_close[e] = modelOf(e);
            if (moved) g_moved[e] = g_close[e];
        }
    }
    g_was.swap(now);
    return n;
}
// The person nearest the camera but the player, within 12 m: for a try by hand
uintptr_t nearestOther(V3 around) {
    uintptr_t me = localPed(), best = 0;
    float bestD = 12.f;
    for (uintptr_t e : live(Pool::Ped)) {
        if (e == me) continue;
        V3 p;
        Quat q;
        transformOf(e, p, q);
        float d = length(p - around);
        if (d < bestD) { bestD = d; best = e; }
    }
    return best;
}
}  // namespace

// An entity's record for the script that is current, as DELETE_OBJECT and DELETE_PED look it up before they go on: the
// flags byte at +0x70 of it; -1 the entity has none for that script, -2 not read
static int recordFlags(uintptr_t e) {
    if (!siteOk(S_SCRIPT_RECORD)) return -2;
    __try {
        uintptr_t rec = fn<uintptr_t (*)(uintptr_t, uint32_t)>(S_SCRIPT_RECORD.rva)(e + 0x10, rd<uint32_t>((uintptr_t)base + 0xAAD383C));
        return rec ? rd<uint8_t>(rec + 0x70) : -1;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -2; }
}

// The world held by SET_GAME_PAUSED for a few seconds: what goes on meanwhile, to know whether the editor could stand in a
// held world. The native ends with two one-shot bytes the frame's own routine turns into the game's pause (some 900 places
// in the executable ask that byte), and it marks the script that called it as one that goes on running; the mod's tick hangs
// on the native calls of scripts, and skeletons are posed by the game's own routine. A thread of the mod's own lets the world
// go again at the latest, by the engine's own two bytes, should the tick have stopped.
static std::atomic<double> g_holdUntil{0};
static double g_holdNext = 0;
static uint32_t g_holdTicks = 0, g_holdCalls = 0, g_holdFrames = 0;
static void holdSay(const char* how) {
    uint32_t frames = nativeHandler(N::GET_FRAME_COUNT) ? (uint32_t)call<int>(N::GET_FRAME_COUNT) : 0;
    logf("hold: %s: %u ticks of the mod, pose routine calls +%u, frames +%u", how, g_holdTicks, pose::calls.load() - g_holdCalls, frames - g_holdFrames);
}
static void holdTick(double now) {
    g_holdTicks++;
    double until = g_holdUntil.load();
    if (now >= g_holdNext) {
        g_holdNext = now + 0.5;
        char b[48];
        snprintf(b, sizeof b, "%.1f s to go: the mod's tick goes on", until - now);
        holdSay(b);
    }
    if (now >= until) {
        g_holdUntil = 0;
        call(N::GAME_PAUSED, false);
        holdSay("let go by the tick");
    }
}
// ---- research: the memory of a clip (the report research\animclip.md: where in a clip its animation is, and in what form) ---------------
// The face route of PLAY_FACIAL_ANIM ends in "put this clip pointer on that expression object" (game+0x434EB0); hooked, it gives
// real clips. Their memory is copied to clipdump.txt on the tick: the clip, its vtable, the dictionary, and what its pointer fields
// point to, two levels deep, with the pages' protection. Only while a dev command asked for it; nothing is written to the game.
using FaceClip = uint64_t (__fastcall*)(void*, void*, void*, uint64_t);
static FaceClip g_origFaceClip = nullptr;
static std::atomic<bool> g_clipDump{false};
static std::mutex g_dumpMutex;
static std::vector<uintptr_t> g_dumpQueue, g_dumped;
static uint64_t __fastcall hkFaceClip(void* expr, void* clip, void* params, uint64_t immediate) {
    if (g_clipDump.load(std::memory_order_relaxed) && clip) {
        std::lock_guard<std::mutex> l(g_dumpMutex);
        if (g_dumpQueue.size() < 64) g_dumpQueue.push_back((uintptr_t)clip);
    }
    return g_origFaceClip(expr, clip, params, immediate);
}
static void hexDump(std::string& out, uintptr_t at, size_t n, const char* what) {
    std::vector<uint8_t> b(n);
    if (!safeRead((const void*)at, b.data(), n)) {
        out += "  " + std::string(what) + ": unreadable\n";
        return;
    }
    MEMORY_BASIC_INFORMATION mi{};
    VirtualQuery((void*)at, &mi, sizeof mi);
    char line[200];
    snprintf(line, sizeof line, "  %s at %p: state %lX, protect %lX, region %llu bytes\n", what, (void*)at, mi.State, mi.Protect, (unsigned long long)mi.RegionSize);
    out += line;
    for (size_t i = 0; i < n; i += 16) {
        std::string h = "    ", a = "    ";
        for (size_t k = 0; k < 16 && i + k < n; k++) {
            snprintf(line, sizeof line, "%02X ", b[i + k]);
            h += line;
            a += b[i + k] >= 32 && b[i + k] < 127 ? (char)b[i + k] : '.';
        }
        uint64_t q0, q1;
        memcpy(&q0, &b[i], 8);
        memcpy(&q1, &b[i + 8], 8);
        snprintf(line, sizeof line, "  | %016llX %016llX\n", (unsigned long long)q0, (unsigned long long)q1);
        out += h + a + line;
    }
}
static bool looksLikePointer(uint64_t q) { return q > 0x10000 && q < 0x7FFFFFFFFFFFull && !(q & 7) && safeRead((void*)(uintptr_t)q, &q, 8); }
static void dumpClip(uintptr_t clip, std::string& out) {
    char line[240];
    snprintf(line, sizeof line, "clip %p (rva %llX)\n", (void*)clip, (unsigned long long)(clip - (uintptr_t)base));
    out += line;
    uint8_t c[0x100];
    hexDump(out, clip, sizeof c, "the clip");
    if (!safeRead((void*)clip, c, sizeof c)) return;
    auto field = [&](size_t o) { uint64_t q; memcpy(&q, c + o, 8); return q; };
    uintptr_t vt = (uintptr_t)field(0);
    if (looksLikePointer(vt)) {
        std::string v;
        hexDump(v, vt, 0x100, "its vtable");
        // the functions of the vtable as rvas: what the clip's class is
        out += v.substr(0, v.find('\n') + 1);
        uint8_t t[0x100];
        if (safeRead((void*)vt, t, sizeof t))
            for (size_t i = 0; i < 0x100; i += 8) {
                uint64_t f;
                memcpy(&f, t + i, 8);
                snprintf(line, sizeof line, "    vtbl[0x%02zX] = rva %llX%s\n", i, (unsigned long long)(f >= (uint64_t)base ? f - (uint64_t)base : 0), f >= (uint64_t)base && f < (uint64_t)base + 0xB000000 ? "" : " (not in the image)");
                out += line;
            }
    }
    hexDump(out, (uintptr_t)field(0x18), 0x80, "the dictionary (+0x18)");
    for (size_t o : {0x08u, 0x20u, 0x28u, 0x30u, 0x38u}) {
        uintptr_t p = (uintptr_t)field(o);
        if (!looksLikePointer(p)) continue;
        snprintf(line, sizeof line, "  field +0x%02zX\n", o);
        out += line;
        hexDump(out, p, 0x100, "  it");
        uint8_t b[0x40];
        if (!safeRead((void*)p, b, sizeof b)) continue;
        for (size_t k = 0; k < 0x40; k += 8) {  // two levels: what this one points to in its first 0x40 bytes
            uint64_t q;
            memcpy(&q, b + k, 8);
            if (!looksLikePointer((uintptr_t)q) || q == vt || (uintptr_t)q == p) continue;
            snprintf(line, sizeof line, "    field +0x%02zX -> %p's +0x%02zX\n", o, (void*)p, k);
            out += line;
            hexDump(out, (uintptr_t)q, 0x100, "    that");
        }
    }
    out += "\n";
}
static void clipDumpTick() {
    if (!g_clipDump.load(std::memory_order_relaxed)) return;
    std::vector<uintptr_t> queue;
    {
        std::lock_guard<std::mutex> l(g_dumpMutex);
        queue.swap(g_dumpQueue);
    }
    for (uintptr_t clip : queue) {
        if (g_dumped.size() >= 12 || std::find(g_dumped.begin(), g_dumped.end(), clip) != g_dumped.end()) continue;
        g_dumped.push_back(clip);
        std::string out;
        dumpClip(clip, out);
        std::ofstream f(dataDir() / L"clipdump.txt", std::ios::app | std::ios::binary);
        f << out;
        logf("clip dump: clip %p written (%zu so far)", (void*)clip, g_dumped.size());
    }
}
void clipDump(bool on) {
    if (on && !g_origFaceClip) {
        if (!siteOk(S_FACE_CLIP)) { logf("clip dump: this build's face-clip function is not the one read offline"); return; }
        void* t = base + S_FACE_CLIP.rva;
        MH_STATUS s = MH_CreateHook(t, (void*)&hkFaceClip, (void**)&g_origFaceClip);
        if (s == MH_OK) s = MH_EnableHook(t);
        logf("clip dump: hook %s", MH_StatusToString(s));
        if (s != MH_OK) return;
        std::error_code ec;
        std::filesystem::remove(dataDir() / L"clipdump.txt", ec);
    }
    g_clipDump = on;
    logf("clip dump %s%s", on ? "on" : "off", on ? ": the clips the game puts on faces are copied to clipdump.txt (stand where faces are animated)" : "");
}

void bang(int kind) {
    V3 cp = call<V3>(N::FINAL_CAM_COORD), cr = call<V3>(N::FINAL_CAM_ROT, 2);
    if (!finite3(cp) || !finite3(cr)) return;
    V3 p = cp + rotate(quatFromEuler(cr), {0, 1, 0}) * 8.f + V3{0, 0, 0.5f};
    call(N::ADD_EXPLOSION, p, kind, 1.f, true, false, -1.f);
    logf("explosion of kind %d asked 8 m before the camera at %.1f %.1f %.1f", kind, p.x, p.y, p.z);
}

static int g_bangRow = 0;  // the next kind of the row, 0: none
static double g_bangAt = 0;
void bangs() {
    g_bangRow = 1;
    g_bangAt = 0;
    logf("explosions of kinds 1 to 8, one a second, in a row before the camera: look somewhere open");
}
static void bangRow(double now) {
    if (!g_bangRow || now < g_bangAt) return;
    g_bangAt = now + 1.0;
    V3 cp = call<V3>(N::FINAL_CAM_COORD), cr = call<V3>(N::FINAL_CAM_ROT, 2);
    if (finite3(cp) && finite3(cr)) {
        V3 p = cp + rotate(quatFromEuler(cr), {0, 1, 0}) * (8.f + 3.f * g_bangRow) + V3{0, 0, 0.5f};
        call(N::ADD_EXPLOSION, p, g_bangRow, 1.f, true, false, -1.f);
        logf("explosion of kind %d, %d m before the camera", g_bangRow, 8 + 3 * g_bangRow);
    }
    g_bangRow = g_bangRow < 8 ? g_bangRow + 1 : 0;
}

void hold(float seconds) {
    double left = g_holdUntil.load() - nowSec();
    if (left > 0) { logf("hold: the world is held for another %.1f s", left); return; }
    if (!nativeHandler(N::GAME_PAUSED) || !nativeHandler(N::GET_FRAME_COUNT)) { logf("hold: the natives are not in this build"); return; }
    g_holdTicks = 0;
    g_holdCalls = pose::calls.load();
    g_holdFrames = (uint32_t)call<int>(N::GET_FRAME_COUNT);
    g_holdNext = nowSec() + 0.5;
    g_holdUntil = nowSec() + seconds;
    logf("hold: asking the game to hold the world for %.1f s%s", seconds, siteOk(S_WORLD_RESUME) ? "" : " (no watchdog in this build: should the tick stop, the world stays held until the game is left)");
    call(N::GAME_PAUSED, true);
    std::thread([] {
        while (double until = g_holdUntil.load()) {
            Sleep(100);
            if (nowSec() < until + 2) continue;
            g_holdUntil = 0;
            if (siteOk(S_WORLD_RESUME)) __try { fn<void (*)()>(S_WORLD_RESUME.rva)(); } __except (EXCEPTION_EXECUTE_HANDLER) {}
            logf("hold: the tick stopped while the world was held: let go again by the watchdog");
            return;
        }
    }).detach();
}

void tick() {
    double now = nowSec();
    if (g_holdUntil.load() > 0) holdTick(now);
    bool report = g_end != 0;
    if (report || (g_cfg.diagnostics && rec::active())) {  // while a report is waited for, and every second of a recording
        if (!g_lastLook || now - g_lastLook >= 1.0) {
            g_lastLook = now;
            V3 cam = call<V3>(N::FINAL_CAM_COORD);
            PoolNow n = look(cam);
            if (report)
                for (auto& [ped, line] : handLines(cam)) g_held[ped] = line;
            if (report) {
                if (now >= g_end) {
                    logf("objects: %d in the pool, %d near the camera, %zu of those moved while watched", n.total, n.around, g_moved.size());
                    logf("  near the camera, by model: %s", tally(g_close, 12).c_str());
                    logf("  moved, by model: %s", tally(g_moved, 12).c_str());
                    for (auto& [ped, line] : g_held) logf("  person %p, %s", (void*)ped, line.c_str());
                    {  // the three nearest, each its model three ways: the slot's draw handler, the model store, GET_ENTITY_MODEL
                        std::vector<std::pair<float, uintptr_t>> closest;  // (not "near": a macro of the Windows headers)
                        for (auto& [x, seen] : g_was) closest.push_back({length(seen.p - cam), x});
                        std::sort(closest.begin(), closest.end());
                        for (int i = 0; i < 3 && i < (int)closest.size(); i++)
                            logf("  %.1f m: model by the slot's handler %s, by the store %s, by the native %s", closest[i].first, hex(modelOf(closest[i].second)).c_str(),
                                 hex(modelByStore(closest[i].second)).c_str(), hex(modelNative(closest[i].second)).c_str());
                    }
                    g_close.clear(); g_moved.clear(); g_held.clear();
                    g_end = 0;
                }
            } else if (now - g_lastLine >= 5) {
                g_lastLine = now;
                logf("objects: %d in the pool, %d near the camera, %d moved in the last second", n.total, n.around, n.moved);
            }
        }
    }
    bangRow(now);
    clipDumpTick();
    Try& t = g_try;
    // What the game says of the object, by its handle (the one the create task gave): where the natives find it, and its model read from
    // that entity three ways. The first slot of the pool that answered to the handle was kept before: not the object (another model's
    // hash in its draw handler, twice), and the walk that found it made a handle of every object in the pool.
    auto state = [&](const Try& x) {
        bool exists = x.h && call<bool>(N::ENTITY_EXISTS, x.h);
        uintptr_t at = exists ? pointerOf(Pool::Object, x.h) : 0;
        V3 p{};
        Quat q;
        if (at) transformOf(at, p, q);
        char b[260];
        snprintf(b, sizeof b, "the native says it %s; the natives find it at %p%s; its model by the draw handler %s, by the model store %s, by GET_ENTITY_MODEL %s; visible %d, on screen %d; at %.1f %.1f %.1f",
                 exists ? "exists" : "is gone", (void*)at, at && slotOf(Pool::Object, at, nullptr) ? "" : " (not a slot of the pool)", at ? hex(modelOf(at)).c_str() : "-",
                 at ? hex(modelByStore(at)).c_str() : "-", exists ? hex(call<uint64_t>(N::GET_ENTITY_MODEL, x.h)).c_str() : "-", exists ? (int)call<bool>(N::IS_ENTITY_VISIBLE, x.h) : -1,
                 exists ? (int)call<bool>(N::IS_ENTITY_ON_SCREEN, x.h) : -1, p.x, p.y, p.z);
        return std::string(b);
    };
    if (t.state == 1) {  // the create task loads the model itself (ViceHook's spawnObject asks for none)
        uintptr_t e = 0;
        int r = pollSpawn(t.id, &e);
        if (r > 0 && e) {
            t.e = e;
            t.born = t.look = now;
            t.state = 2;
            slotOf(Pool::Object, e, &t.slot);
            t.h = handleOf(e);
            logf("object %s: made in %.2f s: %s", hex(t.key).c_str(), now - t.at, state(t).c_str());
            call(N::FREEZE_ENTITY, t.h, true);
            call(N::SET_ENTITY_INVINCIBLE, t.h, true);
            call(N::SET_ENTITY_VISIBLE, t.h, true);
        } else if (r) { t.state = 0; logf("object %s: the game made none", hex(t.key).c_str()); }
        else if (now - t.at > 20) {
            t.state = 0;
            owned(true);
            logf("object %s: the create task did not finish in 20 s", hex(t.key).c_str());
        }
    } else if (t.state == 2) {
        if (now - t.born >= 8) { deleteEntity(t.e, Pool::Object); t.at = now; t.state = 3; logf("object %s: asked the game to delete it", hex(t.key).c_str()); }
        else if (now - t.look >= 2) {
            t.look = now;
            logf("  %.0f s later: %s", now - t.born, state(t).c_str());
        }
    } else if (t.state == 3 && now - t.at > 1) {  // DELETE_OBJECT says nothing when it will not: what it looked at
        if (!t.h || !call<bool>(N::ENTITY_EXISTS, t.h)) { logf("object %s: gone after DELETE_OBJECT (the native says so)", hex(t.key).c_str()); t.state = 0; }
        else {
            int mission = (int)call<bool>(N::IS_MISSION_ENTITY, t.h);
            uint32_t owner = call<uint32_t>(N::GET_ENTITY_SCRIPT, t.h);
            int flags = t.e ? recordFlags(t.e) : -2;  // of the first slot's record for the script the mod runs as
            char fb[8] = "";
            logf("object %s: STILL there after DELETE_OBJECT: mission entity %d, owned by script thread %u, %s; %s", hex(t.key).c_str(), mission, owner,
                 flags >= 0 ? (snprintf(fb, sizeof fb, "the record's flags 0x%02X", flags), fb) : flags == -1 ? "no record for the script the mod runs as" : "the record not read",
                 state(t).c_str());
            t.state = 0;
        }
    }
    DoorTry& d = g_door;
    if (d.state) {
        auto byMemory = [&] {  // the same door by memory, as the recording will read it
            uintptr_t p = pointerOf(Pool::Vehicle, d.vehicle);
            Door x[8];
            int n = p ? game::doors(p, x, 8) : -1;
            for (int i = 0; i < n; i++) if (x[i].id == d.n) return x[i].ratio;
            return -1.f;
        };
        if (d.state == 1 && now - d.at > 1.5) {
            d.state = 2;
            d.at = now;
            logf("door %d: %.1f s after SET_VEHICLE_DOOR_OPEN the native says %s, and by memory it is %.2f open", d.n, 1.5, doorState(d.vehicle, d.n), byMemory());
        } else if (d.state == 2 && now - d.at > 2) {
            call(N::VEHICLE_DOORS_SHUT, d.vehicle, false);
            d.state = 3;
            d.at = now;
            logf("door %d: asked to shut", d.n);
        } else if (d.state == 3 && now - d.at > 1.5) {
            d.state = 0;
            logf("door %d: %.1f s after SET_VEHICLE_DOORS_SHUT the native says %s, and by memory it is %.2f open", d.n, 1.5, doorState(d.vehicle, d.n), byMemory());
        }
    }
}

void objects(float seconds) {
    g_close.clear(); g_moved.clear(); g_held.clear();
    g_end = nowSec() + (seconds > 0 ? seconds : 2.5);
}

void hands() {
    if (!nativeHandler(N::CURRENT_PED_WEAPON)) { logf("hands: the native is not in this build"); return; }
    auto lines = handLines(call<V3>(N::FINAL_CAM_COORD));
    if (lines.empty()) logf("hands: nobody near the camera");
    for (auto& [ped, line] : lines) logf("hands: person %p, %s", (void*)ped, line.c_str());
}
void looks() {
    if (!look::ready()) { logf("outfit: this build's request function is not recognised: outfits stay off"); return; }
    uintptr_t ped = nearestOther(call<V3>(N::FINAL_CAM_COORD));
    if (!ped) { logf("outfit: nobody but the player within 12 m of the camera"); return; }
    look::tryOne(ped);
}

const char* doorState(Ent vehicle, int door) {
    if (!call<bool>(N::ENTITY_EXISTS, vehicle)) return "no vehicle";
    if (call<bool>(N::VEHICLE_DOOR_FULLY_OPEN, vehicle, door)) return "fully open";
    return call<bool>(N::VEHICLE_DOOR_BROKEN, vehicle, door) ? "broken" : "not fully open";
}

void doors() {
    uintptr_t me = localPed();
    Ent v = me ? vehicleOf(me) : Ent{};
    if (!v) { logf("doors: the player is in no vehicle"); return; }
    uintptr_t ptr = pointerOf(Pool::Vehicle, v);
    Door d[8];
    int n = ptr ? game::doors(ptr, d, 8) : -1;  // by memory, where IS_VEHICLE_DOOR_FULLY_OPEN's core reads it
    int told = nativeHandler(N::NUMBER_OF_VEHICLE_DOORS) ? call<int>(N::NUMBER_OF_VEHICLE_DOORS, v) : -1;
    std::string s;
    char b[160];
    for (int i = 0; i < n; i++) {
        snprintf(b, sizeof b, "%s%d: %.2f open, flags %02X, the native says %s", i ? "; " : "", d[i].id, d[i].ratio, d[i].flags, doorState(v, d[i].id));
        s += b;
    }
    logf("doors: by memory %d [%s] (vehicle %p, model %s); GET_NUMBER_OF_VEHICLE_DOORS says %d", n, s.empty() ? "none" : s.c_str(), (void*)ptr, hex(call<uint64_t>(N::GET_ENTITY_MODEL, v)).c_str(), told);
    if (!ptr) return;
    // the vehicle's skeleton as the pose recording sees it, and the doors' records: to find which of its groups are the doors,
    // so that a replay leaves them to the game's own doors (the glass of a door swinging while the door stays shut)
    uintptr_t st = skeletonOf(ptr);
    std::string g;
    uint32_t gn = st ? rd<uint32_t>(st + 0x14) : 0;
    for (uint32_t i = 0; st && i < gn && i < 56; i++) {
        uintptr_t part = 0;
        uint16_t bones = 0;
        if (!safeRead((void*)(st + 0x18 + 8 * i), &part, 8) || !safeRead((void*)(part + 0x6C), &bones, 2)) continue;
        snprintf(b, sizeof b, "%s%u:%u", i ? " " : "", i, bones);
        g += b;
    }
    logf("doors: the vehicle's skeleton has %u groups (number:bones) [%s]", gn, g.c_str());
    uintptr_t recs = 0;
    int m = game::doors(ptr, d, 8, &recs);
    for (int i = 0; recs && i < m + 4 && i < 32; i++) {
        std::string f;
        uint8_t r[0xC0];
        if (!safeRead((void*)(recs + (uintptr_t)i * 0xC0), r, sizeof r)) break;
        uint32_t id = 0;
        memcpy(&id, r + 0x60, 4);
        for (int o = 0; o < 0xC0; o += 4) {  // small numbers in a record: an index of a group or a bone would be one
            uint32_t w = 0;
            memcpy(&w, r + o, 4);
            if (w && w < 64) { snprintf(b, sizeof b, " +%X=%u", o, w); f += b; }
        }
        logf("doors: record %d (id %u):%s", i, id, f.c_str());
    }
}

void door(int n) {
    if (g_door.state) { logf("a door is being tried already"); return; }
    Ent v = vehicleOf(localPed());
    if (!v) { logf("door: the player is in no vehicle"); return; }
    if (!nativeHandler(N::SET_VEHICLE_DOOR_OPEN) || !nativeHandler(N::VEHICLE_DOOR_FULLY_OPEN)) { logf("door: the natives are not in this build"); return; }
    g_door.vehicle = v;
    g_door.n = n;
    g_door.state = 1;
    g_door.at = nowSec();
    logf("door %d: %s; asking the game to open it", n, doorState(v, n));
    call(N::SET_VEHICLE_DOOR_OPEN, v, n, false, false);
}

void owned(bool force) {
    static double last;
    if (!force && nowSec() - last < 2) return;
    last = nowSec();
    if (!nativeHandler(N::IS_MISSION_ENTITY) || !nativeHandler(N::GET_ENTITY_SCRIPT)) { logf("owned: the natives are not in this build"); return; }
    struct Own { int peds = 0, vehicles = 0; };
    std::map<uint32_t, Own> by;
    int all[2] = {}, loose[2] = {};
    bool names = nativeHandler(N::HASH_OF_THREAD) != nullptr;
    for (Pool pl : {Pool::Ped, Pool::Vehicle})
        for (uintptr_t e : live(pl)) {
            all[pl == Pool::Vehicle]++;
            Ent h = handleIfAny(e);  // no handle made: one without is nobody's
            if (!h) continue;
            if (!call<bool>(N::IS_MISSION_ENTITY, h)) { loose[pl == Pool::Vehicle]++; continue; }
            Own& o = by[call<uint32_t>(N::GET_ENTITY_SCRIPT, h)];
            (pl == Pool::Ped ? o.peds : o.vehicles)++;
        }
    logf("what the game counts against its scripts (it stops a script's spawns at 120 peds and 98 vehicles): in the pools %d peds, %d vehicles; nobody's: %d peds, %d vehicles", all[0], all[1],
         loose[0], loose[1]);
    for (auto& [th, o] : by) {
        char n[40] = "";
        if (names) snprintf(n, sizeof n, " (script %08X)", call<uint32_t>(N::HASH_OF_THREAD, th));
        logf("  script thread %u%s owns %d peds, %d vehicles", th, n, o.peds, o.vehicles);
    }
}

void spawnObject(uint64_t k) {
    if (g_try.state) { logf("an object is being tried already"); return; }
    if (!findModel(k).ok) { logf("object %s: the game has no such model", hex(k).c_str()); return; }
    V3 cp = call<V3>(N::FINAL_CAM_COORD), cr = call<V3>(N::FINAL_CAM_ROT, 2);
    if (!finite3(cp) || !finite3(cr)) { logf("object %s: no camera yet to put it in front of", hex(k).c_str()); return; }
    g_try.key = k;
    g_try.p = cp + rotate(quatFromEuler(cr), {0, 1, 0}) * 5.f;  // where the camera looks, 5 m away
    g_try.id = beginSpawn(Pool::Object, k, g_try.p, 0);
    g_try.at = nowSec();
    g_try.state = 1;
    logf("object %s: asked the game to make it (task %d), 5 m from the camera", hex(k).c_str(), g_try.id);
}
}  // namespace diag
