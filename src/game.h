// GTA VI (Xbox Series 1.0.2.1 under vodka): the title image, its script natives, entities, pools, spawning.
#pragma once
#include "common.h"

struct Site;
namespace game {
bool siteOk(const Site& s);  // the expected bytes are there
extern uint8_t* base;  // the title image, null until found
extern bool known;     // this is build 1.0.2.1 and every function used starts with the expected bytes

struct Ent {  // a script entity reference (two cells)
    uint64_t a = 0, b = 0;
    explicit operator bool() const { return a != 0; }
    bool operator==(const Ent& o) const { return a == o.a && b == o.b; }
};
struct NativeContext { uint64_t* args; uint64_t* ret; int32_t argc; int32_t retc; };
using Handler = void (*)(NativeContext*);

bool waitForImage();  // worker thread: finds the image, binds natives, checks functions
void* nativeHandler(uint64_t hash);
void replaceNative(uint64_t hash, void* h);
bool callNative(uint64_t hash, const uint64_t* cells, int n, uint64_t* ret);

struct Cells {
    alignas(16) uint64_t c[32];
    int n = 0;
    void p(uint64_t v) { c[n++] = v; }
    void add(bool v) { p(v ? 1 : 0); }
    void add(int v) { p((uint32_t)v); }
    void add(uint32_t v) { p(v); }
    void add(uint64_t v) { p(v); }
    void add(float v) { uint32_t u; memcpy(&u, &v, 4); p(u); }
    void add(V3 v) { uint64_t t[2] = {}; memcpy(t, &v, 12); p(t[0]); p(t[1]); }
    void add(Ent e) { p(e.a); p(e.b); }
    void add(void* q) { p((uint64_t)q); }
};
template <class R = void, class... A> R call(uint64_t hash, A... a) {
    Cells c;
    (c.add(a), ...);
    alignas(16) uint64_t ret[16] = {};
    callNative(hash, c.c, c.n, ret);
    if constexpr (std::is_same_v<R, bool>) return (ret[0] & 0xFF) != 0;
    else if constexpr (!std::is_void_v<R>) { R r; memcpy(&r, ret, sizeof(R)); return r; }
}

template <class F> F fn(uint32_t rva) { return reinterpret_cast<F>(base + rva); }
template <class T> T rd(uintptr_t p) { return *reinterpret_cast<T*>(p); }  // callers hold a live object
bool safeRead(const void* p, void* out, size_t n);

enum class Pool { Ped, Vehicle, Object };
struct PoolView { uintptr_t storage = 0, flags = 0; uint32_t stride = 0, cap = 0, mask = 0; };
PoolView pool(Pool p);
std::vector<uintptr_t> live(Pool p);
bool slotOf(Pool p, uintptr_t ptr, uint32_t* out);  // index | generation; false if it isn't a live slot
Ent handleOf(uintptr_t ent);
Ent handleIfAny(uintptr_t ent);         // the handle of one that has one; none made (handleOf makes one for an entity without: a record of the script that is current)
uintptr_t pointerOf(Pool p, Ent e);  // the entity a script handle is of, 0 if there is none

uintptr_t localPed();
uint64_t modelOf(uintptr_t ent);
uint64_t modelByStore(uintptr_t ent);  // by the model store, as GET_ENTITY_MODEL does; for the log
uint64_t modelNative(uintptr_t ent);   // by GET_ENTITY_MODEL and the handle: an object's model (a native call each)
void transformOf(uintptr_t ent, V3& pos, Quat& q);
bool setTransform(uintptr_t ent, V3 pos, Quat q, bool warp);
uintptr_t skeletonOf(uintptr_t ent);
struct Door { uint32_t id; float ratio; uint8_t flags; };  // a vehicle's door: the index the door natives take, how far open it is (0..1), a flag byte of its state
int doors(uintptr_t veh, Door* out, int most, uintptr_t* records = nullptr);  // how many it has (at most `most` written out); -1 if they cannot be read; where its records start, if asked

// models and spawning (tick thread)
struct Model { uint32_t id = 0; bool ok = false; };
Model findModel(uint64_t hash);
uint16_t requestModel(uint32_t id);
bool modelReady(uint32_t id, uint16_t req);
void releaseModel(uint16_t req);
int beginSpawn(Pool p, uint64_t model, V3 at, float heading);  // 0: refused
int pollSpawn(int id, uintptr_t* out);  // 0 not yet, 1 there, -1 failed
void dropSpawn(int id);                 // not wanted any more: deleted once it is there
int beginGive(Ent ped, uint32_t key);   // an item (a weapon) into a person's inventory, as the game's cheats do; pollSpawn tells when (1 given, -1 not)
void serviceSpawns();                   // in the owner's pass
extern std::atomic<int> spawnLate;      // create tasks that did not finish (the scene's log)

// Cameras, focus, mission entities and create tasks belong to the script thread that made them and go when it ends. The
// mod's frame runs in whichever thread calls first; what must belong to somebody is handed to the owner, a lasting one.
V3 cameraPos();                             // where the camera of the editor was put last
void cameraAt(V3 p);                         // (by the editor, every tick)
void own(std::function<void()> f);      // done in the owner thread, in order, this frame or soon
void ownerPass();                       // from the owner thread
void deleteEntity(uintptr_t ent, Pool p);
void noPopulationNow();   // no new ambient peds and vehicles this frame
}  // namespace game

