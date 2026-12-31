// The editor's state and its part of each game tick; start-up; test commands.
#include "studio.h"
#include "lod.h"
#include "face.h"
#include "photostudio.h"
#include "objects.h"
#include "MinHook.h"
#include <fstream>
#include <sstream>
#include <thread>

static std::atomic<bool> g_dropOwner{false};
namespace ed {
void testUseLook();  // ui.cpp
State s;

// ---- clips in memory ----------------------------------------------------------------------------------------
struct Cached { std::shared_ptr<Clip> c; bool loading = false, failed = false; };
static std::map<std::string, Cached> g_cache;
std::shared_ptr<Clip> clip(const std::string& id, bool* failed) {
    Cached& e = g_cache[id];
    if (failed) *failed = e.failed;
    if (!e.c && !e.loading && !e.failed) {
        e.loading = true;
        std::thread([id] {
            auto c = loadClip(id);
            if (c) look::recall(*c);  // what its people wore, kept since it was recorded in this run of the game
            Lock l(g_lock);
            Cached& e = g_cache[id];
            e.loading = false;
            e.c = c;
            e.failed = !c;
            if (!c) logf("clip \"%s\" can't be read", id.c_str());
        }).detach();
    }
    return e.c;
}
void dropCache() {  // keeps what the project uses
    for (auto i = g_cache.begin(); i != g_cache.end();) {
        bool used = i->second.loading;
        for (auto& e : s.project.entries) used |= e.clip == i->first;
        i = used ? std::next(i) : g_cache.erase(i);
    }
}
void clipSaved(const std::shared_ptr<Clip>& c) {
    s.clipsStale = true;
    if (c) g_cache[c->id] = {c, false, false};
}

void toggle() { (s.open ? s.wantClose : s.wantOpen) = true; }

// ---- tick ---------------------------------------------------------------------------------------------------
static void sound(bool playing, const Entry* e, float t) {  // the clip's sound along with the picture
    static std::string clipId;
    static float speed, at;
    static bool on;
    static double since;
    if (!playing || !e) { if (on) audio::stop(); on = false; return; }
    float sp = e->speedAt(t) * s.scrub;
    double expect = at + (nowSec() - since) * speed;
    if (on && clipId == e->clip && speed == sp && std::abs(expect - t) < 0.15) return;
    audio::play(e->clip, t, sp, e->volume);
    clipId = e->clip;
    speed = sp;
    at = t;
    since = nowSec();
    on = true;
}

void tick(float dt) {
    if (s.wantOpen) {
        s.wantOpen = false;
        if (!s.open) {
            if (rec::active()) rec::stop(true);
            if (!game::localPed()) notify("Load into the game first");
            else if (!game::known) notify("This game build is not supported");
            else {
                scene::enter();
                s.open = true;
                s.screen = kMain;
                s.clipsStale = s.projectsStale = true;
                input::block = true;
                input::opened();
            }
        }
    }
    if (s.wantClose) {
        s.wantClose = false;
        if (s.open && !exporter::active()) {
            sound(false, nullptr, 0);
            scene::leave();
            s.open = s.playing = s.flying = false;
            input::block = false;
            g_cache.clear();
        }
    }
    scene::afterTick();
    if (!s.open) return;
    if (exporter::tick(dt)) { sound(false, nullptr, 0); return; }

    if (s.screen == kEdit && s.entry >= 0 && s.entry < (int)s.project.entries.size()) {
        Entry& e = s.project.entries[s.entry];
        auto c = clip(e.clip);
        if (!c) { scene::idle(); return; }
        if (s.playing) {
            s.t += dt * e.speedAt(s.t) * s.scrub;
            if (s.t >= e.out) { s.t = e.out; s.playing = false; }
        }
        s.t = std::clamp(s.t, 0.f, c->duration);
        s.cam = s.flying ? s.fly : evalCamera(e, *c, s.t, e.videoTime(s.t));
        if (!s.flying) s.fly = s.cam;
        scene::show(c, s.t, s.cam, s.playing ? e.speedAt(s.t) * s.scrub : g_cfg.pausedSpeed);  // paused: the world's time whole, for what the game simulates on the actors
        objects::apply(e, *c, s.t, s.cam, objects::choosingNow());  // build 111: the placed objects of this clip
        sound(s.playing, &e, s.t);
        return;
    }
    if (s.screen == kPreview) {
        float len = s.project.length(), in;
        int i;
        if (s.playing) { s.t += dt; if (s.t >= len) { s.t = len; s.playing = false; } }
        if (s.project.find(std::clamp(s.t, 0.f, len), i, in)) {
            Entry& e = s.project.entries[i];
            if (auto c = clip(e.clip)) {
                float t = e.clipTime(in);
                s.entry = i;
                s.cam = evalCamera(e, *c, t, s.t);
                scene::show(c, t, s.cam, s.playing ? e.speedAt(t) : g_cfg.pausedSpeed);
                objects::apply(e, *c, t, s.cam, objects::choosingNow());  // build 111
                sound(s.playing, &e, t);
                return;
            }
        }
    }
    sound(false, nullptr, 0);
    scene::idle();
}

// ---- test commands (config.ini [dev] commands=1): lines of dev.txt, then the file is emptied -----------------------
extern int g_fakeKey;
}
namespace ed {
static void command(const std::string& line) {
    std::istringstream i(line);
    std::string c;
    i >> c;
    if (c.empty()) return;
    logf("dev: %s", line.c_str());
    if (c == "open") s.wantOpen = true;
    else if (c == "close") s.wantClose = true;
    else if (c == "owner") g_dropOwner = true;  // as if the owner thread had ended
    else if (c == "rec") rec::start();
    else if (c == "cars") scene::logCars();
    else if (c == "lift") { float x = 0; i >> x; g_cfg.lift = x; logf("the recorded pose of the people on stage raised by %.1f m", (double)x); }
    else if (c == "aidle") { int on = 0; i >> on; g_cfg.actorNoIdle = !(on != 0); logf("the people of the clip play an animation of their own: %d (takes the actors a moment)", on != 0); }
    else if (c == "ainert") { int on = 0; i >> on; g_cfg.actorInert = on != 0; logf("the brains of the people on stage stopped: %d", on != 0); }
    else if (c == "brains") { logf("the brains of the people on stage: %d times stopped since the editor opened", scene::brainsStopped()); }
    else if (c == "aplace") { int on = 0; i >> on; g_cfg.actorPlace = on != 0; logf("the people of the clip placed by the recording: %s", on ? "when they move, and once in half a second when they stand" : "no more"); }
    else if (c == "arag") { int on = 0; i >> on; scene::holdOption(0, on); }
    else if (c == "jsync") {
        double seconds = 3;
        int track = -1;
        i >> seconds >> track;
        int who = scene::syncStart(seconds > 0 && seconds < 20 ? seconds : 3, track);
        logf("jsync: %s", who >= 0 ? "person ...: its timeline from this tick" : "no such body on stage");
        if (who >= 0) logf("jsync: person %d", who);
    }
    else if (c == "jstack") { uint32_t n = 300; i >> n; pose::stackArm(n ? n : 300); }
    else if (c == "jconv") { uint32_t n = 60; i >> n; pose::convArm(n ? n : 60); }
    else if (c == "collide") { double seconds = 5; i >> seconds; scene::collideArm(seconds > 0 && seconds < 120 ? seconds : 5); }
    else if (c == "skel") {
        int track = -1;
        i >> track;
        if (scene::skeletonLook(track) < 0) logf("skel: no such body on stage");
    }
    else if (c == "jcatch") { double seconds = 60; i >> seconds; scene::catchArm(seconds > 0 && seconds < 600 ? seconds : 60); }
    else if (c == "jphys") { double seconds = 10; int track = -1; i >> seconds >> track; scene::physArm(seconds > 0 && seconds < 120 ? seconds : 10, track); }  // build 111: T1 — full physics state of one body each tick
    else if (c == "jflags") { double seconds = 15; i >> seconds; scene::flagsArm(seconds > 0 && seconds < 120 ? seconds : 15); }  // build 111: T1 — flag changes on every stand-in
    else if (c == "jcontact") { double seconds = 15; i >> seconds; scene::contactArm(seconds > 0 && seconds < 120 ? seconds : 15); }  // build 111: T1 — player↔stand-in contacts
    else if (c == "atask") { int on = 0; i >> on; scene::holdOption(1, on); }
    else if (c == "ainv") { int on = 0; i >> on; scene::holdOption(2, on); }
    else if (c == "okeys") { int on = 0; i >> on; g_cfg.outfitKeys = on != 0; logf("a stand-in of a clip of another session dressed by the keys of the recording's pieces: %d", on != 0); }
    else if (c == "hands") { int on = 0; i >> on; g_cfg.hands = on != 0; logf("the bones of the hands the frame has no channel for: %s", on ? "at a recording taken from the skeleton, on playback written into the skeleton after the pose routine" : "left as before (the measure of them goes on)"); }
    else if (c == "seatpose") { int on = 0; i >> on; g_cfg.seatPose = on != 0; logf("a body seated by the game: %s", on ? "posed by the recording on (the test seatpose)" : "animated by the game's seat, as before"); }
    else if (c == "tilt") { int on = 0; i >> on; g_cfg.tiltFix = on != 0; logf("the turn the engine takes off a body's matrix: %s", on ? "given to the bones that hang off the entity (the test tilt)" : "lost, as before"); }
    else if (c == "nospawn") { int on = 0; i >> on; g_cfg.noSpawn = on != 0; logf("the street's life while a clip is on stage: %s", on ? "its densities 0, nothing spawns (the test nospawn)" : "as the game keeps it, and the sweep takes it away"); }
    else if (c == "kdef") { int on = 0; i >> on; g_cfg.keepDefault = on != 0; logf("the bones the animation of the recording left alone: %s", on ? "left to the engine" : "made unset as recorded"); }
    else if (c == "mark") { int on = 0; i >> on; g_cfg.mark = on != 0; logf("the bones of every garment of the people on stage turned one way: %d", on != 0); }
    else if (c == "nopose") i >> scene::testNoPose;
    else if (c == "nat") {  // any native: id, then whole numbers or (with a point) floats
        std::string h, x;
        i >> h;
        game::Cells n;
        while (i >> x) x.find('.') != x.npos ? n.add(std::stof(x)) : n.add(std::stoi(x));
        alignas(16) uint64_t r[16] = {};
        game::callNative(strtoull(h.c_str(), nullptr, 16), n.c, n.n, r);
        logf("= %llX", r[0]);
    }
    else if (c == "wheels") { std::string n; i >> n; scene::dumpWheels(n); }
    else if (c == "wspin") { int on = 1; i >> on; g_cfg.spinWheels = on != 0; logf("the wheel component is written on playback: %d (off: the recorded pose of the wheels is played again, as before build 94 — the A/B of the wheel noise)", (int)g_cfg.spinWheels); }  // build 102: the config's [playback] wheels had no command; "playback.wheels=0" typed into dev.txt was silently ignored
    else if (c == "nosettle") i >> scene::testNoSettle;
    else if (c == "restage") scene::restage();
    else if (c == "strays") scene::logStrays();
    else if (c == "dupes") scene::logDupes();
    else if (c == "uselook") { if (s.screen == kEdit) testUseLook(); }
    else if (c == "stop") rec::stop(true);
    else if (c == "key") { std::string k; i >> k; g_fakeKey = (int)strtol(k.c_str(), nullptr, 0); }
    else if (c == "screen") { int n; i >> n; s.screen = (Screen)n; }
    else if (c == "newest") {  // a project of the newest clip, in the clip editor
        auto l = listClips();
        if (l.empty()) return;
        s.project = {};
        s.project.name = "Test";
        Entry e;
        e.clip = l[0].id;
        e.name = l[0].name;
        e.out = l[0].duration;
        s.project.entries.push_back(e);
        s.entry = 0;
        s.t = 0;
        s.marker = -1;
        s.flying = false;
        s.screen = kEdit;
    } else if (c == "load") { std::string n; std::getline(i >> std::ws, n); if (loadProject(n, s.project)) { s.entry = 0; s.t = 0; s.screen = kEdit; } }
    else if (c == "seek") { i >> s.t; s.playing = false; }
    else if (c == "play") s.playing = true;
    else if (c == "pause") s.playing = false;
    else if (c == "vk") { std::string k; double d = 0.12; i >> k >> d; input::virtualKey((int)strtol(k.c_str(), nullptr, 0), d); }
    else if (c == "okey") { std::string k; double d = 0.2; i >> k >> d; input::otherKey((int)strtol(k.c_str(), nullptr, 0), d); }
    else if (c == "post") { std::string k; i >> k; input::postKey((int)strtol(k.c_str(), nullptr, 0)); }
    else if (c == "mouse") { int x, y; i >> x >> y; input::virtualMouse(x, y, false); }
    else if (c == "look") { int x, y; i >> x >> y; input::virtualMouse(x, y, true); }
    else if (c == "wheel") { int n; i >> n; input::virtualWheel(n); }
    else if (c == "orbit" && !s.project.entries.empty()) {  // markers on a half circle around the player: blend, count, radius
        Entry& e = s.project.entries[s.entry];
        auto cl = clip(e.clip);
        int blend = kSmooth, n = 4;
        float r = 4;
        i >> blend >> n >> r;
        if (!cl) return;
        int pl = -1;
        for (int k = 0; k < (int)cl->tracks.size(); k++) if (cl->tracks[k].player) pl = k;
        e.marks.clear();
        for (int k = 0; k < n; k++) {
            Marker m;
            m.t = e.in + (e.out - e.in) * k / std::max(1, n - 1) * 0.98f;
            m.free = true;
            m.blend = blend;
            V3 p;
            Quat y;
            if (!trackTarget(*cl, pl, m.t, p, y)) continue;
            float a = kPi * k / std::max(1, n - 1);
            m.pos = p + V3{std::cos(a) * r, std::sin(a) * r, 1.f};
            m.rot = eulerFromQuat(lookRotation(p + V3{0, 0, 0.4f} - m.pos));
            m.lookAt = pl;
            e.marks.push_back(m);
        }
    } else if (c == "export") {  // container codec fps samples height
        auto& x = exporter::cfg;
        i >> x.container >> x.codec >> x.fps >> x.samples >> x.height;
        s.screen = kExporting;
        exporter::start(s.project);
    } else if (c == "range" && !s.project.entries.empty()) i >> s.project.entries[0].in >> s.project.entries[0].out;
    else if (c == "objects") diag::objects();
    else if (c == "hand") diag::hands();
    else if (c == "outfit") diag::looks();
    else if (c == "outfits") { int on = 1; i >> on; g_cfg.outfits = on != 0; logf("outfits %s (for this run; config.ini keeps its own)", on ? "on: what people wore is kept from the next recording on" : "off"); }
    else if (c == "owned") diag::owned(true);
    else if (c == "obj") { std::string k; i >> k; diag::spawnObject(strtoull(k.c_str(), nullptr, 16)); }
    else if (c == "diag") { int on = 1; i >> on; g_cfg.diagnostics = on != 0; logf("diagnostics %s", on ? "on" : "off"); }
    else if (c == "gbind") { int on = 1; i >> on; g_cfg.garmentBind = on != 0; logf("garments without a counterpart: %s", on ? "posed as the model rests" : "left to the game"); }
    else if (c == "doors") {  // build 102: with a 0 or 1 it turns the recording and playback of the doors on or off (the flag the config's [recording] doors holds); bare, the diagnostic of the player's vehicle
        int on = -1;
        i >> on;
        if (on >= 0) { g_cfg.doors = on != 0; logf("the vehicles' doors %s (recorded from the next recording on, and opened again on playback)", on ? "are recorded and played" : "are left to the game"); }
        else diag::doors();
    }
    else if (c == "door") { int n = 0; i >> n; diag::door(n); }
    else if (c == "unstick") scene::letGo();
    else if (c == "hold") { float s = 3; i >> s; diag::hold(s); }
    else if (c == "bang") { int k = 0; i >> k; diag::bang(k); }
    else if (c == "bangs") diag::bangs();
    else if (c == "clipdump") { int on = 1; i >> on; diag::clipDump(on != 0); }
    else if (c == "ptx") { int on = 1; i >> on; ptx::logging(on != 0); }
    else if (c == "ptxlist") ptx::list();
    else if (c == "ptxone") { std::string e, a; i >> e >> a; ptx::one(strtoul(e.c_str(), nullptr, 16), a.empty() ? 0 : strtoul(a.c_str(), nullptr, 16)); }
    else if (c == "ptxstop") scene::fxStop();
    else if (c == "ptxeuler") ptx::turnProbe();
    else if (c == "lod") { int d = 500; i >> d; g_cfg.actorLod = d; scene::relod(); }
    else if (c == "lodhold") { int on = 0; i >> on; g_cfg.actorLodHold = on != 0; logf("the people of the clip kept at the engine's best detail: %d", on != 0); }
    else if (c == "lodhook") { int on = 0; i >> on; g_cfg.lodHook = on != 0; logf("the engine's LOD getter answers 0 for the people kept: %d", on != 0); }
    else if (c == "earlyc") {
        int on = 1;
        i >> on;
        pose::earlyOn = on < 0 ? 0 : on > 2 ? 2 : on;
        logf("the recording into the copies a pass makes out of the pose frame: %s", on == 2 ? "before the copies too (by the table of the pass before: the test)" : on == 1 ? "at the pose job, by the frame's own table" : "off");
    }
    else if (c == "jslots") pose::jslotsStatus();
    else if (c == "jrate") pose::rateStatus();
    else if (c == "jjerk") {
        double seconds = 3;
        int track = -1;
        i >> seconds >> track;
        seconds = seconds > 0 && seconds < 20 ? seconds : 3;
        logf("jjerk: %s", scene::jerkLook(seconds, track) ? "the body looked at from this tick: a tick a line, and a line a write of the recording into its frames" : "no such body on stage");
    }
    else if (c == "lodnear") { int on = 1; i >> on; g_cfg.lodNearOnly = on != 0; logf("a body the engine poses at detail 2 or 3 is let to the engine's own detail: %d", on != 0); }
    else if (c == "ffocus") { int on = 1; i >> on; g_cfg.followFocus = on != 0; logf("the engine's focus follows the camera of the editor: %d", on != 0); }
    else if (c == "animlod") { int on = 0; i >> on; lod::animLodOn = on != 0; logf("the detail of the animation object of a body on stage held at 0: taken out (with it at 0 the engine ran a job for bodies held that went down, build 65): nothing is done"); }
    else if (c == "acat") { int k = 7; i >> k; g_cfg.actorCategory = k & 0xFF; logf("the categories the expressions of a body on stage are let by: %02X", g_cfg.actorCategory); }
    else if (c == "prest") { int on = 0; i >> on; pose::poseRest = on != 0; logf("the pose routine's write puts the rest pose where the recording has nothing: %d", on != 0); }
    else if (c == "eraw") {
        int k = 2;
        i >> k;
        pose::earlyUnset = k < 0 ? 0 : k > 2 ? 2 : k;
        logf("where the recording has nothing for a bone, such a copy gets: %s", k == 1 ? "the bone's rest pose" : k == 2 ? "what the engine has" : "the unset marker");
    }
    else if (c == "jtrace") {
        long n = -1;
        i >> n;
        if (n < 0) pose::jtraceStatus();
        else {
            int k = (int)std::min<long>(n, 60000);
            for (auto& v : pose::g_jobs) v = 0;
            pose::countBegin();
            pose::g_jtrace = k;
            logf("the jobs of the bodies held go into the log: the next %d", k);
        }
    }
    else if (c == "early") { logf("the recording went into a pose frame before the copies %u times", pose::earlyBy.load()); }
    else if (c == "ptrace") { float t = 3; i >> t; pose::trace(t); }
    else if (c == "vis") { int on = 0; i >> on; g_cfg.keepVisible = on != 0; logf("the people recorded and on stage stamped \"seen this frame\": %d", on != 0); }
    else if (c == "pcopies") { int on = 0; i >> on; g_cfg.poseCopies = on != 0; logf("the recording's pose in the engine's copies of the body's bones: %d", on != 0); }
    else if (c == "vlod") { float x; if (i >> x) g_cfg.vehicleLod = x; scene::relodVehicles(); }  // bare "vlod": the value it has, told again and put on the vehicles on stage now (a bare vlod used to set 0 — T3, 29.12)
    else if (c == "dim") {  // build 111 (Photo Studio): dim the world's, street's and vehicles' lights — "dim 0 0 0" pitch black but your own; bare, the values now
        float w = g_cfg.lightWorld, s = g_cfg.lightStreets, v = g_cfg.lightVehicles;
        if (i >> w) { i >> s; i >> v; g_cfg.lightWorld = w; g_cfg.lightStreets = s; g_cfg.lightVehicles = v; photostudio::setDim(w, s, v); }
        logf("the lights dimmed: world %.2f, streets %.2f, vehicles %.2f (1: as the game has them)", g_cfg.lightWorld, g_cfg.lightStreets, g_cfg.lightVehicles);
    }
    else if (c == "police") {  // build 111: police/ambulance/fire flashing lights — 0 auto (those that drive), 1 all, 2 none
        int m = g_cfg.policeLights; i >> m; g_cfg.policeLights = std::clamp(m, 0, 2); photostudio::setPolice(g_cfg.policeLights);
        logf("police lights: %s (0 auto, 1 all, 2 none)", g_cfg.policeLights == 0 ? "auto" : g_cfg.policeLights == 1 ? "all" : "none");
    }
    else if (c == "probe99") {
        int on;
        if (i >> on) { g_cfg.probeNatives = on != 0; logf("the vehicle-damage natives probes %s (build 99's diagnostics over the natives ViceHook's dictionary found)", on ? "on" : "off"); }
        scene::reprobe();
    }
    else if (c == "probehurt") {  // build 104: the condition A/B on up to 4 world cars — store, hurt the body health, restore, read everything before/after; says whether VI_RESTORE_VEHICLE_CONDITION takes the damage back
        scene::hurtProbe();
    }
    else if (c == "parts") {  // build 104: the recorded part damages by their ids on playback (VI_SET_VEHICLE_PART_DAMAGE takes two unnamed arguments — off until "probehurt" has verified the family in game)
        int on = -1;
        i >> on;
        g_cfg.playParts = on >= 0 ? on != 0 : !g_cfg.playParts;
        logf("the hurt parts are put on playback by their ids: %d (recording keeps them from the next recording on, whatever this says)", (int)g_cfg.playParts);
    }
    else if (c == "fupdate") { int on = 0; i >> on; g_cfg.forceUpdate = on != 0; if (on) pose::rateStatus(); logf("the animation of the eight people on stage nearest the camera asked to be updated every tick, as FORCE_PED_AI_AND_ANIMATION_UPDATE asks it: %d (jrate says how often each is posed)", on != 0); }
    else if (c == "lodafter") { int on = 0; i >> on; g_cfg.lodAfter = on != 0; logf("the LOD made 0 where the engine hands it to the skeleton: %d", on != 0); }
    else if (c == "gtrace") { std::string a; float t = 3; i >> a >> t; lod::guardTrace(strtoull(a.c_str(), nullptr, 16), t); }
    else if (c == "lodw") { float t = 3; i >> t; lod::writers(t); }
    else if (c == "lodskel") { int on = 0; i >> on; g_cfg.lodSkeleton = on != 0; logf("the LOD handed to the skeleton by the engine's call (risky): %d", on != 0); }
    else if (c == "lodwatch") { int n = 4; i >> n; lod::watch(n); }
    else if (c == "shot") { render::requestShot(); logf("dev: a picture of the screen asked for"); }
    else if (c == "ptxturn") { int on = 1; i >> on; g_cfg.particleTurn = on != 0; logf("effects on playback: %s", on ? "turned as recorded, in the camera's order (an experiment)" : "unturned"); }
    else if (c == "afreeze") { int on = 0; i >> on; g_cfg.actorFreeze = on != 0; scene::rehold(); }
    else if (c == "acollide") { int on = 1; i >> on; g_cfg.actorCollision = on != 0; scene::rehold(); }
    else if (c == "awarp") { int on = 1; i >> on; g_cfg.actorWarp = on != 0; scene::rehold(); }
    else if (c == "avel") { int on = 1; i >> on; g_cfg.actorVelocity = on != 0; logf("the actors' velocity told to the physics: %d (goes with afreeze 0)", on); }
    else if (c == "aloose") { int on = 1; i >> on; g_cfg.actorLoose = on != 0; scene::rehold(); logf("bodies the recording has down let go of the freeze, gravity off: %d", (int)g_cfg.actorLoose); }
    else if (c == "acloth") { int on = 0; i >> on; g_cfg.actorClothFeed = on != 0; if (on != 0) face::install(); logf("the cloth and hair of the bodies on stage follow the recording's pose instead of their own idle: %s (Vice Editor's feedCloth, task 18)", on ? "on (the test acloth)" : "off, as before"); }
    else if (c == "faces") {  // task 2а: what the face steps have read and written since the count began; with a 0 or 1, faces on playback for the next bind
        int on = -1;
        i >> on;
        if (on >= 0) g_cfg.playFaces = on != 0;
        logf("faces: playback %s; %s", g_cfg.playFaces ? "on" : "off (the game's own)", face::describe().c_str());
    }
    else if (c == "frozen") { int on = 1; i >> on; g_cfg.frozenWorld = on != 0; logf("the world while a clip plays: %s", on ? "creeps (time at a thousandth)" : "runs at the clip's speed"); }
    else if (c == "info") {
        V3 p;
        Quat q;
        if (uintptr_t me = game::localPed()) game::transformOf(me, p, q);
        logf("info: player %.2f %.2f %.2f, camera %.2f %.2f %.2f, t %.2f, presents %llu, pose calls %u read %u written %u, %s", p.x, p.y, p.z, s.cam.pos.x, s.cam.pos.y, s.cam.pos.z, s.t,
             render::presents.load(), pose::calls.load(), pose::captured.load(), pose::replayed.load(), scene::status().c_str());
    }
    else logf("the command '%s' is not known; nothing was done (the config keys are set in config.ini and read at the start, not typed as commands)", c.c_str());  // build 102: an unknown line used to pass in silence — "playback.wheels=0" typed into dev.txt looked like a command that did nothing
}
static void devCommands() {
    static double next;
    if (!g_cfg.devCommands || nowSec() < next) return;
    next = nowSec() + 0.25;
    auto p = dataDir() / L"dev.txt";
    std::error_code ec;
    auto n = std::filesystem::file_size(p, ec);
    if (ec || n == 0) return;
    std::vector<std::string> lines;
    { std::ifstream f(p); std::string l; while (std::getline(f, l)) { if (!l.empty() && l.back() == '\r') l.pop_back(); lines.push_back(l); } }
    std::ofstream(p, std::ios::trunc);
    for (auto& l : lines)  // several on one line, apart by a comma or a semicolon ("hand, owned")
        for (size_t a = 0, b = 0; a <= l.size(); a = b + 1) {
            b = l.find_first_of(",;", a);
            if (b == std::string::npos) b = l.size();
            if (std::string one = l.substr(a, b - a); one.find_first_not_of(" \t") != std::string::npos) command(one);
        }
}
// The picture asked for by the dev command "shot", written as a bitmap once it is read back: <mods>\RockstarEditor\Shots\<time>.bmp.
// Any thread may call it (the console's does: the mod's tick stands still in the game's menus); "" when nothing is waiting.
static std::mutex g_shotM;
static std::string g_lastShot;
std::string saveShotIfReady() {
    if (!render::shotReady()) return "";
    std::lock_guard<std::mutex> l(g_shotM);
    if (!render::shotReady()) return "";
    render::Shot s = render::takeShot();
    if (s.px.empty()) return "";
    std::error_code ec;
    auto dir = dataDir() / L"Shots";
    std::filesystem::create_directories(dir, ec);
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t n[64];
    swprintf(n, 64, L"%04d%02d%02d-%02d%02d%02d-%03d.bmp", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    std::ofstream f(dir / n, std::ios::binary);
    uint32_t row = (uint32_t(s.w * 3) + 3) & ~3u, size = 54 + row * s.h;
    uint8_t h[54] = {'B', 'M'};
    auto put = [&](int at, uint32_t v) { memcpy(h + at, &v, 4); };
    put(2, size); put(10, 54); put(14, 40); put(18, s.w); put(22, s.h); h[26] = 1; h[28] = 24; put(34, row * s.h);
    f.write((char*)h, 54);
    std::vector<uint8_t> line(row);
    for (int y = s.h - 1; y >= 0; y--) {
        for (int x = 0; x < s.w; x++) { uint32_t p = s.px[size_t(y) * s.w + x]; line[size_t(x) * 3] = p; line[size_t(x) * 3 + 1] = p >> 8; line[size_t(x) * 3 + 2] = p >> 16; }
        f.write((char*)line.data(), row);
    }
    logf("dev: the picture of the screen written: %S (%d x %d)", n, s.w, s.h);
    g_lastShot = utf8((dir / n).wstring());
    return g_lastShot;
}
void devTick() {
    devCommands();
    lod::tick();
    saveShotIfReady();
}
void devCommand(const std::string& line) { command(line); }  // the developer's console gives dev.txt's lines this way
std::string lastShot() { return g_lastShot; }
}  // namespace ed
namespace ed { void devTick(); }

// ---- the tick: the game's scripts call PLAYER_PED_ID every frame, nearly always; the other two stand in when none does ----------------------------------------------
static constexpr int kTickersN = 8;  // build 85: the three of before, and five more that the game's scripts ask every frame (the first of them to be called in a frame begins the tick)
static game::Handler g_orig[kTickersN];
constexpr uint64_t kTickers[kTickersN] = {N::PLAYER_PED_ID, N::GET_GAME_TIMER, N::GET_FRAME_TIME, N::GET_FRAME_COUNT, N::GET_PLAYER_PED, N::IS_PLAYER_PLAYING, N::DOES_ENTITY_EXIST, N::IS_ENTITY_DEAD};
constexpr const char* const kTickerNames[kTickersN] = {"PLAYER_PED_ID", "GET_GAME_TIMER", "GET_FRAME_TIME", "GET_FRAME_COUNT", "GET_PLAYER_PED", "IS_PLAYER_PLAYING", "DOES_ENTITY_EXIST", "IS_ENTITY_DEAD"};
static int g_firstBy[kTickersN];  // tests: which of them began the frames
// Frames without a tick (4 to 9 of 150 in the logs of build 83): in such a frame the clip stands still, in the next it makes two steps,
// which tells in every quick motion (the falls, the getting into a car)
static uint32_t g_noTick = 0, g_noTickRuns = 0, g_noTickMost = 0, g_lastTickFrame = 0, g_slow = 0;
static double g_slowMost = 0, g_tickMs = 0;
static uint32_t g_tickN = 0;
static double g_tickMost = 0;         // the longest tick of the window, and whether the sweep of the street's life ran in it
static bool g_tickMostSweep = false;
static std::atomic<bool> g_count{false};  // the frames without a tick are counted while the editor is open or a recording goes on
static std::atomic<bool> g_in{false};

static void runTick() {
    static double last;
    double now = nowSec();
    float dt = last ? (float)std::min(now - last, 0.25) : 0.016f;
    last = now;
    Lock l(g_lock);
    g_count.store(ed::s.open || rec::active(), std::memory_order_relaxed);
    const uint32_t sweepsBefore = scene::sweeps();
    if (g_cfg.devCommands) {  // how often this runs
        static double at;
        static int n;
        static uint32_t f0;
        static uint64_t p0;
        n++;
        if (now - at > 5) {
            uint32_t f = game::call<uint32_t>(N::GET_FRAME_COUNT);
            std::string by;
            for (int i = 0; i < kTickersN; i++) {
                if (g_firstBy[i]) by += (by.empty() ? "" : ", ") + std::string(kTickerNames[i]) + " " + std::to_string(g_firstBy[i]);
                g_firstBy[i] = 0;
            }
            logf("rate: %u game frames, %d ticks, %llu presents in %.1f s; %s%s", f - f0, n, render::presents - p0, now - at, scene::spent(n).c_str(), scene::worldCounts().c_str());
            logf("rate by: %s; frames without a tick: %u in %u runs (the longest run %u); ticks that came %.0f ms or more after the one before: %u (the longest %.0f ms); a tick takes %.2f ms on the average, the longest %.1f ms%s",
                 by.empty() ? "none" : by.c_str(), g_noTick, g_noTickRuns, g_noTickMost, 45.0, g_slow, g_slowMost, g_tickN ? g_tickMs / g_tickN : 0.0, g_tickMost, g_tickMostSweep ? " (with a sweep of the street's life in it)" : " (no sweep in it)");
            g_noTick = g_noTickRuns = g_noTickMost = g_slow = 0;
            g_slowMost = 0;
            g_tickMs = 0;
            g_tickN = 0;
            g_tickMost = 0;
            at = now; n = 0; f0 = f; p0 = render::presents;
        }
    }
    ed::devTick();
    dev::tick();  // the developer's console: what it was asked for the tick
    configWatch(rec::active());
    diag::tick();
    rec::tick();
    ed::tick(dt);
    double ms = (nowSec() - now) * 1000.0;
    g_tickMs += ms;
    g_tickN++;
    if (ms > g_tickMost) { g_tickMost = ms; g_tickMostSweep = scene::sweeps() != sweepsBefore; }
    if (dt > 0.045) {
        g_slow++;
        g_slowMost = std::max(g_slowMost, dt * 1000.0);
    }
}
static void tickGuarded() {
    static int faults;
    if (faults > 20) return;
    __try { runTick(); } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (++faults <= 20) logf("a tick faulted (0x%08X)%s", GetExceptionCode(), faults == 20 ? ": the mod stops" : "");
    }
}
static void ownerLocked() { Lock l(g_lock); game::ownerPass(); }
static void ownerGuarded() {
    static int faults;
    if (faults > 20) return;
    __try { ownerLocked(); } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (++faults <= 20) logf("an owner pass faulted (0x%08X)", GetExceptionCode());
    }
}
// The mod's frame runs at the first call of each game frame, from any thread. The owner (see game.h) is the oldest thread
// that keeps calling: scripts of places and events come and go, that one stays.
static void onCall(int by) {
    constexpr int WINDOW = 60;
    struct Seen { uint32_t last = ~0u; int n = 0; };
    static std::map<uint32_t, Seen> seen;
    static uint32_t frame = ~0u, owner;
    static int frames;
    uint32_t f = game::call<uint32_t>(N::GET_FRAME_COUNT), th = game::call<uint32_t>(N::THIS_THREAD);
    bool first = f != frame;
    if (first) {
        g_firstBy[by]++;
        if (g_lastTickFrame && f > g_lastTickFrame + 1 && g_count.load(std::memory_order_relaxed)) {  // the frames since the tick before, when none of the tickers was called (counted while the editor or a recording is on: g_count)
            uint32_t gap = f - g_lastTickFrame - 1;
            g_noTick += gap;
            g_noTickRuns++;
            g_noTickMost = std::max(g_noTickMost, gap);
        }
        g_lastTickFrame = f;
        frame = f;
        if (++frames > WINDOW) {
            if (g_dropOwner.exchange(false)) seen.erase(owner);
            if (!seen.count(owner)) {
                uint32_t next = 0;
                for (auto& t : seen) if (t.second.n >= WINDOW * 2 / 5) { next = t.first; break; }
                if (next) {
                    logf("script thread %u owns the mod's things (%d of %d frames)%s", next, seen[next].n, WINDOW, owner ? ", the one before has ended" : "");
                    bool had = owner != 0;
                    owner = next;
                    if (had) { Lock l(g_lock); scene::newOwner(); }
                }
            }
            seen.clear();
            frames = 1;
        }
    }
    Seen& t = seen[th];
    bool again = t.last == f;
    if (!again) { t.last = f; t.n++; }
    if (first && owner) tickGuarded();
    if (th == owner && !again) ownerGuarded();
}
template <int I> static void hkTicker(game::NativeContext* c) {
    bool idle = false;
    if (c->argc >= 0 && g_in.compare_exchange_strong(idle, true)) { onCall(I); g_in = false; }
    g_orig[I](c);
}

