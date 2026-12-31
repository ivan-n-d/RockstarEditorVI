// How the parts of the mod see each other.
#pragma once
#include "clip.h"
#include "game.h"
#include <functional>

void notify(const std::string& text);  // a line at the top left of the screen for a few seconds

namespace rec {  // tick thread; start / stop / getters under g_lock
void start();
void stop(bool save);
void tick();
bool active();
bool saving();
float elapsed();
size_t memory();
}

namespace scene {  // tick thread
void readWeather(uint32_t& w1, uint32_t& w2, float& pct);
bool isOpen();
void enter();   // takes the world over
void leave();   // gives it back
void show(const std::shared_ptr<Clip>& c, float t, const CamPose& cam, float timeScale);
void idle();    // open, no clip on screen: the world stands still
bool complete();  // what is in the picture now is there, dressed and in full detail (or never will be)
struct Mine { uint64_t model = 0; car::Look look; };
const Mine& myCar();  // the car the player was in, or the nearest, when the editor was opened
std::string spent(int ticks);
std::string worldCounts();       // build 101: what the game holds around the clip, for the rate line (the FPS that sinks to a flat ~15 after minutes of work was not visible from our own ms)
extern bool testNoPose, testNoSettle;
void logStrays();
void logDupes();              // the dev command "dupes": people of the street that stand within 0.6 m of a person on stage, and their look  // tests
void dumpWheels(const std::string& name);
void logCars();    // tests
void restage();   // the clip has changed: put it up anew
void fxStop();    // the particle effects playback started and still holds: let go of them (dev "ptxstop")
bool settled(); // everything of the shown clip is in the world
std::string status();
void afterTick();  // also while closed: the player's landing after leave()
bool letGo();     // that landing by hand, should the game have kept the player after the editor (dev)
bool jerkLook(double seconds, int track);
int syncStart(double seconds, int track);  // the dev command "jsync": the stand-in nearest the camera that replays on foot (or that track's) is looked at for that long
void collideArm(double seconds);           // the dev command "collide"
int skeletonLook(int track);               // the dev command "skel"
void catchArm(double seconds);  // the dev command "jcatch": the catcher of what the engine does to the bodies, on for that long  // the dev command "jjerk": the stand-in nearest the camera (or that track's) is looked at for that long
void physArm(double seconds, int track);   // build 111 "jphys": one body's full physics state each tick (place/up/velocity/flags/root) — T1 research
void flagsArm(double seconds);             // build 111 "jflags": every stand-in's frozen/ragdoll/dead changes — does the engine revert our flags
void contactArm(double seconds);           // build 111 "jcontact": player↔stand-in contacts near the player — the second T1 symptom
void rehold();      // how the actors are held (frozen, collision), as the settings say now, told to those on stage (dev)
int brainsStopped();              // the dev command "brains"
void holdOption(int what, int on);  // the dev commands arag (0), atask (1), ainv (2)
void relod();       // the dev command "lod": how far they are drawn in full detail, told to those on stage
void relodVehicles();  // the dev command "vlod": the clip's vehicles' detail multiplier, told to those on stage
extern std::atomic<bool> hideHud;
}

namespace audio {
struct Cut { double from, to; };  // nowSec() times
struct Pcm { int rate = 48000; double start = 0; std::vector<int16_t> samples; };  // stereo
void startCapture();
Pcm stopCapture();
void removeCuts(Pcm& p, const std::vector<Cut>& cuts);
bool saveWav(const std::filesystem::path& f, const Pcm& p);
bool loadWav(const std::filesystem::path& f, Pcm& p);
bool mixProject(const Project& p, const std::filesystem::path& out);  // the project's sound as one WAV; false if silent
void play(const std::string& clip, float from, float speed, float volume);
void stop();
}

