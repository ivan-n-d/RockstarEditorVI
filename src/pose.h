// Body poses: read from and written into the animation frame the game poses a skeleton from.
#pragma once
#include "common.h"
#include "lod.h"

namespace pose {
enum : uint8_t { kNone = 0, kDefault = 1, kValue = 2 };  // what a bone's channel holds
struct Bone { Quat q; V3 p; uint8_t qs = 0, ps = 0; };
struct Layout {  // bones per group: how bone indexes of one skeleton map to another
    std::vector<uint16_t> groups;
    std::vector<uint64_t> ids;  // per group: the address of its bone data when recorded, which tells a garment from another of the same size; empty in clips before format 5
    std::vector<uint32_t> hashes;  // per bone, in order: the hash of its name; empty in clips before format 11. Tells a stand-in's garment from
                                     // another of the same size in another run of the game, where the addresses say nothing
    std::vector<uint8_t> taken;  // a bit a bone: its turn in this recording was taken from the skeleton as it stood a frame late (the bones of the hands the frame
                                 // has no channel for: pose.cpp); empty in clips before format 13. Written to a stand-in only with the test "hands"
    uint32_t bones = 0;
    bool operator==(const Layout& o) const { return groups == o.groups; }
};
inline bool takenFrom(const Layout& L, uint32_t bone) { return bone < L.bones && L.taken.size() == (size_t)((L.bones + 7) / 8) && (L.taken[bone >> 3] >> (bone & 7) & 1) != 0; }
struct Frame { Layout layout; std::vector<Bone> bones; };
// A hole of the capture: the root of a key (the origin's place with the root bone's place in the pose) lower by depth than in both the
// keys next to it. The engine changes the origin of a body a frame before its pose follows (a ragdoll's first frame), and once in a
// while the frame holds a pose that does not go with the origin for one key: in both the body is under the ground for that key.
inline bool holeKey(float rootBefore, float rootThere, float rootAfter, float depth = 0.3f) { return rootThere < rootBefore - depth && rootThere < rootAfter - depth; }

// A recorded pose track: per layout a reference pose, then per key only the bones that differ from it. A body changes
// its layout when it takes something in hand or loses a hat: such frames go on in the same track, in a second layout.
struct Track {
    static constexpr size_t kMostLayouts = 16;
    std::vector<Layout> layouts;          // the layouts met, in order
    std::vector<std::vector<Bone>> refs;  // each layout's reference pose: its first frame
    std::vector<uint8_t> seg;             // per key: which of them
    std::vector<float> times;
    std::vector<uint64_t> offsets;
    std::vector<uint8_t> data;
    void add(float t, const Frame& f);
    void erase(size_t k);  // a key taken out (a pose that did not go with its place: the recorder, and the load of a clip): the others are as they were
    bool sample(float t, std::vector<Bone>& out, Layout* layout = nullptr) const;  // interpolated; and in which layout
    bool read(size_t k, std::vector<Bone>& out) const { if (k >= times.size()) return false; decode(k, out); return true; }  // one key as it is, not interpolated (the repairs of a clip at its load)
    uint32_t owned(size_t k) const;  // how many of a key's bones have a turn of their own: a value kept in the key, or the reference pose's (not "unset", not "none"); repairQuiet, clip.cpp
    struct Change { uint32_t bone; bool place; Bone v; };  // a bone's turn (place false) or its place given a value of its own
    bool rekey(size_t k, const std::vector<Change>& put);  // a key with some of its channels set so: built anew, the others are as they were
    uint32_t misses = 0;  // frames not added: kMostLayouts layouts met already; not saved
    size_t bytes() const;
    uint32_t bones() const { return layouts.empty() ? 0 : layouts[0].bones; }  // of the first layout
private:
    void decode(size_t i, std::vector<Bone>& out) const;
};

// Which group of the recording each group of a skeleton is: the body's own (the first) by index, -1 for a garment the
// recording has no counterpart for. A garment that the recording knows by its bone data's address (ids) goes by that
// and by nothing else; one it knows only by its size goes by size, in order, the most bones matched.
void mapGroups(uint32_t n, const uint32_t* groups, const uint64_t* ids, const Layout& L, int32_t* to, bool dressed = false, const uint32_t* names = nullptr);

bool install();  // hooks the pose routine and the cloth job
void trace(float seconds);  // the dev command "ptrace": for that long counts what evaluates and copies the bones of the bodies held, and logs it
extern std::atomic<uint32_t> calls, captured, replayed;  // counters for the log
extern std::atomic<uint32_t> earlyBy;     // how often the recording went into a pose frame before the copies were made out of it
extern std::atomic<int> earlyOn;          // earlyc: 1 the commit at the pose job (the default), 2 before the copies too (the test), 0 off
extern std::atomic<uint32_t> askedUpdate;      // lod.cpp: the asks to update a body's animation since the count began
extern std::atomic<uint32_t> g_badBones;       // passes whose skeleton held a value that is no number or too large
extern std::atomic<uint32_t> animLodFixed;     // the detail of an animation object set back to 0 (lod.cpp)
void farLet();                                 // scene.cpp, for each person on stage let to the engine's own detail (jslots says and resets)
// What was seen of the bones of a body's hands at the captures of a recording (pose.cpp): the log of a recording
struct HandStat {
    uint32_t looks = 0;        // captures that looked
    uint32_t bones = 0;        // looks at a bone of the hands the frame had no channel for
    uint32_t none = 0, shared = 0, marker = 0;  // ... its channel: none, one shared with other bones, one with the "unset" marker
    uint32_t other = 0;        // ... its entry in the skeleton turned more than 5 degrees from the model's rest
    float otherMax = 0.f;
    uint32_t moved = 0;        // ... its entry turned more than 3 degrees since the capture before
    float movedMax = 0.f;
    uint32_t taken = 0;        // ... taken from the skeleton (the test "hands")
    uint32_t later = 0, laterBones = 0;  // other evaluations of the same skeleton after a capture, and the bones of the hands they had a channel for
};
HandStat handStat(int slot);
int animDetail(int slot);                   // the detail the body's animation object goes by (0 best, 3 far), -1 when no pose job of it was seen
uintptr_t bodyOf(int slot);                   // the record of the body a job of the slot's names itself by, 0 when none
void countBegin();                            // the count of the passes per body begins (jtrace <n>, jslots)
void jslotsStatus();                          // the dev command "jslots"
void rateStatus();                            // the dev command "jrate"
void onClothJob(uintptr_t job);               // face.cpp's cloth-job detour calls it (task 18, Vice Editor's feedCloth): the recording into the cloth frame, for the test acloth
void jerkBegin(uintptr_t skel, double seconds);  // the dev command "jjerk": the body looked at, and for how long
bool jerkOn();                               // jjerk goes on
uint32_t jerkSaid();                         // jjerk: how many writes were said
bool replaying(int slot);                    // the slot replays now (jjerk's line)
struct Diff {  // the skeleton of a body against the recording (jcatch; what a capture does not hold)
    uint32_t compared = 0;      // bones with a recorded value
    uint32_t boneP = 0;         // the bone farthest by place
    float dp = 0;               // metres
    uint32_t boneQ = 0;         // the bone most turned
    float dq = 0;               // degrees
    float rootOff = 0;          // the root's place against the first sample's, metres
    bool rootHas = false;       // the root has a recorded place
    float root[7] = {};         // the root's turn and place as the skeleton has them
    uint32_t top[4] = {};       // the four bones farthest by place
    float topD[4] = {};
    uint32_t offN = 0;          // the bones off: moved more than 5 cm or turned more than 20 degrees
    uint32_t off[24] = {};      // the first twenty-four of them, with their place (-1: none) and their turn (-1: none)
    float offP[24] = {}, offQ[24] = {};
};
bool snapshot(uintptr_t st);               // jcatch: a copy of the local transforms of a skeleton's entries, and of its table; read on the tick thread
bool deviation(int slot, const std::vector<Bone>* before, Diff& d);  // jcatch: the snapshot against the slot's sample (and the sample of the tick before, if given)
void skeletonDump(uintptr_t st);               // the dev command "skel": the bones of a skeleton, their parents, the hash of each name
uint32_t bonesOf(int slot);                  // all the bones of a slot's skeleton, 0 when none
bool afterCapture(int slot, const Frame& f, Diff& d);  // a recording: the frame just captured against its skeleton as it stands at the tick (what the capture does not hold)
extern std::atomic<bool> poseRest;         // the test prest: the routine's write puts the rest pose where the recording has nothing
extern std::atomic<int> earlyUnset;      // the test eraw: 2 what the engine has (the default); 1 the rest pose; 0 the "unset" marker
extern std::atomic<int> g_jtrace;        // the dev command "jtrace": job lines still to be logged
// jsync, jstack, jconv (the dev commands): the timeline of one body (scene.cpp begins it with syncBegin, and logs its ticks
// while syncIs says so), the ways up from the engine's asking where the bones of a body are, and of the conversion job
void syncBegin(int slot, double seconds);
bool syncOn();
bool syncIs(int slot);
int syncSlot();
uint32_t frameNo();                // the engine's counter of frames
uint32_t sampleOf(int slot);       // which sample of the recording the slot holds
void stackArm(uint32_t takes);     // jstack
void convArm(uint32_t takes);      // jconv
extern std::atomic<uint32_t> g_jobs[16];  // counted since the command, see jtraceStatus
void jtraceStatus();                     // the dev command "jtrace" without a number

// Slots, by tick thread. A slot follows one skeleton.
constexpr int kSlots = 240;  // bodies held at once; face.cpp mirrors these slots one for one (task 2а)
int acquire();
void release(int slot);
void setSkeleton(int slot, uintptr_t state);
void setDressed(int slot, bool on);  // the body wears the recording's clothes, or is the one recorded (see mapGroups)
void requestCapture(int slot);
bool takeCapture(int slot, Frame& out);               // true once the requested pose has come
void setReplay(int slot, const Layout& layout, std::vector<Bone>& bones, float at = -1.f, const Quat* tilt = nullptr);  // swaps bones in, and notes the clip time of the sample; `tilt`: the turn to give the bones that hang off the entity (the test "tilt", build 87)
void clearReplay(int slot);
}  // namespace pose
