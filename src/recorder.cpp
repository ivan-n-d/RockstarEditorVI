// Recording a session: every game frame the place of nearby peds and vehicles and the game's camera, and at the pose
// rate their bodies, plus the game's sound.
#include "studio.h"
#include "lod.h"
#include "face.h"
#include "wheels.h"
#include <thread>
#include <unordered_map>
#include <numeric>
#include <algorithm>

namespace rec {
using namespace game;
struct Live { int track; uintptr_t ptr; uint32_t slot; Pool pool; int pose; float moved, posed, away; float wheelHold = 0; bool inView = false, asked = false, bone = false, wornAsked = false;
    float rootZ[2] = {}, rootT[2] = {};  /* the root's height in the world in the two frames captured before, and their times */ int rootHas = 0;  /* how many of them there are */ bool saidAfter = false; int holes = 0, holeSaid = 0;  /* holes of the capture mended: a key's pose that did not go with its place */
     int bare = 0; lod::View lod; pose::Frame last;
     uint32_t winBase = 0, condBits = 0; bool condHas = false; float condDirt = -1.f; };  // when it last moved, its body was asked for; from the camera; in its picture; what it wears was asked for; a skeleton was seen of it, and how often one was asked for in vain; a vehicle's condition as recorded (task 7)
struct PedStat {  // what became of a person's poses (the log)
    uint32_t asked = 0, got = 0, askedInView = 0, gotInView = 0, noSkeleton = 0;
    double ticks = 0, inView = 0;
    float lastPose = -1, longest = 0;
};
static std::vector<PedStat> g_stat;
static int g_outfits, g_noOutfit;  // what people wore: kept by the game, or not
static int g_wornPeople, g_wornKeys, g_noKey;  // what people wore, piece by piece: people with keys, keys, pieces the game gave no key for
static std::shared_ptr<Clip> g_clip;
static std::vector<Live> g_live;
static int g_holstered = 0;  /* looks at what a person holds that found the weapon in its holster: not put into a stand-in's hand */
static int g_holesHeld = 0, g_holesDropped = 0;  /* the holes of the capture mended as they came: place keys held, pose keys left out */
static int g_afterLooked = 0, g_afterBodies = 0, g_afterBones = 0;  /* what the capture does not hold: people looked at, those with other bones after the passes, their bones by the first look */
// loose things that move while the recording runs (objectsTick)
struct ObjLive { int track; uintptr_t ptr; uint32_t slot; double seen; };
struct ObjSeen { uint32_t slot; V3 p; };
static std::vector<ObjLive> g_objs;

// The part ids of a model, discovered once (task 7, build 104): the game knows a vehicle's parts under names or types
// (VI_GET_VEHICLE_PART_ID_FROM_NAME, VI_GET_VEHICLE_PARTS_OF_TYPE — ViceHook's dictionary, their RVAs in the damage component),
// so kPartWords are asked of both and whatever answers is kept for every reading of that model. The session of 30.12 showed
// why this is needed: the indices 0..7 are not part ids — every part probe over them answered nothing on a car with real
// damage (probe99's own lines). What the game's id space holds is learned from the probe's raw cells; the list of words grows there.
static std::unordered_map<uint64_t, std::vector<uint32_t>> g_partIds;
static const std::vector<uint32_t>& partIdsOf(uint64_t model, Ent h) {
    auto it = g_partIds.find(model);
    if (it != g_partIds.end()) return it->second;
    std::vector<uint32_t> ids;
    for (int w = 0; w < kPartWordCount; w++) {
        uint32_t j = joaat(kPartWords[w]);
        if (nativeHandler(N::VI_GET_VEHICLE_PARTS_OF_TYPE)) {
            alignas(16) uint64_t buf[8] = {};
            if (call<bool>(N::VI_GET_VEHICLE_PARTS_OF_TYPE, h, j, (void*)buf)) {
                const uint32_t* p = (const uint32_t*)buf;  // the list's entries are read as part ids, four to a cell, until the game has said otherwise
                for (int k = 0; k < 16 && ids.size() < 48; k++)
                    if (p[k]) ids.push_back(p[k]);
            }
        }
        if (nativeHandler(N::VI_GET_VEHICLE_PART_ID_FROM_NAME)) {
            uint64_t one = 0;
            if (call<bool>(N::VI_GET_VEHICLE_PART_ID_FROM_NAME, h, (int)j, (void*)&one) && (uint32_t)one) ids.push_back((uint32_t)one);
        }
    }
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    return g_partIds.emplace(model, std::move(ids)).first->second;
}
static std::unordered_map<uintptr_t, ObjSeen> g_objWas;
static double g_lastObj;
static constexpr int kMostObjects = 24;
static uint32_t g_objByCar = 0, g_objByMe = 0;  // looks at objects left out: within reach of a vehicle, of the player (the log at the end)
// Bodies no skeleton was ever found of: animals most likely (squirrels, a turtle, a snake took nine of the twenty-four places
// for people in a clip of 2026-12-23, with nothing to pose them: their stand-ins were statues). Left after twenty asks, and
// not taken again for thirty seconds. Where each is until then, by its pointer.
static std::unordered_map<uintptr_t, float> g_noBone;
static constexpr int kBareAsks = 20;

static std::vector<audio::Cut> g_cuts;
static double g_start, g_lastTick, g_lastScan, g_lastPose, g_lastLights, g_lastHand, g_lastWreck, g_lastState, g_lastWheel, g_lastSteer, g_lastHurt;
static float g_t;
static bool g_wantStart;
static int g_wantStop;  // 1 save, 2 throw away
static pose::Frame g_frame;
static face::Recorder g_faces;  // the people's faces of the recording, keyed by track (task 2а, Vice Editor's RecordFaces)
static std::atomic<int> g_saving{0};
// particle effects (ptx.cpp): the keyed family's rules still going, with the clip's effect each is; how many were out of reach and over the list
static std::vector<std::pair<size_t, ptx::Caught>> g_living;
static uint32_t g_fxFar = 0, g_fxFull = 0;
static constexpr int kMostEffects = 3000;

bool active() { return g_clip != nullptr || g_wantStart; }
float elapsed() { return g_clip ? g_t : 0; }
size_t memory() { return g_clip ? g_clip->bytes() : 0; }
bool saving() { return g_saving > 0; }
void start() { if (!active()) g_wantStart = true; }
void stop(bool save) { if (g_clip) g_wantStop = save ? 1 : 2; g_wantStart = false; }

static void begin() {
    g_clip = std::make_shared<Clip>();
    Clip& c = *g_clip;
    GetLocalTime(&c.made);
    char b[64];
    snprintf(b, sizeof b, "Clip %04d-%02d-%02d %02d.%02d.%02d", c.made.wYear, c.made.wMonth, c.made.wDay, c.made.wHour, c.made.wMinute, c.made.wSecond);
    c.id = c.name = b;
    c.session = sessionId();
    c.h = call<int>(N::CLOCK_H);
    c.m = call<int>(N::CLOCK_M);
    c.s = call<int>(N::CLOCK_S);
    scene::readWeather(c.w1, c.w2, c.wp);
    for (auto& l : g_live) lod::release(l.ptr, l.lod);
    g_live.clear();
    g_stat.clear();
    g_objs.clear();
    g_faces.clear();
    g_objWas.clear();
    g_lastObj = 0;
    g_objByCar = g_objByMe = 0;
    g_noBone.clear();
    g_outfits = g_noOutfit = 0;
    g_wornPeople = g_wornKeys = g_noKey = 0;
    g_holesHeld = g_holesDropped = 0;
    g_holstered = 0;
    g_cuts.clear();
    g_t = 0;
    g_living.clear();
    g_fxFar = g_fxFull = 0;
    g_start = g_lastTick = nowSec();
    g_lastScan = g_lastPose = g_lastLights = g_lastWreck = g_lastState = g_lastWheel = g_lastSteer = g_lastHurt = 0;
    if (g_cfg.recordAudio) audio::startCapture();
    render::requestThumbnail();
    fx::record(g_cfg.explosions);  // what explodes from now on is the clip's
    ptx::record(g_cfg.particles);  // and every effect that starts
    logf("recording started%s%s", g_cfg.explosions ? "" : " (explosions off)", g_cfg.particles ? "" : " (effects off)");
}

// Loose things that move while the recording runs (pushed, dropped, thrown, torn off): each a track of its own, of places only.
// Looked for ten times a second among the objects within the recording's radius: one whose place moved by 3 cm or more since
// the look before is written down until it has stood still for a second, at most 24 of them a recording. Left out, and no place
// kept of them (a thing has to move on its own, away from all of these, to be taken):
// - what a person recorded holds: within reach of one it is in a hand most likely, and what is held is put in hands by its own track;
// - what belongs to a vehicle: within 6.5 m of one. A vehicle's wheels and doors are objects of their own in the pool, hanging on
//   it (Redemption Editor's research on this engine's family, vehicles-pieces.md; seen in game on 2026-12-23: five to eight to a
//   car, moving with it, read as "moved"). Made again as objects they were grey shells of cars: a low-poly copy of a car the
//   player had hit, eight vans where one exploded, and cars going by that were never in the clip as vehicles;
// - what rides with the camera: within 8 m of the player. An object of the pool is always where the gameplay camera is, 3 m
//   behind and 1.5 m above the player, 6 m behind in a vehicle (the same clip). Adopted by the clip it was frozen, made the
//   mod's and moved along, and the player's body was not drawn for the whole clip.
// A thing's model is asked of GET_ENTITY_MODEL, as for an object only that native tells it.
static void objectsTick(V3 around) {
    static std::vector<std::pair<V3, uint64_t>> cars;  // where the vehicles are, and their models
    cars.clear();
    for (uintptr_t v : live(Pool::Vehicle)) {
        V3 p;
        Quat q;
        transformOf(v, p, q);
        cars.push_back({p, modelOf(v)});
    }
    uintptr_t mePtr = localPed();
    V3 me{};
    if (mePtr) { Quat w; transformOf(mePtr, me, w); }
    std::unordered_map<uintptr_t, ObjSeen> now;
    for (uintptr_t e : live(Pool::Object)) {
        uint32_t slot;
        if (!slotOf(Pool::Object, e, &slot)) continue;
        V3 p;
        Quat q;
        transformOf(e, p, q);
        if (length(p - around) > g_cfg.radius) continue;
        bool onCar = false;
        for (const auto& c : cars) onCar |= length(p - c.first) < 6.5f;
        if (onCar) { g_objByCar++; continue; }
        if (mePtr && length(p - me) < 8.f) { g_objByMe++; continue; }
        auto was = g_objWas.find(e);
        bool moved = was != g_objWas.end() && was->second.slot == slot && length(p - was->second.p) >= 0.03f;
        now[e] = {slot, p};
        if (!moved) continue;
        int ti = -1;
        for (const auto& o : g_objs)
            if (o.ptr == e && o.slot == slot) { ti = o.track; break; }
        if (ti < 0) {
            bool held = false;  // within reach of a person recorded: in a hand most likely
            for (const auto& l : g_live) {
                if (l.pool != Pool::Ped) continue;
                V3 v;
                Quat w;
                transformOf(l.ptr, v, w);
                if (length(v - p) < 1.5f) { held = true; break; }
            }
            if (held || g_objs.size() >= kMostObjects) continue;
            uint64_t model = modelNative(e);  // as GET_ENTITY_MODEL tells it: the hash by an object's draw handler is not its model's (a bush's, a fence's was read there)
            if (!model) continue;
            for (const auto& c : cars) if (c.second == model) model = 0;  // a vehicle's own, whatever way it got here
            if (!model) continue;
            Track t;
            t.type = 2;
            t.model = model;
            t.ptr = e;
            t.slot = slot;
            ti = (int)g_clip->tracks.size();
            g_clip->tracks.push_back(std::move(t));
            g_stat.emplace_back();
            g_objs.push_back({ti, e, slot, g_t});
            if (g_cfg.diagnostics) logf("object %d (model %016llX) moves from %.2f s on", ti, (unsigned long long)model, g_t);
        }
        Track& t = g_clip->tracks[ti];
        if (t.x.empty() || length(t.x.back().p - p) > 0.003f) t.x.push_back({g_t, p, q});
        for (auto& o : g_objs)
            if (o.track == ti) o.seen = g_t;
    }
    g_objWas.swap(now);
    for (size_t i = 0; i < g_objs.size();)
        if (g_t - g_objs[i].seen > 1.0) g_objs.erase(g_objs.begin() + i);
        else i++;
}

// What a person is doing, as the game is asked of it (the natives are the safe ones of research\replay-natives.md: every one looks
// for nothing before it reads): dead, in a ragdoll, in a vehicle (which seat, which of the recorded vehicles: the one its place is
// within), or on foot still, walking, running, sprinting, and how fast. Written when it changes, and once a second while it goes on.
static void askState(Live& l, Track& t) {
    Ent h = handleOf(l.ptr);
    if (!h || !call<bool>(N::ENTITY_EXISTS, h)) return;
    StateKey k;
    k.t = g_t;
    k.speed = call<float>(N::GET_ENTITY_SPEED, h);
    if (call<bool>(N::IS_PED_DEAD_OR_DYING, h, false)) k.state = kDead;
    else if (call<bool>(N::IS_PED_RAGDOLL, h)) k.state = kRagdoll;
    else if (call<bool>(N::IS_PED_IN_ANY_VEHICLE, h, false, false, false)) {
        k.state = kInVehicle;
        k.seat = (int8_t)call<int>(N::GET_SEAT_PED_IS_USING, h);
        V3 p;
        Quat q;
        transformOf(l.ptr, p, q);
        float best = 3.5f;
        for (const auto& v : g_live) {
            if (v.pool != Pool::Vehicle) continue;
            V3 w;
            Quat z;
            transformOf(v.ptr, w, z);
            float d = length(w - p);
            if (d < best) { best = d; k.vehicle = v.track; }
        }
    } else if (call<bool>(N::IS_PED_STILL, h)) k.state = kIdle;
    else if (call<bool>(N::IS_PED_WALKING, h)) k.state = kWalk;
    else if (call<bool>(N::IS_PED_SPRINTING, h)) k.state = kSprint;
    else if (call<bool>(N::IS_PED_RUNNING, h)) k.state = kRun;
    else k.state = k.speed > 0.3f ? kWalk : kIdle;
    if (t.states.empty()) { t.states.push_back(k); return; }
    const StateKey& last = t.states.back();
    if (last.state == k.state && last.seat == k.seat && last.vehicle == k.vehicle && (k.state == kIdle || k.state == kDead || g_t - last.t < 1.f) && std::abs(last.speed - k.speed) < 0.3f) return;
    if (t.states.size() < 600) t.states.push_back(k);
}

static void drop(size_t i) { pose::release(g_live[i].pose); lod::release(g_live[i].ptr, g_live[i].lod); g_live.erase(g_live.begin() + i); }

// Whether a person recorded stands within reach of a door of the vehicle
static bool someoneBy(uintptr_t veh) {
    V3 p;
    Quat w;
    transformOf(veh, p, w);
    for (const auto& o : g_live) {
        if (o.pool != Pool::Ped) continue;
        V3 q;
        Quat v;
        transformOf(o.ptr, q, v);
        if (length(q - p) < 4.5f) return true;
    }
    return false;
}
// The game takes the garments off a person's skeleton when the person is not in the camera's picture, and for a moment after the
// person first appears: the skeleton then has the body's group only, and a pose taken of it has nothing for the clothes. Seen in a clip
// of 2026-12-22: 6% of the poses of people, in runs of one to five seconds, and on playback the clothes stood on a body that sat
// or lay, for their bones were left as the model rests. So such a pose keeps the garments of the pose before it, the last with them,
// and takes the body of its own.
static void holdGarments(Live& l, pose::Frame& f) {
    if (f.layout.groups.size() > 1) {
        l.last = f;
        return;
    }
    const pose::Frame& last = l.last;
    if (last.bones.empty() || last.layout.groups.empty() || last.layout.groups[0] != f.layout.groups[0] || last.bones.size() <= f.layout.groups[0]) return;
    size_t body = f.layout.groups[0];
    f.bones.resize(last.bones.size());
    for (size_t b = body; b < last.bones.size(); b++) f.bones[b] = last.bones[b];
    f.layout = last.layout;
}

static uint32_t handKey(uintptr_t ped) {  // what it holds: the key GET_CURRENT_PED_WEAPON gives (0 or Unarmed: nothing)
    uint64_t out[2] = {};
    Ent h = handleOf(ped);
    if (!h) return 0;
    // A weapon in its holster is not in the hand: GET_CURRENT_PED_WEAPON names it all the same (a deputy's pistol on his belt, and
    // the stand-in held it drawn: "he holds a pistol he never drew", jerking as he lay, the user, 2026-12-24). The core of this native
    // reads one flag of the weapon component and nothing else.
    if (call<bool>(N::IS_PED_CURRENT_WEAPON_HOLSTERED, h)) {
        call(N::CURRENT_PED_WEAPON, h, (void*)out, 0, false);
        if (out[0]) g_holstered++;
        return 0;
    }
    if (h) call(N::CURRENT_PED_WEAPON, h, (void*)out, 0, false);
    return (uint32_t)out[0];
}

static int trackOf(uint32_t id) {  // the track of the entity the engine knows by that id (the id at +0xA0 of it, as the effect rules keep it)
    for (const auto& l : g_live) {
        uint32_t d = 0;
        if (safeRead((void*)(l.ptr + 0xA0), &d, 4) && d == id) return l.track;
    }
    return -1;
}

// The place key nearest in time to a moment (the pose keys and the place keys are not always one to one)
static size_t nearestPlace(const Track& t, float tt) {
    size_t best = t.x.size();
    float d = 1e9f;
    for (size_t j = t.x.size(); j-- > 0 && t.x[j].t >= tt - 0.15f;) {
        float e = std::abs(t.x[j].t - tt);
        if (e <= d) { d = e; best = j; }
    }
    return best;
}
static void finish(bool save) {
    fx::record(false);
    ptx::record(false);
    std::vector<pose::HandStat> hands(g_clip ? g_clip->tracks.size() : 0);  // what was seen of the bones of the hands (pose.cpp), by person, before the slots go
    int handPeople = 0, handMoving = 0;
    for (const auto& l : g_live)
        if (l.pool == Pool::Ped && l.track >= 0 && l.track < (int)hands.size()) hands[l.track] = pose::handStat(l.pose);
    for (const auto& h : hands) { handPeople += h.bones > 0; handMoving += h.moved > 0 || h.other > 0; }
    while (!g_live.empty()) drop(g_live.size() - 1);
    auto c = g_clip;
    g_clip = nullptr;
    auto sound = std::make_shared<audio::Pcm>(audio::stopCapture());
    if (!save || g_t < 0.5f) { logf("recording thrown away"); notify(save ? "Recording too short: not saved" : "Recording cancelled"); return; }
    c->duration = g_t;
    c->faces = g_faces.tracks();  // the faces of the recording, by track (task 2а)
    if (g_cfg.recordFaces) {  // what became of them (as Vice Editor's log does)
        int moving = 0;
        for (const auto& k : c->faces) moving += k.t.size() > 2;
        logf("faces: %zu recorded, %zu of them moving; %s", c->faces.size(), moving, face::describe().c_str());
    }
    if (g_cfg.diagnostics)
        for (size_t i = 0; i < c->tracks.size(); i++) {  // what became of each person's poses
            const Track& t = c->tracks[i];
            if (t.type || t.x.size() < 2) continue;
            const PedStat& s = g_stat[i];
            logf("person %zu%s %016llX, %.1f to %.1f s: %zu poses, %u taken of %u asked for (in view %u of %u, out of view %u of %u), another layout %u, no skeleton %u, longest pause %.0f ms, in view %.0f%% of the time",
                 i, t.player ? " (the player)" : "", (unsigned long long)t.model, t.first(), t.last(), t.pose.times.size(), s.got, s.asked, s.gotInView, s.askedInView, s.got - s.gotInView,
                 s.asked - s.askedInView, t.pose.misses, s.noSkeleton, s.longest * 1e3, s.ticks > 0 ? 100 * s.inView / s.ticks : 0.0);
            if (i < hands.size() && hands[i].bones)  // the bones of its hands the frame had no channel for (pose.cpp)
                logf("person %zu: the bones of its hands the frame had no channel for: %u a key (the channel: none %u, shared with other bones %u, the marker %u); in the skeleton other than the model rests %u (up to %.0f°), moved since the key before %u (up to %.0f° a key)%s%s",
                     i, hands[i].bones / std::max(1u, hands[i].looks), hands[i].none, hands[i].shared, hands[i].marker, hands[i].other, (double)hands[i].otherMax, hands[i].moved, (double)hands[i].movedMax,
                     hands[i].taken ? "; taken from the skeleton (the test hands)" : "", hands[i].later ? "; other evaluations of its skeleton after a capture" : "");
        }
    if (g_cfg.diagnostics && handPeople) logf("hands: %d people with bones of the hands the frame has no channel for, of them %d with such a bone moving in the skeleton or posed other than the model rests%s", handPeople, handMoving, g_cfg.hands ? " (the test hands was on)" : "");
    if (g_cfg.diagnostics && g_holstered) logf("what they held: %d looks found a weapon in its holster: not in the hand, not given to a stand-in", g_holstered);
    if (g_cfg.diagnostics && (g_holesHeld || g_holesDropped)) logf("the holes of the capture mended as they came: %d place keys held where the body was, %d pose keys left out (a pose that did not go with its place)", g_holesHeld, g_holesDropped);
    // Bodies of which nothing could be posed (an animal that showed a skeleton late, or not for long): not in the file. Their
    // stand-ins would be statues (2026-12-23)
    // Tracks with less than two places go too. Both lots go at once, and the tracks the others name (the vehicle a person sat in,
    // the entity an effect was on) are put right after. Until build 69 the first lot went first and only then were the numbers put
    // right: every track after it kept a number too high by the lot's count, and in a clip of 2026-12-23 all 114 "in vehicle" keys
    // named another vehicle (a woman was put into a parked car 79 m away, and back by the placing: she vanished from her car, which
    // drove off by itself).
    auto kept = [](const Track& t) { return !(t.type == 0 && !t.player && t.pose.times.empty()) && t.x.size() >= 2; };
    std::vector<int32_t> went(c->tracks.size(), -1);  // where each track went: the tracks others name are put right
    for (size_t i = 0, k = 0; i < c->tracks.size(); i++)
        if (kept(c->tracks[i])) went[i] = (int32_t)k++;
    c->tracks.erase(std::remove_if(c->tracks.begin(), c->tracks.end(), [&](const Track& t) { return !kept(t); }), c->tracks.end());
    auto put = [&](int32_t& track) { track = track >= 0 && track < (int32_t)went.size() ? went[track] : -1; };
    for (auto& t : c->tracks)
        for (auto& s : t.states) put(s.vehicle);  // the vehicle a person sat in
    // The particle effects: those whose look is made again another way are left out (an explosion's comes with ADD_EXPLOSION, a burning
    // vehicle's with its exploding again), and the rest by time.
    int byBang = 0, byWreck = 0;
    for (size_t i = 0; i < c->fxs.size();) {
        FxKey& f = c->fxs[i];
        put(f.entity);
        bool out = false;
        for (const auto& b : c->bangs) out |= f.t >= b.t - 0.05f && f.t <= b.t + 0.6f && length(f.p - b.p) < 15.f;
        const Track* on = f.attached == 1 && f.entity >= 0 ? &c->tracks[f.entity] : nullptr;
        bool wrecked = on && on->type == 1 && on->wrecked >= 0 && f.t >= on->wrecked;
        byBang += out && !wrecked;
        byWreck += wrecked;
        if (out || wrecked) c->fxs.erase(c->fxs.begin() + i);
        else i++;
    }
    std::sort(c->fxs.begin(), c->fxs.end(), [](const FxKey& a, const FxKey& b) { return a.t < b.t; });
    logf("effects in the recording: %zu (%u went through the hook since the game started; %u out of reach, %u over the list's %d; left out: %d with explosions, %d on wrecks)", c->fxs.size(), ptx::seen(),
         g_fxFar, g_fxFull, kMostEffects, byBang, byWreck);
    {
        std::map<std::pair<uint32_t, uint32_t>, std::pair<int, int>> n;  // (asset, name) -> (how many, class)
        for (const auto& f : c->fxs) { auto& k = n[{f.asset, f.effect}]; k.first++; k.second = f.cls; }
        std::vector<std::pair<int, std::pair<uint32_t, uint32_t>>> most;
        for (auto& [k, v] : n) most.push_back({v.first, k});
        std::sort(most.begin(), most.end(), [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
        std::string line;
        char b[96];
        for (size_t i = 0; i < most.size() && i < 8; i++) { snprintf(b, sizeof b, "%s%08X/%08X x%d (class %d)", i ? ", " : "", most[i].second.first, most[i].second.second, most[i].first, n[most[i].second].second); line += b; }
        if (!most.empty()) logf("effects, the most of them (asset/name): %s%s", line.c_str(), most.size() > 8 ? ", ..." : "");
        int keyed = 0, ended = 0;
        for (const auto& f : c->fxs) { keyed += f.cls == -1; ended += f.cls == -1 && f.end >= 0; }
        if (keyed) logf("effects of the keyed family: %d, of those the engine had let go of by the end: %d", keyed, ended);
    }
    g_living.clear();
    look::keep(c->id, *c);  // the tracks are as the file will have them: what they wore is remembered by this order
    c->peds = c->vehicles = 0;
    for (auto& t : c->tracks) (t.type == 1 ? c->vehicles : t.type == 2 ? c->objects : c->peds)++;
    c->thumb = render::takeThumbnail();
    size_t poses = 0;
    for (auto& t : c->tracks) poses += t.pose.times.size();
    logf("recording stopped: %.1f s, %zu tracks, %zu poses, %.1f MB in memory; pose routine calls %u, read %u", g_t, c->tracks.size(), poses,
         c->bytes() / 1048576.0, pose::calls.load(), pose::captured.load());
    logf("explosions in the recording: %zu (the hook saw %u since the game started); %d loose things moved (%u looks left out within reach of a vehicle, %u within reach of the player)", c->bangs.size(), fx::seen(), c->objects, g_objByCar, g_objByMe);
    {
        size_t seated = 0;
        for (const auto& t : c->tracks) seated += t.type == 0 && !t.states.empty() && t.states.back().state == kInVehicle;
        logf("people's doings: %zu tracks keep them, %zu end in a vehicle", std::count_if(c->tracks.begin(), c->tracks.end(), [](const Track& t) { return !t.states.empty(); }), seated);
    }
    if (g_cfg.diagnostics && g_cfg.recordWheels) {
        size_t cars = 0, keys = 0, steer = 0;
        for (const auto& t : c->tracks)
            if (t.type == 1 && (!t.wheels.empty() || !t.steer.empty())) { cars++; keys += t.wheels.size(); steer += t.steer.size(); }
        logf("wheels: %zu of %zu vehicles keep a direct state, %zu wheel keys and %zu steering keys; it does not depend on what the player looked at", cars, c->vehicles, keys, steer);
    }
    if (g_cfg.diagnostics && g_cfg.recordDamage) {
        size_t cars = 0, keys = 0, damaged = 0;
        for (const auto& t : c->tracks)
            if (t.type == 1 && !t.damage.empty()) {
                cars++;
                keys += t.damage.size();
                for (const auto& d : t.damage)
                    if (d.bits & 0x00FFFFFFu) { damaged++; break; }
            }
        logf("condition: %zu of %zu vehicles keep one (%zu keys), %zu had damage bits; it does not depend on what the player looked at", cars, c->vehicles, keys, damaged);
    }
    if (g_cfg.outfits) logf("what they wore: the game kept it for %d people, gave none for %d", g_outfits, g_noOutfit);
    logf("what they wore, piece by piece (keys, good in any session): %d people with keys, %d keys; %d pieces the game gave no key for", g_wornPeople, g_wornKeys, g_noKey);
    if (g_cfg.diagnostics && g_afterLooked) logf("what the capture does not hold: of %d people looked at, %d had bones in the skeleton after the passes other than in the frame captured (%d bones by the first look of each)", g_afterLooked, g_afterBodies, g_afterBones);
    notify("Saving clip...");
    g_saving++;
    std::thread([c, sound, cuts = g_cuts] {
        audio::removeCuts(*sound, cuts);
        if (!sound->samples.empty()) c->audio = audio::saveWav(clipsDir() / (wide(c->id) + L".wav"), *sound);
        steadyTimes(*c);
        extendTracks(*c);
        bool ok = saveClip(*c);
        Lock l(g_lock);
        g_saving--;
        ed::clipSaved(ok ? c : nullptr);
        notify(ok ? "Clip saved: " + c->name : "The clip could not be saved");
    }).detach();
}

static void scan(V3 around) {
    struct Cand { float d; uintptr_t p; Pool pool; uint32_t slot; };
    std::vector<Cand> peds, vehs;
    uintptr_t me = localPed();
    for (Pool pl : {Pool::Ped, Pool::Vehicle})
        for (uintptr_t e : live(pl)) {
            V3 p;
            Quat q;
            transformOf(e, p, q);
            float d = length(p - around);
            if (e == me) d = 0;
            uint32_t s;
            if (d > g_cfg.radius || !slotOf(pl, e, &s)) continue;
            (pl == Pool::Ped ? peds : vehs).push_back({d, e, pl, s});
        }
    auto nearest = [](const Cand& a, const Cand& b) { return a.d < b.d; };
    std::sort(peds.begin(), peds.end(), nearest);
    std::sort(vehs.begin(), vehs.end(), nearest);
    int room = g_cfg.maxPeds, vroom = g_cfg.maxVehicles;
    for (auto& l : g_live) (l.pool == Pool::Ped ? room : vroom)--;
    for (auto* list : {&peds, &vehs})
        for (auto& c : *list) {
            bool have = false;
            for (auto& l : g_live) have |= l.ptr == c.p && l.slot == c.slot;
            int& r = c.pool == Pool::Ped ? room : vroom;
            if (have) continue;
            if (c.pool == Pool::Ped) {
                auto nb = g_noBone.find(c.p);
                if (nb != g_noBone.end() && g_t < nb->second) continue;
            }
            if (r <= 0) {  // full: in place of the one farthest away
                int f = -1;
                for (int i = 0; i < (int)g_live.size(); i++)
                    if (g_live[i].pool == c.pool && g_live[i].ptr != me && (f < 0 || g_live[i].away > g_live[f].away)) f = i;
                if (f < 0 || g_live[f].away < c.d * 1.15f + 5) continue;
                drop(f);
                r++;
            }
            r--;
            int ti = -1;  // one that left and came back goes on in its own track
            for (int i = 0; i < (int)g_clip->tracks.size(); i++)
                if (g_clip->tracks[i].ptr == c.p && g_clip->tracks[i].slot == c.slot) ti = i;
            if (ti < 0) {
                ti = (int)g_clip->tracks.size();
                Track t;
                t.type = c.pool == Pool::Ped ? 0 : 1;
                t.player = c.p == me;
                t.model = modelOf(c.p);
                t.ptr = c.p;
                t.slot = c.slot;
                g_clip->tracks.push_back(std::move(t));
                g_stat.emplace_back();
            }
            g_stat[ti].lastPose = -1;  // a pause counts while it is there, not while it was away
            g_live.push_back({ti, c.p, c.slot, c.pool, pose::acquire(), g_t, -1, c.d});
        }
}

void tick() {
    if (g_wantStart && !g_clip) { g_wantStart = false; if (localPed()) begin(); else notify("Load into the game first"); }
    if (!g_clip) return;
    double now = nowSec(), dt = now - g_lastTick;
    if (dt > 0.4) {  // the game was paused or stuck: cut the time out of clip and sound
        g_cuts.push_back({g_lastTick + 0.02, now});
        dt = 0.02;
    }
    g_lastTick = now;
    g_t += (float)dt;

    if (g_t - g_lastObj > 0.1 || g_lastObj == 0) { g_lastObj = g_t + 1e-6; objectsTick(call<V3>(N::FINAL_CAM_COORD)); }
    static std::vector<fx::Caught> caught;  // the explosions since the tick before: each at its own moment between the two
    caught.clear();
    fx::take(caught);
    fx::watch(caught);  // the game's list: what is new in it since the tick before
    for (const auto& c : caught) {
        if (!finite3(c.p) || g_clip->bangs.size() >= 512) continue;
        if (c.listed) {  // one the hook told of a moment before (a car's) is not taken twice: same kind, same place
            bool same = false;
            for (const auto& b : g_clip->bangs)
                if (g_t - b.t < 0.5f && b.type == c.type && length(b.p - c.p) < 2.f) same = true;
            if (same) continue;
        }
        Bang b;
        b.t = std::clamp(g_t - float(now - c.t), 0.f, g_t);
        b.p = c.p; b.type = c.type; b.radius = c.radius; b.reach = c.reach; b.a = c.a; b.b = c.b;
        g_clip->bangs.push_back(b);
        if (g_cfg.diagnostics)
            logf("explosion at %.2f s: kind %d at %.1f %.1f %.1f%s, radius %.1f, reach %.1f, flags %u %u (the record's +0x137: %u, the call's third: %u)", b.t, b.type, b.p.x, b.p.y, b.p.z,
                 c.listed ? ", from the game's list" : "", b.radius, b.reach, b.a, b.b, c.flag137, c.owner);
    }

    V3 cp = call<V3>(N::FINAL_CAM_COORD), cr = call<V3>(N::FINAL_CAM_ROT, 2);
    float fov = call<float>(N::FINAL_CAM_FOV);
    Quat cq = quatFromEuler(cr);
    if (finite3(cp) && finite3(cr)) g_clip->cam.push_back({g_t, cp, cq, fov > 1 && fov < 170 ? fov : 50.f});

    // The particle effects that started since the tick before (ptx.cpp), each at its own moment between the two. Those near the camera
    // are the clip's, as the engine had them; the rest are counted only. The keyed family's are watched from here on: when the engine lets
    // go of one's rule is when it ended, which playback needs to know to let go of its own.
    static std::vector<ptx::Caught> started;
    started.clear();
    ptx::take(started);
    float reach = std::min(g_cfg.radius, 100.f);  // an effect is small: farther than this it is not in the picture
    for (const auto& s : started) {
        if (!finite3(s.p)) continue;
        if (length(s.p - cp) > reach) { g_fxFar++; continue; }
        if ((int)g_clip->fxs.size() >= kMostEffects) { g_fxFull++; continue; }
        FxKey f;
        f.t = std::clamp(g_t - float(now - s.t), 0.f, g_t);
        f.p = s.p;
        memcpy(f.m, s.m, sizeof f.m);
        f.effect = s.effect; f.cls = s.cls; f.scale = s.scale; f.seed = s.seed; f.axis = s.axis; f.attached = s.attached;
        f.asset = ptx::assetOf(s.def, s.effect);
        f.entity = s.attached == 1 ? trackOf(s.entity) : -1;
        if (s.cls == -1) g_living.push_back({g_clip->fxs.size(), s});
        g_clip->fxs.push_back(f);
        if (g_cfg.diagnostics && g_clip->fxs.size() <= 12)
            logf("effect at %.2f s: %08X of asset %08X (class %d) at %.1f %.1f %.1f, scale %.2f, %s%s", f.t, f.effect, f.asset, f.cls, f.p.x, f.p.y, f.p.z, f.scale,
                 f.attached == 1 ? "on an entity" : f.attached == 2 ? "at a place" : "on nothing in particular", f.attached == 1 && f.entity >= 0 ? " of the recording" : "");
    }
    for (size_t i = 0; i < g_living.size();)
        if (ptx::alive(g_living[i].second)) i++;
        else { g_clip->fxs[g_living[i].first].end = g_t; g_living.erase(g_living.begin() + i); }

    bool lightTime = g_t - g_lastLights > 0.08 || g_lastLights == 0;
    if (lightTime) g_lastLights = g_t + 1e-6;
    bool handTime = g_cfg.weapons && (g_t - g_lastHand > 0.25 || g_lastHand == 0);  // what people hold, four times a second
    if (handTime) g_lastHand = g_t + 1e-6;
    bool stateTime = g_t - g_lastState > 0.2 || g_lastState == 0;  // what people are doing, five times a second
    if (stateTime) g_lastState = g_t + 1e-6;
    bool wreckTime = g_t - g_lastWreck > 0.25 || g_lastWreck == 0;  // whether a vehicle is a wreck from now on, four times a second
    if (wreckTime) g_lastWreck = g_t + 1e-6;
    bool hurtTime = g_cfg.recordDamage && (g_t - g_lastHurt > 0.25 || g_lastHurt == 0);  // a vehicle's condition four times a second (task 7)
    if (hurtTime) g_lastHurt = g_t + 1e-6;
    bool wheelTime = g_cfg.recordWheels && (g_t - g_lastWheel > 0.1 || g_lastWheel == 0);  // each wheel ten times a second
    if (wheelTime) g_lastWheel = g_t + 1e-6;
    bool steerTime = g_cfg.recordWheels && (g_t - g_lastSteer > 0.25 || g_lastSteer == 0);  // the driver's input four times a second
    if (steerTime) g_lastSteer = g_t + 1e-6;
    Ent playerCar = localPed() ? call<Ent>(N::GET_VEHICLE_PED_IS_USING, handleOf(localPed()), false) : Ent{};
    // the poses of the last frame and the places it was drawn at belong together
    for (size_t i = 0; i < g_live.size();) {
        Live& l = g_live[i];
        uint32_t s;
        if (!slotOf(l.pool, l.ptr, &s) || s != l.slot) { drop(i); continue; }
        Track& t = g_clip->tracks[l.track];
        XKey k{g_t};
        transformOf(l.ptr, k.p, k.q);
        l.away = length(k.p - cp);
        if (l.away > g_cfg.radius * 1.4f && l.ptr != localPed()) { drop(i); continue; }
        if (t.x.empty() || length(t.x.back().p - k.p) > 0.002f) l.moved = g_t;
        t.x.push_back(k);
        if (t.type == 1 && t.look.parts.empty() && g_t - t.x.front().t < 3) car::read(l.ptr, t.look);  // a new one gets its parts late
        if (t.type == 1 && lightTime) { uint32_t on = car::lights(l.ptr); if (t.lights.empty() || t.lights.back().on != on) t.lights.push_back({g_t, on}); }
        if (t.type == 1 && g_cfg.doors && lightTime) {  // the doors while they move, and every 2 s otherwise
            Door d[8];
            int n = doors(l.ptr, d, 8);
            if (n >= 0) {
                DoorKey k;
                k.t = g_t;
                for (int i = 0; i < n; i++) k.ratio[d[i].id] = d[i].ratio;
                k.n = n ? 8 : 0;
                bool keep = t.door.empty() || t.door.back().n != k.n;
                for (int i = 0; i < 8 && !keep; i++) keep = std::abs(t.door.back().ratio[i] - k.ratio[i]) > 0.01f;
                if (t.door.empty() || keep || g_t - t.door.back().t > 2) t.door.push_back(k);
            }
        }
        if (t.type == 1 && hurtTime) {  // task 7: the vehicle's condition — windows, tyres, broken doors, siren, dirt; read as Vice Editor's recordVehicle does, on change only. A window already not intact when the car is first seen is missing or rolled down, not broken (an undamaged car read 0x3C there); only ones that break during the clip are kept
            static int hurtNatives = -1;
            if (hurtNatives < 0) {
                hurtNatives = nativeHandler(N::WINDOW_INTACT) && nativeHandler(N::TYRE_BURST) && nativeHandler(N::NUMBER_OF_VEHICLE_DOORS) && nativeHandler(N::SIREN_ON) && nativeHandler(N::DIRT_GET) ? 1 : 0;
                if (!hurtNatives && g_cfg.diagnostics) logf("vehicle condition: a native of it is not in this build (windows/tyres/doors/siren/dirt); nothing will be kept");
            }
            Ent h = handleOf(l.ptr);
            if (hurtNatives == 1 && h) {
                uint32_t win = 0;
                for (int w = 0; w < 8; w++)
                    if (!call<bool>(N::WINDOW_INTACT, h, w)) win |= 1u << w;
                if (!l.condHas) l.winBase = win;
                uint32_t bits = win & ~l.winBase;
                int nd = call<int>(N::NUMBER_OF_VEHICLE_DOORS, h);
                for (int d = 0; d < nd && d < 8; d++)
                    if (call<bool>(N::VEHICLE_DOOR_BROKEN, h, d)) bits |= 1u << (16 + d);
                for (int i = 0; i < 8; i++)
                    if (call<bool>(N::TYRE_BURST, h, i, false)) bits |= 1u << (8 + i);
                if (call<bool>(N::SIREN_ON, h)) bits |= 1u << 24;
                float dirt = call<float>(N::DIRT_GET, h);
                if (!std::isfinite(dirt)) dirt = l.condHas ? l.condDirt : 0.f;
                // build 104 (task 7): the vehicle's own damage state, read with the natives ViceHook's dictionary verifies —
                // whole damage, condition, deformation level, body and engine health; and the hurt parts by their ids. Every
                // read guarded: a native that is not there leaves its field at -1 and nothing of it is kept or applied
                float dmg = -1.f, cond = -1.f, deform = -1.f, body = -1.f, engine = -1.f;
                if (nativeHandler(N::VI_GET_VEHICLE_DAMAGE)) { float x = call<float>(N::VI_GET_VEHICLE_DAMAGE, h); if (std::isfinite(x)) dmg = x; }
                if (nativeHandler(N::VI_GET_VEHICLE_CONDITION)) { float x = call<float>(N::VI_GET_VEHICLE_CONDITION, h, false); if (std::isfinite(x)) cond = x; }
                if (nativeHandler(N::VI_GET_VEHICLE_DEFORMATION_LEVEL)) { float x = call<float>(N::VI_GET_VEHICLE_DEFORMATION_LEVEL, h); if (std::isfinite(x)) deform = x; }
                if (nativeHandler(N::GET_VEHICLE_BODY_HEALTH)) { float x = call<float>(N::GET_VEHICLE_BODY_HEALTH, h); if (std::isfinite(x)) body = x; }
                if (nativeHandler(N::GET_VEHICLE_ENGINE_HEALTH)) { float x = call<float>(N::GET_VEHICLE_ENGINE_HEALTH, h); if (std::isfinite(x)) engine = x; }
                PartDmg pd[16];
                uint32_t np = 0;
                if (nativeHandler(N::VI_GET_VEHICLE_PART_DAMAGE_RATIO))
                    for (uint32_t id : partIdsOf(t.model, h)) {
                        if (np >= 16) break;
                        float r = call<float>(N::VI_GET_VEHICLE_PART_DAMAGE_RATIO, h, (int)id);
                        if (std::isfinite(r) && r > 0.01f) pd[np++] = {id, r};
                    }
                DamageKey k;
                k.t = g_t;
                k.bits = bits;
                k.dirt = dirt;
                k.dmg = dmg;
                k.cond = cond;
                k.deform = deform;
                k.body = body;
                k.engine = engine;
                k.nParts = np;
                for (uint32_t q = 0; q < np; q++) k.parts[q] = pd[q];
                auto moved = [](float a, float b, float e) { return (a < 0 || b < 0) ? a != b : std::abs(a - b) > e; };
                bool changed = !l.condHas;
                if (!changed) {
                    const DamageKey& o = t.damage.back();
                    changed = bits != o.bits || std::abs(dirt - o.dirt) > 0.02f || moved(k.dmg, o.dmg, 0.01f) || moved(k.cond, o.cond, 0.005f) ||
                              moved(k.deform, o.deform, 0.005f) || moved(k.body, o.body, 1.f) || moved(k.engine, o.engine, 1.f) || k.nParts != o.nParts;
                    for (uint32_t q = 0; !changed && q < np; q++)
                        if (k.parts[q].id != o.parts[q].id || std::abs(k.parts[q].ratio - o.parts[q].ratio) > 0.01f) changed = true;
                }
                if (changed && t.damage.size() < 10000) {
                    t.damage.push_back(k);
                    if (g_cfg.diagnostics && t.damage.size() == 1)
                        logf("vehicle %d: its condition kept from %.2f s on (bits %08X, dirt %.2f, damage %.3f, condition %.3f, deformation %.3f, body %.1f, engine %.1f, %u part%s hurt)",
                             l.track, g_t, bits, dirt, dmg, cond, deform, body, engine, np, np == 1 ? "" : "s");
                }
                l.condHas = true;
                l.condBits = bits;
                l.condDirt = dirt;
            }
        }
        if (t.type == 1 && steerTime) {  // the driver's input, as a track rather than a rarely evaluated wheel bone
            Ent h = handleOf(l.ptr);
            if (h) {
                float value = wheels::steeringAngle(h);
                if (t.steer.empty() || std::abs(t.steer.back().value - value) > 0.005f || g_t - t.steer.back().t > 1.f) {
                    if (t.steer.size() < 100000) t.steer.push_back({g_t, value});
                }
            }
        }
        if (t.type == 1 && wheelTime) {  // read the component directly: a distant car's pose job may not run at all
            Ent h = handleOf(l.ptr);
            float angle[wheels::kMaxWheels], spin[wheels::kMaxWheels];
            int n = h ? wheels::read(h, angle, spin) : 0;
            if (n > 0) {
                bool own = h == playerCar;
                if (!own) {  // other cars: every moving one, and a moment longer after a slip (burnouts and locked brakes)
                    float r = wheels::radius(h), ground = call<float>(N::GET_ENTITY_SPEED, h), slip = 0.f;
                    for (int k = 0; k < std::min(n, 4); ++k) slip = std::max(slip, std::abs(std::abs(spin[k]) * r - ground));
                    if (r > 0.f && slip > 3.f) l.wheelHold = g_t + 0.3f;
                    bool moving = ground > 0.5f;
                    if (!moving && slip <= 3.f && g_t > l.wheelHold) n = 0;
                }
            }
            if (n > 0) {
                WheelKey k;
                k.t = g_t;
                for (int j = 0; j < wheels::kMaxWheels; ++j) k.spin[j] = spin[j];
                if (t.wheels.empty()) {
                    for (int j = 0; j < wheels::kMaxWheels; ++j) k.angle[j] = angle[j];
                } else {
                    const WheelKey& previous = t.wheels.back();
                    float dt = g_t - previous.t;
                    for (int j = 0; j < wheels::kMaxWheels; ++j) k.angle[j] = previous.angle[j] - 0.5f * (previous.spin[j] + spin[j]) * dt;
                }
                wheels::Springs up;
                k.suspension = wheels::readSprings(h, up);
                if (k.suspension)
                    for (int j = 0; j < wheels::kMaxWheels; ++j) k.springs[j] = wheels::packSpring(up.up[j][0], up.up[j][1]);
                if (t.wheels.size() < 100000) {
                    t.wheels.push_back(k);
                    if (g_cfg.diagnostics && t.wheels.size() == 1) logf("vehicle %d: wheels recorded directly (%d), steering and suspension kept", l.track, n);
                }
            }
        }
        if (t.type == 1 && wreckTime && t.wrecked < 0) {  // not driveable any more: a wreck from this moment on, made one again on playback
            Ent h = handleOf(l.ptr);
            if (h && !call<bool>(N::IS_VEHICLE_DRIVEABLE, h, true, false)) {  // the second flag on: without it the game answers by the vehicle's kind only (the executable, game+0x4AA7C20); twice in a row, that a moment's state is not a wreck
                if (t.wrecked == -2.f) {
                    t.wrecked = g_t - 0.25f;
                    logf("vehicle %d: a wreck from %.2f s on", l.track, t.wrecked);
                } else t.wrecked = -2.f;
            } else if (t.wrecked == -2.f) t.wrecked = -1.f;
        }
        if (!t.type && stateTime) askState(l, t);
        if (!t.type && handTime) {
            uint32_t key = handKey(l.ptr);
            if (t.hand.empty() || t.hand.back().key != key) t.hand.push_back({g_t, key});
        }
        if (t.type) {
            if (pose::takeCapture(l.pose, g_frame)) t.pose.add(g_t, g_frame);
        } else {
            PedStat& s = g_stat[l.track];
            bool seen = diag::inView(cp, cq, fov, k.p);
            s.ticks++;
            s.inView += seen;
            l.inView = seen;
            // what it wears, kept by the game for its stand-in (look.cpp): asked for the first time it is asked for a pose within the
            // recording's radius, in the picture or not (seen in game on 2026-12-22: of 64 people 17 had it, the ones in the picture;
            // a stand-in without it is in other clothes, and its garments get no pose), 120 people at most a recording
            if (l.away < g_cfg.radius && g_cfg.outfits && !t.player && !t.outfit && !l.asked && g_outfits + g_noOutfit < 120) {
                l.asked = true;
                t.outfit = look::save(l.ptr);
                if (t.outfit) g_outfits++; else g_noOutfit++;
            }
            if (!t.player && !l.wornAsked && l.away < g_cfg.radius) {  // what it wears, piece by piece: the key of each piece, good in any run of the game (look.cpp)
                l.wornAsked = true;
                int n = look::worn(l.ptr, t.worn);
                if (n >= 0) { g_wornPeople += !t.worn.empty(); g_wornKeys += (int)t.worn.size(); g_noKey += n - (int)t.worn.size(); }
            }
            if (pose::takeCapture(l.pose, g_frame)) {
                if (l.pool == Pool::Ped) holdGarments(l, g_frame);
                t.pose.add(g_t, g_frame);
                if (g_cfg.recordFaces && l.pool == Pool::Ped) {  // the face with the pose (Vice Editor's RecordFaces, task 2а): the numbers it is shaped from, as the passes read them
                    static face::Now s_face;
                    if (face::latest(l.pose, s_face)) g_faces.add(uint16_t(l.track), g_t, s_face);
                }
                // A hole of the capture (the user, 2026-12-24: "a hand sticks out of the ground" for a frame as a man is knocked
                // down). The engine changes the origin of a body a frame before the pose follows when a ragdoll begins (the origin
                // goes on the ground), and once in a ragdoll the frame held the animation's pose for one key while the origin stayed
                // on the ground: in both the pose of a key does not go with the place of it, and the body is under the ground for that
                // key. Known by the root of the pose: the origin's place with the root bone's place in it is 0.3 m or more lower than
                // in both the keys next to it (in seven clips, 341 people: six keys, and nothing else). Where the origin jumped at that
                // key the place is held where the body was (builds 77 to 79 did so where the root stood still within a centimetre: a
                // body bending as the blow landed moved three to seven centimetres, and was let be); where it did not, the pose key is
                // the intruder and is taken out. Seen a key late: the key after it must be there. A person in a vehicle is not looked
                // at: one in a fast-climbing one has its origin jump a frame at a time.
                if (l.pool == Pool::Ped && !g_frame.bones.empty() && g_frame.bones[0].ps == pose::kValue && (t.states.empty() || t.states.back().state != kInVehicle)) {
                    float r = t.x.back().p.z + rotate(t.x.back().q, g_frame.bones[0].p).z;
                    if (l.rootHas >= 2 && pose::holeKey(l.rootZ[0], l.rootZ[1], r)) {
                        float depth = std::min(l.rootZ[0], r) - l.rootZ[1];
                        size_t j1 = nearestPlace(t, l.rootT[1]), j0 = nearestPlace(t, l.rootT[0]);
                        if (j1 < t.x.size() && j0 < t.x.size() && j1 != j0) {
                            if (std::abs(t.x[j1].p.z - t.x[j0].p.z) >= 0.3f) {
                                t.x[j1].p = t.x[j0].p;
                                t.x[j1].q = t.x[j0].q;
                                l.holes++;
                                g_holesHeld++;
                                if (!l.holeSaid++) logf("person %d at %.2f s: for one key the root of its pose stood %.2f m lower than in both the keys next to it, and its origin had jumped there: the place held where the body was", l.track, (double)l.rootT[1], (double)depth);
                            } else if (t.pose.times.size() >= 3 && std::abs(t.pose.times[t.pose.times.size() - 2] - l.rootT[1]) < 0.002f) {
                                t.pose.erase(t.pose.times.size() - 2);
                                l.holes++;
                                g_holesDropped++;
                                if (!l.holeSaid++) logf("person %d at %.2f s: for one key the frame held a pose %.2f m lower than in both the keys next to it while its origin stood still: that pose key left out", l.track, (double)l.rootT[1], (double)depth);
                            }
                        }
                    }
                    l.rootZ[0] = l.rootZ[1];
                    l.rootZ[1] = r;
                    l.rootT[0] = l.rootT[1];
                    l.rootT[1] = g_t;
                    l.rootHas = std::min(l.rootHas + 1, 2);
                } else l.rootHas = 0;
                s.got++;
                s.gotInView += seen;
                if (s.lastPose >= 0) s.longest = std::max(s.longest, g_t - s.lastPose);
                s.lastPose = g_t;
                if (g_cfg.diagnostics && l.pool == Pool::Ped && !l.saidAfter) {  // once a person: the frame captured against its skeleton after the passes
                    pose::Diff d;
                    if (pose::afterCapture(l.pose, g_frame, d)) {
                        l.saidAfter = true;
                        g_afterLooked++;
                        if (d.offN) {
                            g_afterBodies++;
                            g_afterBones += (int)d.offN;
                            std::string list;
                            for (uint32_t k = 0; k < d.offN && k < 16; k++) {
                                char one[64];
                                snprintf(one, sizeof one, "%s%u(%.2f m, %.0f°)", k ? ", " : "", d.off[k], (double)std::max(0.f, d.offP[k]), (double)std::max(0.f, d.offQ[k]));
                                list += one;
                            }
                            logf("person %d at %.2f s: what the capture does not hold: %u of %u bones of the frame are other in the skeleton after the passes (moved at most %.2f m, bone %u; turned at most %.0f°, bone %u): %s%s", l.track, (double)g_t, d.offN, d.compared, (double)d.dp, d.boneP, (double)d.dq, d.boneQ, list.c_str(), d.offN > 16 ? " ..." : "");
                        }
                    }
                }
            }
        }
        i++;
    }
    if (g_t - g_lastScan > 0.5 || g_lastScan == 0) { g_lastScan = g_t + 1e-6; scan(cp); }
    if (g_t - g_lastPose >= 1.0 / g_cfg.poseRate - 0.004 || g_lastPose == 0) {
        g_lastPose = g_t + 1e-6;
        // Not FORCE_PED_AI_AND_ANIMATION_UPDATE, tried until 2026-12-22: for people in the street it writes through a component they have
        // none of (handler game+0x4BC9FF0: the write at the start of game+0x1FB81D0 without a look for nothing), the game hung and
        // went down with the first recording. force_anim is read as off (common.cpp).
        static std::vector<size_t> bare;  // those left this time: no skeleton in kBareAsks asks
        bare.clear();
        for (size_t i = 0; i < g_live.size(); i++) {
            Live& l = g_live[i];
            // parked, and nobody recorded stands by it: a door's bones are the car's, and asked for twice a second a door opening came out
            // in slow steps in game (2026-12-22)
            if (l.pool == Pool::Vehicle && g_cfg.parkedThrottle && g_t - l.moved > 1 && l.posed >= 0 && g_t - l.posed < 0.5f && !someoneBy(l.ptr)) continue;
            l.posed = g_t;
            uintptr_t st = skeletonOf(l.ptr);
            if (l.pool == Pool::Ped) {
                if (g_cfg.forceUpdate && l.inView) lod::askUpdate(l.ptr);  // in the picture: its pose is evaluated every frame
                if (g_cfg.keepVisible) lod::seen(l.ptr);  // its garments stay on its skeleton, and go into the recording
                if (g_cfg.recordLodHold) lod::hold(l.ptr, l.lod);  // the engine's detail of it held at the best, that the pose taken is the full one
                PedStat& s = g_stat[l.track];
                s.asked++;
                s.askedInView += l.inView;
                s.noSkeleton += st == 0;
                l.bone |= st != 0;
                if (!l.bone && ++l.bare >= kBareAsks && l.ptr != localPed()) bare.push_back(i);
            }
            pose::setSkeleton(l.pose, st); pose::requestCapture(l.pose);
        }
        for (size_t k = bare.size(); k-- > 0;) {
            Live& l = g_live[bare[k]];
            g_noBone[l.ptr] = g_t + 30.f;
            if (g_cfg.diagnostics) logf("person %d left out: no skeleton found in %d asks (an animal most likely)", l.track, l.bare);
            drop(bare[k]);
        }
    }

    if (g_t >= g_cfg.maxSeconds) { notify("Recording limit reached"); g_wantStop = 1; }
    static int every;
    if (++every % 120 == 0 && g_clip->bytes() > size_t(g_cfg.maxMemoryMB) << 20) { notify("Recording memory limit reached"); g_wantStop = 1; }
    if (g_wantStop) { finish(g_wantStop == 1); g_wantStop = 0; }
}
}  // namespace rec