namespace render {
bool installHooks();          // from DllMain, before the game's window exists
void requestThumbnail();
std::vector<uint32_t> takeThumbnail();
extern std::atomic<uint64_t> presents;
extern std::atomic<int> backW, backH, backFormat;
extern HWND window;
float uiScale();              // back buffer pixels per 1080p pixel
// thumbnails as textures (present thread)
uint64_t texture(const std::string& key, const std::vector<uint32_t>& rgba, int w, int h);
// export: copies the picture of this present before the UI goes over it
void setCapture(bool on);
// a picture of the screen for the developer (the dev command "shot"): asked for, then taken a few presents later
struct Shot { int w = 0, h = 0; std::vector<uint32_t> px; };  // RGBA, at most kShotW wide
constexpr int kShotW = 1280;
void requestShot();
bool shotReady();
Shot takeShot();
}

namespace input {
void install();
void attach(HWND w);
void opened();                        // the editor is there: other mods' menus go away
void feed(float scaleX, float scaleY, float dt);  // present thread: keyboard and mouse to ImGui
bool pressed(int vk);                 // went down since the last feed, the game window in front
bool down(int vk);
extern std::atomic<bool> block;       // the game gets no input
bool mouseLook(bool on, float& dx, float& dy);  // relative mouse while on
void virtualKey(int vk, double seconds);        // tests only
void virtualMouse(int x, int y, bool relative);
void virtualWheel(int n);
void otherKey(int vk, double seconds);            // for another mod alone (Menyoo), as if the game were in front
void postKey(int vk);
}

namespace scene { void newOwner(); uint32_t sweeps(); }
namespace scene { void eachVehicle(const std::function<void(int track, uintptr_t ent)>& f); }  // build 111: the clip's vehicles on stage (track, entity), for the photo-studio sirens
namespace scene { void reprobe(); void hurtProbe(); }  // build 99: the vehicle-damage probes run again over the vehicles on stage now (the dev command "probe99"); build 104: the condition A/B — store, hurt the body health, restore, read (the dev command "probehurt")  // sweeps: how often the street's own life was taken away since the start (the rate line: the longest tick with a sweep or without)

// Explosions (fx.cpp): the engine's own "add an explosion" is hooked; while a recording runs each one that goes through it is taken,
// and on playback the clip's are made again by ADD_EXPLOSION.
namespace fx {
struct Caught {  // one, as the engine passed it
    double t = 0;  // the wall clock: the recorder makes it a time of the clip
    V3 p;
    int32_t type = 0;
    float radius = 0, reach = 0;
    uint8_t a = 0, b = 0;
    uint8_t flag137 = 0;  // set by ADD_EXPLOSION's core, not by the others: for the log
    uint32_t owner = 0;   // the call's third argument (6 from the native's core)
    bool listed = false;  // seen in the game's list of what is exploding, not in the hook: a grenade's, with the list's kind and place only
};
constexpr int kExplosions = 32;  // the places of that list
bool install();                              // the worker thread that bound the natives
void record(bool on);                        // from now on the ones that come are kept
void take(std::vector<Caught>& out);         // the recorder, each tick: those that came, and none kept
void watch(std::vector<Caught>& out);        // the recorder, each tick too: the game's list of what is exploding, read: what is new in it
uint32_t seen();                             // how many went through the hook since the game started
}

