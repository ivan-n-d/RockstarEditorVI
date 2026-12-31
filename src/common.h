// Rockstar Editor VI - shared types, logging, paths, settings.
#pragma once
#include <functional>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

struct V3 { float x = 0, y = 0, z = 0; };
inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float length(V3 a) { return std::sqrt(dot(a, a)); }
inline V3 normalize(V3 a) { float l = length(a); return l > 1e-8f ? a * (1.f / l) : V3{0, 1, 0}; }
inline V3 lerp(V3 a, V3 b, float t) { return a + (b - a) * t; }
inline float lerp(float a, float b, float t) { return a + (b - a) * t; }
inline bool finite3(V3 a) { return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z); }

struct Quat { float x = 0, y = 0, z = 0, w = 1; };
Quat slerp(Quat a, Quat b, float t);
Quat mul(Quat a, Quat b);
Quat conj(Quat a);
V3 rotate(Quat q, V3 v);
Quat normalize(Quat q);
Quat quatFromBasis(V3 right, V3 fwd, V3 up);
void basisFromQuat(Quat q, V3& right, V3& fwd, V3& up);
// Game camera rotation, radians: x pitch, y roll, z yaw (yaw about Z, then pitch about X, then roll about Y).
Quat quatFromEuler(V3 r);
V3 eulerFromQuat(Quat q);

constexpr float kPi = 3.14159265358979f;
uint32_t joaat(const char* s);  // the game's name hash, as every native that takes a name by hash wants it (task 7, build 104)
extern const char* const kPartWords[];  // candidate names and types of a vehicle's parts: the game knows its parts under names (VI_GET_VEHICLE_PART_ID_FROM_NAME, VI_GET_VEHICLE_PARTS_OF_TYPE), so these words are asked of both until the game has said which it knows; the probe's lines say what answered, and the list grows from there
constexpr int kPartWordCount = 39;
constexpr const char* kBuild = "1.0 + diagnostics 111";  // said in the log at start, to tell the builds apart

void logf(const char* fmt, ...);
std::filesystem::path dataDir();  // <mods>\RockstarEditor
std::filesystem::path clipsDir();
std::filesystem::path projectsDir();
std::filesystem::path videosDir();
std::string utf8(const std::wstring& w);
std::wstring wide(const std::string& s);

