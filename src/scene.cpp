// Playing a clip back in the world: the recorded peds and vehicles (the same ones while they are still there, new ones
// of the same model otherwise) are put where they were each frame, in the pose they had, and everything else is hidden.
#include "studio.h"
#include "lod.h"
#include "sites.h"
#include "face.h"
#include "wheels.h"
#include "dust.h"
#include "photostudio.h"
#include "objects.h"
#include "MinHook.h"
#include <fstream>
#include <unordered_map>

namespace scene {
using namespace game;
std::atomic<bool> hideHud{false};
constexpr uint32_t kUnarmed = 0x5595784F;  // what GET_CURRENT_PED_WEAPON says of an empty hand (ViceHook)

struct Actor {
    int track = -1;
    Pool pool = Pool::Ped;
    uintptr_t ptr = 0;
    uint32_t slot = 0;
    bool spawned = false, visible = true, failed = false;
    Model model;
    uint16_t req = 0;
    int birth = 0;  // being created
    double born = -100;
    int tries = 0;
    double asked = 0;
    int pose = -1;
    V3 p0;  // where an adopted one was
    Quat q0;
    V3 last;
    Quat lastQ;                          // the turn the engine left it with at the tick before (the test "tilt": only the first tick has no comparison)
    bool lastQSet = false;
    double lastAt = 0;                  // when it was placed at last
    bool here = false;                  // in the picture
    bool dressed = false;               // has its look
    int dressing = 0, checked = 0, settled = 0;
    float far_ = 1e9f;
    bool inView = false;
    double missing = 0;                 // since when the export waits for it
    bool given = false;                 // and no longer does
    float doorCmd[8] = {};              // what was last asked of each of its doors
    bool doorSet[8] = {};
    int doorLag[8] = {};                 // consecutive ticks a door lagged its target (build 110)
    uint32_t condSet = 0;               // vehicles: the condition bits written to this stand-in (task 7): windows | tyres << 8 | broken doors << 16 | siren << 24
    bool condHas = false;               // its condition was applied at least once
    uint32_t partsSig = 0;              // build 111 (T4): a signature of the part damages last applied, so they are put on only when they change (the SET is an event; asking it every tick fights the placement)
    bool partsSolid = false;            // build 111 (T4): the car was made solid to let the part-damage event dispatch (an inert body has no listener); to be let go again
    bool probed = false;                // build 99: the vehicle-damage natives probe ran over it once
    float dirtSet = -1.f;               // its dirt level as set (-1: not yet)
    float bodySet = -1.f, engineSet = -1.f;  // build 104: its body and engine health as set (-1: not yet) — the recording's own numbers, put back as numbers
    uint32_t glass = 0; int glassTick = -1;  // windows still to break, and the ticks spent on them (-1: not started) (task 7, Vice Editor's breakGlass)
    double looseAt = -100;        // when the "aloose" hold of this body was last switched (hysteresis, build 97): a state key near its threshold would otherwise flap down/up every tick and each switch is a frame the engine gets at the matrix (the video of 30.12)
    uint32_t handBase = 0, handNow = 0;  // what the person held when the clip began, and what its stand-in holds now
    int giveId = 0;                      // an item on its way into the stand-in
    uint32_t giveKey = 0, got[4] = {};  // and the ones it was given
    int gotN = 0;
    uint32_t refused[4] = {};           // the ones the game would not give: not asked for again
    int refusedN = 0;
    uint32_t collectionOf = 0;          // the weapon the synchronous give was tried for
    int rearmed = 0;                    // how often the game had put its weapon away and it was put back
    look::Dress dress;                  // being dressed as the recording saw it
    look::Keys keys;                    // the same by the keys of the pieces (the test "okeys": a clip of another session)
    lod::View lod;                      // the engine's detail of it, held at the best while it is on stage
    bool dressWanted = false, dressSaid = false;
    bool wrecked = false;               // made a wreck, as the recording has it from some moment on
    bool seated = false;                // put into a seat of the clip's vehicle, where the game animates it
    float seatKey = -1;                 // the doing it was seated for
    int seatTries = 0;
    int seatDrift = 0;                  // how often it was found away from where the recording has it, and told of
    double seatAt = 0;                   // when it is asked for the seat again
    double seatedAt = 0;                 // when the game took it into the seat
    float seatSaid = -1.f;              // the key of the recording last said of as naming a vehicle far from the person
    float seatSaid2 = -1.f;             // the key last said of as one the game would not seat it for
    V3 seatLocal;                       // where the recording had the body in its car as it was seated: let out of the seat when the recording has it away from there
    bool seatHas = false;
    float seatSaid3 = -1.f;             // the key last said of as one it left its seat in
    float seatSaid4 = -1.f;             // the key last said of as one whose seat waits for its limbs
    bool justWarped = false;             // warped out of a seat this tick: the next setTransform is a warp, not the smooth path (the seat's place still reads for one tick)
    bool looseHold = false;              // let go of the freeze and gravity off because the recording has it down (actorLoose, tasks.md 19): the engine does not hold an unfrozen body upright
    bool jerk = false;                  // jjerk looks at this body
    struct Tick { float t = 0, e[3] = {}, dp = 0, dq = 0, ro = 0; uint32_t pb = 0; };  // jcatch: what a tick found
    Tick tick[16] = {};
    uint32_t tickN = 0;                 // jcatch: how many ticks were taken
    double tickDump = -100;             // jcatch: when this body was last said of
    bool tickSeen = false;              // jcatch: looked at in the window going on
    bool hit = false;                    // collide: found to have collided with something in the window
    double carrying = -100;             // vehicles: when somebody was last seated in it by the game
    int carried = 0;                    // and how often it was placed by the game's own command for that
    int brainSaid = 0;                  // how often the log told of its stopped brain
    std::vector<float> travel;          // vehicles: forward distance at each place key, for wheels without a detailed recording
    bool wheelPose = false;             // vehicles: its recorded pose is left to the engine while its wheel component is written (task 17)
    dust::State dust;                   // vehicles: the cosmetic effects at their tyre contacts
};
static bool g_open;
static std::shared_ptr<Clip> g_clip;
static std::vector<Actor> g_actors;
struct Hidden { uintptr_t p; uint32_t slot; Pool pool; Ent h; bool seen; };
static std::vector<Hidden> g_hidden;
static int g_cam;
static int g_tick;
static double g_clipAt;
static float g_at;  // where in the clip we are
// The game holds some 200 of a script's peds and vehicles, and a drive passes more: only those around this moment exist.
constexpr float kAhead = 5, kBehind = 2;
constexpr int kMost = 170;
constexpr int kMostOf[3] = {118, 96, 150};  // people, vehicles, loose things: the game stops a script's spawns at 120 and 98 of the first two (ViceHook's findings on this build), of the third none seen under 200
static float away(const Track& t) { return std::max({0.f, t.begin() - g_at, g_at - t.end()}); }  // 0: it is there now
static bool wanted(const Track& t) { return !t.x.empty() && g_at > t.begin() - kAhead && g_at < t.end() + kBehind; }
static bool faraway(const Track& t) { return t.x.empty() || g_at < t.begin() - kAhead * 2 || g_at > t.end() + kBehind * 2; }
// the world as it was
static uintptr_t g_me;
static V3 g_mePos;
static Quat g_meQuat;
static Ent g_myVehicle;
static int g_h, g_m, g_s;
static uint32_t g_w1, g_w2;
static float g_wp;
static double g_unfreezeAt;
static Ent g_landing;
static std::vector<pose::Bone> g_bones;
static Mine g_mine;
static std::atomic<bool> g_restage{false};
static std::vector<uint32_t> g_fxAsked;   // the assets of the clip's particle effects, asked for when it comes on stage (fxCome)
static void fxCome(const Clip& c);
const Mine& myCar() { return g_mine; }
void restage() { g_restage = true; }

// ---- HUD: the game draws its 2D UI from one list ------------------------------------------------------------
using DrawList = void (*)(void*);
static DrawList g_drawList;
static void hkDrawList(void* filter) { if (!hideHud.load(std::memory_order_relaxed)) g_drawList(filter); }
// The hook is there only while the editor is open: other mods (Menyoo's Hide HUD) want the same function, and refuse it
// when it is not as the game made it. One that came first is a jump through the 8 bytes behind it, which can be hooked too.
static void hudHook() {
    static bool on, bad;
    static double last;
    if (bad || !known) return;
    void* t = base + S_UI_EXEC_DRAW_LIST.rva;
    if (hideHud) {
        last = nowSec();
        if (on) return;
        static const uint8_t jump[6] = {0xFF, 0x25};
        uint8_t b[16];
        bool read = safeRead(t, b, 16), other = read && !memcmp(b, jump, 6);
        if (!read || (!other && memcmp(b, S_UI_EXEC_DRAW_LIST.b, 16))) { bad = true; logf("HUD hook: not the expected code, the HUD stays"); return; }
        MH_STATUS a = MH_CreateHook(t, (void*)&hkDrawList, (void**)&g_drawList);
        if (a == MH_OK) a = MH_EnableHook(t);
        on = a == MH_OK;
        bad = !on;
        logf("HUD hook: %s%s", MH_StatusToString(a), other ? ", over another mod's" : "");
    } else if (on && nowSec() - last > 1) {
        MH_STATUS a = MH_DisableHook(t);
        if (a == MH_OK) a = MH_RemoveHook(t);
        on = false;
        bad = a != MH_OK;
        logf("HUD hook taken out: %s", MH_StatusToString(a));
    }
}

void readWeather(uint32_t& w1, uint32_t& w2, float& pct) {
    alignas(16) uint32_t a[4] = {}, b[4] = {};
    alignas(16) float p[4] = {};
    call(N::GET_WEATHER, (void*)a, (void*)b, (void*)p);
    w1 = a[0]; w2 = b[0]; pct = p[0];
}
static void setWeather(uint32_t w1, uint32_t w2, float pct, bool freeze) { if (w1) call(N::SET_WEATHER, w1, w2 ? w2 : w1, std::clamp(pct, 0.f, 1.f), freeze); }

static bool alive(const Actor& a) { uint32_t s; return a.ptr && slotOf(a.pool, a.ptr, &s) && s == a.slot; }

// How an actor is held while the clip is on stage. Frozen and without collision, as it always was: placed every frame by the recording,
// nothing of the world pushes it. Off (actor_freeze 0, actor_collision 1) the game's physics goes with it, as Redemption Editor keeps
// its puppets active: an experiment for what the game simulates on a body, hair and cloth, which breaks on a held one.
// FREEZE_ENTITY is a count in this game (the player was seen frozen several times over). Setting it repeatedly adds counts;
// releasing it once leaves the body frozen. Keep the requested state instead of adding another hold.
static void setFrozen(Ent h, bool on) {
    if (on) {
        if (!call<bool>(N::IS_FROZEN, h)) call(N::FREEZE_ENTITY, h, true);
    } else {
        for (int n = 0; n < 8 && call<bool>(N::IS_FROZEN, h); n++) call(N::FREEZE_ENTITY, h, false);
    }
}
static void held(Ent h) {
    if (g_me && h == handleOf(g_me)) return;  // the player is never re-held here: hold() keeps him frozen and out of the physics flags himself, and the complete-collision native must not touch him (build 76: after the editor he fell through the ground, and the weak restore did not give it back)
    setFrozen(h, g_cfg.actorFreeze);
    call(N::SET_ENTITY_COLLISION, h, g_cfg.actorCollision, false, true);
    // Vice Editor's makeActor (replay.cpp:593): beside the weak off, the complete native — (e, FALSE, TRUE) takes the body out of
    // the engine's physics scene for good, so there is no capsule to ground it and no upright stance to hold it with; (e, TRUE,
    // TRUE) puts it back (their physicsBack). Set once at the hold, never flipped back and forth (their vehicleclip.cpp:181:
    // flipping corrupts the physics). The engine had a lying stand-in by the ears while this was missing (out since build 77):
    // jsync of 30.12 shows it held 0.3 to 1.0 m above the recording, upright, fighting every placement — up to 3.5 m/s of push
    // after a recorded fall, then a constant offset for seconds (tasks.md 10).
    if (nativeHandler(N::SET_ENTITY_COMPLETELY_DISABLE_COLLISION)) call(N::SET_ENTITY_COMPLETELY_DISABLE_COLLISION, h, g_cfg.actorCollision != 0, true);
}
void rehold() {
    int n = 0;
    for (auto& a : g_actors)
        if (alive(a)) {
            Ent h = handleOf(a.ptr);
            bool wasLoose = a.looseHold;
            bool gravityBack = wasLoose && a.pool == Pool::Ped && nativeHandler(N::SET_ENTITY_HAS_GRAVITY);
            if (gravityBack) call(N::SET_ENTITY_HAS_GRAVITY, h, true);
            held(h);
            if (gravityBack && g_cfg.diagnostics) logf("person %d: rehold: gravity on, frozen now %d", a.track, (int)call<bool>(N::IS_FROZEN, h));
            a.looseHold = false; n++;
        }  // re-held frozen: a body the recording has down is let go again tick by tick (actorLoose)
    logf("the actors are held now by: frozen %d, collision %d, each frame a warp %d, ragdoll allowed %d, tasks their own %d, invincible %d (%d actors told)", (int)g_cfg.actorFreeze, (int)g_cfg.actorCollision, (int)g_cfg.actorWarp,
         (int)g_cfg.actorRagdoll, (int)g_cfg.actorTasks, (int)g_cfg.actorInvincible, n);
}
void relod() {  // the dev command "lod": how far the actors are drawn in full detail, told to those on stage now
    int n = 0;
    if (g_cfg.actorLod > 0)
        for (auto& a : g_actors)
            if (alive(a)) { call(N::SET_ENTITY_LOD_DIST, handleOf(a.ptr), g_cfg.actorLod); n++; }
    logf("the actors' distance of full detail: %d (%d actors told)", g_cfg.actorLod, n);
}
void relodVehicles() {  // the dev command "vlod": the clip's vehicles' detail multiplier, told to those on stage now
    int n = 0;
    for (auto& a : g_actors)
        if (a.pool == Pool::Vehicle && alive(a)) { call(N::VEHICLE_LOD, handleOf(a.ptr), g_cfg.vehicleLod); n++; }
    logf("the clip's vehicles' detail multiplier %.2f (%d vehicles told)", g_cfg.vehicleLod, n);
}
// The engine's detail of a person on stage, held at the best (lod.cpp). Said when the engine puts its own back after a tick:
// then what asks the LOD through the getter still sees the engine's, and lod_hook 1 is the other half of it.
// The engine poses a body by the detail of its animation object, which goes by the body's distance from the engine's focus
// (`jslots`, 2026-12-23: 3 at 40 m and more, few of its bones posed, 20 to 30 passes a second or fewer). Held at LOD 0, such a body
// was drawn with every garment over bones the engine had not posed: the stretched skin and cloth of the user's pictures, with every
// turn of the camera that brought more of them in view. With the focus following the camera (build 67) the engine itself gives the
// bodies near the camera their best detail; the far ones are let to its own (lodnear), as any far person of the street is.
// The dev command "jjerk": the body looked at while it jerks — the stand-in nearest the camera, or that track's
bool jerkLook(double seconds, int track) {
    float best = 1e9f;
    V3 cam = cameraPos();
    Actor* chosen = nullptr;
    for (auto& a : g_actors) {
        a.jerk = false;
        if (!a.ptr || a.pool != Pool::Ped) continue;
        const Track& tr = g_clip->tracks[a.track];
        if (track < 0 ? tr.player : a.track != track) continue;
        V3 at;
        Quat q;
        transformOf(a.ptr, at, q);
        float d = length(at - cam);
        if (d < best) { best = d; chosen = &a; }
    }
    if (!chosen) return false;
    chosen->jerk = true;
    pose::jerkBegin(skeletonOf(chosen->ptr), seconds);
    return true;
}

static void holdLod(Actor& a) {
    static double saidAt = 0;
    static int again = 0;
    if (a.pose >= 0) lod::animLodHold(pose::bodyOf(a.pose));
    int detail = g_cfg.lodNearOnly && a.pose >= 0 ? pose::animDetail(a.pose) : -1;
    if (detail >= 2) {
        pose::farLet();
        if (a.lod.held != 0xFF) lod::release(a.ptr, a.lod);
        return;
    }
    if (g_cfg.keepVisible) lod::seen(a.ptr);
    if (!g_cfg.actorLodHold || !lod::hold(a.ptr, a.lod) || ++again < 3 || nowSec() - saidAt < 2) return;
    saidAt = nowSec();
    again = 0;
    if (g_cfg.diagnostics) logf("the engine puts its own LOD back on person %d after a tick (lodhook 1 makes all that asks the LOD see 0)", a.track);
}
// The brain of a person on stage stopped: as Redemption Editor's puppets have none. A sixth of the people are looked at a
// tick: one that began to walk, run, shoot or fight has its tasks cleared at once.
static int g_brainsStopped = 0;
static void inert(Actor& a) {
    // A body just made, or one the game is dressing again, is asked of nothing yet: in a clip of the same session (2026-12-24,
    // 22 stand-ins dressed) IS_PED_IN_WRITHE faulted on one, and the game went down
    if (nowSec() - a.born < 2.0 || (a.dress.state > 0 && a.dress.state < 3)) return;
    Ent h = handleOf(a.ptr);
    const char* what = call<bool>(N::IS_PED_SHOOTING, h) ? "shooting" : call<bool>(N::IS_PED_RUNNING_MELEE_TASK, h) ? "in a fight" : call<bool>(N::IS_PED_IN_COMBAT, h, Ent{}) ? "in combat"
                   : call<bool>(N::IS_PED_RUNNING, h) ? "running" : call<bool>(N::IS_PED_WALKING, h) ? "walking" : nullptr;  // IS_PED_IN_WRITHE is not asked: it faulted on a stand-in twice (2026-12-24: task 9, and the crash at the staging of a clip of the same session), and a body in writhe stands still anyway
    if (!what) return;
    call(N::CLEAR_TASKS_NOW, h, false, false);
    call(N::BLOCK_EVENTS, h, true);
    g_brainsStopped++;
    if (a.brainSaid < 2) { a.brainSaid++; logf("person %d: its own brain was %s in the editor: stopped", a.track, what); }
}
int brainsStopped() { return g_brainsStopped; }
// The dev commands arag, atask, ainv: what hold() does with a person's ragdoll, tasks and events, and life, told to the people on stage now
// ---- collide: whether the game finds a body colliding with anything (the dev command "collide [seconds]") ----------------------
// Redemption Editor's puppets are kept from every pair of the engine's physics (docs/research/peds-puppets.md), and the user saw
// the player's foot push a stand-in lying on the ground under it (2026-12-24). For that long every person on stage within 40 m of
// the camera is asked each tick (HAS_ENTITY_COLLIDED_WITH_ANYTHING): who is found colliding, how often; said while it goes (24
// lines at the most) and once at the end.
static std::atomic<double> g_collideUntil{0};
static bool g_collideOn = false;
static uint32_t g_collideLooked = 0, g_collideTicks = 0, g_collideBodies = 0, g_collideSaid = 0;
void collideArm(double seconds) {
    g_collideUntil.store(nowSec() + seconds, std::memory_order_relaxed);
    g_collideLooked = g_collideTicks = g_collideBodies = g_collideSaid = 0;
    for (auto& a : g_actors) a.hit = false;
    logf("collide: on for %.0f s: every person on stage within 40 m of the camera is asked each tick whether the game finds it colliding with anything", seconds);
}
static void collideLook(Actor& a, bool player, float t, const V3& p, const V3& cam) {
    double now = nowSec();
    if (now > g_collideUntil.load(std::memory_order_relaxed) || length(p - cam) > 40.f) return;
    if (!nativeHandler(N::HAS_ENTITY_COLLIDED_WITH_ANYTHING)) return;
    g_collideLooked++;
    if (!call<bool>(N::HAS_ENTITY_COLLIDED_WITH_ANYTHING, handleOf(a.ptr))) return;
    g_collideTicks++;
    if (!a.hit) {
        a.hit = true;
        g_collideBodies++;
    }
    if (g_collideSaid++ < 24) logf("collide: %s %d has collided with something, at clip %.2f s", player ? "the player," : "person", a.track, (double)t);
}
static void collideSummary() {
    double now = nowSec();
    if (now < g_collideUntil.load(std::memory_order_relaxed)) g_collideOn = true;
    else if (g_collideOn) {
        g_collideOn = false;
        logf("collide: over: %u ticks of looking, %u found a person colliding with something; %u people did", g_collideLooked, g_collideTicks, g_collideBodies);
        g_collideLooked = g_collideBodies = 0;
    }
}
// The dev command "skel": the bones of a person on stage as the engine keeps them: that track's, or the stand-in on foot nearest
// the camera whose body is a small one (150 bones at the most: the street's people, 95 to 131 bones, whose bones go off).
int skeletonLook(int track) {
    float best = 1e9f;
    V3 cam = cameraPos();
    Actor* chosen = nullptr;
    for (auto& a : g_actors) {
        if (!a.ptr || a.pool != Pool::Ped) continue;
        if (track >= 0 ? a.track != track : g_clip->tracks[a.track].player || a.seated || pose::bonesOf(a.pose) == 0 || pose::bonesOf(a.pose) > 150) continue;
        V3 at;
        Quat q;
        transformOf(a.ptr, at, q);
        float d = length(at - cam);
        if (d < best) { best = d; chosen = &a; }
    }
    if (!chosen) return -1;
    logf("skel: person %d (%s), %u bones in its skeleton", chosen->track, g_clip->tracks[chosen->track].player ? "the player" : "a stand-in", pose::bonesOf(chosen->pose));
    pose::skeletonDump(skeletonOf(chosen->ptr));
    return (int)chosen->track;
}
// The dev command "jsync": the timeline of one body for that long: every tick of the mod (the clip time, the place), every pose
// job of it and every time the engine asks where its bones are (the sample of the recording each read, the engine's frame number),
// by the wall clock: in which order the engine asks, poses and draws, and whether what poses a body and what places it read
// one and the same sample. The stand-in on foot nearest the camera that replays, or that track's. The track number is the
// one the editor shows ("Person 28", "Vehicle 3", "Player"): the count of tracks of the same kind, not the index of the
// tracks array. The index a track of another kind was recorded at is not what the editor shows, so a number taken from
// the editor must be turned into the index here (build 88: `jsync 10 28` on the deputy of 05:01 answered "no such body on
// stage" twice, because the count of people is not the index of the track).
static int displayToIndex(int display) {
    if (display < 1 || !g_clip) return -1;
    int n = 0;
    for (int i = 0; i < (int)g_clip->tracks.size(); i++) {
        const Track& tr = g_clip->tracks[i];
        if (tr.player) continue;
        if (tr.type == 0 && ++n == display) return i;  // the people, in the order the editor lists them
    }
    return -1;
}
int syncStart(double seconds, int track) {
    float best = 1e9f;
    V3 cam = cameraPos();
    Actor* chosen = nullptr;
    int want = track >= 0 ? displayToIndex(track) : -1;
    if (track >= 0 && want < 0) { logf("jsync: no Person %d in this clip", track); return -1; }
    for (auto& a : g_actors) {
        if (!a.ptr || a.pool != Pool::Ped) continue;
        const Track& tr = g_clip->tracks[a.track];
        if (want < 0 ? (tr.player || a.seated || a.pose < 0 || !pose::replaying(a.pose)) : a.track != want) continue;
        V3 at;
        Quat q;
        transformOf(a.ptr, at, q);
        float d = length(at - cam);
        if (d < best) { best = d; chosen = &a; }
    }
    if (!chosen || chosen->pose < 0) return -1;
    pose::syncBegin(chosen->pose, seconds);
    return (int)chosen->track;
}
// ---- jcatch: what the engine does to a body after the mod's tick -----------------------------------------------------------
// The mod places a body and puts its pose up at its tick, early in the frame; what the engine makes of it after that is drawn.
// Looked at each tick: every stand-in on foot that replays within 35 m of the camera: where the engine left the entity against
// where the mod put it the tick before, and how far the bones of its skeleton are from the recording (the skeleton as it stands at
// the tick: what the frame before drew). A body 6 cm off its place or its root, or with a bone 8 cm or 12 degrees from the
// recording, is said of with its last twelve ticks (three seconds apart at the least, forty-eight times at most); every two
// seconds a line of how many are off, the player's own numbers beside them for a measure. On by itself for two minutes as a clip
// comes on stage, and by the dev command "jcatch [seconds]".
static std::atomic<double> g_catchUntil{0};
static std::atomic<uint32_t> g_catchDumps{0};
static double g_catchNext = 0;
static bool g_catchOn = false;
static uint32_t g_catchLooks = 0, g_catchBad = 0;
static float g_catchOff = 0, g_catchDp = 0, g_catchDq = 0;
static int g_catchTrack = -1;
static uint32_t g_catchBone = 0;
static void catchReset() {
    g_catchLooks = g_catchBad = 0;
    g_catchOff = g_catchDp = g_catchDq = 0;
    g_catchTrack = -1;
    g_catchBone = 0;
    for (auto& a : g_actors) a.tickSeen = false;
}
void catchArm(double seconds) {
    g_catchUntil.store(nowSec() + seconds, std::memory_order_relaxed);
    g_catchDumps.store(0, std::memory_order_relaxed);
    g_catchNext = 0;
    g_catchOn = false;
    catchReset();
    logf("jcatch: on for %.0f s: a body found off its recording is said of (where the engine left it, the bones of its skeleton, its root)", seconds);
}
static void catchLook(Actor& a, const V3& was, const V3& put, float t) {
    pose::Diff d;
    uintptr_t sk = skeletonOf(a.ptr);
    if (!sk || !pose::snapshot(sk) || !pose::deviation(a.pose, &g_bones, d) || !d.compared) return;
    V3 off = was - put;
    Actor::Tick& k = a.tick[a.tickN % 16];
    k.t = t;
    k.e[0] = off.x; k.e[1] = off.y; k.e[2] = off.z;
    k.dp = d.dp; k.pb = d.boneP; k.dq = d.dq; k.ro = d.rootOff;
    bool had = a.tickN > 0;
    a.tickN++;
    a.tickSeen = true;
    g_catchLooks++;
    double now = nowSec();
    if (now > g_catchUntil.load(std::memory_order_relaxed)) return;
    float away = length(off);
    if (!had || !(away > 0.06f || d.rootOff > 0.06f || d.dp > 0.08f || d.dq > 12.f)) return;
    g_catchBad++;
    if (d.dp > g_catchDp || g_catchTrack < 0) {
        g_catchDp = d.dp; g_catchDq = d.dq; g_catchOff = away; g_catchTrack = (int)a.track; g_catchBone = d.boneP;
    }
    if (now - a.tickDump < 3.0 || g_catchDumps.load(std::memory_order_relaxed) >= 48) return;
    a.tickDump = now;
    g_catchDumps.fetch_add(1, std::memory_order_relaxed);
    logf("jcatch: person %d (the pose slot %d) off its recording at clip %.2f s: the entity %.3f m from where the mod put it the tick before (%+.2f %+.2f %+.2f); the bones of its skeleton against the recording: bone %u %.3f off, bone %u turned %.0f°; the root %.3f off; the farthest: %u %.2f, %u %.2f, %u %.2f, %u %.2f; %u bones looked at",
         a.track, a.pose, (double)t, (double)away, (double)off.x, (double)off.y, (double)off.z, d.boneP, (double)d.dp, d.boneQ, (double)d.dq, (double)d.rootOff,
         d.top[0], (double)d.topD[0], d.top[1], (double)d.topD[1], d.top[2], (double)d.topD[2], d.top[3], (double)d.topD[3], d.compared);
    if (d.offN) {  // which bones: moved (m) and turned (°); -1 where the one is not recorded
        std::string list;
        for (uint32_t k = 0; k < d.offN && k < 24; k++) {
            char one[64];
            snprintf(one, sizeof one, "%s%u(%.2f m, %.0f°)", k ? ", " : "", d.off[k], (double)std::max(0.f, d.offP[k]), (double)std::max(0.f, d.offQ[k]));
            list += one;
        }
        logf("jcatch:   the bones off, %u%s: %s", d.offN, d.offN > 24 ? " (the first 24)" : "", list.c_str());
    }
    logf("jcatch:   the last ticks (clip time; the entity off where it was put, x y z; the worst bone, m; the worst turn, °; the root, m):");
    for (uint32_t j = a.tickN < 12 ? 0 : a.tickN - 12; j < a.tickN; j++) {
        const Actor::Tick& q = a.tick[j % 16];
        logf("jcatch:     %6.2f  %+.2f %+.2f %+.2f  %.2f  %3.0f  %.2f", (double)q.t, (double)q.e[0], (double)q.e[1], (double)q.e[2], (double)q.dp, (double)q.dq, (double)q.ro);
    }
}
static void catchSummary(float t) {
    double now = nowSec();
    if (now >= g_catchUntil.load(std::memory_order_relaxed)) {
        if (g_catchOn) logf("jcatch: over at clip %.1f s: %u bodies said of", (double)t, g_catchDumps.load());
        g_catchOn = false;
        g_catchNext = 0;
        return;
    }
    if (!g_catchOn) {
        g_catchOn = true;
        g_catchNext = now + 2;
        catchReset();
        return;
    }
    if (now < g_catchNext) return;
    g_catchNext = now + 2;
    uint32_t bodies = 0;
    for (auto& a : g_actors) bodies += a.tickSeen;
    uint32_t looks = g_catchLooks, bad = g_catchBad;
    float pdp = 0, pdq = 0;
    uint32_t pb = 0;
    if (g_clip)
        for (auto& a : g_actors) {
            if (!a.ptr || !g_clip->tracks[a.track].player || a.pose < 0 || !pose::replaying(a.pose)) continue;
            pose::Diff d;
            uintptr_t sk = skeletonOf(a.ptr);
            if (sk && pose::snapshot(sk) && pose::deviation(a.pose, nullptr, d)) { pdp = d.dp; pdq = d.dq; pb = d.boneP; }
            break;
        }
    logf("jcatch: clip %.1f s, the last 2 s: %u bodies looked at, %u ticks of %u off their recording; worst: person %d, the entity %.2f m from where it was put, bone %u %.2f off, turned %.0f°; the player, for a measure: bone %u %.2f off, turned %.0f°; %u said of",
         (double)t, bodies, bad, looks, g_catchTrack, (double)g_catchOff, g_catchBone, (double)g_catchDp, (double)g_catchDq, pb, (double)pdp, (double)pdq, g_catchDumps.load());
    catchReset();
}
// ---- T1 research tools (build 111): different views of the engine's fight, not jsync again -------------------------
// jsync answers only "where is the entity vs the recording". These answer the other questions the ~100 jsync runs
// could not: what velocity the engine imparts, whether it reverts the flags we set, and what happens on player contact.
// readVelocity: the engine's own velocity vector of an entity (physics component 0x50BB780 by the id at +0x9C, then
// 0x4E40A00 writes 16 bytes to its second argument — verified by disassembly: vmovaps [rdx], xmm0 of body+0x80).
static bool readVelocity(uintptr_t ent, V3& out) {
    __try {
        if (!game::siteOk(S_PHYSICS_COMPONENT) || !game::siteOk(S_PHYSICS_GET_VELOCITY)) return false;
        uintptr_t comp = fn<uintptr_t (*)(uint32_t)>(S_PHYSICS_COMPONENT.rva)(rd<uint32_t>(ent + 0x9C));
        if (!comp) return false;
        alignas(16) V3 v{};
        fn<void (*)(uintptr_t, V3*)>(S_PHYSICS_GET_VELOCITY.rva)(comp, &v);
        out = v;
        return finite3(v);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// jphys: one body, every tick — the full physics state against the recording. The flagship T1 instrument.
static std::atomic<double> g_physUntil{0};
static uintptr_t g_physBody = 0;
static int g_physLastRag = -1, g_physLastFrozen = -1, g_physLastDead = -1;
static V3 g_physLastVel{};
void physArm(double seconds, int track) {
    float best = 1e9f;
    V3 cam = cameraPos();
    Actor* chosen = nullptr;
    int want = track >= 0 ? displayToIndex(track) : -1;
    for (auto& a : g_actors) {
        if (!a.ptr || a.pool != Pool::Ped) continue;
        const Track& tr = g_clip->tracks[a.track];
        if (want < 0 ? (tr.player || a.seated || a.pose < 0 || !pose::replaying(a.pose)) : a.track != want) continue;
        V3 at; Quat q; transformOf(a.ptr, at, q);
        float d = length(at - cam);
        if (d < best) { best = d; chosen = &a; }
    }
    if (!chosen) { logf("jphys: no such body on stage%s", track >= 0 ? " (that Person number)" : ""); return; }
    g_physBody = chosen->ptr;
    g_physUntil.store(nowSec() + seconds, std::memory_order_relaxed);
    g_physLastRag = g_physLastFrozen = g_physLastDead = -1;
    g_physLastVel = {};
    logf("jphys: person %d for %.0f s — each tick: the entity vs the recording (place, up), the engine's velocity vector, frozen/ragdoll/dead read back, the recording's state, the root bone. Transitions and velocity spikes said apart.", chosen->track, seconds);
}
static void physLook(Actor& a, const Track& tr, float t, const V3& p, const Quat& q) {
    if (a.ptr != g_physBody || nowSec() > g_physUntil.load(std::memory_order_relaxed)) return;
    Ent h = handleOf(a.ptr);
    if (!h) return;
    V3 is, vel{}; Quat iq;
    transformOf(a.ptr, is, iq);
    bool hasVel = readVelocity(a.ptr, vel);
    float speed = call<float>(N::GET_ENTITY_SPEED, h);
    int frozen = call<bool>(N::IS_FROZEN, h) ? 1 : 0;
    int rag = call<bool>(N::IS_PED_RAGDOLL, h) ? 1 : 0;
    int dead = call<bool>(N::IS_PED_DEAD_OR_DYING, h) ? 1 : 0;
    V3 upWas = rotate(q, V3{0, 0, 1}), upIs = rotate(iq, V3{0, 0, 1});
    const StateKey* st = tr.stateAt(t);
    V3 gap = is - p;
    logf("jphys: %.3f clip %.3f sample %u: gap %+.3f %+.3f %+.3f (%.3f m); up rec %+.2f %+.2f %+.2f body %+.2f %+.2f %+.2f; vel %+.2f %+.2f %+.2f (speed %.2f%s); frozen %d rag %d dead %d; rec state %d seat %d",
         nowSec(), (double)t, pose::sampleOf(a.pose), (double)gap.x, (double)gap.y, (double)gap.z, (double)length(gap),
         (double)upWas.x, (double)upWas.y, (double)upWas.z, (double)upIs.x, (double)upIs.y, (double)upIs.z,
         (double)vel.x, (double)vel.y, (double)vel.z, (double)speed, hasVel ? "" : ", vec n/a", frozen, rag, dead, st ? (int)st->state : -1, st ? (int)st->seat : -3);
    if (rag != g_physLastRag && g_physLastRag >= 0) logf("jphys:   RAGDOLL %d -> %d at clip %.3f (the engine's own transition)", g_physLastRag, rag, (double)t);
    if (frozen != g_physLastFrozen && g_physLastFrozen >= 0) logf("jphys:   FROZEN %d -> %d at clip %.3f (we did not ask for it)", g_physLastFrozen, frozen, (double)t);
    if (dead != g_physLastDead && g_physLastDead >= 0) logf("jphys:   DEAD %d -> %d at clip %.3f", g_physLastDead, dead, (double)t);
    if (hasVel && length(vel - g_physLastVel) > 0.5f) logf("jphys:   VELOCITY SPIKE %+.2f %+.2f %+.2f -> %+.2f %+.2f %+.2f at clip %.3f (the engine pushed it)", (double)g_physLastVel.x, (double)g_physLastVel.y, (double)g_physLastVel.z, (double)vel.x, (double)vel.y, (double)vel.z, (double)t);
    g_physLastRag = rag; g_physLastFrozen = frozen; g_physLastDead = dead;
    if (hasVel) g_physLastVel = vel;
}
// jflags: every stand-in, every tick — read the state back and say only when it CHANGES (which bodies the engine
// transitions / freezes / kills despite what we set). Tests the build-107 hypothesis "the engine returns the flags".
static std::atomic<double> g_flagsUntil{0};
struct FlagState { int frozen = -1, rag = -1, dead = -1; };
static std::map<uintptr_t, FlagState> g_flags;
void flagsArm(double seconds) {
    g_flagsUntil.store(nowSec() + seconds, std::memory_order_relaxed);
    g_flags.clear();
    logf("jflags: every stand-in for %.0f s — said only when frozen/ragdoll/dead changes (the engine reverting or transitioning despite our flags).", seconds);
}
static void flagsLook(Actor& a, float t) {
    if (nowSec() > g_flagsUntil.load(std::memory_order_relaxed) || a.pool != Pool::Ped || !a.ptr || a.ptr == g_me) return;
    Ent h = handleIfAny(a.ptr);
    if (!h) return;
    int frozen = call<bool>(N::IS_FROZEN, h) ? 1 : 0;
    int rag = call<bool>(N::IS_PED_RAGDOLL, h) ? 1 : 0;
    int dead = call<bool>(N::IS_PED_DEAD_OR_DYING, h) ? 1 : 0;
    auto& s = g_flags[a.ptr];
    if (s.frozen < 0) { s = {frozen, rag, dead}; return; }
    if (frozen != s.frozen || rag != s.rag || dead != s.dead) {
        logf("jflags: person %d at clip %.3f: frozen %d->%d, ragdoll %d->%d, dead %d->%d%s", a.track, (double)t, s.frozen, frozen, s.rag, rag, s.dead, dead,
             (rag != s.rag && !g_cfg.actorRagdoll) ? "  (ragdoll although we forbid it)" : "");
        s = {frozen, rag, dead};
    }
}
// jcontact: the player and the stand-ins near them — distance, the player's speed, whether the game finds a contact,
// and the stand-in's velocity. Said when a contact begins and each tick while it lasts (the second T1 symptom).
static std::atomic<double> g_contactUntil{0};
static std::map<uintptr_t, bool> g_contactWas;
void contactArm(double seconds) {
    g_contactUntil.store(nowSec() + seconds, std::memory_order_relaxed);
    g_contactWas.clear();
    logf("jcontact: the player and stand-ins within 4 m for %.0f s — distance, player speed, HAS_ENTITY_COLLIDED_WITH_ANYTHING, the stand-in's velocity; a contact beginning is said apart.", seconds);
}
static void contactLook(float t) {
    if (nowSec() > g_contactUntil.load(std::memory_order_relaxed) || !g_me) return;
    V3 me; Quat mq; transformOf(g_me, me, mq);
    Ent mh = handleIfAny(g_me);
    float pspeed = mh ? call<float>(N::GET_ENTITY_SPEED, mh) : 0.f;
    for (auto& a : g_actors) {
        if (a.pool != Pool::Ped || !a.ptr || a.ptr == g_me) continue;
        V3 at; Quat aq; transformOf(a.ptr, at, aq);
        float d = length(at - me);
        if (d > 4.f) { g_contactWas[a.ptr] = false; continue; }
        Ent h = handleIfAny(a.ptr);
        bool hit = h && nativeHandler(N::HAS_ENTITY_COLLIDED_WITH_ANYTHING) && call<bool>(N::HAS_ENTITY_COLLIDED_WITH_ANYTHING, h);
        V3 vel{}; readVelocity(a.ptr, vel);
        bool was = g_contactWas[a.ptr];
        if (hit && !was) logf("jcontact: CONTACT begins person %d at clip %.3f: %.2f m from the player (player speed %.2f), stand-in vel %+.2f %+.2f %+.2f", a.track, (double)t, (double)d, (double)pspeed, (double)vel.x, (double)vel.y, (double)vel.z);
        else if (hit) logf("jcontact: person %d clip %.3f: %.2f m, player speed %.2f, stand-in vel %+.2f %+.2f %+.2f", a.track, (double)t, (double)d, (double)pspeed, (double)vel.x, (double)vel.y, (double)vel.z);
        else if (was) logf("jcontact: contact ends person %d at clip %.3f", a.track, (double)t);
        g_contactWas[a.ptr] = hit;
    }
}
void holdOption(int what, int on) {
    if (what == 0) g_cfg.actorRagdoll = on != 0;
    else if (what == 1) g_cfg.actorTasks = on != 0;
    else g_cfg.actorInvincible = on != 0;
    int n = 0;
    for (auto& a : g_actors) {
        if (!a.ptr || !alive(a)) continue;
        Ent h = handleOf(a.ptr);
        if (what == 0 && a.pool == Pool::Ped) { call(N::CAN_RAGDOLL, h, on != 0); n++; }
        else if (what == 1 && a.pool == Pool::Ped) { call(N::BLOCK_EVENTS, h, !(on != 0)); n++; }
        else if (what == 2) { call(N::SET_ENTITY_INVINCIBLE, h, on != 0); n++; }
    }
    logf("the people on stage: %s %s (%d told)", what == 0 ? "ragdoll allowed" : what == 1 ? "tasks and events their own" : "invincible", on ? "on" : "off", n);
}
// No animation of a person's own: the idle of a stand-in went on under the recorded pose, and the cloth and the hair
// followed the idle ("a friend who is a suit", the user, 2026-12-23). Told again twice a second while it stands on stage.
static void noIdleOf(Ent h) {
    call(N::CAN_PLAY_AMBIENT_ANIMS, h, false);
    call(N::CAN_PLAY_AMBIENT_BASE_ANIMS, h, false);
}
static void hold(Actor& a) {  // the game's own hands off
    Ent h = handleOf(a.ptr);
    own([h] { call(N::AS_MISSION_ENTITY, h, true, true); });
    if (a.pool == Pool::Ped) {
        if (!g_cfg.actorTasks) {
            call(N::CLEAR_TASKS_NOW, h, false, false);  // whatever its brain was at (a fight with the player went on in the editor: 2026-12-23)
            call(N::BLOCK_EVENTS, h, true);
        }
        call(N::CAN_RAGDOLL, h, g_cfg.actorRagdoll);
        if (nativeHandler(N::CAN_RAGDOLL_FROM_PLAYER_IMPACT)) call(N::CAN_RAGDOLL_FROM_PLAYER_IMPACT, h, false);  // build 110: block player-limb ragdoll impulses
        if (g_cfg.actorNoIdle) noIdleOf(h);  // no animation of its own: a puppet of Redemption Editor has none
    }
    call(N::SET_ENTITY_INVINCIBLE, h, g_cfg.actorInvincible);
    if (a.ptr == g_me) {  // the player stays frozen as he always was: the editor holds him in place; actor_freeze 0 is for the stand-ins (Vice Editor's and Redemption Editor's model), his landing is leave()'s business
        setFrozen(h, true);
        call(N::SET_ENTITY_COLLISION, h, g_cfg.actorCollision, false, true);
    } else {
        held(h);  // unfrozen by default since build 97 (actor_freeze 0): an active body the recording places every tick; the old frozen hold on 1
        if (!g_cfg.actorFreeze && nativeHandler(N::SET_ENTITY_HAS_GRAVITY))
            call(N::SET_ENTITY_HAS_GRAVITY, h, false);  // Vice Editor's makeActor gives EVERY double gravity off, not only the people: a vehicle left unfrozen with its gravity on sinks into the ground wherever it is not being put again — the parked cars of the editor went under it after the config migration of build 101, and all who sat in them with them (the user, session of 30.12, T2/T6)
    }
    a.looseHold = false;  // the hold starts as the config says: a body the recording has down is let go of it tick by tick only under actorLoose with the freeze on
    call(N::SET_ENTITY_VISIBLE, h, true);
    if (g_cfg.vehicleLod > 0 && a.pool == Pool::Vehicle) call(N::VEHICLE_LOD, h, g_cfg.vehicleLod);  // an experiment: the vehicle in full detail from farther
    if (g_cfg.actorLod > 0) call(N::SET_ENTITY_LOD_DIST, h, g_cfg.actorLod);  // an experiment: drawn in full detail from farther (faces, weapons in hands), as Redemption Editor keeps its puppets at theirs
    if (a.spawned) call(N::SET_ENTITY_ALPHA, h, 255, false);
    a.visible = true;
    a.pose = pose::acquire();
}
static void loose(Ent h, bool ped) {
    // Vice Editor's physicsBack order (replay.cpp:610): the complete native back on FIRST ((e, TRUE, TRUE) — its FALSE had taken
    // the body out of the physics scene in held()), then the weak one, so nothing carries a disabled collision out of the editor
    // (build 76: the player's ground did not come back with the weak native alone).
    if (nativeHandler(N::SET_ENTITY_COMPLETELY_DISABLE_COLLISION)) call(N::SET_ENTITY_COMPLETELY_DISABLE_COLLISION, h, true, true);
    // Unfrozen, then collision on with both flags off, then unfrozen once more: in this order and with these it freed the player in
    // game (2026-12-22, the third step of the landing), while collision on with the second flag and then one "unfrozen" left him frozen.
    call(N::FREEZE_ENTITY, h, false);
    call(N::SET_ENTITY_COLLISION, h, true, false, true);
    call(N::FREEZE_ENTITY, h, false);
    call(N::SET_ENTITY_INVINCIBLE, h, false);
    if (ped) { call(N::BLOCK_EVENTS, h, false); call(N::CAN_RAGDOLL, h, true); if (nativeHandler(N::SET_ENTITY_HAS_GRAVITY)) call(N::SET_ENTITY_HAS_GRAVITY, h, true); }  // gravity back on for one the recording had down (actorLoose): left off, it would not come down in the world again
}
static void let(Actor& a) {
    dust::clear(a.dust);
    bool open = false;  // a door the replay left open: shut again before the vehicle is given back
    for (int i = 0; i < 8; i++) open |= a.doorSet[i] && a.doorCmd[i] >= 0.02f;
    for (bool& d : a.doorSet) d = false;
    if (a.handNow && alive(a)) { Ent h = handleOf(a.ptr); if (h) call(N::SET_CURRENT_PED_WEAPON, h, kUnarmed, true, 0, 0, 0, 0); }  // what it was given in hand: away again (spawned ones are deleted below, but the weapon is put away first, so the next viewing starts empty)
    a.handNow = 0;
    pose::release(a.pose);
    a.pose = -1;
    if (alive(a)) lod::release(a.ptr, a.lod); else a.lod = {};  // the engine's own detail goes back on it
    if (a.seated && alive(a)) call(N::WARP_PED_OUT_OF_VEHICLE, handleOf(a.ptr));  // out of a seat before its vehicle goes
    a.seated = false;
    a.looseHold = false;  // the hold goes with the actor: gravity is back on in loose() below, where the body is let go
    releaseModel(a.req);
    a.req = 0;
    if (a.birth) dropSpawn(a.birth);
    a.birth = 0;
    if (a.giveId) dropSpawn(a.giveId);
    a.giveId = 0;
    a.gotN = 0;
    a.dress = {};
    if (!alive(a)) { a.ptr = 0; return; }
    if (a.spawned) { deleteEntity(a.ptr, a.pool); a.ptr = 0; return; }
    Ent h = handleOf(a.ptr);
    if (a.pool == Pool::Vehicle) {
        if (!g_clip->tracks[a.track].lights.empty()) car::freeLights(a.ptr);
        if (open) call(N::VEHICLE_DOORS_SHUT, h, false);
        if ((a.condSet & 0x00FFFFFFu || a.glass) && nativeHandler(N::VEHICLE_FIXED)) call(N::VEHICLE_FIXED, h);  // the damage the playback put on an adopted car: off before it goes back to the world (Vice Editor repairs on unstage)
        a.condSet = 0;
        a.condHas = false;
        a.glass = 0;
        a.glassTick = -1;
        a.dirtSet = -1.f;
        a.bodySet = -1.f;  // build 104: the health the playback put on goes with the repair before the car goes back to the world
        a.engineSet = -1.f;
    }
    call(N::SET_ENTITY_VISIBLE, h, true);
    if (a.ptr != g_me) {  // the player is put back in leave()
        setTransform(a.ptr, a.p0, a.q0, true);
        loose(h, a.pool == Pool::Ped);
        own([h] { alignas(16) Ent ref = h; call(N::NO_LONGER_NEEDED, (void*)&ref); });
    } else if (g_cfg.actorFreeze) {
        call(N::FREEZE_ENTITY, h, false);  // what hold() put on him goes now, that the next staging's does not come on top of it: the freeze counts, and with three stagings the landing's let-gos left one (the player stood fast after the editor, 2026-12-23)
    }
    a.ptr = 0;
}

// Whether a person's stand-in, where one has to be made, gets what the one recorded wore: the game kept it (in this run
// of the game). The one recorded itself plays, as long as it is alive and as it was: it wears that already.
// The world's own life around the clip, let go: the ambient vehicles of the sphere are asked away by CLEAR_AREA (its flag 8: the
// player's, missions' and the mod's are kept, the executable game+0x1D17C90), and the ambient people are deleted one by one, as the
// mod deletes its own stand-ins (those that are somebody's mission entity, the actors among them, are left). The road population
// the editor had let go already on opening (NO_ROAD_POPULATION). A second after the clip is on stage, that the actors taken from the
// world are the mod's by then.
static double g_clearAt;
// The player's state, for the log: he was not drawn for a whole clip on 2026-12-23, and the log had nothing to tell of him.
static void sayPlayer(const char* when) {
    uintptr_t me = localPed();
    Ent h = me ? handleIfAny(me) : Ent{};
    if (!h || !call<bool>(N::ENTITY_EXISTS, h)) { logf("the player %s: no handle", when); return; }
    V3 p;
    Quat q;
    transformOf(me, p, q);
    logf("the player %s: visible %d, in a vehicle %d, frozen %d, dead %d, at %.1f %.1f %.1f", when, (int)call<bool>(N::IS_ENTITY_VISIBLE, h), (int)call<bool>(N::IS_IN_VEHICLE, h, false, false, false),
         (int)call<bool>(N::IS_FROZEN, h), (int)call<bool>(N::IS_ENTITY_DEAD, h), p.x, p.y, p.z);
}
static double g_sweepAt = 0;  // while a clip is on stage the street's own life is swept away twice a second: the world's time goes on (live_time)
static uint32_t g_sweeps = 0;
uint32_t sweeps() { return g_sweeps; }
static void clearWorld(bool again = false) {
    if (!g_clip || g_clip->cam.empty()) return;
    g_sweeps++;
    V3 center = g_clip->cam.front().p;
    float radius = std::max(g_cfg.radius + 20.f, 450.f);  // far enough for what the camera of the clip can still show: the street's own cars drove through the picture in low detail at 140 m (the user, 2026-12-23)
    int gone = 0, kept = 0;
    uintptr_t me = localPed();
    Ent mine = me ? handleIfAny(me) : Ent{};
    bool seated = mine && call<bool>(N::IS_IN_VEHICLE, mine, false, false, false);
    // Not while the player sits in a vehicle: to the game a vehicle is the player's by his being in it, and the mod has had him
    // elsewhere ever since the clip came on stage (2026-12-23, the one open question of that clip). The hidden ones stand still anyway.
    if (!seated && !g_cfg.sweepAll && nativeHandler(N::CLEAR_AREA)) call(N::CLEAR_AREA, center, radius, (uint64_t)1 << 8);
    for (uintptr_t e : live(Pool::Ped)) {
        bool actor = e == me;
        for (const auto& a : g_actors) actor |= a.ptr == e;
        if (actor) continue;
        V3 p;
        Quat q;
        transformOf(e, p, q);
        if (length(p - center) > radius) continue;
        Ent h = handleIfAny(e);
        if (mine && h == mine) continue;  // whatever the game answers of this one: never the player's
        // What it is to the population tells the street's own people from a scene's cast: 1 to 5 are the random kinds, 7 a
        // mission's. IS_ENTITY_A_MISSION_ENTITY is true of ordinary traffic here (Kerosene's research, 2026-12-06; and the clip
        // of 2026-12-23 "kept" four of them that way), so it is not asked any more.
        int kind = h ? call<int>(N::ENTITY_POPULATION_TYPE, h) : 0;
        if (!g_cfg.sweepAll && (kind < 1 || kind > 5)) { kept++; continue; }  // a mission's, or a kind not known: left (with sweep_all 0)
        deleteEntity(e, Pool::Ped);
        gone++;
    }
    int cars = 0;
    for (uintptr_t v : live(Pool::Vehicle)) {  // and the street's own vehicles of the sphere, the actors' and what the player sits in kept
        bool actor = false;
        for (const auto& a : g_actors) actor |= a.ptr == v;
        if (actor) continue;
        V3 p;
        Quat q;
        transformOf(v, p, q);
        if (length(p - center) > radius || length(p - g_mePos) < 12.f) continue;
        Ent h = handleIfAny(v);
        int kind = h ? call<int>(N::ENTITY_POPULATION_TYPE, h) : 0;
        if (!g_cfg.sweepAll && (kind < 1 || kind > 5)) continue;  // with sweep_all 1 the street's cars go whatever kind they name: those that drove through the picture named another than 1 to 5
        deleteEntity(v, Pool::Vehicle);
        cars++;
    }
    if (!again || gone || cars) logf("the world around the clip let go: %d of the street's own people deleted, %d others left (missions', or of a kind not known), %d of its vehicles deleted, the ambient vehicles of %.0f m %s", gone, kept, cars, radius, seated ? "left (the player sits in one)" : "asked away");
    if (!again) {
        sayPlayer("a second after");
        g_sweepAt = nowSec() + 0.5;
    }
}

// A person the recording has in a vehicle goes into that seat of the clip's vehicle, and the game animates it there: seated as
// the game seats, with what it simulates on the body going with it. The seat natives: SET_PED_INTO_VEHICLE(ped, vehicle, seat) with
// -1 the driver's seat, 0.. a passenger's and -2 the first free one, nothing done when the seat is taken; IS_PED_IN_VEHICLE to
// see whether it took; _WARP_PED_OUT_OF_VEHICLE when the recording has it out again (research\replay-natives.md).
static bool seat(Actor& a, const Track& tr, float t, const V3& p) {
    if (tr.type != 0 || !g_cfg.nativeSeat || tr.player || !a.ptr) return false;
    const StateKey* k = tr.stateAt(t);
    bool want = false;
    if (k && k->state == kInVehicle && k->vehicle >= 0 && k->vehicle < (int)g_clip->tracks.size() && g_clip->tracks[k->vehicle].type == 1) want = true;
    Ent h = handleOf(a.ptr);
    Actor* v = nullptr;
    if (want)
        for (auto& o : g_actors)
            if (o.track == k->vehicle) { v = &o; break; }
    Ent vh = v && v->ptr && v->dressed ? handleOf(v->ptr) : Ent{};
    if (!want || !vh) {
        if (a.seated) { a.justWarped = true; call(N::WARP_PED_OUT_OF_VEHICLE, h); a.seated = false; a.seatTries = 0; a.seatSaid2 = -1.f; a.seatHas = false; }
        return false;
    }
    if (a.seated) {
        if (call<bool>(N::IS_PED_IN_VEHICLE, h, vh, false, false, false)) {
            // The recording has the body away from where it sat in this car: it is getting out. The state is asked for five times a second
            // and said "in a vehicle" a second after the getting out began, and until then the body sat in the game's seat: it was put out
            // beside the car at once, without the getting out ("he got out without any animation", the user, 2026-12-24).
            V3 w, there;
            Quat z;
            if (a.seatHas && g_clip->tracks[k->vehicle].at(t, w, z)) {
                there = rotate(conj(z), p - w);
                if (length(there - a.seatLocal) > 0.35f) {
                    // Getting out: the warp out of the seat is a teleport, and the next tick's setTransform is a
                    // warp too only when the body is more than 5 m from its last place. A body that steps out
                    // within 0.35 m of the seat is put by the smooth path, so the frame after the warp still
                    // reads the seat's place and the body draws one tick back: a micro-jerk at the end of the
                    // exit (00:36, 00:17.25). Remembering the warp makes the next tick warp as well, so
                    // the first tick on foot is put at the recording's place, not interpolated from the seat.
                    a.justWarped = true;
                    call(N::WARP_PED_OUT_OF_VEHICLE, h);
                    a.seated = false;
                    a.seatTries = 0;
                    a.seatSaid2 = -1.f;
                    a.seatHas = false;
                    if (g_cfg.diagnostics && a.seatSaid3 != k->t) {
                        a.seatSaid3 = k->t;
                        logf("person %d: the recording has it away from its seat in vehicle %d at %.2f s: on foot again, posed by the recording", a.track, k->vehicle, t);
                    }
                    return false;
                }
            }
            v->carrying = nowSec();
            return true;
        }
        a.seated = false;  // out of the seat: the game's doing, or a piece of the recording before it
        a.seatTries = 0;
    }
    {  // the recording has the vehicle by the person: where it is put, the person is; otherwise it would be drawn out of its place and back
        V3 w;
        Quat z;
        float apart = g_clip->tracks[k->vehicle].at(t, w, z) ? length(w - p) : 1e9f;
        if (apart > 8.f) {
            if (a.seatSaid != k->t) {
                a.seatSaid = k->t;
                logf("person %d: the recording has it in vehicle %d at %.2f s, but their places are %.0f m apart: left on foot", a.track, k->vehicle, t, (double)apart);
            }
            return false;
        }
    }
    if (a.seatKey != k->t) { a.seatKey = k->t; a.seatTries = 0; a.seatSaid2 = -1.f; }  // another piece of the recording: the seat as recorded again
    {  // Not before the recording has the body at its seat: a quarter of a second ahead the recording has it 12 cm elsewhere yet (on its way
       // from the door), and the body stays on foot, posed by the recording. Seated sooner it sat in the air beside the car for a frame (the
       // user, 2026-12-24). A vehicle the recording has moving takes it at once.
        V3 ahead, carNow, carAhead;
        Quat z;
        const Track& car = g_clip->tracks[k->vehicle];
        bool moving = car.at(t, carNow, z) && car.at(t + 0.25f, carAhead, z) && length(carAhead - carNow) > 0.05f;
        V3 behind;
        bool settled = (!tr.at(t + 0.25f, ahead, z) || length(ahead - p) <= 0.12f) && (!tr.at(t - 0.35f, behind, z) || length(behind - p) <= 0.12f);  // stopped there for a third of a second: the origin stops before the last of the limbs has come in, and the game's seat ends the entering at once (the user: "the last of it plays as if in one frame")
        if (!moving && !settled) return false;
        // The limbs too (build 84): the state is asked for five times a second, and the recording has the last of the entering (an arm
        // coming in, the door) a quarter of a second after it says "in a vehicle"; the game's seat ended the entering at once, and the
        // body jumped from the limbs half-way in to those of the seat ("the worst of the jerks is at the end of the seating", the user,
        // 2026-12-24; person 2 of the clip of 11:53: seated at 8.43 s, the limbs turning 13 to 43 degrees a key until 8.66). While a
        // bone turns more than ten degrees in a quarter of a second the body waits on foot, posed by the recording; a second after the
        // state key at the most, then the game's seat takes it as before.
        if (!moving && t - k->t < 0.6f) {
            static thread_local std::vector<pose::Bone> limbs, after;
            if (tr.pose.sample(t, limbs) && tr.pose.sample(t + 0.25f, after)) {
                bool still = true;
                size_t m = std::min(limbs.size(), after.size());
                for (size_t i = 0; still && i < m; i++) {
                    if (!(limbs[i].qs == pose::kValue && after[i].qs == pose::kValue)) continue;
                    const Quat &x = limbs[i].q, &y = after[i].q;
                    float n = std::sqrt((x.x * x.x + x.y * x.y + x.z * x.z + x.w * x.w) * (y.x * y.x + y.y * y.y + y.z * y.z + y.w * y.w));
                    still = !(n > 0.f) || (float)(2.0 * std::acos(std::min(1.0, std::abs((double)(x.x * y.x + x.y * y.y + x.z * y.z + x.w * y.w) / n))) * 57.295779513) <= 10.f;
                }
                if (!still) {
                    if (g_cfg.diagnostics && a.seatSaid4 != k->t) {
                        a.seatSaid4 = k->t;
                        logf("person %d: the recording still has its limbs moving at %.2f s: the seat waits", a.track, t);
                    }
                    return false;
                }
            }
        }
    }
    double now = nowSec();
    if (now < a.seatAt) return false;
    // The seat as recorded, and no other: asked for six times over three seconds (the game needs a moment after a body was taken
    // out of a seat, as a piece of the recording rewound does). Until build 70 the third try took "the first free seat", and so it
    // stayed for that piece of the recording: the driver on the passenger's seat (the user, 2026-12-24).
    if (a.seatTries >= 6) {
        if (a.seatSaid2 != k->t) {
            a.seatSaid2 = k->t;
            logf("person %d: the game would not seat it in seat %d of vehicle %d at %.2f s: left on foot", a.track, k->seat, k->vehicle, t);
        }
        return false;
    }
    a.seatAt = now + 0.5;
    int s = k->seat;
    a.seatTries++;
    call(N::FREEZE_ENTITY, h, false);  // the seat is to hold it
    call(N::SET_PED_INTO_VEHICLE, h, vh, s);
    a.seated = call<bool>(N::IS_PED_IN_VEHICLE, h, vh, false, false, false);
    if (a.seated) {
        a.seatedAt = now;
        v->carrying = now;
        V3 w;
        Quat z;
        a.seatHas = g_clip->tracks[k->vehicle].at(t, w, z) != false;
        if (a.seatHas) a.seatLocal = rotate(conj(z), p - w);
        if (g_cfg.diagnostics) logf("person %d: put into seat %d of vehicle %d at %.2f s", a.track, s, k->vehicle, t);
    }
    return a.seated;
}

static bool dressable(const Track& t) { return !t.type && !t.player && t.outfit && g_cfg.outfits && look::ready() && g_clip->session == sessionId(); }

static void adoptOrPrepare(Actor& a, const Track& t) {
    uint32_t s;
    uintptr_t me = localPed();
    if (t.player && me && modelOf(me) == t.model) { a.ptr = me; slotOf(Pool::Ped, me, &a.slot); }
    else if (t.type == 2 && g_cfg.adoptObjects && g_clip->session == sessionId() && slotOf(Pool::Object, t.ptr, &s) && s == t.slot) {  // the thing itself, back where it was
        a.ptr = t.ptr;
        a.slot = s;
        a.dressed = true;
    }
    else if (!t.player && t.type != 2 && (t.type ? g_cfg.adoptVehicles : g_cfg.adoptPeople) && g_clip->session == sessionId() && slotOf(a.pool, t.ptr, &s) && s == t.slot && modelOf(t.ptr) == t.model && t.ptr != me
             && !(a.pool == Pool::Ped && call<bool>(N::IS_ENTITY_DEAD, handleOf(t.ptr)))) {
        car::Look now;  // one that was changed since stays as it is, and another plays the part
        if (t.look.parts.empty() || !car::read(t.ptr, now) || now == t.look) { a.ptr = t.ptr; a.slot = s; a.dressed = true; }
        if (a.ptr && a.pool == Pool::Ped && g_cfg.clearBlood) {  // the blood it got since the recording (a clip says nothing of it). Not CLEAR_PED_ENV_DIRT: its core
            Ent h = handleOf(a.ptr);                             // goes on with a component it never looks for (game+0x583C730), as the one that hung the game did
            call(N::CLEAR_PED_BLOOD, h);
        }
    }
    if (a.ptr) {  // one that was recorded plays itself: it wears what it wore then, as a rule
        transformOf(a.ptr, a.p0, a.q0);
        hold(a);
        pose::setDressed(a.pose, a.pool == Pool::Ped);
        return;
    }
    if (!t.player && t.type == 0 && t.pose.times.empty()) {  // a body of which nothing was ever asked that could pose it: an animal (squirrels, a turtle, a snake in a clip of 2026-12-23, nine of them among the 24 people). A stand-in would be a statue
        a.failed = true;
        return;
    }
    a.dressWanted = dressable(t);
    a.model = findModel(t.model);
    if (!a.model.ok) { a.failed = true; logf("model 0x%016llX is not in this game", t.model); return; }
    a.req = requestModel(a.model.id);
    a.asked = nowSec();
}

// A loose thing of a clip that is no thing of its own (clips of builds 13 to 16 took them): of a vehicle's model (its wheels and
// doors, grey shells made again), or riding with the camera (within 8 m of the player all along, and that took the player's body
// with it). Left out on the stage; recorder.cpp tells how they are told apart now.
static bool looseThing(const Track& t, const std::vector<Track>& all, const Track* pl) {
    if (t.x.empty()) return false;
    for (const auto& o : all) if (o.type == 1 && o.model == t.model) return false;
    for (uintptr_t v : live(Pool::Vehicle)) if (modelOf(v) == t.model) return false;
    if (!pl || pl->x.empty()) return true;
    size_t k = 0;
    int near_ = 0;
    for (const auto& key : t.x) {  // the player's place at that moment: both in the order of time
        while (k + 1 < pl->x.size() && pl->x[k + 1].t <= key.t) k++;
        near_ += length(pl->x[k].p - key.p) < 8.f;
    }
    return near_ * 2 < (int)t.x.size();
}

static void setClip(const std::shared_ptr<Clip>& c) {
    fxStop();
    g_fxAsked.clear();
    for (auto& a : g_actors) let(a);
    g_actors.clear();
    g_clip = c;
    g_clipAt = nowSec();
    if (!c) return;
    if (g_cfg.playFaces) logf("faces: %zu recorded faces in this clip%s; %s", c->faces.size(), c->faces.empty() ? "" : ", by track", face::describe().c_str());  // task 2а, as Vice Editor's replay log does
    fxCome(*c);
    call(N::SET_CLOCK_TIME, c->h, c->m, c->s, false);
    setWeather(c->w1, c->w2, c->wp, true);
    const Track* pl = nullptr;
    for (const auto& t : c->tracks) if (t.player) pl = &t;
    int notThings = 0, noPose = 0;
    for (int i = 0; i < (int)c->tracks.size(); i++) {
        Actor a;
        a.track = i;
        a.pool = c->tracks[i].type == 1 ? Pool::Vehicle : c->tracks[i].type == 2 ? Pool::Object : Pool::Ped;
        a.handBase = a.pool == Pool::Ped && !c->tracks[i].hand.empty() ? c->tracks[i].hand.front().key : 0;
        if (c->tracks[i].type == 2 && !looseThing(c->tracks[i], c->tracks, pl)) { a.failed = true; notThings++; g_actors.push_back(a); continue; }
        bool poseless = c->tracks[i].type == 0 && !c->tracks[i].player && c->tracks[i].pose.times.empty();
        adoptOrPrepare(a, c->tracks[i]);
        noPose += poseless && !a.ptr;
        g_actors.push_back(a);
    }
    int adopted = 0, make[3] = {}, dress = 0;  // people, vehicles, loose things to make; dress: stand-ins to be made new and dressed as recorded
    for (auto& a : g_actors) {
        adopted += a.ptr != 0;
        if (!a.ptr && !a.failed) make[(int)a.pool]++;
        dress += a.dressWanted;
    }
    int plain = 0;  // people whose clothes the game kept nothing of: their stand-ins get no pose for their garments
    for (auto& a : g_actors) plain += !a.ptr && a.pool == Pool::Ped && !a.dressWanted && !c->tracks[a.track].player && !a.failed;
    g_clearAt = g_cfg.clearWorld && !c->cam.empty() ? nowSec() + 1.0 : 0;  // the world's own life of the area, once the actors are ours
    logf("clip \"%s\" on stage: %zu actors, %d of them still here; to make: %d people, %d vehicles, %d loose things; %d to be dressed as recorded, %d without their clothes kept", c->name.c_str(), g_actors.size(),
         adopted, make[0], make[1], make[2], dress, plain);
    if (notThings) logf("%d of the clip's loose things left out: pieces of vehicles, or riding with the camera (a clip of an older build)", notThings);
    if (noPose) logf("%d of the clip's bodies left out: nothing was ever asked of them that could pose them (animals, most likely)", noPose);
    sayPlayer("as the clip comes on stage");
    if (g_cfg.diagnostics) catchArm(120);  // the catcher of what the engine does to the bodies
}

bool isOpen() { return g_open; }

void enter() {
    if (g_open) return;
    g_open = true;
    g_me = localPed();
    g_mine = {};
    if (g_me) {
        transformOf(g_me, g_mePos, g_meQuat);
        Ent h = handleOf(g_me);
        g_myVehicle = {};
        if (call<bool>(N::IS_IN_VEHICLE, h, false, false, false)) {  // which one: the nearest, whose box the player is in
            float best = 4;
            for (uintptr_t v : live(Pool::Vehicle)) {
                V3 p;
                Quat q;
                transformOf(v, p, q);
                if (length(p - g_mePos) < best) { best = length(p - g_mePos); g_myVehicle = handleOf(v); }
            }
        }
        uintptr_t car = 0;
        float best = 15;
        for (uintptr_t v : live(Pool::Vehicle)) {
            V3 p;
            Quat q;
            transformOf(v, p, q);
            if (length(p - g_mePos) < best) { best = length(p - g_mePos); car = v; }
        }
        if (car && car::read(car, g_mine.look)) g_mine.model = modelOf(car);
        call(N::SET_ENTITY_INVINCIBLE, h, true);
        setFrozen(h, true);  // the player stays frozen while the editor is open (actor_freeze 0 is for the stand-ins); his landing is afterTick()'s business
        call(N::SET_ENTITY_COLLISION, h, g_cfg.actorCollision, false, true);
    }
    g_h = call<int>(N::CLOCK_H); g_m = call<int>(N::CLOCK_M); g_s = call<int>(N::CLOCK_S);
    readWeather(g_w1, g_w2, g_wp);
    call(N::PAUSE_CLOCK, true, false);
    own([] { call(N::NO_ROAD_POPULATION, true, true); call(N::RANDOM_TRAINS, false); call(N::RANDOM_BOATS, false); });
    hideHud = true;
    logf("editor opened at %.1f %.1f %.1f", g_mePos.x, g_mePos.y, g_mePos.z);
}

void leave() {
    if (!g_open) return;
    setClip(nullptr);
    for (auto& h : g_hidden) {
        uint32_t s;
        if (!slotOf(h.pool, h.p, &s) || s != h.slot || h.p == g_me) continue;
        call(N::FREEZE_ENTITY, h.h, false);
        // build 106: hideOthers() sets alpha 0 unconditionally, but leave() restored it only when seen.
        // A vehicle hidden while already invisible (e.g. the player's last car) stayed alpha 0 — invisible, still drivable.
        call(N::SET_ENTITY_ALPHA, h.h, 255.f, false);
        if (h.seen) call(N::SET_ENTITY_VISIBLE, h.h, true);
    }
    g_hidden.clear();
    if (g_cam) {
        own([c = g_cam] {
            call(N::SET_CAM_ACTIVE, c, false);
            call(N::RENDER_SCRIPT_CAMS, false, false, 0, true, false, 0);
            call(N::DESTROY_CAM, c, false);
        });
        g_cam = 0;
    }
    own([] { call(N::CLEAR_FOCUS); call(N::ROAD_POPULATION); call(N::RANDOM_TRAINS, true); call(N::RANDOM_BOATS, true); });
    call(N::SET_TIME_SCALE, 1.f);
    call(N::SET_CLOCK_TIME, g_h, g_m, g_s, false);
    call(N::PAUSE_CLOCK, false, false);
    setWeather(g_w1, g_w2, g_wp, false);
    call(0x9001C33C7F5C670Eull);  // CLEAR_OVERRIDE_WEATHER
    if (g_me && slotOf(Pool::Ped, g_me, nullptr)) {
        setTransform(g_me, g_mePos, g_meQuat, true);
        g_landing = handleOf(g_me);
        call(N::SET_ENTITY_VISIBLE, g_landing, true);
        g_unfreezeAt = nowSec() + 1.5;  // once the ground is there again
    }
    hideHud = false;
    g_open = false;
    photostudio::clear();  // build 111: the world's lights and the police lights go back to the game's own
    objects::clear();      // build 111
    logf("editor closed");
}

// The player's landing after leave(): the game's own hands off it again, with a handle made now (one made when the
// editor closed has not always answered since). It is done in steps, each a way of letting go, the next 1.2 s after
// the one before (0.7 s), and each told in the log by whether the player moved since and what the game says of it: after
// the editor the first three, by hand (the dev command "unstick") all four. Seen in game on 2026-12-22: once the player
// was frozen still after the first step (frozen twice, let go once) and moved after the third; once unfrozen after
// the first but moving only after the second (his tasks cleared).
static struct { int next = -1, last = -1; double at = 0, done = 0; V3 was; } g_unstick;  // next: the step still to do; -1 none
static void unstickStart(int last) {
    if (g_unstick.next >= 0) { g_unstick.last = std::max(g_unstick.last, last); return; }  // going on already: the steps are added to it
    g_unstick.next = 0;
    g_unstick.last = last;
    g_unstick.at = 0;
}
static void unfreezeAll(Ent h);
static void unstickTick() {
    if (g_unstick.next < 0 || g_open || nowSec() < g_unstick.at) return;
    double now = nowSec();
    uintptr_t me = localPed();
    Ent h = me ? handleOf(me) : Ent{};
    V3 p{};
    Quat q;
    if (me) transformOf(me, p, q);
    bool ok = h && call<bool>(N::ENTITY_EXISTS, h);
    if (g_unstick.next > 0)
        logf("let go, %.1f s after step %d: the player %s (%.1f m); frozen %d, playing %d, dead %d, in a vehicle %d", now - g_unstick.done, g_unstick.next - 1,
             length(p - g_unstick.was) > 0.05f ? "moved" : "did not move", length(p - g_unstick.was), ok ? (int)call<bool>(N::IS_FROZEN, h) : -1,
             call<bool>(N::IS_PLAYER_PLAYING, call<int>(N::GET_PLAYER_INDEX)), ok ? (int)call<bool>(N::IS_ENTITY_DEAD, h) : -1, ok ? (int)call<bool>(N::IS_IN_VEHICLE, h, false, false, false) : -1);
    if (g_unstick.next > g_unstick.last) { g_unstick.next = -1; return; }  // the last step has had its time and was told
    if (!ok) { logf("the player could not be let go: no handle"); g_unstick.next = -1; return; }
    const char* what = "";
    switch (g_unstick.next) {
        case 0:
            loose(h, true);
            unfreezeAll(h);
            if (g_myVehicle && call<bool>(N::ENTITY_EXISTS, g_myVehicle)) call(0x61E3F9C208A4F29Dull, h, g_myVehicle, -1);  // SET_PED_INTO_VEHICLE
            what = "collision on, unfrozen (as many times as frozen), not invincible, events let in, ragdoll allowed";
            break;
        case 1: call(N::CLEAR_TASKS_NOW, h, false, false); what = "tasks cleared"; break;
        case 2:
            call(N::SET_ENTITY_COLLISION, h, true, false, true);
            unfreezeAll(h);
            what = "unfrozen again (as many times as it takes), collision on with other flags";
            break;
        case 3: own([h] { alignas(16) Ent ref = h; call(N::NO_LONGER_NEEDED, (void*)&ref); }); what = "given back by the script that held it"; break;
    }
    logf("let go, step %d at %.1f %.1f %.1f: %s", g_unstick.next, p.x, p.y, p.z, what);
    g_unstick.was = p;
    g_unstick.done = now;
    g_unstick.next++;
    g_unstick.at = now + 0.7;
}
bool letGo() {
    unstickStart(3);
    unstickTick();
    return true;
}
// The freeze is a count in this game: each holding of the player (on opening, and each time a clip comes on stage) adds one,
// and one "unfrozen" takes one off. Asked until the game says he is not frozen, at most eight times.
static void unfreezeAll(Ent h) {
    int n = 0;
    while (n < 8 && call<bool>(N::IS_FROZEN, h)) { call(N::FREEZE_ENTITY, h, false); n++; }
    if (n > 2) logf("the player was frozen %d times over: let go %d times", n - 2, n);
}
void afterTick() {
    hudHook();
    // The test "nospawn" (build 87): while a clip is on stage the street's life is not to spawn at all. The sweep took 3 to 13 of the street's own
    // people away twice a second all through a clip (the logs of 83 to 85), and every such pass is a long frame of the game (66 to 140 ms,
    // in which no script runs: "frames without a tick"): the clip stands still in it and makes two steps in the next. Each of these is for a frame.
    if (g_cfg.noSpawn && g_open && g_clip) {
        call(N::SET_PED_DENSITY_MULTIPLIER_THIS_FRAME, 0.f);
        call(N::SET_SCENARIO_PED_DENSITY_MULTIPLIER_THIS_FRAME, 0.f);
        call(N::SET_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME, 0.f);
        call(N::SET_RANDOM_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME, 0.f);
        call(N::SET_PARKED_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME, 0.f);
    }
    if (g_clearAt && g_open && nowSec() >= g_clearAt) {
        g_clearAt = 0;
        clearWorld();
    }
    if (g_sweepAt && g_open && g_clip && g_cfg.clearWorld && g_cfg.liveTime && nowSec() >= g_sweepAt) {
        g_sweepAt = nowSec() + 0.5;
        clearWorld(true);
    }
    if (g_unfreezeAt && !g_open && nowSec() >= g_unfreezeAt) {
        g_unfreezeAt = 0;
        unstickStart(2);  // once the ground is there again: the tasks too were what held him once (2026-12-22)
    }
    unstickTick();
}

// The game's own traffic and people go on living as the clip plays, new ones come, and it shows hidden ones again when it
// likes: every frame whatever is not of the clip is out of sight and held where it is.
static int g_newSeen, g_reshown;  // tests
static int g_near[2][4];
static void countNear(uintptr_t e, Pool pl) { V3 p, c = call<V3>(N::FINAL_CAM_COORD); Quat q; transformOf(e, p, q); float d = length(p - c); g_near[pl == Pool::Vehicle][d < 50 ? 0 : d < 100 ? 1 : d < 200 ? 2 : 3]++; }
static void hideOthers() {
    static std::unordered_map<uintptr_t, size_t> at;
    static std::unordered_map<uintptr_t, bool> ours;
    at.clear();
    ours.clear();
    for (auto& a : g_actors) if (a.ptr) ours[a.ptr] = true;
    g_hidden.erase(std::remove_if(g_hidden.begin(), g_hidden.end(), [](const Hidden& h) { uint32_t s; return !slotOf(h.pool, h.p, &s) || s != h.slot || ours.count(h.p); }), g_hidden.end());
    // The handles are looked over now and then. A handle is a record of the script thread that made it in the game's table, and
    // when that thread ends the game may drop it: the handle then names nothing, "is it visible" says no, and the entity was
    // never hidden again (the world's traffic drove through a paused clip, 2026-12-23). Such a one is given a new handle.
    static int look = 0;
    bool verify = ++look % 15 == 0;
    int remade = 0, noHandle = 0, shown = 0;
    for (size_t i = 0; i < g_hidden.size(); i++) {
        at[g_hidden[i].p] = i;
        if (!verify) continue;
        Hidden& k = g_hidden[i];
        if (call<bool>(N::ENTITY_EXISTS, k.h) && pointerOf(k.pool, k.h) == k.p) continue;
        Ent fresh = handleOf(k.p);
        if (fresh && pointerOf(k.pool, fresh) == k.p) { k.h = fresh; remade++; }
        else noHandle++;
    }
    for (Pool pl : {Pool::Ped, Pool::Vehicle})
        for (uintptr_t e : live(pl)) {
            if (ours.count(e)) continue;
            auto i = at.find(e);
            Ent h;
            if (i != at.end()) h = g_hidden[i->second].h;
            else {
                uint32_t s;
                if (!slotOf(pl, e, &s)) continue;
                h = handleOf(e);
                if (!h) { noHandle++; continue; }
                bool seen = call<bool>(N::IS_ENTITY_VISIBLE, h);
                g_hidden.push_back({e, s, pl, h, seen});
                call(N::FREEZE_ENTITY, h, true);
                // Build 98: alpha 0 as well as not visible — the game shows some of the world's own again now and then, and a
                // body only "not visible" is back in the picture for the frame between its showing and our next tick (the parked
                // car the user saw flickering, 30.12); alpha the game's showing again does not reset, so nothing of it can flash.
                call(N::SET_ENTITY_ALPHA, h, 0.f, false);
                if (seen) { g_newSeen++; countNear(e, pl); call(N::SET_ENTITY_VISIBLE, h, false); }
                continue;
            }
            if (!call<bool>(N::IS_ENTITY_VISIBLE, h)) continue;
            g_reshown++;
            shown++;
            countNear(e, pl);
            g_hidden[i->second].seen = true;
            call(N::FREEZE_ENTITY, h, true);
            call(N::SET_ENTITY_ALPHA, h, 0.f, false);
            call(N::SET_ENTITY_VISIBLE, h, false);
        }
    if (verify && (remade || noHandle || shown)) logf("the world's own life: %d handles made anew, %d of the world's without a handle, %d hidden ones the game had shown again (hidden anew)", remade, noHandle, shown);
}

static void still(float scale) {
    // The world's time goes on with live_time: hair and cloth are worked out from it, and with it at a thousandth they stayed
    // where they were while the bodies went by the recording (the pause of the editor, 2026-12-23). The living world is kept out then.
    call(N::SET_TIME_SCALE, g_cfg.liveTime ? 1.f : std::clamp(scale, 0.001f, 1.f));
    noPopulationNow();
}
bool testNoPose, testNoSettle;
static double g_spent[4];  // tests: seconds in placing, posing, the rest of the actors, hiding
std::string spent(int ticks) {
    char b[96];
    snprintf(b, sizeof b, "place %.1f pose %.1f actors %.1f hide %.1f ms", g_spent[0] * 1e3 / ticks, g_spent[1] * 1e3 / ticks, g_spent[2] * 1e3 / ticks, g_spent[3] * 1e3 / ticks);
    for (double& s : g_spent) s = 0;
    return b;
}
std::string worldCounts() {  // build 101, for the rate line: the game's own world around the clip, and how many of the clip's cars on stage are solid for pending glass. The FPS that sinks to a flat ~15 after minutes of work (ses1 at 06:57, ses2 at 07:13; our ticks light through it) was not visible from our own ms — with these counts one can tell whether the scene grows with the sink
    int cars = 0, peds = 0, solid = 0;
    for (uintptr_t v : live(Pool::Vehicle)) cars++;
    for (uintptr_t e : live(Pool::Ped)) peds++;
    for (auto& a : g_actors) if (a.pool == Pool::Vehicle && a.here && (a.glass || a.glassTick >= 0)) solid++;
    char b[128];
    snprintf(b, sizeof b, "; world cars %d, peds %d; of the clip's cars on stage %d solid for glass", cars, peds, solid);
    return b;
}
void idle() {
    if (!g_open) return;
    hideHud = true;
    still(0.001f);
    photostudio::clear();  // build 111: no clip shown — the world's lights and the police lights go back to the game's own
    objects::clear();      // build 111: the placed objects go too
}

// the thread the camera and the actors belonged to has ended: everything again in the new one's name
void newOwner() {
    if (!g_open) return;
    own([c = g_cam] { if (c) call(N::DESTROY_CAM, c, false); });
    g_cam = 0;
    for (auto& a : g_actors) if (alive(a) && a.ptr != g_me) own([h = handleOf(a.ptr)] { call(N::AS_MISSION_ENTITY, h, true, true); });
}

static void camera(const CamPose& c) {
    static bool asked, focusAsked;
    cameraAt(c.pos);
    static V3 focus;
    static const bool canAsk = nativeHandler(0x89B028FBEAC52BA8ull) != nullptr;  // DOES_CAM_EXIST
    if (g_cam && canAsk && !call<bool>(0x89B028FBEAC52BA8ull, g_cam)) { logf("camera %d is gone", g_cam); g_cam = 0; }
    if (!g_cam) {
        if (!asked) own([] {
            asked = false;
            if (!g_open) return;
            g_cam = call<int>(N::CREATE_CAMERA, 0x019286A9u, false);  // DEFAULT_SCRIPTED_CAMERA
            if (!g_cam) { static bool said; if (!said) logf("the game made no camera"); said = true; return; }
            call(N::SET_CAM_ACTIVE, g_cam, true);
            logf("camera %d", g_cam);
        });
        asked = true;
        return;
    }
    call(N::SET_CAM_COORD, g_cam, c.pos, false);
    call(N::SET_CAM_ROT, g_cam, eulerFromQuat(c.rot), 2, false);
    call(N::SET_CAM_FOV, g_cam, c.fov);
    if (c.focus > 0) call(N::SET_CAM_FOCUS_DISTANCE, g_cam, c.focus);
    if (!call<bool>(N::IS_CAM_RENDERING, g_cam) && !asked) {  // the first time, and when a script took it away
        asked = true;
        own([] {
            asked = false;
            if (!g_open || !g_cam) return;
            call(N::SET_CAM_ACTIVE, g_cam, true);
            call(N::RENDER_SCRIPT_CAMS, true, false, 0, true, false, 0);
        });
    }
    focus = c.pos;
    // The engine measures a body's detail from its focus (SET_FOCUS_POS_AND_VEL; the engine's "viewer"). It was set once, where the
    // camera was when the editor opened; with the camera elsewhere every body of a clip stood 40 m and more from it, was posed at
    // detail 3 (few of its bones) and drawn at its best: the stretched skin and cloth (jslots, 2026-12-23). A script camera's focus
    // is set every frame it renders: so is this now, with the camera's speed.
    static V3 lastP;
    static double lastT = 0;
    double now = nowSec();
    V3 speed = V3{};
    if (lastT > 0) {
        double dt = now - lastT;
        if (dt > 0.001 && dt < 1.0) {
            speed = (c.pos - lastP) * (float)(1.0 / dt);
            if (!finite3(speed) || length(speed) > 500.f) speed = V3{};
        }
    }
    lastP = c.pos;
    lastT = now;
    V3 at = c.pos;
    if (g_cfg.followFocus) own([at, speed] { if (g_open) call(N::SET_FOCUS, at, speed); });
    else if (!focusAsked) own([] { focusAsked = false; if (g_open) call(N::SET_FOCUS, focus, V3{}); });
    focusAsked = true;
}

// What a person held, put into its stand-in's hand. A stand-in made for the clip gets the item once, as the game's
// weapon cheats give it, and then has it put in its hand or put away as recorded; one that was there already, and the
// player, only get in hand what they have: nothing is left on anybody.
static void keepHands(Actor& a, const Track& tr, float t) {
    const HandKey* k = tr.handAt(t);
    if (!k || !a.here) return;
    Ent h = handleOf(a.ptr);
    if (!h) return;
    uint32_t key = k->key;
    if (!key || key == kUnarmed) {  // nothing in its hand: put away what the previous viewing left in it (p.3.2, 2026-12-27)
        if (a.handNow && a.handNow != key) {
            call(N::SET_CURRENT_PED_WEAPON, h, a.handBase && a.handBase != kUnarmed ? a.handBase : kUnarmed, true, 0, 0, 0, 0);
            a.handNow = key;
        }
        return;
    }
    // The weapon is already in its hand: the game may put it away (a body seated, moved, dressed anew), so it is put
    // back, but only for a body that was there already (a stand-in made for the clip gets it once, below). On the
    // second viewing the stand-in already holds it, so this rearm is the only thing that must not be skipped.
    if (key == a.handNow) {
        if (!a.spawned && key && g_tick % 15 == 0) {
            uint64_t out[2] = {};
            call<bool>(N::CURRENT_PED_WEAPON, h, (void*)out, 0, false);
            if ((uint32_t)out[0] != key) {
                call(N::SET_CURRENT_PED_WEAPON, h, key, true, 0, 0, 0, 0);
                a.rearmed++;
                if (g_cfg.diagnostics && a.rearmed <= 3) logf("person %d: the game had put its %08X away; in its hand again at %.2f s", a.track, key, t);
            }
        }
        return;
    }
    for (int i = 0; i < a.refusedN; i++)
        if (a.refused[i] == key) return;  // the game would not give it: every asking again was a task that never ended (2026-12-23)
    if (a.giveId) return;
    bool has = false;
    for (int i = 0; i < a.gotN; i++) has |= a.got[i] == key;
    if (!has && !a.spawned) has = call<bool>(N::HAS_PED_GOT_WEAPON, h, key, 0, 0);
    if (!has && a.spawned && a.collectionOf != key) {  // the synchronous give first, the way spawned people are armed elsewhere (Kerosene's bodyguards, in game): asked with the weapon's own hash for the collection. The task below never ended for a stand-in's pistol (2026-12-23)
        a.collectionOf = key;
        call(N::GIVE_WEAPON_COLLECTION, h, key, 0x066532DDu);  // joaat "loadout"
        has = call<bool>(N::HAS_PED_GOT_WEAPON, h, key, 0, 0);
        if (g_cfg.diagnostics) logf("person %d: %08X by the synchronous give: %s", a.track, key, has ? "given" : "not given, the task asked for instead");
    }
    if (has) { call(N::SET_CURRENT_PED_WEAPON, h, key, true, 0, 0, 0, 0); a.handNow = key; }
    else if (a.spawned) { a.giveKey = key; a.giveId = beginGive(h, key); }
}

// A vehicle's doors as recorded (build 111, T2 — Vice Editor's applyVehicleState, the proven recipe).
// The game holds an angle it is given for a moment only, then shuts the door: so SET_VEHICLE_DOOR_CONTROL
// is asked EVERY FRAME for a door that should be open, not only when its target changes (the change-gate
// of builds 106–110 let the game shut the door between samples — the regression "doors do not open").
// Between two readings the door swings: the change took place within the last quarter second before the
// next reading, so the target is interpolated there. Where the door still lags half its target after five
// frames, the game's own "open wide" (or shut) is used instead, as Vice Editor does.
static void keepDoors(Actor& a, const Track& tr, float t) {
    const DoorKey* k = tr.doorsAt(t);
    if (!k || !a.here) return;
    Ent h = handleOf(a.ptr);
    if (!h) return;
    size_t at = k - tr.door.data();
    const DoorKey* next = at + 1 < tr.door.size() ? &tr.door[at + 1] : nullptr;
    // the swing factor: the door moves within the last 0.25 s before the next reading (Vice Editor)
    float swing = 0.f;
    if (next) {
        float from = std::max(k->t, next->t - 0.25f);
        if (t > from && next->t > from) swing = std::min(1.f, (t - from) / (next->t - from));
    }
    for (int i = 0; i < 8; i++) {
        if (a.condSet & (1u << (16 + i))) continue;  // a door the recording has torn off: not asked for again
        float now = k->ratio[i], then = next ? next->ratio[i] : now;
        float want = now + (then - now) * swing;
        if (!(want >= 0.f)) want = 0.f;
        if (want > 1.f) want = 1.f;
        bool shut = want < 0.02f;
        if (shut) {
            if (!a.doorSet[i] || a.doorCmd[i] >= 0.02f) call(N::SET_VEHICLE_DOOR_SHUT, h, i, false);
            a.doorCmd[i] = want; a.doorSet[i] = true; a.doorLag[i] = 0;
            continue;
        }
        // open: ask every frame. Read the actual angle back; a door that stays under half its target for
        // five frames is opened the game's own way (it bypasses the latch gate that aborts the control).
        if (a.doorSet[i] && a.doorCmd[i] >= 0.16f && a.doorLag[i] < 5 && nativeHandler(N::GET_VEHICLE_DOOR_ANGLE_RATIO)) {
            float is = call<float>(N::GET_VEHICLE_DOOR_ANGLE_RATIO, h, i);
            a.doorLag[i] = (is < a.doorCmd[i] * 0.5f) ? a.doorLag[i] + 1 : 0;
            if (a.doorLag[i] == 5 && g_cfg.diagnostics)
                logf("vehicle %d: door %d stays at %.2f when set to %.2f; opened the game's way", a.track, i, is, a.doorCmd[i]);
        }
        if (a.doorLag[i] >= 5) {
            if (want >= 0.35f) call(N::SET_VEHICLE_DOOR_OPEN, h, i, false, true);
            else call(N::SET_VEHICLE_DOOR_SHUT, h, i, false);
        } else {
            if (!a.doorSet[i] && g_cfg.diagnostics) logf("vehicle %d: door %d asked to move to %.3f", a.track, i, want);
            call(N::SET_VEHICLE_DOOR_CONTROL, h, i, 0, want);  // speed 0: the unlatch step is not skipped
        }
        a.doorCmd[i] = want; a.doorSet[i] = true;
    }
}

// Build 99: guarded probes over the vehicle-damage natives ViceHook's name dictionary found for them
// (data/native-names.json with its code evidence; docs/research/vicehook-038-natives-review.md). Once
// over every vehicle on stage they read what answers — the whole damage, the per-part damage of the
// indices 0..7, the deformation level (the average of the vehicle's dent records), the condition, the
// wheels and the control inputs the game's own scripts drive by name hash — and log it, so the capture
// of task 7 can be built on what is alive in this runtime. Only reads go to the game, plus one
// store/restore of the condition (a no-op when nothing changed between the two) and its record taken
// away again; nothing is applied to the vehicle. A fault stops the probes for the run.
namespace {
constexpr uint64_t kPDamage = 0xC26C7E69CF94CBB1ULL, kPCondition = 0x1721E2C44D50D142ULL, kPDeform = 0x67DBA2EBEC606795ULL,
    kPWheelCount = 0x3FFEBA819F9FD60AULL, kPWheelsBreak = 0xB2A7B40FB307E3DDULL, kPCtrlIn = 0x2FB102F52A8CC950ULL,
    kPStoreCond = 0x22F74E670A7452D6ULL, kPRestoreCond = 0x14E5F2782BB15189ULL, kPRemoveStored = 0x18E5C2204FFA7A1FULL,
    kPPartMaxDmg = 0x127FAA37E18754BCULL, kPTyreMissing = 0xF6EEA69D3C3FC26AULL, kPPartDmg = 0x3AF90116C7183177ULL;  // build 104: the part reads go through N::VI_GET_VEHICLE_PART_DAMAGE_RATIO and the id discovery of common.h's words; the max-damage line stayed for the raw read
constexpr uint32_t kInSteering = 0x74D5E091, kInThrottle = 0xEA0151DC, kInBrake = 0x0E83633C;  // the joaat of the words the game's scripts pass as the input's name
int g_probeFaults = 0;
}  // namespace

// Build 101 (S8, the user: "probe99 wasn't working in the live world"): what is probed is not only a car of the clip but any one — the
// same reads, the same guards; the world's cars are found by live(Pool::Vehicle) as logCars() does and named by their model hash. The
// probes over the vehicles of the sessions of 30.12 (all three logs) never faulted, but every one answered damage 0: the clip's cars are
// made new on stage, so there was nothing to read. A world car that has been crashed is what tells which of these natives answer for real.
static void probeEnt(Ent h, const char* what, int id, uint64_t model) {
    if (!g_cfg.probeNatives || g_probeFaults > 8) return;
    char b[224];
    __try {
        float dmg = -1.f, cond = -1.f, deform = -1.f;
        int wheels = -1;
        bool canBreak = false, tyreMiss = false;
        if (nativeHandler(kPDamage)) dmg = call<float>(kPDamage, h);
        if (nativeHandler(kPCondition)) cond = call<float>(kPCondition, h, false);
        if (nativeHandler(kPDeform)) deform = call<float>(kPDeform, h);
        if (nativeHandler(kPWheelCount)) wheels = call<int>(kPWheelCount, h);
        if (nativeHandler(kPWheelsBreak)) canBreak = call<bool>(kPWheelsBreak, h);
        if (nativeHandler(kPTyreMissing)) tyreMiss = call<bool>(kPTyreMissing, h);
        if (model)
            snprintf(b, sizeof b, "probe99: %s %d (model %016llX): damage %.3f condition %.3f deformation %.3f wheels %d canBreak %d tyreMissing %d", what, id, (unsigned long long)model, dmg, cond, deform, wheels, (int)canBreak, (int)tyreMiss);
        else
            snprintf(b, sizeof b, "probe99: %s %d: damage %.3f condition %.3f deformation %.3f wheels %d canBreak %d tyreMissing %d", what, id, dmg, cond, deform, wheels, (int)canBreak, (int)tyreMiss);
        logf(b);
        // build 104: the part ids of this car, discovered as the recording discovers them (the game knows its parts under names
        // or types, not by index — session of 30.12: every part probe over the indices 0..7 answered nothing on a car with real
        // damage). The raw cells of each word that answers are logged, that the game's layout of the list can be read from them
        int seen = 0;
        for (int wIdx = 0; wIdx < kPartWordCount; wIdx++) {
            uint32_t j = joaat(kPartWords[wIdx]);
            if (nativeHandler(N::VI_GET_VEHICLE_PARTS_OF_TYPE)) {
                alignas(16) uint64_t buf[8] = {};
                if (call<bool>(N::VI_GET_VEHICLE_PARTS_OF_TYPE, h, j, (void*)buf)) {
                    const uint32_t* p = (const uint32_t*)buf;
                    snprintf(b, sizeof b, "probe99:   type %s answers, cells %016llX %016llX %016llX %016llX", kPartWords[wIdx],
                             (unsigned long long)buf[0], (unsigned long long)buf[1], (unsigned long long)buf[2], (unsigned long long)buf[3]);
                    logf(b);
                    for (int q = 0; q < 4 && q < 16; q++) {
                        uint32_t id = p[q];
                        if (!id) continue;
                        float ratio = nativeHandler(N::VI_GET_VEHICLE_PART_DAMAGE_RATIO) ? call<float>(N::VI_GET_VEHICLE_PART_DAMAGE_RATIO, h, (int)id) : -1.f;
                        float mx = nativeHandler(kPPartMaxDmg) ? call<float>(kPPartMaxDmg, h, (int)id) : -1.f;
                        if (ratio > 0.f) seen++;
                        snprintf(b, sizeof b, "probe99:   part %08X (%s): ratio %.3f max %.1f", id, kPartWords[wIdx], ratio, mx);
                        logf(b);
                    }
                }
            }
            if (nativeHandler(N::VI_GET_VEHICLE_PART_ID_FROM_NAME)) {
                uint64_t one = 0;
                if (call<bool>(N::VI_GET_VEHICLE_PART_ID_FROM_NAME, h, (int)j, (void*)&one) && (uint32_t)one) {
                    float ratio = nativeHandler(N::VI_GET_VEHICLE_PART_DAMAGE_RATIO) ? call<float>(N::VI_GET_VEHICLE_PART_DAMAGE_RATIO, h, (int)(uint32_t)one) : -1.f;
                    if (ratio > 0.f) seen++;
                    snprintf(b, sizeof b, "probe99:   name %s -> part %08X: ratio %.3f", kPartWords[wIdx], (unsigned)(uint32_t)one, ratio);
                    logf(b);
                }
            }
        }
        if (!seen) logf("probe99:   no part word of the %d answered a damage above 0 (the indices 0..7 are not part ids — build 104 asks the names instead)", kPartWordCount);
        if (nativeHandler(kPCtrlIn)) {
            alignas(16) uint64_t o1[8] = {}, o2[8] = {}, o3[8] = {};
            bool s = call<bool>(kPCtrlIn, h, kInSteering, (void*)o1);
            bool t = call<bool>(kPCtrlIn, h, kInThrottle, (void*)o2);
            bool br = call<bool>(kPCtrlIn, h, kInBrake, (void*)o3);
            logf("probe99:   control inputs: steering %d cell %016llX, throttle %d cell %016llX, brake %d cell %016llX", (int)s, (unsigned long long)o1[0], (int)t, (unsigned long long)o2[0], (int)br, (unsigned long long)o3[0]);
        }
        if (g_cfg.probeRoundtrip && nativeHandler(kPStoreCond)) {
            // build 104: the roundtrip says what it measured — the condition before the store and after the restore, next to the
            // restore's own answer. The session of 30.12 logged only "stored 3561202152, restored 1": that 1 is the native's true,
            // not a broken record, and nothing was read after it — whether the condition goes back was unknown (the dev command
            // "probehurt" does that A/B on a hurt body health)
            float c0 = nativeHandler(N::VI_GET_VEHICLE_CONDITION) ? call<float>(N::VI_GET_VEHICLE_CONDITION, h, false) : -1.f;
            uint32_t id2 = call<uint32_t>(kPStoreCond, h);
            bool ok = false;
            if (id2 && nativeHandler(kPRestoreCond)) ok = call<bool>(kPRestoreCond, h, (int)id2, 0);
            float c1 = nativeHandler(N::VI_GET_VEHICLE_CONDITION) ? call<float>(N::VI_GET_VEHICLE_CONDITION, h, false) : -1.f;
            if (id2 && nativeHandler(kPRemoveStored)) call(kPRemoveStored, (int)id2);
            logf("probe99:   condition roundtrip: stored %u, restore said %d; condition %.3f before the store, %.3f after the restore", id2, (int)ok, c0, c1);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_probeFaults++;
        logf("probe99: %s %d: a probe faulted (0x%08X); the rest of the run asks nothing of them", what, id, GetExceptionCode());
    }
}
static void probeVehicle(Actor& a) {
    if (a.probed || !a.here || !a.ptr) return;
    a.probed = true;
    Ent h = handleOf(a.ptr);
    if (h) probeEnt(h, "vehicle", a.track, 0);
}

// A vehicle's condition as recorded (task 7; Vice Editor's applyVehicleState/breakGlass): tyres burst and doors come off at once;
// a window is smashed over some ticks — the game breaks glass by hitting it, so while one is pending the car is made solid (a
// stand-in is held without collision, as held() leaves it) — and glass that still stands after three smashes is taken out. Seeking
// back past damage repairs the whole car, then applies the keys again; let() takes the damage off before an adopted car goes back.
static void keepDamage(Actor& a, const Track& tr, float t) {
    const DamageKey* k = tr.damageAt(t);
    if (!k || !a.here) return;
    Ent h = handleOf(a.ptr);
    if (!h) return;
    static int saidSet = 0, saidGlass = 0;
    uint32_t dmg = k->bits & 0x00FFFFFFu;
    if (a.condHas && (a.condSet & 0x00FFFFFFu & ~dmg) && nativeHandler(N::VEHICLE_FIXED)) {
        call(N::VEHICLE_FIXED, h);
        a.condSet &= 0xFF000000u;
        a.glass = 0;
        a.dirtSet = -1.f;
        a.bodySet = -1.f;  // build 104: the repair takes the body and engine health back to whole, as the recording's keys will set them again
        a.engineSet = -1.f;
        for (int i = 0; i < 8; i++) { a.doorCmd[i] = 0; a.doorSet[i] = false; }  // the repair shut the doors: their place is asked for again
        if (g_cfg.diagnostics && saidGlass++ < 8) logf("vehicle %d: sought back past its damage at %.2f s: repaired, then applied again", a.track, t);
    }
    uint32_t add = dmg & ~(a.condSet & 0x00FFFFFFu);
    if (add) {
        for (int i = 0; i < 8; i++) {
            if (add & (1u << i)) { a.glass |= 1u << i; a.glassTick = -1; }
            if ((add & (1u << (8 + i))) && nativeHandler(N::BURST_TYRE)) call(N::BURST_TYRE, h, i, false, 1000.f);
            if ((add & (1u << (16 + i))) && nativeHandler(N::BREAK_DOOR)) call(N::BREAK_DOOR, h, i, true);
        }
        if (g_cfg.diagnostics && saidSet++ < 8) logf("vehicle %d: its recorded damage applied at %.2f s (bits %08X)", a.track, t, add);
    }
    bool siren = (k->bits >> 24) & 1;
    if ((!a.condHas || siren != ((a.condSet >> 24) & 1)) && nativeHandler(N::SET_SIREN)) call(N::SET_SIREN, h, siren);
    if (std::abs(k->dirt - a.dirtSet) > 0.02f && nativeHandler(N::DIRT_SET)) {
        call(N::DIRT_SET, h, k->dirt < 0 ? 0.f : (k->dirt > 1 ? 1.f : k->dirt));
        a.dirtSet = k->dirt;
    }
    // build 104 (task 7): the vehicle's own state — body and engine health as recorded, put on as the same numbers whatever
    // their scale is (the read is of what the setter sets). The hurt parts go behind the parts flag: VI_SET_VEHICLE_PART_DAMAGE
    // takes two arguments ViceHook's dictionary leaves unnamed, and "probehurt" has not yet said in game that the call accepts them
    if (k->body >= 0 && std::abs(k->body - a.bodySet) > 1.f && nativeHandler(N::SET_VEHICLE_BODY_HEALTH)) {
        call(N::SET_VEHICLE_BODY_HEALTH, h, k->body);
        a.bodySet = k->body;
    }
    if (k->engine >= 0 && std::abs(k->engine - a.engineSet) > 1.f && nativeHandler(N::SET_VEHICLE_ENGINE_HEALTH)) {
        call(N::SET_VEHICLE_ENGINE_HEALTH, h, k->engine);
        a.engineSet = k->engine;
    }
    if (g_cfg.playParts && k->nParts && nativeHandler(N::VI_SET_VEHICLE_PART_DAMAGE)) {
        // build 111 (T4): apply only when the parts change (a signature of them). The SET is an event
        // (ViceHook's dictionary): on a stand-in held out of the physics scene its dispatch has no listener
        // (build 110's finding — "probehurt" on the inert car never moved the ratio), so the car is made
        // solid for the write, as breakGlass does for a window, then let go again. Asking it every tick
        // fought the placement and never showed. Whether the solid write takes is what "probehurt" tells.
        uint32_t sig = 2166136261u;
        for (uint32_t q = 0; q < k->nParts; q++) {
            sig ^= k->parts[q].id; sig *= 16777619u;
            float r = std::clamp(k->parts[q].ratio, 0.f, 1.f); uint32_t rb; memcpy(&rb, &r, 4);
            sig ^= rb; sig *= 16777619u;
        }
        if (sig != a.partsSig) {
            a.partsSig = sig;
            bool complete = nativeHandler(N::SET_ENTITY_COMPLETELY_DISABLE_COLLISION) != nullptr;
            if (complete) call(N::SET_ENTITY_COMPLETELY_DISABLE_COLLISION, h, true, true);  // solid: the event has a body to act on
            call(N::SET_ENTITY_COLLISION, h, true, false, true);
            static int saidParts = 0;
            for (uint32_t q = 0; q < k->nParts; q++) {
                float r = std::clamp(k->parts[q].ratio, 0.f, 1.f);
                call(N::VI_SET_VEHICLE_PART_DAMAGE, h, (int)k->parts[q].id, r, true, false, h, 0);  // byMax, set; the last two as the vehicle itself and nothing
            }
            if (complete) call(N::SET_ENTITY_COMPLETELY_DISABLE_COLLISION, h, false, true);  // out of the physics scene again
            call(N::SET_ENTITY_COLLISION, h, g_cfg.actorCollision, false, true);
            if (g_cfg.diagnostics && saidParts++ < 8) logf("vehicle %d: its recorded part damages put on at %.2f s (%u parts, byMax set, solid for the write)", a.track, t, k->nParts);
        }
    }
    a.condHas = true;
    a.condSet = k->bits;
    if (!a.glass && a.glassTick < 0) return;
    auto solid = [&](bool on) { if (nativeHandler(N::SET_ENTITY_COLLISION)) call(N::SET_ENTITY_COLLISION, h, on ? true : g_cfg.actorCollision, false, true); };
    if (!a.glass) { solid(false); a.glassTick = -1; return; }
    if (a.glassTick < 0) { solid(true); a.glassTick = 0; return; }
    int tick = a.glassTick++;
    for (int i = 0; i < 8; i++) {
        uint32_t m = 1u << i;
        if (!(a.glass & m)) continue;
        bool intact = nativeHandler(N::WINDOW_INTACT) ? call<bool>(N::WINDOW_INTACT, h, i) : false;
        if (!intact || tick > 26) {
            a.glass &= ~m;
            if (g_cfg.diagnostics && saidGlass++ < 16) logf("vehicle %d: window %d %s after %d ticks", a.track, i, intact ? "would not break" : (tick > 24 ? "taken out" : "broken"), tick);
        } else if (tick == 24) {
            if (nativeHandler(N::REMOVE_WINDOW)) call(N::REMOVE_WINDOW, h, i);
        } else if (tick < 24 && tick % 8 == 0) {
            solid(true);
            if (nativeHandler(N::SMASH_WINDOW)) call(N::SMASH_WINDOW, h, i);
        }
    }
}

// A vehicle's look and lights.
// A vehicle the recording has as a wreck from some moment on is made one then, by the game's own exploding of it: that it burns and
// comes apart as it did. Not undone when the clip is sought back: a wreck stays a wreck ("restage" sets the stage anew).
static void wreck(Actor& a, const Track& tr, float t) {
    Ent h = handleOf(a.ptr);
    a.wrecked = true;
    call(N::SET_ENTITY_INVINCIBLE, h, false);
    call(N::SET_VEHICLE_BODY_HEALTH, h, 0.f);
    call(N::SET_VEHICLE_ENGINE_HEALTH, h, 0.f);
    call(N::EXPLODE_VEHICLE, h, true, false, Ent{0, 0});
    logf("vehicle %d: made a wreck at %.2f s", a.track, t);
}
static void keepCar(Actor& a, const Track& tr, float t, float far_) {
    a.far_ = far_;
    if (tr.wrecked >= 0 && t >= tr.wrecked && !a.wrecked && a.dressed) wreck(a, tr, t);
    if (g_cfg.doors) keepDoors(a, tr, t);
    if (g_cfg.playDamage) keepDamage(a, tr, t);
    if (!a.dressed && g_tick % 4 == 0) {
        int left = tr.look.parts.empty() ? 0 : car::dress(a.ptr, tr.look);
        if (left <= 0 || ++a.dressing > 40) {
            a.dressed = true;
            if (left) logf("vehicle %d: its look could not be restored in full (%d parts)", a.track, left);
        }
    }
    if (a.dressed && a.spawned && far_ < 60 && (g_tick + a.track) % 15 == 0) car::setPlate(a.ptr, tr.look);
    if (!tr.lights.empty() && g_tick - a.checked >= 10) {
        a.checked = g_tick;
        uint32_t want = tr.lightsAt(t), now = car::lights(a.ptr);
        if (want != now) car::setLights(a.ptr, want, now);
    }
    if (a.here && a.ptr) probeVehicle(a);  // build 99: the vehicle-damage natives read once over it
}

// The A/B of the condition record (task 7, build 104, dev command "probehurt"): store a world car's condition, hurt its body
// health, read everything again, put the condition back and read it once more — one line that says whether VI_RESTORE_VEHICLE_
// CONDITION takes the damage back and whether the deformation level follows it. The session of 30.12 could not say: its roundtrip
// logged the restore's true as a failure ("the record taken away again") and never read the state after it. Run where no car is
// missed: up to 4 world cars are hurt for a moment and their condition put back; the clip's own stand-ins are not touched.
// The probe of one car sits in its own function: __try forbids anything with a destructor in the same function, and the walk over
// the street's vehicles hands out a vector of handles.
static void hurtOne(uintptr_t v, int w) {
    Ent h = handleIfAny(v);
    if (!h) return;
    __try {
        // Find a part id the game knows (first word that answers by name, else by type), then hurt that part
        // for real. build 111 (T4): two phases — the SET as-is on the active world car, and the SET with the
        // car made solid (the build-110 finding: the part-damage SET is an event whose dispatch needs a body
        // in the physics scene). Each reads the ratio, the damage points and the deformation level back after
        // a frame's delay, so the log says plainly which phase moves them. The car is put back after each.
        uint32_t partId = 0;
        const char* word = nullptr;
        if (nativeHandler(N::VI_GET_VEHICLE_PART_ID_FROM_NAME))
            for (int wi = 0; wi < kPartWordCount && !partId; wi++) {
                uint64_t one = 0;
                if (call<bool>(N::VI_GET_VEHICLE_PART_ID_FROM_NAME, h, (int)joaat(kPartWords[wi]), (void*)&one) && (uint32_t)one) { partId = (uint32_t)one; word = kPartWords[wi]; }
            }
        if (!partId && nativeHandler(N::VI_GET_VEHICLE_PARTS_OF_TYPE))
            for (int wi = 0; wi < kPartWordCount && !partId; wi++) {
                alignas(16) uint64_t buf[8] = {};
                if (call<bool>(N::VI_GET_VEHICLE_PARTS_OF_TYPE, h, joaat(kPartWords[wi]), (void*)buf) && (uint32_t)buf[0]) { partId = (uint32_t)buf[0]; word = kPartWords[wi]; }
            }
        auto ratio = [&] { return nativeHandler(N::VI_GET_VEHICLE_PART_DAMAGE_RATIO) ? call<float>(N::VI_GET_VEHICLE_PART_DAMAGE_RATIO, h, (int)partId) : -1.f; };
        auto points = [&] { return nativeHandler(kPPartDmg) ? call<float>(kPPartDmg, h, (int)partId) : -1.f; };
        auto deform = [&] { return nativeHandler(N::VI_GET_VEHICLE_DEFORMATION_LEVEL) ? call<float>(N::VI_GET_VEHICLE_DEFORMATION_LEVEL, h) : -1.f; };
        auto setTo = [&](float r) { if (nativeHandler(N::VI_SET_VEHICLE_PART_DAMAGE)) call(N::VI_SET_VEHICLE_PART_DAMAGE, h, (int)partId, r, true, false, h, 0); };
        bool complete = nativeHandler(N::SET_ENTITY_COMPLETELY_DISABLE_COLLISION) != nullptr;
        auto solid = [&](bool on) { if (complete) call(N::SET_ENTITY_COMPLETELY_DISABLE_COLLISION, h, on, true); call(N::SET_ENTITY_COLLISION, h, on, false, true); };
        float r0 = ratio(), dm0 = points(), df0 = deform();
        float r1 = -1, dm1 = -1, df1 = -1, r2 = -1, dm2 = -1, df2 = -1;
        if (partId) {
            setTo(0.5f); Sleep(200);  // phase 1: as-is on the active car; the damage may land only on the next frame
            r1 = ratio(); dm1 = points(); df1 = deform();
            setTo(0.f); Sleep(150);
            solid(true); setTo(0.5f); Sleep(200);  // phase 2: solid, so the event has a body to act on
            r2 = ratio(); dm2 = points(); df2 = deform();
            setTo(0.f); Sleep(150); solid(false);
        }
        logf("probehurt: world car %d (model %016llX): part %s id %08X: before ratio %.3f dmg %.1f deform %.3f | as-is 0.5: ratio %.3f dmg %.1f deform %.3f | SOLID 0.5: ratio %.3f dmg %.1f deform %.3f (restored)",
             w, (unsigned long long)modelOf(v), word ? word : "none", (unsigned)partId, r0, dm0, df0, r1, dm1, df1, r2, dm2, df2);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_probeFaults++;
        logf("probehurt: world car %d faulted (0x%08X); the rest of the run asks nothing of them", w, GetExceptionCode());
    }
}
void hurtProbe() {
    if (!g_cfg.probeNatives || g_probeFaults > 8) { logf("probehurt: the probes are off (probe99 0) or a fault stopped their run"); return; }
    int w = 0;
    for (uintptr_t v : live(Pool::Vehicle)) {
        if (w >= 4 || g_probeFaults > 8) break;
        Ent h = handleIfAny(v);
        if (!h) continue;
        bool onStage = false;
        for (auto& a : g_actors) if (a.here && a.ptr && handleOf(a.ptr) == h) { onStage = true; break; }
        if (onStage) continue;  // the clip's own cars: their state belongs to the recording, not to this test
        hurtOne(v, w);
        w++;
    }
    logf("probehurt: %d world car%s read (the clip's own stand-ins are not touched)", w, w == 1 ? "" : "s");
}

void reprobe() {  // the dev command "probe99": the probes run again over the vehicles on stage now, and over the world's cars (build 101)
    int n = 0;
    for (auto& a : g_actors) if (a.probed) { a.probed = false; n++; }
    logf("probe99: %d vehicle%s to be probed again on the coming ticks", n, n == 1 ? "" : "s");
    if (!g_cfg.probeNatives || g_probeFaults > 8) return;
    int w = 0;
    for (uintptr_t v : live(Pool::Vehicle)) {  // the street's own cars: read-only and guarded as the rest; a car of the clip the tick probes itself
        if (w >= 64 || g_probeFaults > 8) break;  // build 106: the crashed car may sit beyond the first 16 world cars
        Ent h = handleIfAny(v);
        if (!h) continue;
        bool onStage = false;
        for (auto& a : g_actors) if (a.here && a.ptr && handleOf(a.ptr) == h) { onStage = true; break; }
        if (onStage) continue;
        probeEnt(h, "world car", w, modelOf(v));
        w++;
    }
    logf("probe99: %d world car%s read now%s", w, w == 1 ? "" : "s", g_probeFaults > 8 ? " (a fault stopped the run)" : "");
}

static bool fadingIn();
static void actors() {  // the log: where the clip's actors are
    int there = 0, fresh = 0, making = 0, waiting = 0, givenUp = 0;
    for (auto& a : g_actors) { there += a.ptr != 0; fresh += a.spawned; making += a.birth != 0; waiting += !a.ptr && !a.birth && !a.failed; givenUp += a.failed; }
    logf("actors at %.2f s: %zu, there %d (made new %d), being made %d, waiting %d, given up %d", g_at, g_actors.size(), there, fresh, making, waiting, givenUp);
}

// The particle effects on playback (FxKey; ptx.cpp names the natives): one started again at its place by the native of its family.
struct FxLive { int handle; const FxKey* of; };
static std::vector<FxLive> g_fxLive;      // the keyed family's, with their handles
void fxStop() {
    if (!g_fxLive.empty()) {
        for (auto& f : g_fxLive) call(N::PTF_REMOVE, f.handle, false);
        if (g_cfg.diagnostics) logf("effects let go of: %zu still held", g_fxLive.size());
    }
    g_fxLive.clear();
}
static void fxCome(const Clip& c) {  // a clip on stage: its effects' assets asked for now, that they are loaded when wanted
    fxStop();
    g_fxAsked.clear();
    for (const auto& f : c.fxs)
        if (f.asset && std::find(g_fxAsked.begin(), g_fxAsked.end(), f.asset) == g_fxAsked.end() && g_fxAsked.size() < 64) {
            g_fxAsked.push_back(f.asset);
            call(N::PTF_ASSET_REQUEST, f.asset);
        }
    if (!c.fxs.empty()) logf("the clip's effects: %zu, their assets %zu (%d of them known by name)", c.fxs.size(), g_fxAsked.size(), (int)std::count_if(c.fxs.begin(), c.fxs.end(), [](const FxKey& f) { return f.asset != 0; }));
}
static void fxGo(const FxKey& f, float t) {
    if (!g_cfg.particles) return;
    uint32_t use = f.asset ? f.asset : ptx::kAnyAsset;  // the asset's name when the clip knows it, else any but zero
    if (f.asset && !call<bool>(N::PTF_ASSET_LOADED, f.asset)) {  // not there (a clip of another session, asked for a moment ago): none this time
        call(N::PTF_ASSET_REQUEST, f.asset);
        static double told = -100;
        static uint32_t toldOf = 0;
        if (g_cfg.diagnostics && (f.asset != toldOf || nowSec() - told > 2)) { told = nowSec(); toldOf = f.asset; logf("effect %08X at %.2f s: its asset %08X is not loaded, asked for it again: none made", f.effect, t, f.asset); }
        return;
    }
    call(N::PTF_USE_ASSET, use);  // for the next start alone
    V3 turn = g_cfg.particleTurn ? eulerFromQuat(quatFromBasis({f.m[0], f.m[1], f.m[2]}, {f.m[3], f.m[4], f.m[5]}, {f.m[6], f.m[7], f.m[8]})) : V3{};  // the three vectors the engine kept of the effect's turn, back as the angles it makes them of: its order is yaw about Z, then pitch about X, then roll about Y, the camera's (its function 0x1180580 asked on 2026-12-23, eight turns, all matching)
    float scale = f.scale >= 0 && f.scale < 50 ? f.scale : 1.f;
    static int told = 0;  // the first few of each clip in the log
    static double toldAt = -1;
    if (toldAt != g_clipAt) { toldAt = g_clipAt; told = 0; }
    if (f.cls == -1) {
        int h = call<int>(N::PTF_AT_PLACE_KEYED, f.effect, f.p, turn, scale, false, false, false, 0, (int)f.seed);
        if (h <= 0 && !g_fxLive.empty()) {  // no handle to be had (the game keeps a few): the one held longest let go of, and once more
            call(N::PTF_REMOVE, g_fxLive.front().handle, false);
            g_fxLive.erase(g_fxLive.begin());
            call(N::PTF_USE_ASSET, use);
            h = call<int>(N::PTF_AT_PLACE_KEYED, f.effect, f.p, turn, scale, false, false, false, 0, (int)f.seed);
            if (g_cfg.diagnostics) logf("effect %08X at %.2f s: no handle to be had, the one held longest let go of%s", f.effect, t, h > 0 ? ", then made" : ", and still none: not made");
        }
        if (h <= 0) {
            if (g_cfg.diagnostics && told < 30) { told++; logf("effect %08X at %.2f s: not made (no handle)", f.effect, t); }
            return;
        }
        g_fxLive.push_back({h, &f});
    } else call(N::PTF_AT_PLACE, f.effect, f.p, turn, scale, false, false, false, 0, (int)f.seed);
    if (g_cfg.diagnostics && told < 30) { told++; logf("effect made again at %.2f s: %08X of %08X, %s, scale %.2f%s", t, f.effect, f.asset, f.cls == -1 ? "keyed" : "one that ends by itself", scale, g_cfg.particleTurn ? ", turned" : ""); }
}
void show(const std::shared_ptr<Clip>& c, float t, const CamPose& cam, float timeScale) {
    if (!g_open) return;
    if (g_restage.exchange(false)) setClip(nullptr);
    if (c != g_clip) setClip(c);
    hideHud = true;
    g_at = t;
    static double ownedAt = -100;
    static int late = 0;
    if (g_cfg.diagnostics && ((nowSec() - g_clipAt > 1.5 && ownedAt < g_clipAt) || spawnLate.load() != late)) {  // once the clip is on stage, and whenever a create task gave up
        ownedAt = g_clipAt;
        late = spawnLate.load();
        diag::owned(true);
        actors();
    }
    // The world's speed while a clip plays: the clip's own (a fade needs the time to pass), or with frozen_world a creep, as in the idle editor: the actors are
    // placed and posed by the recording anyway, and what lives its own life in the world (traffic, the police, hair and cloth) stands still
    still(fadingIn() && (timeScale < 0.01f || g_cfg.frozenWorld) ? 1.f : g_cfg.frozenWorld ? 0.001f : timeScale);
    // The explosions of the recording, made again by ADD_EXPLOSION as the clip goes past them one frame at a time; a jump over them (a
    // seek, the start of the clip) makes none, and the paused picture repeats none
    static const Clip* bangOf = nullptr;
    static size_t bangAt = 0;
    static float bangTime = -1;
    static double bangStage = -1;
    if (bangStage != g_clipAt) { bangStage = g_clipAt; bangOf = nullptr; }  // another clip on stage (the same address may be another clip's now)
    if (!c->bangs.empty()) {
        if (c.get() != bangOf || t < bangTime) {
            bangOf = c.get();
            bangAt = 0;
            while (bangAt < c->bangs.size() && c->bangs[bangAt].t <= t) bangAt++;
        } else if (t - bangTime > 0 && t - bangTime <= 0.3f) {
            while (bangAt < c->bangs.size() && c->bangs[bangAt].t <= t) {
                const Bang& b = c->bangs[bangAt++];
                int kind = b.type == 0 && g_cfg.grenadeAs > 0 ? g_cfg.grenadeAs : b.type;  // a grenade's has no look of its own made by ADD_EXPLOSION: made as another kind if one is set, else as it is (it still pushes)
                bool own = false;  // a vehicle's own, made by its exploding: not made twice. Not a grenade's: that is what made the vehicle explode, and is made as any other (a van blown up by one showed neither blast, 2026-12-23)
                if (b.type != 0)
                    for (const auto& tr : c->tracks) {
                        V3 p;
                        Quat q;
                        if (!tr.type || tr.wrecked < 0 || std::abs(tr.wrecked - b.t) > 0.6f || !tr.at(tr.wrecked, p, q)) continue;
                        own |= length(p - b.p) < 7.f;
                    }
                if (kind >= 0 && !own) {
                    call(N::ADD_EXPLOSION, b.p, kind, b.radius > 0 && b.radius < 100 ? b.radius : 5.f, b.a != 0, b.b != 0, b.reach > 0 ? b.reach : 0.f);
                    if (g_cfg.diagnostics) logf("explosion made again at %.2f s: kind %d%s", t, b.type, kind != b.type ? " (a grenade's, as this kind)" : "");
                }
            }
        } else
            while (bangAt < c->bangs.size() && c->bangs[bangAt].t <= t) bangAt++;
        bangTime = t;
    }
    // The particle effects of the recording (ptx.cpp), started again by the natives as the clip goes past them one frame at a time, as
    // the explosions: a jump over them makes none, and the paused picture repeats none. Each where it started, as the engine had it
    // turned (or not turned: particle_turn). The keyed family gives a handle, let go of when the engine let the recorded one go, or when
    // the game has none of it any more, and at the latest when the clip leaves the stage.
    static const Clip* fxOf = nullptr;
    static size_t fxAt = 0;
    static float fxTime = -1;
    static double fxStage = -1;
    if (fxStage != g_clipAt) { fxStage = g_clipAt; fxOf = nullptr; }
    if (c.get() != fxOf || t < fxTime) {
        fxOf = c.get();
        fxStop();
        fxAt = 0;
        while (fxAt < c->fxs.size() && c->fxs[fxAt].t <= t) fxAt++;
    } else if (t - fxTime > 0 && t - fxTime <= 0.3f) {
        while (fxAt < c->fxs.size() && c->fxs[fxAt].t <= t) fxGo(c->fxs[fxAt++], t);
    } else
        while (fxAt < c->fxs.size() && c->fxs[fxAt].t <= t) fxAt++;
    fxTime = t;
    for (size_t i = 0; i < g_fxLive.size();) {  // the keyed ones: let go when the engine let the recorded one go, or as soon as the game has none of it any more (its handles are few, 128: in a fight they were out in a second, 2026-12-23)
        bool ended = g_fxLive[i].of->end >= 0 && t >= g_fxLive[i].of->end;
        if (ended || !call<bool>(N::PTF_EXISTS, g_fxLive[i].handle)) {
            if (ended) call(N::PTF_REMOVE, g_fxLive[i].handle, false);
            g_fxLive.erase(g_fxLive.begin() + i);
        } else i++;
    }
    camera(cam);
    {  // a long frame said: the simulations of cloth and hair are worked out with the time between frames (a hitch throws them)
        static double last = 0, said = 0;
        double now = nowSec();
        if (last && g_open && now - last > 0.12 && now - last < 30.0 && g_cfg.diagnostics && now - said > 1) {  // longer: the editor showed no clip, not a stall
            said = now;
            logf("a frame of %.0f ms: the game stood still", (now - last) * 1000.0);
        }
        last = now;
    }
    static std::vector<std::pair<float, uintptr_t>> near_;  // the people on stage nearest the camera (fupdate)
    near_.clear();
    double began = nowSec(), placed = 0, posed = 0;
    // one new one a frame: the one needed first, and of those the nearest
    auto need = [&](const Track& tr) {
        V3 p;
        Quat q;
        if (tr.player) return -1.f;
        if (!tr.at(t, p, q)) p = t < tr.first() ? tr.x.front().p : tr.x.back().p;
        return away(tr) * 40 + length(p - cam.pos);
    };
    Actor* next = nullptr;
    float nextNeed = 0;
    int births = 0, there = 0;
    for (auto& a : g_actors) {
        const Track& tr = c->tracks[a.track];
        births += a.birth != 0;
        there += a.ptr || a.birth;
        if (a.ptr || a.birth || a.failed || !a.model.ok || !wanted(tr)) continue;
        if (!a.req) { a.req = requestModel(a.model.id); a.asked = nowSec(); }  // let go before
        if (!modelReady(a.model.id, a.req)) { if (nowSec() - std::max(a.asked, g_clipAt) > 60) { a.failed = true; logf("model 0x%016llX did not load", tr.model); } continue; }
        float n = need(tr);
        if (!next || n < nextNeed) { next = &a; nextNeed = n; }
    }
    if (next) {  // the game has no room for more (some 200 of a script's, and 98 vehicles or 120 peds by ViceHook's findings): in place of the one needed least
        int kind = (int)next->pool;
        int of[3] = {};
        for (auto& a : g_actors) of[(int)a.pool] += a.ptr || a.birth;
        if (there >= kMost || of[kind] >= kMostOf[kind]) {
            Actor* least = nullptr;
            float most = nextNeed + 20;
            for (auto& a : g_actors)
                if (a.spawned && a.ptr && !a.inView && (int)a.pool == kind) { float n = need(c->tracks[a.track]); if (n > most) { most = n; least = &a; } }
            if (least) { let(*least); least->spawned = false; least->visible = true; least->here = false; }
            next = nullptr;
        }
    }
    if (next && births < 12) {
        const Track& tr = c->tracks[next->track];
        V3 p;
        Quat q;
        next->birth = beginSpawn(next->pool, tr.model, tr.at(t, p, q) ? p : g_at > tr.last() ? tr.x.back().p : tr.x.front().p, 0);
    }
    for (auto& a : g_actors) {
        const Track& tr = c->tracks[a.track];
        if ((a.spawned || a.birth) && faraway(tr)) { let(a); a.spawned = false; a.visible = true; a.here = false; continue; }
        V3 p;
        Quat q;
        bool here = a.here = tr.at(t, p, q);
        if (a.ptr && !alive(a)) {  // the game took it away: make another
            pose::release(a.pose);
            a.pose = -1;
            a.ptr = 0;
            a.spawned = false;
            if (tr.player) continue;
            a.model = findModel(tr.model);
            if (a.model.ok && !a.req) a.req = requestModel(a.model.id);
            a.asked = nowSec();
        }
        if (!a.ptr && a.birth) {
            uintptr_t e = 0;
            int r = pollSpawn(a.birth, &e);
            if (r) a.birth = 0;
            if (r > 0 && slotOf(a.pool, e, &a.slot)) {  // a loose thing has no look to give: it is as it is
                a.ptr = e; a.spawned = true; a.born = nowSec(); a.dressed = tr.type == 2; a.given = false; a.dressing = a.settled = 0; a.missing = 0; hold(a); if (a.dressWanted) look::begin(a.dress, tr.outfit);
            }
            else if (r && a.tries++ < 2) a.asked = nowSec();
            else if (r) {
                a.failed = true;
                logf("the game made no %s of model 0x%016llX", a.pool == Pool::Ped ? "ped" : a.pool == Pool::Vehicle ? "vehicle" : "object", tr.model);
                if (g_cfg.diagnostics) { diag::owned(); actors(); }
            }
        }
        if (!a.ptr) continue;
        if (a.giveId) {  // an item on its way into the stand-in
            uintptr_t item = 0;
            int r = pollSpawn(a.giveId, &item);
            if (r) {
                a.giveId = 0;
                if (r < 0) {
                    if (g_cfg.diagnostics) logf("person %d: the game would not give it 0x%08X (%s)", a.track, a.giveKey, a.refusedN < 4 ? "not asked for again" : "not asked for again this time");
                    if (a.refusedN < 4) a.refused[a.refusedN++] = a.giveKey;
                } else if (a.gotN < 4) a.got[a.gotN++] = a.giveKey;
            }
        }
        if (g_cfg.outfitKeys && a.spawned && !a.dressWanted && !tr.player && tr.type == 0 && !tr.worn.empty() && a.keys.state == 0) {  // a stand-in of a clip of another session: by the keys of the recording's pieces (look.cpp)
            a.keys.state = 1;
            if (g_cfg.diagnostics) logf("person %d: to be dressed by the keys of %zu pieces", a.track, tr.worn.size());
        }
        if (a.keys.state == 1 || a.keys.state == 2) {
            int r = look::byKeys(a.keys, a.ptr, tr.worn);
            if (r && g_cfg.diagnostics)
                logf("person %d: %s (%.2f s after it was made): %u pieces put on, %u refused by the game, %u asks for an asset, %u of its own pieces taken off, %u the game did not put on%s", a.track,
                     r > 0 ? (tr.worn.size() < 8 ? "as its model has it: the recording keeps few pieces of it" : "dressed as recorded, piece by piece") : "could not be dressed by keys: given up",
                     nowSec() - a.born, a.keys.given, a.keys.refused, a.keys.asks, a.keys.removed, a.keys.unworn, a.keys.waiting ? "" : "");
        }
        if (a.dress.state > 0 && look::step(a.dress, handleOf(a.ptr))) {
            pose::setDressed(a.pose, a.dress.state == 3);  // in the recording's clothes its garments go by size (mapGroups)
            if (g_cfg.diagnostics) logf("person %d: %s (%.2f s after it was made)", a.track, a.dress.state == 3 ? "its stand-in is dressed as recorded" : "the clothes of the recording could not be put on its stand-in", nowSec() - a.born);
        }
        a.inView = here && [&] { V3 to = p - cam.pos; return length(to) > 0.1f && rotate(cam.rot, {0, 1, 0}).x * to.x + rotate(cam.rot, {0, 1, 0}).y * to.y + rotate(cam.rot, {0, 1, 0}).z * to.z > 0.8f * length(to); }();
        if (tr.type == 1) keepCar(a, tr, t, length((here ? p : tr.x.front().p) - cam.pos));
        else if (tr.type == 0 && g_cfg.weapons) keepHands(a, tr, t);
        if (here != a.visible) { call(N::SET_ENTITY_VISIBLE, handleOf(a.ptr), here); a.visible = here; }
        if (tr.player && here && g_tick % 30 == 0 && !call<bool>(N::IS_ENTITY_VISIBLE, handleOf(a.ptr))) {  // the game hides a body again at times (Kerosene shows its new ped again for 2 s): the player, not drawn for a whole clip on 2026-12-23, is shown again
            call(N::SET_ENTITY_VISIBLE, handleOf(a.ptr), true);
            logf("the player was not drawn: shown again at %.2f s", t);
        }
        // A new vehicle's tyres may be drawn far from its wheels after a while, unless it was put somewhere anew once it
        // was complete: done twice, as a rule before it comes into the picture.
        bool settle = tr.type == 1 && a.spawned && a.dressed && a.settled < 2 && nowSec() - a.born > 0.8 + a.settled && !testNoSettle;
        a.settled += settle;
        if (!here) {
            if (tr.type == 1) dust::clear(a.dust);
            pose::clearReplay(a.pose);
            if (settle) { const XKey& k = t < tr.first() ? tr.x.front() : tr.x.back(); setTransform(a.ptr, k.p, k.q, true); a.last = k.p; }
            continue;
        }
        double t0 = nowSec();
        if (a.pool == Pool::Ped && (g_cfg.actorLodHold || g_cfg.keepVisible)) holdLod(a);
        bool look = a.pool == Pool::Ped && !tr.player && !a.seated && a.pose >= 0 && a.lastAt > 0 && pose::replaying(a.pose) && nowSec() < g_catchUntil.load(std::memory_order_relaxed) && length(p - cam.pos) < 35.f;  // jcatch
        V3 was = {}, put = a.last;
        if (look) { Quat wq; transformOf(a.ptr, was, wq); }  // where the engine left it since the tick before
    // The test "tilt" (build 87): the engine keeps a stand-in on foot upright (jsync, 00:36: the recording's up 22 degrees off the vertical, the body's 0.00),
        // and the pose recorded in a tilted matrix is drawn turned by the tilt: a body in a fall lies and turns wrong. The turn the engine
        // took off the matrix is given to the pose's bones that hang off the entity, so that the body is drawn as the recording had it. Of a body seated by the game nothing is taken.
        // The turn is absolute, not the change since the tick before: q is what the recording has the body at, and iq what the engine left
        // it at, so the turn the engine took off is q against iq, however long the body has been tilted. The change since the tick before
        // was only the fall's start, and once the body lay still it said nothing (jsync 00:36, clip 17 to 20: the up of the recording 22
        // degrees off, the turn given 0.115, then 0.000 the next tick).
        Quat tilt;
        bool tilted = false;
        if (g_cfg.tiltFix && a.pool == Pool::Ped && !tr.player && !a.seated && here) {
            V3 at;
            Quat iq;
            transformOf(a.ptr, at, iq);
            if (!a.lastQSet) { a.lastQ = iq; a.lastQSet = true; }  // the first tick: only remembered, nothing to compare with yet
            else {
                tilt = mul(conj(iq), q);
                tilted = !(std::abs(tilt.x) < 2e-4f && std::abs(tilt.y) < 2e-4f && std::abs(tilt.z) < 2e-4f);
                a.lastQ = iq;
            }
        }
        bool jerk = a.jerk && pose::jerkOn();  // jjerk: the body looked at, a line a tick
        if (jerk) {
            V3 at;
            Quat toward;
            uintptr_t sk = skeletonOf(a.ptr);
            transformOf(a.ptr, at, toward);
            float rootLocal[3] = {0, 0, 0}, rootObject[3] = {0, 0, 0};
            int entry = -1;
            {  // the first posed bone's entry: its place in the local matrices and in the object ones (every read guarded by itself)
                uintptr_t arr = 0;
                uint32_t posed = 0;
                int16_t slot = -1;
                if (sk && game::safeRead((const void*)sk, &arr, 8) && game::safeRead((const void*)(sk + 0x1D8), &posed, 4) && arr && posed && posed < 8192
                    && game::safeRead((const void*)(arr + (uintptr_t)posed * 0x60 + 0x30), &slot, 2) && slot >= 0 && (uint32_t)slot < posed) {
                    entry = slot;
                    game::safeRead((const void*)(arr + (uintptr_t)slot * 0x30 + 0x10), rootLocal, 12);
                    game::safeRead((const void*)(arr + (uintptr_t)posed * 0x30 + 0x30 + (uintptr_t)slot * 0x30 + 0x10), rootObject, 12);
                }
            }
            logf("jerk: tick %.4f: the entity at %.3f %.3f %.3f (the recording has it at %.3f %.3f %.3f); the root bone (entry %d) local %.3f %.3f %.3f, object %.3f %.3f %.3f; seated %d, replays %d, the pose slot %d",
                 nowSec(), (double)at.x, (double)at.y, (double)at.z, (double)p.x, (double)p.y, (double)p.z, entry, (double)rootLocal[0], (double)rootLocal[1], (double)rootLocal[2],
                 (double)rootObject[0], (double)rootObject[1], (double)rootObject[2], a.seated ? 1 : 0, a.pose >= 0 && pose::replaying(a.pose) ? 1 : 0, a.pose);
        }
        if (a.pool == Pool::Ped && g_cfg.forceUpdate && !tr.player) { float d = length(p - cam.pos); if (d < 40.f) near_.emplace_back(d, a.ptr); }
        if (a.pool == Pool::Ped && g_cfg.actorInert && (g_tick + (size_t)a.track) % 6 == 0) inert(a);
        if (a.pool == Pool::Ped && g_cfg.actorNoIdle && (g_tick + (size_t)a.track) % 30 == 0) noIdleOf(handleOf(a.ptr));
        if (a.pool == Pool::Ped) collideLook(a, tr.player, t, p, cam.pos);  // collide: while the dev command has it on
        if (a.pose >= 0 && a.pose == pose::syncSlot() && pose::syncOn()) {  // jsync: where the recording has it, where the body is, and its state; a body seated by the game too (its line went on only while it was on foot until build 79)
            V3 is;
            Quat iq;
            transformOf(a.ptr, is, iq);
            V3 upWas = rotate(q, V3{0, 0, 1}), upIs = rotate(iq, V3{0, 0, 1});  // build 85: the turn too: the up vector of the recording's matrix and of the body's as the engine left it (a lying body's is tilted 13 to 40 degrees)
            logf("sync: tick     %.4f frame %u clip %.4f sample %u: the recording has it at %.3f %.3f %.3f; it is at %.3f %.3f %.3f; seated %d, its detail %d%s; the up of the recording %+.2f %+.2f %+.2f, of the body %+.2f %+.2f %+.2f; the turn given to the bones%s %+.3f %+.3f %+.3f %+.3f",
                 nowSec(), pose::frameNo(), (double)t, pose::sampleOf(a.pose), (double)p.x, (double)p.y, (double)p.z, (double)is.x, (double)is.y, (double)is.z, a.seated ? 1 : 0, pose::animDetail(a.pose),
                 a.seated ? (call<bool>(N::IS_IN_VEHICLE, handleOf(a.ptr), false, false, false) ? ", in a vehicle" : ", NOT in a vehicle") : "",
                 (double)upWas.x, (double)upWas.y, (double)upWas.z, (double)upIs.x, (double)upIs.y, (double)upIs.z,
                 tilted ? "" : " (none given)", (double)tilt.x, (double)tilt.y, (double)tilt.z, (double)tilt.w);
        }
        if (seat(a, tr, t, p)) {  // seated by the game: it animates the body there, with what it simulates on it. The vehicle is placed by the recording, frozen, and its seats do not carry the body along with that (a man who had got into a car was left where he had got in while the car drove on, 2026-12-23): so the body is placed too
            if (g_cfg.seatPose) {  // the test "seatpose" (build 86): the seated body goes on with the recording's pose. The entering ends in the recorded seated pose, without the jump into the game's seat animation (11:53, the user: "only at the end a sharp transition"), and a body that sits from the first frame is not jerked by that animation (00:36, the truck)
                pose::Layout seated;
                if (tr.pose.sample(t, g_bones, &seated)) {
                    pose::setSkeleton(a.pose, skeletonOf(a.ptr));
                    pose::setReplay(a.pose, seated, g_bones, t);
                }
            } else pose::clearReplay(a.pose);
            if (a.pose >= 0 && a.pose == pose::syncSlot() && pose::syncOn()) {  // jsync: the car it sits in, where the recording has it and where it is
                const StateKey* s = tr.stateAt(t);
                V3 w, vs;
                Quat z, vq;
                if (s && s->vehicle >= 0 && s->vehicle < (int)g_clip->tracks.size() && g_clip->tracks[s->vehicle].at(t, w, z))
                    for (auto& o : g_actors)
                        if (o.track == s->vehicle && o.ptr) {
                            transformOf(o.ptr, vs, vq);
                            logf("sync: vehicle   %.4f clip %.4f: the recording has it at %.3f %.3f %.3f; it is at %.3f %.3f %.3f (%.2f m away)", nowSec(), (double)t, (double)w.x, (double)w.y, (double)w.z, (double)vs.x, (double)vs.y, (double)vs.z, (double)length(w - vs));
                            break;
                        }
            }
            // The place of the body is looked at half a second after the game took it into the seat (before that it still reads
            // where the body stood by the door: 1.1 to 1.5 m from the seat), and the body is put where the recording has it only when
            // it is 5 m and more away. Until build 70 every body seated was put there by hand at once, which drew it out of the seat,
            // and it was seated again half a second to a second later: its pose went from the game's to the recording's and back
            // (the jerky getting in of the user, 2026-12-24).
            if (nowSec() - a.seatedAt > 0.5) {
                V3 at;
                Quat toward;
                transformOf(a.ptr, at, toward);
                float drift = length(at - p);
                if (drift > 5.f) {
                    setTransform(a.ptr, p, q, true);
                    if (++a.seatDrift <= 2) logf("person %d: seated in vehicle %d, but %.1f m from where the recording has it: put there", a.track, tr.stateAt(t) ? tr.stateAt(t)->vehicle : -1, drift);
                }
            }
            if (g_tick % 15 == 0 && !call<bool>(N::IS_ENTITY_VISIBLE, handleOf(a.ptr))) call(N::SET_ENTITY_VISIBLE, handleOf(a.ptr), true);  // shown again, should the game hide it with its vehicle
            a.last = p;
            a.lastAt = nowSec();
            continue;
        }
        // tasks.md 19 (items 15/18, from Vice Editor's makeActor): the engine keeps a frozen stand-in upright and lifts its root -
        // a body the recording has lying is drawn floating above the ground and shaking (jsync build 89, person 41: +0.6 m, and 0.29 m
        // tick to tick, through the whole fall). One that is not frozen and has no gravity stays where the recording puts it. Only for
        // bodies the recording has down - in ragdoll, dead, or lying (up more than 60 degrees off the vertical): everyone else stays frozen.
        if (g_cfg.actorLoose && a.pool == Pool::Ped && !tr.player && !a.seated) {
            const StateKey* stt = tr.stateAt(t);
            bool down = (stt && (stt->state == kRagdoll || stt->state == kDead)) || rotate(q, V3{0, 0, 1}).z < 0.5f;
            // Hysteresis (build 97): a state key near its threshold would flap down/up every tick, and the video of 30.12 shows what
            // a switch costs — one frame the engine gets at the matrix and throws the body. At least two seconds between switches.
            if (down != a.looseHold && nowSec() - a.looseAt > 2.0) {
                Ent h = handleOf(a.ptr);
                if (h && (!down || nativeHandler(N::SET_ENTITY_HAS_GRAVITY))) {  // down: only let go where gravity can be turned off, else it would sag between placements
                    if (down) {
                        if (g_cfg.actorFreeze) setFrozen(h, false);  // with the freeze on (actor_freeze 1) a lying body is let go of it; unfrozen by default there is nothing to let go of
                        call(N::SET_ENTITY_HAS_GRAVITY, h, false);
                        a.looseHold = true;
                        a.looseAt = nowSec();
                        if (g_cfg.diagnostics) logf("person %d: the recording has it down at %.2f s (state %d): unfrozen, gravity off, frozen now %d - the engine held a frozen one upright and lifted it (tasks.md 19)", a.track, (double)t, stt ? (int)stt->state : -1, (int)call<bool>(N::IS_FROZEN, h));
                    } else {
                        if (g_cfg.actorFreeze) setFrozen(h, true);
                        call(N::SET_ENTITY_HAS_GRAVITY, h, true);
                        a.looseHold = false;
                        a.looseAt = nowSec();
                        if (g_cfg.diagnostics) logf("person %d: up again at %.2f s: frozen and gravity on, frozen now %d", a.track, (double)t, (int)call<bool>(N::IS_FROZEN, h));
                    }
                }
            }
        }
        bool carrying = tr.type == 1 && nowSec() - a.carrying < 0.5;  // somebody sits in it by the game's own seating
        float went = length(p - a.last);
        // build 111 (T1): the transition-aware "down" of a person. A body falling into a ragdoll is tilted
        // before it lies flat and moves fast while it falls; the old up.z<0.5 test missed those transition
        // frames, which were smooth-placed and told a velocity the engine fought (the jerk at the
        // animation→ragdoll transition the user names). Catch the tilt earlier (>45° off vertical), the
        // ragdoll/dead state, and a fast move (>0.5 m this tick — a fall or a thrown body). Such a body is
        // warped to its place and told no velocity, so the engine's character controller gets no foothold
        // between ticks. The pose, the copies and the cloth feed are untouched (hair and cloth as before).
        const StateKey* stNow = tr.stateAt(t);
        float upZ = rotate(q, V3{0.f, 0.f, 1.f}).z;
        bool downNow = a.pool == Pool::Ped && !tr.player && (upZ < 0.7f || (stNow && (stNow->state == kRagdoll || stNow->state == kDead)) || went > 0.5f);
        // A vehicle is placed both ways: the matrix setter sets its turn (the native below takes no turn), and the game's own
        // command sets its place, which carries what is seated in it along (the matrix setter left a seated body where it got in,
        // 11 and 29 m behind, 2026-12-23). The native goes every tick a vehicle moves, not only while somebody is seated: a
        // frozen car set only by the matrix setter slides, does not turn, and sinks into the textures (the user, 2026-12-27,
        // p.3.10). People keep the matrix setter alone, every tick as before.
        // T1 root fix (31.12): held() runs once at spawn; the engine later re-enables
        // ragdoll/collision/gravity for a stand-in (player-limb contact pushes the body,
        // ragdoll start/end throws it). Re-assert every tick for lying/ragdoll bodies,
        // staggered every 30 ticks for the rest, so no engine physics ever gets a foothold.
        if (a.pool == Pool::Ped && !tr.player && !a.seated) {
            if (downNow || g_tick % 30 == (size_t)(a.track % 30)) {
                Ent h = handleOf(a.ptr);
                if (h) {
                    if (nativeHandler(N::CAN_RAGDOLL)) call(N::CAN_RAGDOLL, h, false);
                    if (nativeHandler(N::CAN_RAGDOLL_FROM_PLAYER_IMPACT)) call(N::CAN_RAGDOLL_FROM_PLAYER_IMPACT, h, false);
                    if (nativeHandler(N::SET_ENTITY_HAS_GRAVITY)) call(N::SET_ENTITY_HAS_GRAVITY, h, false);
                    // build 110: do NOT re-toggle the complete-collision native every tick — it corrupts physics
                }
            }
        }
        bool place = g_cfg.actorPlace && (tr.type != 1 || carrying || settle || g_cfg.actorWarp || went > 0.0005f);
        if (place) {
            // build 105/111: a lying body, one in a ragdoll, and one in the transition (tilted >45° or moving
            // fast — a fall) is put at once, not interpolated: interpolation lagged the fall and the engine
            // threw the body up between ticks (jsync 30.12: 53.811→53.862, 28.808→30.127 while the recording
            // lay at 29.600). Warping made no difference to hair or cloth (notes.md, the afreeze/acollide/awarp tests).
            bool warp = settle || g_cfg.actorWarp || went > 5.f || a.justWarped || downNow;
            a.justWarped = false;
            setTransform(a.ptr, p, q, warp);  // every tick, as before (aplace 0: not at all, the test of 2026-12-23)
            Ent vh = handleOf(a.ptr);
            if (vh && tr.type == 1 && (carrying || settle || went > 0.0005f)) {
                call(N::ENTITY_COORDS_NO_OFFSET, vh, p, true, true, true, 0.f);
                if (g_cfg.diagnostics && ++a.carried == 1) logf("vehicle %d: placed by the game's own command from now on, somebody seated in it", a.track);
            }
        }
        if (jerk) logf("jerk:   placed by the mod at %.4f%s", nowSec(), (settle || g_cfg.actorWarp || length(p - a.last) > 5.f) ? " (a warp)" : "");
        // Vice Editor tells the physics every double's velocity every tick (replay.cpp:2455): the recorded one while it plays,
        // zero while paused or scrubbed. The place write alone leaves the engine's own velocity running between placements —
        // impulses pile up in it and the body is thrown off the track (jsync of 30.12: a lying body pushed up at 3.5 m/s against
        // the recording, then held 0.3 m above it for seconds). People get it too now, not only vehicles; the old actor_velocity
        // experiment of builds 90-97 is over and its key goes unread. A seated body goes with its car and is not told separately.
        if (a.lastAt > 0 && !a.seated && a.ptr != g_me) {  // the player too is not told: he is frozen and held by the recording, and his velocity was never the experiment's
            bool downv = a.pool == Pool::Ped ? downNow : upZ < 0.5f;  // build 111: a person in the transition gets no velocity either (it re-creates a physics body and pushes it); a flipped vehicle still none
            if (!downv) {  // build 109: a down/ragdoll body gets no velocity — velocity re-creates a physics body and pushes it
                float dt = (float)std::max(0.001, nowSec() - a.lastAt);
                V3 v = timeScale < 0.01f ? V3{} : (p - a.last) * (1.f / dt);
                if (finite3(v) && length(v) < 200.f) call(N::SET_ENTITY_VELOCITY, handleOf(a.ptr), v);
            }
        }
        // T1 (build 109): the flag re-assertion from before `place` is not enough: `place`
        // (setTransform) and `SET_ENTITY_VELOCITY` after it can put the body back into the
        // physics scene — the engine re-enables ragdoll/collision/gravity in the same tick,
        // and the velocity then pushes the body. Re-assert AGAIN after place + velocity,
        // every tick for down/ragdoll bodies, staggered for the rest.
        if (a.pool == Pool::Ped && !tr.player && !a.seated) {
            const StateKey* st2 = tr.stateAt(t);
            bool down2 = rotate(q, V3{0.f, 0.f, 1.f}).z < 0.5f || (st2 && (st2->state == kRagdoll || st2->state == kDead));
            if (down2 || g_tick % 30 == (size_t)(a.track % 30)) {
                Ent h2 = handleOf(a.ptr);
                if (h2) {
                    if (nativeHandler(N::CAN_RAGDOLL)) call(N::CAN_RAGDOLL, h2, false);
                    if (nativeHandler(N::CAN_RAGDOLL_FROM_PLAYER_IMPACT)) call(N::CAN_RAGDOLL_FROM_PLAYER_IMPACT, h2, false);
                    if (nativeHandler(N::SET_ENTITY_HAS_GRAVITY)) call(N::SET_ENTITY_HAS_GRAVITY, h2, false);
                }
            }
        }
        if (tr.type == 1 && a.pool == Pool::Vehicle) {  // task 17: turn the component itself, not a bone the LOD may not evaluate
            if (a.travel.empty()) a.travel = wheels::travelOf(tr);
            Ent h = handleOf(a.ptr);
            float rolled = 0.f, speed = 0.f;
            bool wrote = false;
            if (h && wheels::motionAt(tr, a.travel, t, rolled, speed)) {
                if (timeScale < 0.01f) speed = 0.f;
                float steering = 0.f;
                if (g_cfg.spinWheels && wheels::sampleSteer(tr, t, steering)) wheels::steer(h, steering);
                WheelKey w;
                float spin[wheels::kMaxWheels] = {};
                bool haveSpin = false;
                if (wheels::sampleWheel(tr, t, w)) {
                    haveSpin = true;
                    for (int k = 0; k < wheels::kMaxWheels; ++k) spin[k] = timeScale < 0.01f ? 0.f : w.spin[k];
                    wrote = wheels::setEach(h, w.angle, spin);
                    if (w.suspension) {
                        wheels::Springs up;
                        for (int k = 0; k < wheels::kMaxWheels; ++k) wheels::unpackSpring(w.springs[k], up.up[k]);
                        wheels::setSprings(h, &up);
                    }
                } else wrote = wheels::set(h, rolled, speed);
                V3 velocity{};
                if (timeScale >= 0.01f && a.lastAt > 0) {
                    float dt = float(std::max(0.001, nowSec() - a.lastAt));
                    velocity = (p - a.last) * (1.f / dt);
                }
                dust::update(h, a.dust, p, q, velocity, haveSpin ? spin : nullptr, timeScale >= 0.01f);
            }
            // Vice Editor does not drive a vehicle's pose slot: it places the car and writes its wheel component
            // (replay.cpp, activate/apply). Our recorded vehicle pose did the opposite — it wrote the wheels as bones,
            // and where the engine evaluated that skeleton seldom (a car the player was not looking at) those bones
            // were stale and covered the component's angle. While the component takes the write, the recorded pose is
            // left to the engine; where the component cannot be written, the old pose replay stays as the fallback.
            if (wrote != a.wheelPose) {
                a.wheelPose = wrote;
                if (wrote) {
                    pose::clearReplay(a.pose);
                    if (g_cfg.diagnostics) logf("vehicle %d: its wheels are written to the engine's component; its recorded pose is left to the engine", a.track);
                } else if (g_cfg.diagnostics) logf("vehicle %d: its wheel component is off or could not be written; the recorded pose is played again", a.track);
            }
        }
        a.lastAt = nowSec();
        double t1 = nowSec();
        placed += t1 - t0;
        a.last = p;
        if (testNoPose) { pose::clearReplay(a.pose); continue; }  // people too (it was vehicles and loose things only until 2026-12-23: the test "nopose" told nothing of people)
        pose::Layout layout;
        if (tr.type == 1 && a.wheelPose) {  // task 17: the engine poses this car from its wheel component; a recorded bone would cover it again
        } else if (tr.pose.sample(t, g_bones, &layout)) {
            pose::setSkeleton(a.pose, skeletonOf(a.ptr));
            pose::setReplay(a.pose, layout, g_bones, t, tilted ? &tilt : nullptr);
            if (g_cfg.playFaces && !g_clip->faces.empty()) {  // the face of the sample into the slot's frame, and the passes write it from there (Vice Editor's PlayFaces, task 2а)
                static face::Now s_face;
                if (face::at(g_clip->faces, uint16_t(a.track), t, s_face)) face::set(a.pose, s_face);
            }
        }
        if (a.pool == Pool::Ped && a.pose >= 0 && a.pose == pose::syncSlot() && pose::syncOn()) {  // jsync, build 103: right after our write — did the place take at all? The next tick's line reads what the engine had left of it before the write; Vice Editor's want-vs-is drift line is read after the placement for the same reason (replay.cpp:2447)
            V3 atPut;
            Quat qPut;
            transformOf(a.ptr, atPut, qPut);
            V3 upPut = rotate(qPut, V3{0, 0, 1});
            logf("sync: put      %.4f clip %.4f: the mod has it at %.3f %.3f %.3f; right after the write it is at %.3f %.3f %.3f (up %+.2f %+.2f %+.2f)",
                 nowSec(), (double)t, (double)p.x, (double)p.y, (double)p.z, (double)atPut.x, (double)atPut.y, (double)atPut.z,
                 (double)upPut.x, (double)upPut.y, (double)upPut.z);
        }
        if (look) catchLook(a, was, put, t);  // jcatch: after the sample: g_bones is the sample of the tick before now (setReplay swaps)
        physLook(a, tr, t, p, q);  // build 111: jphys — the full physics state of the watched body
        flagsLook(a, t);           // build 111: jflags — flag changes on every stand-in
        posed += nowSec() - t1;
    }
    if (!near_.empty()) {  // the animation of the eight nearest asked of the engine this tick, as FORCE_PED_AI_AND_ANIMATION_UPDATE asks it:
        std::sort(near_.begin(), near_.end());                          // until build 71 the ask was made once, as a body was made (fupdate)
        for (size_t i = 0; i < near_.size() && i < 8; i++) lod::askUpdate(near_[i].second);
    }
    catchSummary(t);
    collideSummary();
    contactLook(t);  // build 111: jcontact — the player and the stand-ins near them
    g_tick++;
    double done = nowSec();
    g_spent[0] += placed;
    g_spent[1] += posed;
    g_spent[2] += done - began - placed - posed;
    hideOthers();
    g_spent[3] += nowSec() - done;
    photostudio::apply(*c, t, cam);  // build 111: the white pixel, light dimming, police lights (game-side; pose/cloth untouched)
    photostudio::report();
}

// The game fades new entities in over game time: it runs normally until they are there (everything recorded is held anyway).
static bool fadingIn() {
    for (auto& a : g_actors) if (a.birth || nowSec() - a.born < 2) return true;
    return false;
}
void dumpWheels(const std::string& name) {  // tests: the nearest car's wheels, as they are in memory
    const Actor* b = nullptr;
    for (auto& a : g_actors) if (a.pool == Pool::Vehicle && a.ptr && a.here && (!b || a.far_ < b->far_)) b = &a;
    if (!b) return;
    auto c = fn<uint8_t* (*)(uint32_t)>(0x515D910)(rd<uint32_t>(b->ptr + 0x9C));
    uint8_t head[0x100] = {};
    if (!c || !safeRead(c, head, sizeof head)) { logf("no wheels"); return; }
    uint32_t n;
    uint64_t list;
    memcpy(&n, head + 0x94, 4);
    memcpy(&list, head + 0x98, 8);
    logf("wheels of vehicle %d: component %p, count %u, list %llX, pose keys %zu bones %u", b->track, c, n, list, g_clip->tracks[b->track].pose.times.size(), g_clip->tracks[b->track].pose.bones());
    std::ofstream o(dataDir() / wide(name + ".bin"), std::ios::binary);
    static uint8_t w[0x1400];
    for (int i = 0; i < 4 && i < (int)(n & 0xFF); i++) {
        uint64_t p = 0;
        memset(w, 0, sizeof w);
        safeRead((void*)(list + i * 8), &p, 8);
        safeRead((void*)p, w, sizeof w);
        o.write((char*)w, sizeof w);
    }
}
void logCars() {
    auto say = [](const char* w, int i, uintptr_t v, const car::Look* want, uint32_t wantLights) {
        car::Look l;
        bool ok = car::read(v, l);
        int more = 0, less = 0;
        if (want) { for (auto p : want->parts) more += !std::binary_search(l.parts.begin(), l.parts.end(), p); for (auto p : l.parts) less += !std::binary_search(want->parts.begin(), want->parts.end(), p); }
        logf("%s %d model %016llX: read %d, %zu parts, kit %08X preset %08X plate \"%.8s\" lights %03X detail %d | wanted %zu parts, %d missing, %d too many, plate \"%.8s\", lights %03X", w, i, modelOf(v), ok, l.parts.size(), l.kit, l.preset,
             l.plate, car::lights(v), car::detail(v), want ? want->parts.size() : 0, more, less, want ? want->plate : "", wantLights);
    };
    if (!g_open) { int i = 0; for (uintptr_t v : live(Pool::Vehicle)) if (i < 12) say("world car", i++, v, nullptr, 0); return; }
    for (auto& a : g_actors) if (a.pool == Pool::Vehicle && a.ptr && a.here) { auto& t = g_clip->tracks[a.track]; say(a.spawned ? "new car" : "same car", a.track, a.ptr, &t.look, t.lightsAt(g_at)); logf("   %.0f m away, dressed %d after %d steps", a.far_, a.dressed, a.dressing); }
}
// what is in the world and not of the clip
// build 111: the clip's vehicles on stage, for the photo-studio sirens (track index, entity). Under g_lock by the caller.
void eachVehicle(const std::function<void(int, uintptr_t)>& f) {
    for (auto& a : g_actors) if (a.pool == Pool::Vehicle && a.ptr && a.here && alive(a)) f(a.track, a.ptr);
}
// Are there two of a person? The user sees a body stand in the clip's pose while its cloth and hair play another animation,
// "a friend who is a suit": that is what two bodies in one place look like, one of them not drawn. For each person on stage: every
// other live body of the same model within 0.6 m, with what the game says of it (visible, alpha, frozen, the kind of population).
static std::vector<uintptr_t> s_dupePeds;  // not of this frame: the guard below may not sit over a thing that has to be undone
static bool placeSafe(uintptr_t e, V3& p, Quat& q) {
    __try { transformOf(e, p, q); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
static int seenOf(uintptr_t e) {  // what the game says of a body, each asked under its own guard: -1 when it cannot be asked
    Ent h = handleIfAny(e);
    if (!h) return -1;
    int r = 0;
    __try { r = call<int>(N::ENTITY_POPULATION_TYPE, h); } __except (EXCEPTION_EXECUTE_HANDLER) { r = -2; }
    return r;
}
static int visibleOf(uintptr_t e) {
    Ent h = handleIfAny(e);
    if (!h) return -1;
    int r = 0;
    __try { r = call<bool>(N::IS_ENTITY_VISIBLE, h) ? 1 : 0; } __except (EXCEPTION_EXECUTE_HANDLER) { r = -2; }
    return r;
}
static bool describeDupe(const Actor& a, Ent ha, uint64_t model, uintptr_t e, float d, bool ours) {
    uint64_t m2 = 0;
    __try { m2 = modelByStore(e); } __except (EXCEPTION_EXECUTE_HANDLER) { m2 = 0; }
    logf("dupe: person %d (%s, %p) has %s body %p at %.2f m: model %016X %s%s", a.track, a.spawned ? "a stand-in" : "one that was recorded", (void*)a.ptr,
         d <= 0.6f ? "within it" : "near it", (void*)e, (double)d, (unsigned long long)m2, model && m2 == model ? "the same" : "another", ours ? ", of the clip" : ", NOT of the clip");
    logf("dupe:   the actor: visible %d, kind %d; the other: visible %d, kind %d", visibleOf(a.ptr), seenOf(a.ptr), visibleOf(e), seenOf(e));
    return true;
}
void logDupes() {
    s_dupePeds = live(Pool::Ped);
    int pairs = 0, actors = 0;
    for (const auto& a : g_actors) {
        if (a.pool != Pool::Ped || !a.ptr || !alive(a)) continue;
        actors++;
        V3 p;
        Quat q;
        if (!placeSafe(a.ptr, p, q)) continue;
        uint64_t model = modelByStore(a.ptr);
        Ent ha = handleIfAny(a.ptr);
        for (uintptr_t e : s_dupePeds) {
            if (e == a.ptr) continue;
            V3 p2;
            Quat q2;
            if (!placeSafe(e, p2, q2)) continue;
            float d = length(p2 - p);
            if (d > 0.6f && !(model && modelByStore(e) == model && d < 3.f)) continue;
            bool ours = false;
            for (const auto& o : g_actors) ours |= o.ptr == e;
            pairs += describeDupe(a, ha, model, e, d, ours);
        }
    }
    logf("dupes: %d people on stage looked at, %d other bodies near them; %zu people live in all", actors, pairs, s_dupePeds.size());
}
void logStrays() {
    static std::map<uintptr_t, V3> was;
    int n[2] = {}, seen[2] = {}, moving[2] = {}, noHandle[2] = {}, known_ = 0;
    V3 cam = call<V3>(N::FINAL_CAM_COORD);
    for (Pool pl : {Pool::Ped, Pool::Vehicle})
        for (uintptr_t e : live(pl)) {
            bool ours = false;
            for (auto& a : g_actors) ours |= a.ptr == e;
            if (ours) continue;
            int k = pl == Pool::Vehicle;
            n[k]++;
            Ent h = handleOf(e);
            bool vis = h && call<bool>(N::IS_ENTITY_VISIBLE, h), hid = false;
            for (auto& x : g_hidden) hid |= x.p == e;
            V3 p;
            Quat q;
            transformOf(e, p, q);
            bool mv = was.count(e) && length(was[e] - p) > 0.05f;
            was[e] = p;
            noHandle[k] += !h; seen[k] += vis; moving[k] += mv; known_ += hid && vis;
            if (vis && k) logf("stray vehicle %p %.0f m from the camera, hidden before %d, moving %d, model %016llX", (void*)e, length(p - cam), hid, mv, modelOf(e));
        }
    logf("since the last time: %d new ones were visible, %d shown again by the game", g_newSeen, g_reshown);
    for (auto& n : g_near) { logf("  %s: under 50 m %d, 100 m %d, 200 m %d, farther %d", &n == g_near ? "peds" : "vehicles", n[0], n[1], n[2], n[3]); n[0] = n[1] = n[2] = n[3] = 0; }
    g_newSeen = g_reshown = 0;
    logf("strays: peds %d (visible %d, moving %d, no handle %d), vehicles %d (visible %d, moving %d, no handle %d); %d visible again after hiding", n[0], seen[0], moving[0], noHandle[0], n[1], seen[1], moving[1], noHandle[1], known_);
}
// The game draws a car at level 0 up to some 12 m, 1 to 60 m, then 2 and 3: one far coarser than that is not loaded yet.
// (Those out of view are left coarse.)
static bool coarse(const Actor& a) { if (!a.inView) return false; int d = car::detail(a.ptr); return (a.far_ < 20 && d >= 2) || (a.far_ < 35 && d >= 3); }
static bool full() { int n = 0; for (auto& a : g_actors) n += a.ptr || a.birth; return n >= kMost - 1; }
bool complete() {
    if (!g_clip) return false;
    const bool noRoom = full();
    bool all = true;
    for (auto& a : g_actors) {
        const Track& tr = g_clip->tracks[a.track];
        if (a.failed || a.given || away(tr) > 0.2f || (!a.ptr && !a.model.ok)) continue;
        bool done = a.dressed && (!a.spawned || a.settled >= 2);
        if (a.ptr && !a.inView && done) { a.missing = 0; continue; }
        const char* why = !a.ptr ? "not there" : tr.type == 0 ? (a.dress.state > 0 && a.dress.state < 3 ? "in other clothes yet" : nullptr) : !done ? "without its look" : tr.type == 1 && a.here && coarse(a) ? "in low detail" : nullptr;
        if (why && !a.missing) logf("waiting for %s %d, %s, %.0f m away, at %.2f s", tr.type == 1 ? "vehicle" : tr.type == 2 ? "thing" : "person", a.track, why, a.far_, g_at);
        if (!why) { a.missing = 0; continue; }
        if (!a.missing) a.missing = nowSec();
        if (nowSec() - a.missing > (a.ptr ? 5 : noRoom ? 1 : 15)) { a.given = true; logf("%s %d stays %s at %.2f s: not waited for any longer", tr.type == 1 ? "vehicle" : tr.type == 2 ? "thing" : "person", a.track, why, g_at); continue; }
        all = false;
    }
    return all && !objects::settling();  // build 111: the export waits for the placed objects too (25 s cap inside)
}
bool settled() {
    if (fadingIn()) return false;
    if (nowSec() - g_clipAt < 1.0) return false;
    if (full()) return true;
    for (auto& a : g_actors) if (!a.ptr && !a.failed && a.model.ok && wanted(g_clip->tracks[a.track])) return false;
    return true;
}
std::string status() {
    int n = 0, left = 0;
    for (auto& a : g_actors) if (!a.failed && away(g_clip->tracks[a.track]) < 1) { n++; left += !a.ptr; }
    return left ? "Loading " + std::to_string(n - left) + " / " + std::to_string(n) : "";
}
}  // namespace scene