static DWORD WINAPI startThread(void*) {
    logf("Rockstar Editor VI %s, waiting for the game", kBuild);
    input::install();
    if (!game::waitForImage()) return 0;
    if (g_cfg.console) dev::start(g_cfg.consolePort);
    void* t = game::nativeHandler(N::PLAYER_PED_ID);
    if (!t || !game::nativeHandler(N::GET_FRAME_COUNT) || !game::nativeHandler(N::THIS_THREAD)) { logf("the tick natives are missing: the mod stays off"); return 0; }
    if (game::known) pose::install();
    if (game::known && g_cfg.actorClothFeed) face::install();  // the cloth job hooked from the start when the config asks for it (acloth), faces or no faces
    if (game::known) fx::install();
    if (game::known) ptx::install();
    if (game::known) photostudio::install();  // build 111: the white pixel, board guard, light dimming, police lights (game-side)
    photostudio::setDim(g_cfg.lightWorld, g_cfg.lightStreets, g_cfg.lightVehicles);
    photostudio::setPolice(g_cfg.policeLights);
    if (game::known) { objects::makeRoom(); objects::install(); }  // build 111: Objects — pool headroom (best before the game builds its pools) + site checks
    void* const hooks[kTickersN] = {(void*)&hkTicker<0>, (void*)&hkTicker<1>, (void*)&hkTicker<2>, (void*)&hkTicker<3>, (void*)&hkTicker<4>, (void*)&hkTicker<5>, (void*)&hkTicker<6>, (void*)&hkTicker<7>};
    for (int i = 0; i < kTickersN; i++) {
        void* h = game::nativeHandler(kTickers[i]);
        if (!h) { logf("tick hook %d (%s): not in this build", i + 1, kTickerNames[i]); continue; }
        MH_STATUS s = MH_CreateHook(h, hooks[i], (void**)&g_orig[i]);
        if (s == MH_OK) { game::replaceNative(kTickers[i], (void*)g_orig[i]); s = MH_EnableHook(h); }
        logf("tick hook %d (%s): %s", i + 1, kTickerNames[i], MH_StatusToString(s));
    }
    notify("Rockstar Editor VI ready");
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, void*) {
    if (why == DLL_PROCESS_ATTACH) {
        g_self = h;
        DisableThreadLibraryCalls(h);
        loadConfig();
        exporter::load();
        if (MH_Initialize() != MH_OK) { logf("MinHook did not start"); return TRUE; }
        render::installHooks();
        CreateThread(nullptr, 0, startThread, nullptr, 0, nullptr);
    }
    return TRUE;
}
