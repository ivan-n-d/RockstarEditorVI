// Recorded clips, and projects made of them (camera markers, timeline).
#pragma once
#include "common.h"
#include "pose.h"
#include "car.h"
#include "facedata.h"

// ---- clips ------------------------------------------------------------------------------------------------
struct XKey { float t; V3 p; Quat q; };
struct DoorKey { float t; uint8_t n = 0, pad[3] = {}; float ratio[8] = {}; };  // a vehicle's doors at t: how far open the door of index 0..7 is (n: how many indexes are kept)
struct Bang {  // an explosion of the recording (fx.cpp): when, where, of what kind, how wide
    float t = 0;
    V3 p;
    int32_t type = 0;
    float radius = 0, reach = 0;
    uint8_t a = 0, b = 0;
};
struct WornKey { uint8_t key[12]; uint32_t category = 0; };  // a piece a person wears: the game's 12-byte key of it (it starts with the item and ends in 0xFF), and its category
struct HandKey { float t; uint32_t key; };  // what a person holds from t on: the key GET_CURRENT_PED_WEAPON gives (0 or Unarmed: nothing)
constexpr int kWheelCountMax = 6;
struct WheelKey {  // a vehicle's wheels at t; angles are unwrapped, spin is rad/s (task 17)
    float t = 0;
    float angle[kWheelCountMax] = {};
    float spin[kWheelCountMax] = {};
    uint32_t springs[kWheelCountMax] = {};  // two clamped floats per wheel, packed by wheels::packSpring
    bool suspension = false;
};
struct SteerKey { float t = 0; float value = 0; };  // the driver's steering input
struct PartDmg { uint32_t id = 0; float ratio = 0; };  // one part of a vehicle by the id the game gave it, and its damage ratio (task 7, clip version 17)
struct DamageKey {  // a vehicle's condition at t (task 7, clip version 16+), as Vice Editor reads it: windows 0..7 | tyres << 8 | broken doors << 16 | siren << 24; from version 17 the vehicle's own state as well
    float t = 0;    // when it was read
    uint32_t bits = 0;
    float dirt = 0;  // its dirt level 0..1
    // version 17 (build 104): the vehicle's own damage state, as the natives ViceHook's dictionary verifies read it. -1 where a native did not answer
    float dmg = 0;       // VI_GET_VEHICLE_DAMAGE: the whole damage 0..1
    float cond = -1;     // VI_GET_VEHICLE_CONDITION (entity, false)
    float deform = -1;   // VI_GET_VEHICLE_DEFORMATION_LEVEL: the average of its dent records
    float body = -1;     // GET_VEHICLE_BODY_HEALTH — what SET_VEHICLE_BODY_HEALTH sets
    float engine = -1;   // GET_VEHICLE_ENGINE_HEALTH
    uint32_t nParts = 0;     // how many of parts[] are filled
    PartDmg parts[16] = {};  // the parts hurt at t (their ratio above 0.01), by the ids the game gave them
};

// A vehicle's door on playback: the game is asked of it only when its place moves by a fifth, or it opens or shuts.
enum DoorAsk { kDoorNothing, kDoorShut, kDoorMove };
DoorAsk doorAsk(float want, float asked, bool wasAsked);
enum : uint8_t { kIdle = 0, kWalk = 1, kRun = 2, kSprint = 3, kInVehicle = 4, kRagdoll = 5, kDead = 6 };  // what a person was doing
struct StateKey {     // a person's doing from t on, as the game was asked of it while recording (all of these natives are safe: research\replay-natives.md)
    float t = 0;
    uint8_t state = kIdle;
    int8_t seat = -3;    // in a vehicle: -1 driver, 0.. a passenger, -3 on foot
    float speed = 0;     // m/s while it went
    int32_t vehicle = -1;  // the track of the vehicle it sat in, -1 none found
};
struct FxKey {     // a particle effect of the recording (ptx.cpp), as the engine started it: where and how it is made again on playback
    float t = 0;             // when it started
    V3 p;                    // where, in the world
    float m[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};  // how it was turned: the rows right, forward, up (any inverted axis is in them already)
    uint32_t asset = 0;      // the ptfx asset its definition is in, 0: not found in those loaded
    uint32_t effect = 0;     // the hash of its name
    int32_t cls = 0;         // its definition's class: -1 is the engine's keyed family, which the natives start with a handle (it is let go of at `end`)
    float scale = 1.f;
    uint32_t seed = 0;
    float end = -1.f;        // the keyed ones: when the engine let their rule go; -1: it had not by the end of the recording
    uint8_t axis = 0;        // the axis-invert bits as recorded (for the log)
    uint8_t attached = 0;    // 1 it was on an entity, 2 at a place; played again at its place either way
    uint16_t pad = 0;
    int32_t entity = -1;     // the track of the entity it was on, -1 none of the recording's
    bool operator==(const FxKey& o) const { return t == o.t && p.x == o.p.x && p.y == o.p.y && p.z == o.p.z && !memcmp(m, o.m, sizeof m) && asset == o.asset && effect == o.effect && cls == o.cls && scale == o.scale && seed == o.seed && end == o.end && axis == o.axis && attached == o.attached && entity == o.entity; }
};
struct Track {
    uint8_t type = 0;  // 0 ped, 1 vehicle, 2 a loose thing
    bool player = false;
    uint64_t model = 0;
    uintptr_t ptr = 0;  // the entity in the session it was recorded in
    uint32_t slot = 0;
    std::vector<XKey> x;
    car::Look look;  // vehicles
    std::vector<car::LightKey> lights;
    std::vector<DoorKey> door;  // vehicles
    std::vector<WheelKey> wheels;  // vehicles: each wheel's angle, spin and suspension (clips of version 15)
    std::vector<SteerKey> steer;  // vehicles: the driver's steering input (clips of version 15)
    std::vector<DamageKey> damage;  // vehicles: its condition — windows, tyres, broken doors, siren, dirt (clips of version 16, task 7)
    float wrecked = -1.f;      // vehicles: from when on it is a wreck (not driveable any more); -1: never, -2: seen so once (clips of version 7 keep -1 or a time)
    std::vector<HandKey> hand;  // people
    std::vector<StateKey> states;  // people: what they were doing (clips of version 8)
    uint32_t outfit = 0;       // people: the game's collection of what this one wore when it was first recorded (look.cpp); good in the run of the game it was made in only, so never written to a file
    std::vector<WornKey> worn;  // people: what this one wore, piece by piece (clips of version 12): good in any run of the game
    pose::Track pose;
    uint32_t lightsAt(float t) const;
    const DoorKey* doorsAt(float t) const;  // the last one taken at or before t
    const DamageKey* damageAt(float t) const;  // the vehicle's condition as of t: the last key taken at or before t
    float doorEnd(size_t k, int door) const;  // where that door is going from sample k on: it keeps moving up to there
    const HandKey* handAt(float t) const;
    const StateKey* stateAt(float t) const;  // the last one taken at or before t
    bool at(float t, V3& p, Quat& q) const;  // false outside the time it was there
    float first() const { return x.empty() ? 0 : x.front().t; }
    float last() const { return x.empty() ? 0 : x.back().t; }
    // Vehicles come into a recording late and leave it early. Where that can be told they are there before and after it:
    // parked ones where they stand, others going on as they went (extendTracks).
    float from = 1e9f, to = -1e9f;
    V3 vIn, vOut;
    float begin() const { return std::min(from, first()); }
    float end() const { return std::max(to, last()); }
};
struct CamPose { V3 pos; Quat rot; float fov = 50, focus = 0; };
struct CamKey { float t; V3 p; Quat q; float fov; };