// Particle effects (ptx.cpp; research\ptfx.md): the engine's one "start an effect" is hooked, which every effect goes through. While a
// recording runs each one that starts is copied, and the recorder keeps those near the camera as the clip's FxKeys; on playback the clip's
// are started again by the natives (scene.cpp).
namespace ptx {
struct Caught {  // one, as it started
    double t = 0;         // the wall clock: the recorder makes it a time of the clip
    uintptr_t rule = 0;   // the engine's record of the effect (0x10A0 bytes), while it lives
    uint16_t slot = 0xFFFF, gen = 0;  // its place in the engine's pool and the generation it was made in: together tell whether it lives still (0xFFFF: not known, taken as living)
    uintptr_t def = 0;    // the effect's definition: which asset holds it is looked for on the tick, not in the hook
    V3 p;                 // where it starts, in the world
    float m[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};  // how it is turned: the rows right, forward, up
    uint32_t effect = 0;  // the hash of its name
    int32_t cls = 0;      // the definition's class (-1: the engine's keyed family)
    float scale = 1.f;
    uint32_t seed = 0;
    uint8_t axis = 0, attached = 0;  // the axis-invert bits; 1 on an entity, 2 at a place
    uint32_t entity = 0;  // on an entity: the entity's id as the engine keeps it at +0xA0 of it
};
bool install();                          // the worker thread that bound the natives
void record(bool on);                    // from now on the ones that come are kept
void take(std::vector<Caught>& out);     // the recorder, each tick: those that came, and none kept
bool alive(const Caught& c);             // the tick: the engine still has that rule
uint32_t assetOf(uintptr_t def, uint32_t effect);  // the ptfx asset a definition of that name is in, 0 if none of those loaded: a walk of the engine's registry, kept for a second
uint32_t seen();                         // how many effects went through the hook since the game started
constexpr uint32_t kAnyAsset = 0xC27BFEA1;  // joaat "core", always loaded (Kerosene's research, measured in game): what a start is told of the asset when the clip does not know it. The engine tests the hash for zero only (0x29E84E0; with zero it asks for the calling script's asset and, with none, starts nothing, as every effect of a clip did on 2026-12-23) and looks the effect up by its name in every asset loaded
void logging(bool on);                   // the dev command "ptx": each one as it starts, into the log
void list();                             // the dev command "ptxlist": the assets of effects that are loaded, and how many each defines
void one(uint32_t effect, uint32_t asset);  // the dev command "ptxone": one effect 8 m before the camera by the natives, as playback does
void turnProbe();                       // the dev command "ptxeuler": what the engine makes of the angles a start takes, into the log
}
// What a person wears, kept by the game and put on a stand-in (look.cpp): a collection is made from a recorded person,
// and its look is asked for and put on the stand-in a few ticks later. The collections are the game's until it is left:
// look::keep remembers a clip's by its tracks' order, look::recall gives them to the clip when it is read again.
namespace look {
struct Keys {  // a stand-in being dressed by the keys of the recording's pieces (the test "okeys")
    int state = 0;  // 1 to begin, 2 going on, 3 dressed, -1 given up
    double t0 = 0, done = 0, asked = 0;  // begun; the last piece put on, or the clearing; the last request for an asset
    size_t at = 0;                       // the piece waited for
    uint32_t tries = 0;                  // how often that piece was asked for
    uint32_t removed = 0, given = 0, refused = 0, asks = 0, waiting = 0, unworn = 0;  // of its own pieces taken off; pieces the native was asked for; it refused; requests made; the item waited for; pieces it did not put on in
    std::vector<double> askedAt;        // per piece of the recording: when its asset was last asked for (build 84: all of them at once)
    std::vector<uint32_t> pieceTries;   // per piece: how often the native was asked for it five tries
};
int worn(uintptr_t ped, std::vector<WornKey>& out);    // what a person wears now: the key of each piece and its category; how many pieces it has, -1 where reading faulted
int byKeys(Keys& k, uintptr_t ped, const std::vector<WornKey>& worn);  // each tick of a stand-in: 0 it goes on, 1 dressed, -1 given up
struct Dress {  // a stand-in being dressed
    int state = 0;  // 1 the look is asked for, 2 put on (the ped is rebuilt a moment later), 3 done, -1 it never will be
    uint32_t outfit = 0;
    game::Ent item{0, 0};  // the look the collection gives
    double at = 0;
    bool asked = false;
};
bool ready();                                      // this build's request function was recognised
uint32_t save(uintptr_t ped);                      // a collection with what the person wears now; 0 if the game gave none, or the person has no look to keep yet
void tryOne(uintptr_t ped);                        // the dev command "look": what save gives for one person, told step by step, and the collection given back
void keep(const std::string& clip, const Clip& c);  // when a recording is finished, before it is saved: its collections by its tracks' order
void recall(Clip& c);                              // when a clip is read again in the run of the game it was recorded in
void begin(Dress& d, uint32_t outfit);             // asks for the collection's look
bool step(Dress& d, game::Ent ped);                // each tick: true once the ped wears it, or when it never will (state -1)
int released();                                    // 0: none are released before the game is left
}

// The developer's console (research.cpp): a socket on this machine the developer's tools talk to; what needs the game's
// thread is done in tick(). On with [dev] console=1.
namespace dev {
void start(int port);   // once the game's image is found
void tick();            // the mod's tick
}