struct Config {
    int keyRecord = VK_F1, keyCancel = VK_F3, keyEditor = VK_F2;
    float poseRate = 30;  // body poses per second
    int maxPeds = 24;     // peds whose body is recorded, nearest first
    int maxVehicles = 100;
    float radius = 120;   // metres around the camera
    int maxSeconds = 180;
    int maxMemoryMB = 3000;
    bool recordAudio = false;
    float camSpeed = 6, camSens = 1;
    std::string ffmpeg;    // empty: looked for
    std::string videoDir;  // empty: <mods>\RockstarEditor\Videos
    bool devCommands = false;  // reads commands from dev.txt (testing)
    bool console = true;       // the developer's console: a socket (127.0.0.1, console_port) for the developer's tools (research.cpp)
    int consolePort = 47213;
    bool diagnostics = true;   // the log tells what was recorded, played and left out
    bool parkedThrottle = true;  // a vehicle that stands still is asked for its pose twice a second only (off: at the pose rate, for doors)
    bool doors = true;           // build 111 (T2): vehicles' doors are recorded and opened again on playback by default — Vice Editor's every-frame doorControl recipe (the change-gate of 106–110 let the game shut the door between samples). Off: "doors 0"
    bool recordWheels = true;    // record each wheel and the steering input (task 17)
    bool spinWheels = true;      // turn the wheel component on playback instead of waiting for the vehicle pose job
    bool wheelDust = true;       // dust, dirt, sand, grass and spray from the recorded wheel slip (a cosmetic addition to wheels)
    bool recordDamage = true;    // vehicles' condition — windows, tyres, broken doors, siren, dirt — read while recording (task 7)
    bool playDamage = true;      // the recorded condition is put on the stand-in cars on playback (task 7)
    bool playParts = false;      // build 104: and the hurt parts by their ids, through VI_SET_VEHICLE_PART_DAMAGE — off until "probehurt" has said in game that the call takes its last two unnamed arguments (ViceHook's dictionary leaves them unnamed); the whole body/engine health goes with playDamage
    bool weapons = true;         // build 111: what people hold is recorded and put into their stand-ins' hands on playback (the player only switches to what they already own — inventory untouched). Off: "weapons 0"
    bool garmentBind = true;     // on playback a bone the recording has no counterpart for is posed as the model rests, not by the game's own animation (which stretches clothes and hair)
    bool frozenWorld = false;    // an experiment: while a clip plays the world creeps (its time at a thousandth), as in the idle editor; the actors are placed and posed by the recording anyway
    bool actorFreeze = false;     // build 97: the stand-ins are NOT frozen any more — Vice Editor's and Redemption Editor's model (an active body without gravity, collision, tasks, events and ragdoll, placed every tick by the recording). The freeze was what the engine fought: it held a frozen lying body upright and lifted its root (jsync build 89: +0.6 m, 0.29 m tick to tick; the user's video of 30.12: a lying body thrown ~1 m into the air for one frame). On: the old frozen hold (A/B)
    bool actorCollision = false;  // ... without collision as always; on: the game's physics goes with it
    bool actorWarp = false;       // ... and each frame's placing is a teleport in the engine's eyes
    bool actorVelocity = false;    // ... and its velocity is told to the physics each frame, as much as its way from the frame before (with actor_freeze 0)
    float pausedSpeed = 1.f;     // the world's time while a clip is on stage and paused: whole, so that what the game simulates on the actors (hair, cloth) goes on and settles; a thousandth before
    bool forceAnim = false;      // off: FORCE_PED_AI_AND_ANIMATION_UPDATE hung the game with people in the street (read as off whatever config.ini says)
    bool explosions = true;       // explosions are recorded (from the engine's own adding of them) and made again on playback
    int grenadeAs = 1;            // a grenade's explosion (kind 0) has no look of its own when made by ADD_EXPLOSION: it is made as this kind instead (1 looked the part in game); 0: as it is
    bool poseCopies = true;          // on again since build 74 (2026-12-24): the engine asks where the bones of a person are 35 to 95 times a second (4DA5670 and its kin,
                                    // posing a scratch copy of the skeleton; the player is never asked of), and what places a body on the ground goes by it: with the
                                    // recording kept from them (build 72) every stand-in came out sunk a little, a sitting one by the step's height (the user). Off in
                                    // 72 for a thought of the jerks that proved nothing: they stayed
    float traceSeconds = 3;        // the dev command "ptrace": how long    float traceSeconds = 3;        // the dev command "ptrace": how long
    bool keepVisible = true;        // the people recorded and the people on stage are stamped "seen this frame" every tick, as Redemption Editor's "animate as if visible": the engine keeps their garments on their skeleton and animates them every frame
    bool actorNoIdle = true;         // the people of a clip play no animation of their own (SET_PED_CAN_PLAY_AMBIENT_ANIMS and ..._BASE_ANIMS off): their own idle was what the cloth and the hair followed, "another body", while the mod posed the skeleton
    float lift = 0;                 // the dev command "lift": the recorded pose of every person raised by so many metres (the root bone). 0: the default 3 cm, so the feet of a standing or walking body do not sink into the ground (p.4, 2026-12-27)
    bool actorInert = true;          // the brains of the people on stage are stopped: their tasks cleared as they are taken, and at once when one of them begins to walk, run, shoot or fight (a woman the player had beaten in the clip shot at him in the editor, 2026-12-23)
    bool actorPlace = true;          // the people of the clip are placed by the recording every tick (0: left where they were last put; the pose goes on)
    bool actorRagdoll = false;        // the people of the clip may ragdoll, as Redemption Editor's puppets may: the mod forbade it (the simulation of cloth and hair lives in the physics of a body: the user saw no change from pose, freeze or collision, 2026-12-23)
    bool actorLoose = false;         // the test "aloose" (tasks.md 19, items 15/18, from Vice Editor's makeActor): a body the recording has down - in ragdoll, dead or lying - is let go of the freeze and its gravity turned off, so the engine does not hold it upright and lift it (jsync build 89: a frozen lying body floated 0.6 m and shook 0.29 m tick to tick). Everyone else stays frozen. Off by default; "aloose 1" while a clip is looked at; where the gravity native is not bound nothing changes
    bool actorClothFeed = true;      // build 97: on with the unfrozen stand-ins (Vice Editor feeds the cloth always): the recording is written into the cloth jobs of the bodies on stage, so hair and cloth follow the recording and not the body's idle. Off: "acloth 0" while a clip is looked at
    bool actorTasks = false;        // ... and their tasks are not cleared and their events not blocked (as there)
    bool actorInvincible = true;    // ... and they are invincible
    bool sweepAll = true;          // the sweep takes every vehicle and person of the street within its reach, whatever kind of population they name (only the clip's, the player's and what he sits in stay)
    bool mark = false;             // the dev command "mark": the bones of every garment turned one way on playback
    bool outfitKeys = false;      // the test "okeys": a stand-in of a clip of another session is dressed by the keys of the recording's pieces (look.cpp, byKeys).
                                  // The keys are read at every recording since build 82 whatever this is
    bool hands = false;            // the test "hands": the bones of the hands the frame has no channel for are taken from the skeleton at every recording since build 83 (a frame
                                   // late); with this on they are written to a stand-in: by their channel where it has one, else into the skeleton's entries after the pose
                                   // routine. Off: they are not written. May be turned on while a clip is looked at
    bool seatPose = true;          // build 97: locked in — the seated body goes on with the recording's pose (Vice Editor's SeatedPoses=1 always): no jump into the game's seat animation at the end of a getting in, no jerk of a body that sits from the first frame. Off: "seatpose 0" (A/B)
    bool probeNatives = true;      // build 99: the guarded probes over the vehicle-damage natives ViceHook's name dictionary found read once over every vehicle on stage and go to the log as "probe99:" lines — only reads, plus one store/restore of the condition (a no-op); docs/research/vicehook-038-natives-review.md. Off: "probe99 0"
    bool probeRoundtrip = true;    // the store/restore half of those probes; off: the probes read only
    int migratedTo = 0;            // build 101: up to which build this config.ini was brought to its defaults. A file of an earlier build pinned them (the three sessions of 30.12 ran with actor_freeze=1, seat_pose=0, no_spawn=0, actor_cloth=0 — the builds 97–99 never took effect there); the keys that go with a build are put back to their defaults once, logged, with a copy of the file before it as config.ini.bak
    bool tiltFix = false;          // the test "tilt" (build 87): the turn the engine takes off a stand-in's matrix (it keeps it upright) is given to the bones that hang off the entity, so a lying body is drawn as recorded. May be turned on while a clip is looked at
    bool noSpawn = true;           // build 97: on — while a clip is on stage the densities of the street's people and vehicles are 0 for every frame: nothing of the street spawns into the picture (the sweep used to have to take it away twice a second, each pass a long frame of the game). Off: "nospawn 0"
    bool keepDefault = false;        // a bone the animation of the recording left alone is left to the engine on playback too (about 200 of a body's 870 bones: what the simulation drives); 0: its channel is made "unset" as it was in the recording
    bool liveTime = true;          // the world's time goes on while the editor is open, on pause too: the living world is kept out by the sweep instead (as Redemption Editor keeps it: removed, new spawns denied). 0: time creeps at a thousandth, and hair and cloth, which are worked out from the game's time, stay where they were while the bodies go by the recording (seen in game, 2026-12-23)
    float vehicleLod = 0;          // an experiment: SET_VEHICLE_LOD_MULTIPLIER on the clip's vehicles (their people in the seats drawn from farther?); 0: the game's own
    float lightWorld = 1, lightStreets = 1, lightVehicles = 1;  // build 111 (Photo Studio): dim the world's, the street's and the vehicles' lights (0 black .. 1 as the game has them); dev "dim w s v"
    int policeLights = 0;          // build 111: the flashing lights of police/ambulance/fire engines — 0 auto (those that drive in the clip), 1 all, 2 none; dev "police 0|1|2"
    bool clearWorld = true;       // build 98: back on by the user's word — the street's own life IS deleted while a clip is on stage (reliable: nothing of the world is left to flicker through). The flicker it used to come with (a deleted car respawned by the population, shown until the next sweep) is closed two ways: the densities are 0 every frame while a clip is on stage (nospawn), so nothing respawns into the picture, and what hideOthers() keeps holds it with alpha 0, which the game's showing again does not reset. Off: only the hiding (A/B)
    bool nativeSeat = true;        // a person the recording has in a vehicle is put into that seat of the clip's vehicle, and the game animates it there (hair and cloth with it)
    bool adoptPeople = true;      // a person recorded that is still there, alive and as it was, plays itself; off: one is made for it, dressed as it was
    bool adoptObjects = true;      // a loose thing recorded that is still there plays itself (moved as the recording has it, put back after); off: one is made for it
    bool adoptVehicles = false;   // the same for vehicles: off, for a vehicle carries what it got since (a broken window seen in game), and one made for it gets the recorded look
    bool outfits = true;         // what a person wore is kept by the game when it is recorded, and put on a stand-in made for it on playback (the dev command "outfit" tries it on one)
    bool clearBlood = true;      // one recorded that plays itself again has the blood and dirt it got since taken off it
    bool particles = true;       // particle effects that start near the camera are recorded (from the engine's own starting of them) and started again on playback
    bool particleTurn = true;    // the recorded turn is given to the start natives as angles (pitch, roll, yaw), applied yaw about Z, then pitch about X, then roll about Y: the engine's own order, as its function 0x1180580 was asked on 2026-12-23 (eight turns, all matching)
    bool lodNearOnly = true;     // a body the engine poses at detail 2 or 3 (far from its focus) is let to the engine's own detail: not held at 0,
                                 // not stamped seen. Held at 0 it was drawn with every garment over bones the engine had not posed: the stretched
                                 // skin and cloth (2026-12-23). The dev command lodnear
    bool actorLodHold = true;    // the people of the clip are kept at their best detail: the engine's animation LOD held at 0, that faces, hair and cloth are worked out every frame (lod.cpp)
    bool lodSkeleton = false;     // ... and the engine's own "LOD to the skeleton" is called too: off, it rebuilt skeletons against the animation jobs
    bool forceUpdate = false;        // the animation of the people on stage is asked to be updated every tick (as FORCE_PED_AI_AND_ANIMATION_UPDATE asks it): a held body was evaluated ten times a second, not every frame
    bool lodAfter = true;          // ... and where the engine hands its own LOD to the body's skeleton, on the engine's thread, the LOD is made 0: the engine puts its own back after every tick (a person 40 m off: LOD 3)
    bool followFocus = true;    // the engine's focus (where it measures a body's detail from) follows the camera of the editor every tick, as a script
                                // camera's does; it was set once, where the camera was when the editor opened, and the bodies of a clip 40 m and
                                // more from it were posed at detail 3 while drawn at their best (2026-12-23); the dev command ffocus
    int actorCategory = 7;     // the categories the expressions of a body on stage are let by (07 as a body near the viewer; the test acat 0: none)
    bool lodHook = false;        // ... and the engine's LOD getter answers 0 for them too: all that asks the LOD, not the job of the expressions only
    bool recordLodHold = false;   // recording too: the people recorded are kept at their best detail, that the poses taken are the full ones
    int actorLod = 0;            // an experiment: how far the actors are drawn in full detail by SET_ENTITY_LOD_DIST (faces, weapons in hands); 0: the game's own
    bool recordFaces = true;     // a person's face is recorded with its poses (Vice Editor's RecordFaces, task 2а): the numbers of the frame the face is shaped from, per pose sample
    bool playFaces = true;       // the recorded faces go back into the stand-ins' frames on playback (PlayFaces)
    int faceStep = 7;            // where a face is read and written, added up: 1 the cloth job, 2 the pose job, 4 the step that shapes the face up close (FaceStep); the latest of them that runs has the last word
};
extern Config g_cfg;
void loadConfig();
void saveConfig();
void configWatch(bool busy);  // called now and then: takes a change of config.ini while the game runs, unless busy (a recording runs)

extern HMODULE g_self;
// One lock for the editor's state: taken by the game tick and by the UI (present) thread, never across a wait.
extern std::recursive_mutex g_lock;
using Lock = std::lock_guard<std::recursive_mutex>;

double nowSec();  // steady clock