constexpr int kThumbW = 320, kThumbH = 180;
struct ClipInfo {
    std::string id, name;  // id = file name without extension
    float duration = 0;
    SYSTEMTIME made{};
    int peds = 0, vehicles = 0;
    uint64_t fileSize = 0;
    std::vector<uint32_t> thumb;  // kThumbW x kThumbH RGBA, or empty
    bool audio = false;
};
struct Clip : ClipInfo {
    uint64_t session = 0;  // which run of the game it was recorded in
    int h = 12, m = 0, s = 0;
    uint32_t w1 = 0, w2 = 0;
    float wp = 0;
    uint32_t version = 0;
    std::vector<CamKey> cam;
    std::vector<Track> tracks;
    std::vector<Bang> bangs;  // the explosions, by time (clips of version 6)
    std::vector<FxKey> fxs;   // the particle effects, by time (clips of version 9)
    std::vector<face::Track> faces;  // the people's faces, keyed by track index (clips of version 14; task 2а, Vice Editor's FAC1 block)
    int objects = 0;          // tracks of loose things that moved (type 2), counted, not in the file
    CamPose gameCam(float t) const;
    size_t bytes() const;
};
uint64_t sessionId();
void steadyTimes(Clip& c);   // the game's own frame times, from how everything in the clip moved
void extendTracks(Clip& c);
bool saveClip(Clip& c);
std::shared_ptr<Clip> loadClip(const std::string& id);
std::vector<ClipInfo> listClips();
bool renameClip(const std::string& id, const std::string& name);
void deleteClip(const std::string& id);

// ---- projects ---------------------------------------------------------------------------------------------
enum Blend { kCut, kLinear, kSmooth, kEase, kBlends };
enum Shake { kNoShake, kHandheld, kVehicleShake, kExplosionShake, kDrunkShake, kShakes };
extern const char* const kBlendNames[kBlends];
extern const char* const kShakeNames[kShakes];
struct Marker {
    float t = 0;       // clip time
    bool free = false; // free camera, else the camera as recorded
    V3 pos, rot;       // world (or offset from `attach`), radians pitch / roll / yaw
    float fov = 50;
    int blend = kSmooth;  // how the camera goes on to the next marker
    float speed = 1;
    int attach = -1, lookAt = -1;  // track index
    int shake = kNoShake;
    float shakeAmount = 0.5f;
    float focus = 0;   // metres, 0 = the game's own
};
struct Entry {
    std::string clip, name;
    float in = 0, out = 0;  // clip time
    float fadeIn = 0, fadeOut = 0;
    float volume = 1;
    std::vector<Marker> marks;  // sorted by time
    float speedAt(float t) const;
    float length() const;             // seconds of video
    float clipTime(float v) const;    // video second of this entry -> clip time
    float videoTime(float t) const;   // and back
    float fadeAt(float v) const;      // 0 black .. 1
};
struct Project {
    std::string file, name;
    std::vector<Entry> entries;
    float length() const;
    bool find(float v, int& entry, float& inEntry) const;
};
CamPose evalCamera(const Entry& e, const Clip& c, float t, float shakeTime);
Quat lookRotation(V3 dir);
bool trackTarget(const Clip& c, int track, float t, V3& p, Quat& yawOnly);

struct ProjectInfo { std::string file, name; int clips = 0; float length = 0; std::string firstClip; };
std::vector<ProjectInfo> listProjects();
bool loadProject(const std::string& file, Project& p);
bool saveProject(Project& p);
void deleteProject(const std::string& file);
std::string fmtTime(float s);  // 00:12.34
std::string safeName(std::string s);