// For the one who develops the mod: what the world holds, what was left out of a recording, who owns what. All into the log.
namespace diag {void tick();                                      // tick thread
bool inView(V3 cam, Quat rot, float fov, V3 p);   // well inside the camera's picture
void objects(float seconds = 0);                  // the object pool and what people hold, over the next seconds (2.5)
void hands();                                     // what the people nearest the camera hold, now (GET_CURRENT_PED_WEAPON only: the other two make them let go of it)
void looks();                                    // the person nearest the camera: what look::save gives, step by step (the dev command "outfit")
void owned(bool force = false);                   // what the game counts against each script; at most every 2 s unless forced
void spawnObject(uint64_t model);                 // an object of this model in front of the player: made, held 8 s, deleted
void hold(float seconds = 3);                    // SET_GAME_PAUSED for that long: the log says what went on while the world was held
void rehold();                                   // the dev commands afreeze, acollide, awarp: how the actors are held, as set now, told to them now
void clipDump(bool on);                        // research: the memory of the animation clips the game puts on faces, copied to clipdump.txt (research\animclip.md)
void bang(int kind);                            // an explosion of that kind 8 m before the camera, by ADD_EXPLOSION: which kinds have a look
void bangs();                                  // kinds 1 to 8, one a second, in a row before the camera: to pick the look of one for grenades
const char* doorState(game::Ent vehicle, int door);  // by two natives
void doors();                                     // the doors of the player's vehicle, now
void door(int n);                                 // opens that door of the player's vehicle, then shuts it: whether the natives move doors
}

namespace exporter {
struct Settings {
    int container = 0, codec = 0, fps = 2, height = 0, rateMode = 0, preset = 1;
    int bitrate = 40;         // Mbit/s
    int quality = 18;         // CRF / CQ
    int samples = 8;          // pictures blended into one video frame (1 = no motion blur)
    float shutter = 0.5f;     // part of the frame time the shutter is open
    bool audio = false;
    int audioCodec = 0, audioRate = 2;
    std::string name;
};
extern Settings cfg;
extern const char *const kContainers[6], *const kCodecs[13], *const kHeights[6], *const kPresets[3], *const kAudioCodecs[4];
extern const int kFps[8], kAudioRates[4];
bool codecFits(int container, int codec);
void load();
void save();
bool active();
void start(const Project& p);   // under g_lock
void cancel();
struct Progress { int frame = 0, frames = 0; double started = 0; std::string stage, file, error; bool done = false, ok = false; };
Progress progress();
bool tick(float dt);            // tick thread; true while it drives the scene
extern std::atomic<bool> alertKey;  // vodka is to see F11 pressed: that dismisses a performance alert, which would be in the video
void onFrame(const uint8_t* px, uint32_t pitch, int w, int h, int format, uint64_t present);  // one captured picture
bool wantsFrame(uint64_t present);
std::string findFfmpeg();
double estimateMB(const Project& p);
}

namespace ed {  // the editor
enum Screen { kMain, kClips, kProjects, kProject, kEdit, kPreview, kExport, kExporting, kSettings, kVideos };
struct State {
    bool open = false, wantOpen = false, wantClose = false;
    Screen screen = kMain;
    Project project;
    bool dirty = false;
    int entry = 0;              // the clip being edited
    float t = 0;                // playhead, clip time (edit) or video time (preview)
    bool playing = false;
    float scrub = 1;            // preview speed
    bool flying = false;        // the free camera is in the user's hands
    CamPose fly;
    int marker = -1;            // selected
    CamPose cam;                // as shown now
    std::vector<ClipInfo> clips;
    std::vector<ProjectInfo> projects;
    bool clipsStale = true, projectsStale = true;
};
extern State s;
std::shared_ptr<Clip> clip(const std::string& id, bool* failed = nullptr);  // from the cache, null while it loads
void dropCache();
void clipSaved(const std::shared_ptr<Clip>& c);
void tick(float dt);            // tick thread, under g_lock
void draw();                    // present thread, under g_lock
void toggle();
}