// natives used, by 64-bit id
namespace N {
constexpr uint64_t PLAYER_PED_ID = 0x6471F11FF69D8A77, GET_FRAME_COUNT = 0x030EFF3E882056A7, THIS_THREAD = 0x9410969FAAADA3CB,
    CREATE_CAMERA = 0x15B993B9A8320786, SET_CAM_ACTIVE = 0x9EC7FF3778D6A435, SET_CAM_COORD = 0x611B6219061182BE,
    SET_CAM_ROT = 0xF52878E69C20597E, SET_CAM_FOV = 0x77262BD6D89991A6, SET_CAM_NEAR_CLIP = 0x8D59EC9B56DBFD7D,
    SET_CAM_MOTION_BLUR = 0x9BE7E061BA0276EC, SET_CAM_FOCUS_DISTANCE = 0xE48A98CDEE0CD449, RENDER_SCRIPT_CAMS = 0x1B6BD1B0CCD7EE98,
    DESTROY_CAM = 0x2802AEBAB1981F49, IS_CAM_RENDERING = 0x3AC92C60BBEA0759,
    FINAL_CAM_COORD = 0x13D4BE90ACAD1FDA, FINAL_CAM_ROT = 0x7A22D9359FD97A42, FINAL_CAM_FOV = 0xE1AF7095FB508868,
    SET_FOCUS = 0x99BABF1DDA091077, CLEAR_FOCUS = 0x1B6C104179335083, SET_TIME_SCALE = 0xAF7AB7A9697D509F,
    GET_FRAME_TIME = 0xEB31C3C7A18DFDD6, GET_GAME_TIMER = 0x582C0998B0981713, CLOCK_H = 0x3D4E6E6637D30DF7, CLOCK_M = 0x47DC2440B1E9DDCE, CLOCK_S = 0x9D4A0F7F49EFE541,
    SET_CLOCK_TIME = 0x04D21127C5AD3A60, PAUSE_CLOCK = 0x6D40C881B2E5A6F3, GET_WEATHER = 0xCBD0EB0DF539864D, SET_WEATHER = 0x5E2192A205C1C357,
    DENSITY_PED = 0x20E10293D13ADD21, DENSITY_SCENARIO = 0x5E3FC76785AA9EBC, DENSITY_AMBIENT = 0x1DF591DA54F2AAC0,
    DENSITY_VEH = 0x03D84ECC9F9C8B14, DENSITY_RANDOM_VEH = 0x6F1E15F3E06E2BBB, DENSITY_PARKED = 0xC729E2B501205689,
    SET_ENTITY_VISIBLE = 0x37B27ED0E86B4B03, IS_ENTITY_VISIBLE = 0x805BFB3500369134, SET_ENTITY_ALPHA = 0xE2618458F20896D4,
    SET_ENTITY_COLLISION = 0xF6BAC47309907DF6, FREEZE_ENTITY = 0x294E68AB82610485, SET_ENTITY_INVINCIBLE = 0x3BD903475A3C78C9,
    SET_ENTITY_HAS_GRAVITY = 0x5EF7C058F31248D7,  // Vice Editor's gravity (tasks.md 19, items 15/18): off, a body is not pulled down and the engine does not hold a frozen stand-in upright and lift it
    SET_ENTITY_COMPLETELY_DISABLE_COLLISION = 0xB7EC78A51FA7F137,  // Vice Editor's makeActor (replay.cpp:593): (e, FALSE, TRUE) takes the body out of the physics scene for good, (e, TRUE, TRUE) puts it back (their physicsBack, replay.cpp:611). Never on the player — build 76: his ground did not come back after the editor with the weak native alone
    AS_MISSION_ENTITY = 0xF7D1A79123E63D77, NO_LONGER_NEEDED = 0xE9D4698BB68E2D07,
    ENTITY_EXISTS = 0xD1F0E9882BD42914, DELETE_PED = 0x066C9A3A33F10EBF, DELETE_VEHICLE = 0x73B58F071DF56F62,
    CLEAR_TASKS_NOW = 0x834CDF67555CB075, BLOCK_EVENTS = 0x9268240B607556B2,
    CAN_PLAY_AMBIENT_ANIMS = 0x66DA58F19C8C2ECB, CAN_PLAY_AMBIENT_BASE_ANIMS = 0xEADAB8BFF14FA7A2, PLAY_ENTITY_SCRIPTED_ANIM = 0xB818030E885E113A, STOP_ENTITY_ANIM = 0x79216EA6879A6E26, IS_PED_SHOOTING = 0x32F80E5ECB9E97D7,
    IS_PED_RUNNING_MELEE_TASK = 0x72CA8A3B6BECD283, IS_PED_IN_COMBAT = 0x9959D871B7A60E03, IS_PED_IN_WRITHE = 0xD91829BF21492ADE, CAN_RAGDOLL = 0xA95AB1D54ED7C88F, HAS_ENTITY_COLLIDED_WITH_ANYTHING = 0x38B06F0020E78AE1,
    CAN_RAGDOLL_FROM_PLAYER_IMPACT = 0x16F545DA2066C11A,  // build 110: blocks player-limb ragdoll impulses on stand-ins (expert review)
    DISABLE_CONTROL = 0xF863094301664992, EVERYONE_IGNORE = 0x76DA47ADCB9CF589, POLICE_IGNORE = 0x3CDC5451252F7504,
    NO_ROAD_POPULATION = 0x577DA37A39233D5C, ROAD_POPULATION = 0x1ADD715E436F420B, VEHICLE_LOD = 0x615133F0A0A1D4E4,
    IS_IN_VEHICLE = 0xE2DA35F466854298, IS_SCREEN_FADED_OUT = 0x20D007B80AB8D37F,
    MINIMAP_OVERRIDE = 0xA1EA197B49682366, IS_ENTITY_DEAD = 0x18AFB44582A4E077, GET_PLAYER_PED = 0x2DFE46C8D8A0DAA1, DOES_ENTITY_EXIST = 0xD1F0E9882BD42914,
    SET_PED_DENSITY_MULTIPLIER_THIS_FRAME = 0x20E10293D13ADD21, SET_SCENARIO_PED_DENSITY_MULTIPLIER_THIS_FRAME = 0x5E3FC76785AA9EBC,  // the densities of the street's life, a frame each (the test "nospawn", build 87)
    SET_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME = 0x03D84ECC9F9C8B14, SET_RANDOM_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME = 0x6F1E15F3E06E2BBB, SET_PARKED_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME = 0xC729E2B501205689,
    // from Script Hook VI's native list as ViceHook carries it (CC BY 4.0), used as ViceHook's source does
    DELETE_OBJECT = 0x78DD3D9C6CE6EBD9, IS_MISSION_ENTITY = 0xB24B442EEC7E6F09, GET_ENTITY_SCRIPT = 0x5B4D4934A2E49B9E,
    IS_ENTITY_ON_SCREEN = 0x272487E09EC3EA2A, IS_ENTITY_OCCLUDED = 0x7B9BA9DBEBFE7717,
    HASH_OF_THREAD = 0xCA4D7C2F8DB34762, CURRENT_PED_WEAPON = 0x465FE2ABC5781BB4, WEAPON_OBJECT_OF_PED = 0x4BFA2EE339598764,
    IS_PED_CURRENT_WEAPON_HOLSTERED = 0x272EFAD142263DCA,  // (ped): its core reads bit 3 of the weapon component's byte +0x11C8 (game+0x4AA7F40)
    SET_CURRENT_PED_WEAPON = 0xAB6883F352096D4D, HAS_PED_GOT_WEAPON = 0x770BD74372134FD0,
    // not asked: it hangs the game with people in the street (recorder.cpp)
    FORCE_PED_AI_AND_ANIM = 0xEDB7D5E5DDF7BC7F,
    GET_PLAYER_INDEX = 0x26A8372BB81C7A4F, IS_PLAYER_PLAYING = 0x93551A734004CA67,
    GET_ENTITY_MODEL = 0x6DEF2C9A2589560C, GET_ENTITY_ALPHA = 0xB050D415E44AFE9D, NUMBER_OF_VEHICLE_DOORS = 0x187C68171888220C, VEHICLE_DOOR_FULLY_OPEN = 0xC3856EF8851E6EEB,
    IS_FROZEN = 0xA848BFF0F7C2B682, GAME_PAUSED = 0xD74E21B50513F772,
    VEHICLE_DOOR_BROKEN = 0xFD52CBFD168644A9, SET_VEHICLE_DOOR_OPEN = 0x5B98DBEDAAF31C6D, VEHICLE_DOORS_SHUT = 0xA4EE0DA55B00329B,
    SET_VEHICLE_DOOR_CONTROL = 0x457EB1302A80EF14, SET_VEHICLE_DOOR_SHUT = 0xE02F15F695C3DB46,
    GET_VEHICLE_DOOR_ANGLE_RATIO = 0x098A5D55219FEBD4,  // (vehicle, door) how far open it is 0..1, as Vice Editor's nat::doorAngle reads it back (build 111, T2)
    // a vehicle's condition (task 7): the set Vice Editor reads with (its nat.h, the same openrage natives); a window already not
    // intact when a car is first seen is missing or rolled down, not broken (an undamaged car read 0x3C there)
    WINDOW_INTACT = 0xC1FA4ED3F186EF59, SMASH_WINDOW = 0x6E20D1C36CF323AE, REMOVE_WINDOW = 0xEA0D220E8BA0EA5D,  // (vehicle, window 0..7)
    TYRE_BURST = 0x0522993D57192214, BURST_TYRE = 0x7EBEF0D1E7E88C8D,  // (vehicle, wheel 0..7, false); the burst takes a speed to fix at
    BREAK_DOOR = 0x5E39287F699930DF,  // (vehicle, door, true): the door off for good
    DIRT_GET = 0x08DEC77710F86AAA, DIRT_SET = 0x116EA2F58A73CB9F,  // (vehicle) its dirt level 0..1
    VEHICLE_FIXED = 0x562E51A9867EED7D,  // (vehicle): repaired whole — the way back is undone when the clip is sought back
    SIREN_ON = 0x2BD8340A7E0612F6, SET_SIREN = 0xBF8DB1700AE93DC1,
    SIREN_SET_NAMED = 0x1B9107B9A2DDFF65,  // build 111: ViceHook's named SET_VEHICLE_SIREN (@0x4A94780); the add-on uses it. Our SET_SIREN above is on 0x4A94660 (unnamed) — semantics to verify in game
    SIREN_MUTED = 0xA8F21F3C1960BF50, VEHICLE_NO_DRIVER = 0x4691430DE010F97C, VEHICLE_ENGINE = 0x3465D18749B305EB,  // build 111 (sirens): mute the sound, no driver, engine on/off
    // the vehicle's own damage state (task 7, build 104): the hashes ViceHook's dictionary verifies (data/natives-1794606036.json,
    // their RVAs in the damage component 0x2B78C.. and the vehicle component 0x4A8..)
    VI_GET_VEHICLE_DAMAGE = 0xC26C7E69CF94CBB1, VI_GET_VEHICLE_CONDITION = 0x1721E2C44D50D142,  // (vehicle[, false]) the whole damage and the condition, each 0..1
    VI_GET_VEHICLE_DEFORMATION_LEVEL = 0x67DBA2EBEC606795,  // (vehicle) the average of its dent records; read-only — no setter is known
    VI_GET_VEHICLE_PART_DAMAGE_RATIO = 0x5D3957FD8E8CFC2D,  // (vehicle, part id) its damage 0..1 — the one the recording keeps per part
    VI_GET_VEHICLE_PART_DAMAGE = 0x3AF90116C7183177,  // (vehicle, part id) the part's damage in points, not a share
    GET_VEHICLE_BODY_HEALTH = 0x81CC3E91BDEEC47A, GET_VEHICLE_ENGINE_HEALTH = 0xBC4DDF7E6F240053,  // (vehicle) what the setters below set; read as numbers and put back as numbers, whatever the scale is
    VI_GET_VEHICLE_PARTS_OF_TYPE = 0x6E0B2C1768B0DA7B, VI_GET_VEHICLE_PART_ID_FROM_NAME = 0x282FA1C2890CEA5F,  // (vehicle, name/type hash, out): a vehicle's parts are known by the game under names — what answers of kPartWords is kept and asked of again (session of 30.12: the indices 0..7 are not part ids, which is why every part probe answered nothing)
    VI_SET_VEHICLE_PART_DAMAGE = 0x7D6D6C67FD875D32,  // (vehicle, part id, amount, byMax, addSet, entity, int): the last two are unnamed in ViceHook's dictionary — put on playback only behind the parts flag, after "probehurt" has said in game that the call takes them
    // what a person wears (look.cpp; the working names are ViceHook's)
    OUTFIT_MAKE = 0xF3C87E2F9F2FF6B1, OUTFIT_COPY_PED = 0xB50C7619AE6B8700, OUTFIT_LOOK = 0xAFA09F8BEEEE7FB7, OUTFIT_LOADED = 0xFCB8DFE9665755DB,
    OUTFIT_WEAR = 0x33E80177B03DA5B6, OUTFIT_RELEASE = 0x8D7FC24751107432,
    ADD_EXPLOSION = 0x6256DACF8290A709, EXPLODE_VEHICLE = 0x13A896288A231261, IS_VEHICLE_DRIVEABLE = 0xF09D8C864792D64E,
    SET_VEHICLE_BODY_HEALTH = 0x0D73985FAA33551B, SET_VEHICLE_ENGINE_HEALTH = 0x74B9AB107423A466, SET_ENTITY_VELOCITY = 0x91692E90E3664484,
    SET_PED_INTO_VEHICLE = 0x61E3F9C208A4F29D, WARP_PED_OUT_OF_VEHICLE = 0x44C88ED01F49E127,  // seat -1 driver, n passenger, -2 the first free
    IS_PED_IN_ANY_VEHICLE = 0xE2DA35F466854298, IS_PED_IN_VEHICLE = 0xD86446245C11B5F8, GET_SEAT_PED_IS_USING = 0xDDD5FF1AB18934A8,
    GET_VEHICLE_PED_IS_USING = 0xE5D157829F6B52FE,
    IS_PED_DEAD_OR_DYING = 0x7736AFC7CCE82124, IS_PED_RAGDOLL = 0xA7E3A4AAB81B1688, IS_PED_STILL = 0x1070FE7F53D6DAC1, IS_PED_WALKING = 0xD464F8E521B3E7B4,
    IS_PED_RUNNING = 0xE890D75D3AD79003, IS_PED_SPRINTING = 0xD3F03E97A81BA832, GET_ENTITY_SPEED = 0x5ACC207E04945AEF,
    CLEAR_AREA = 0x15882A4EC477D569,  // (place, radius, flags): flag 8 the ambient vehicles of the sphere (the player's, missions' and ours kept)
    CLEAR_PED_BLOOD = 0x5A5BA7E8701DD98A,  // CLEAR_PED_ENV_DIRT 0x597BAD5A9A7A26AA is not asked: its core writes through a component it never looks for
    // particle effects (ptx.cpp): unnamed in the lists; what they take was read off their handlers (research\ptfx.md): the turn in radians,
    // the last int a seed. An effect is looked up by its name in the assets that are loaded, so the asset is asked for first and named
    // before each start (that naming lasts one start)
    PTF_ASSET_REQUEST = 0x43F2B1700D4DCAC4, PTF_ASSET_LOADED = 0x6EC70A299A448D0D, PTF_ASSET_RELEASE = 0x61E37E5D0DF7997D,
    PTF_USE_ASSET = 0x3DCB22ED5EF24F80,
    PTF_AT_PLACE = 0xAEF262DAD70A4BA1,         // (name, place, turn, scale, invert x, y, z, 0, seed): one that ends by itself, nothing comes back
    PTF_AT_PLACE_KEYED = 0x98DF1D7AC33CD18C,   // the same for the other family (the engine's own keyed rules): a handle comes back, to let it go by
    PTF_REMOVE = 0x863676D6BA6A670A,           // (handle, false)
    PTF_EXISTS = 0x9E1770D5622A500A,           // (handle): the game still has it
    FX_ON_ENTITY = 0x5841BD5608DDAE5Full,      // (effect, entity, local offset, turn radians, scale, flags, seed)
    FX_STOP = 0xF774ECC4DD68F0C5,              // (handle, false)
    FX_EVOLVE = 0x4F05327FC98B0C76,            // (handle, named parameter, value, false)
    FX_OFFSETS = 0x36B017C42C5B56A0,           // (handle, local offset, turn radians)
    GROUND_MATERIAL = 0x004F7197441A49C1,      // (place, flags..., ground z, material hash, flags)
    BONE_BY_NAME = 0x3893EDB145357016,         // (entity, name hash)
    ENTITY_BONE_POSITION = 0xCB97E35A7D305AF1, // (entity, bone index)
    // what a thing is to the population (Kerosene's research, read in game): 1 to 5 the random kinds of the street, 7 a mission's;
    // IS_ENTITY_A_MISSION_ENTITY is true of ordinary traffic in this game
    ENTITY_POPULATION_TYPE = 0x492847A4521D779D,
    NO_VEHICLE_RANGE = 0xFA3FF61B2CBDA50C,     // (float) new ambient vehicles are made within this range: 0, while the editor is open
    RANDOM_TRAINS = 0x817D5675EEA93911,        // (bool), back on when the editor closes
    RANDOM_BOATS = 0xB1C924780BB2BB92,         // (bool), the same
    SET_ENTITY_LOD_DIST = 0x58378840A04BF80F,  // (entity, int): how far it is drawn in full detail (an experiment for faces and weapons in hands)
    GIVE_WEAPON_COLLECTION = 0x338DA2FB7665FB50,  // (ped, collection, type): the game's weapon sets, synchronously; asked with one weapon's hash for the collection
    ENTITY_COORDS_NO_OFFSET = 0x53E25C7ADC65CCAE;  // (entity, place, x on, y on, z on, 0): the game's own placing, which carries what is seated in a vehicle along
}
