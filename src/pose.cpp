// The game poses every skeleton in one routine, eval_pose(state, frame, records), on worker threads. Each bone's
// record names the channels of `frame` (float4s) holding its local position and rotation. Recording reads those
// channels; playback writes the recorded values into them just before the routine runs, so the game itself computes
// the body, skin and attachments from the recorded pose. (Layout: VISE's skeleton-pose notes, checked in the exe.)
#include "pose.h"
#include "game.h"
#include "sites.h"
#include "face.h"
#include "MinHook.h"

namespace pose {
std::atomic<uint32_t> calls, captured, replayed;
std::atomic<uint32_t> earlyBy{0};
std::atomic<uintptr_t> jerkSkel{0};            // jjerk: the skeleton of the body looked at
std::atomic<double> jerkUntil{0};             // jjerk: until when
std::atomic<uint32_t> jerkWrites{0};          // jjerk: the writes said
std::atomic<uint32_t> askedUpdate{0};  // lod.cpp: the asks to update a body's animation made since the count began (jrate)

constexpr uint32_t kMostGroups = 56;
struct Slot {
    std::atomic<uintptr_t> state{0};
    std::atomic<bool> used{false}, want{false}, done{false}, replay{false};
    SRWLOCK lock = SRWLOCK_INIT;
    Frame frame;  // captured, or to replay
    // replay: which group of the recording each group of this skeleton is (made by setReplay, read by the hook)
    uint32_t groups = 0;
    uint32_t pg[kMostGroups] = {};
    uint64_t pid[kMostGroups] = {};  // and the address of each one's bone data
    std::atomic<uintptr_t> arr{0};  // where its bones are, and how many
    uint32_t bones = 0;
    std::atomic<uintptr_t> frameAddr{0};  // the frame the engine poses this skeleton from: its other evaluations of these bones read the same one
    std::atomic<uintptr_t> owner{0};       // the body's record a job names itself by (the pointer its timing goes to, less 0xB0)
    // The body's pose job as it last ran (its hook writes, the copy job's reads): the frame and the channel table it holds are
    // exact for each other, so they go as a pair behind a count
    std::atomic<uint32_t> jobSeq{0};
    std::atomic<uintptr_t> jobFrame{0}, jobRec{0}, jobSt{0};
    std::atomic<uint32_t> jobBytes{0};       // the bytes of the frame that table is for
    std::atomic<uint32_t> poses{0};         // the body's pose jobs since the count began (jslots)
    std::atomic<uint8_t> animLod{0};        // the detail its animation object goes by (its record is the body's less 0x38, the byte at +0x10)
    std::atomic<float> hz{0};               // its pose jobs a second (jslots)
    double stamps[256] = {};               // when its pose jobs ran, the last 256 (jrate: how often, how even)
    std::atomic<uint32_t> stampN{0};       // how many were taken in all
    std::atomic<uint32_t> sampleSeq{0};    // jsync: which sample of the recording the slot holds
    std::atomic<float> clipAt{-1.f};       // jsync: the clip time of that sample
    std::atomic<uint32_t> sites[4]{};      // its evaluations of the pose routine by the call of the engine: the pose job, 4DA5670, 2BB4390, 329710
    // The pass of the body (the job trace, 2026-12-23: 7109 passes of 31 bodies): a whole copy fills the pose frame from one
    // buffer of the body (7048), one or two whole copies are made out of the frame into buffers of the body (7047 and 6506), the
    // pose job poses the frame, and a part of it is copied out again. The copies out of the frame are made before the pose job,
    // so they never held what the mod writes inside it.
    SRWLOCK jobLock = SRWLOCK_INIT;       // what is below: written by the hooks of the jobs, on several threads
    struct Whole { uintptr_t dst, src; uint32_t size; int role; };
    Whole ring[8] = {};                   // the whole copies of the pass going on and what the hook made of each; emptied at the pose job
    uint32_t ringN = 0;
    uintptr_t fromBuffer = 0;             // the body's buffer its pose frame was filled from the pass before (the engine changes it at times)
    uintptr_t passFill = 0;               // the pose frame of the pass going on as its fill named it; 0 once its pose job is done
    int32_t to[kMostGroups] = {};
    // The test "tilt" (build 87): the engine keeps a stand-in on foot upright (jsync: the recording's up 22 degrees off the vertical, the
    // body's 0.00), so the turn of a lying body's matrix is lost. The turn the engine took off since the tick before is given to the bones
    // that hang straight off the entity (their parent is none)
    Quat tilt{0, 0, 0, 1};
    bool turned = false;
    bool rootsSaid = false;             // the bones without a parent said of once a slot, the first time a turn is given
    std::vector<uint32_t> roots;
    std::vector<uint32_t> names;  // the hash of each bone's name in the skeleton the slot follows, in order (mapSkeleton), to pair its garments by
    std::vector<uint16_t> hashGroups;  // the groups the names below were taken for
    std::vector<uint32_t> hashOf;        // the hash of each bone's name of the layout last captured
    // The bones of the hands (the body's own group): from the hand's bone to the neck's on the left, as many on the right, by the names; -1 where not found
    int32_t handL[2] = {-1, -1}, handR[2] = {-1, -1};
    std::vector<uint8_t> taken;   // a bit a bone: taken from the skeleton at this recording (the layout's `taken`)
    std::vector<Quat> handPrev;  // what the entries of those bones held at the capture before (the measure)
    bool handPrevHas = false;
    // The measure of them at a capture (said by the recorder at the end of a recording): looks; bones without a channel and what their channel is;
    // other than the model rests in the skeleton's entry, and moved since the key before; taken from the skeleton (the test "hands"); evaluations of
    // the same skeleton after the capture that had a channel for them
    uint32_t handLooks = 0, handBones = 0, handNone = 0, handShared = 0, handMarker = 0, handOther = 0, handMoved = 0, handTaken = 0, handLater = 0, handLaterBones = 0;
    float handOtherMax = 0.f, handMovedMax = 0.f;
    bool dressed = false;  // the body wears what the recording's did (look.cpp), or is the one recorded: then its garments go by size
    bool dressTold = false; // the log told the map made for it once dressed
    Layout told;  // the layout its groups were last logged against
};
static Slot g_slots[kSlots];  // kSlots from pose.h (face.cpp mirrors the slots)
static std::atomic<int> g_top{0};

using EvalPose = void (*)(uintptr_t, uint8_t*, const uint16_t*);
static EvalPose g_orig;

struct Skel {
    uint32_t groups, bones, posed;
    const int16_t* slots;
};
static bool skel(uintptr_t st, Skel& s) {
    s.groups = game::rd<uint32_t>(st + 0x14);
    s.posed = game::rd<uint32_t>(st + 0x1D8);
    uintptr_t arr = game::rd<uintptr_t>(st);
    if (!arr || s.groups == 0 || s.groups > 54 || s.posed > 8192) return false;
    s.bones = 0;
    for (uint32_t g = 0; g < s.groups; g++) s.bones += game::rd<uint16_t>(game::rd<uintptr_t>(st + 0x18 + 8 * g) + 0x6C);
    s.slots = (const int16_t*)(arr + (uintptr_t)s.posed * 0x60 + 0x30);
    return s.bones > 0 && s.bones <= 8192;
}

// How many posed bones read each channel: one written for several bones would turn them all.
struct Uses {
    uint32_t epoch = 0;
    std::vector<uint32_t> mark = std::vector<uint32_t>(0x8000);  // epoch << 1 | shared
    void start() { if (++epoch >= 0x7FFFFFF0) { epoch = 1; std::fill(mark.begin(), mark.end(), 0); } }
    void add(uint16_t c) { uint32_t& m = mark[c & 0x7FFF]; m = (m >> 1) == epoch ? m | 1 : epoch << 1; }
    bool shared(uint16_t c) const { return mark[c & 0x7FFF] & 1; }
};
static void countUses(const Skel& s, const uint16_t* rec, Uses& u) {
    u.start();
    for (uint32_t b = 0; b < s.bones; b++)
        if (s.slots[b] != -1) {
            if (!(rec[b * 6] & 0x8000)) u.add(rec[b * 6]);
            if (!(rec[b * 6 + 1] & 0x8000)) u.add(rec[b * 6 + 1]);
        }
}
static bool isDefault(const float* c) {
    const uint32_t* u = (const uint32_t*)c;
    return (u[0] & u[1] & u[2] & u[3]) == 0xFFFFFFFF;
}

static const float* boneRecord(uintptr_t st, uint32_t bone);
static float turnOf(const Quat& a, const Quat& b);
// ---- the bones of the hands at the capture -------------------------------------------------------------------------------
// In a skeleton of few bones (90 to 145: most of the street) the hand has one bone of the fingers and its helpers, and the frame the pose
// routine is given has no channel for them: none was ever captured, and a stand-in's hand is as the model rests ("the palms are not
// animated, like a doll's", the user, 2026-12-24). In a body of 560 bones every finger has its channel. Whether the engine poses those
// bones after the routine, so that the skeleton's entries hold more than the frame, is measured at every capture of a recording, and with
// the test "hands" they are taken from there: the bones of the hands, from the hand's bone to the neck's, as many on the right; the
// entry's turn as it stands when the routine is called (what the frame before left), a frame late.
static void handRanges(Slot& sl, const uint32_t* h, uint32_t n) {
    sl.handL[0] = sl.handL[1] = sl.handR[0] = sl.handR[1] = -1;
    int lh = -1, rh = -1, nk = -1;
    if (!h) return;
    for (uint32_t b = 0; b < n; b++) {
        if (h[b] == 0xA49BBD43u) lh = (int)b;                     // SKEL_L_Hand
        else if (h[b] == 0xB35ABA83u) rh = (int)b;                // SKEL_R_Hand
        else if (h[b] == 0x5F057D66u && nk < 0) nk = (int)b;      // SKEL_Neck1
    }
    if (lh < 0 || rh < 0) return;
    int span = 12;  // a hand's bones as the smallest skeletons have them: the hand, IK, PH, a finger and its helpers
    if (nk > lh && nk < rh && nk - lh <= 128) span = nk - lh;  // from the hand to the neck: the fingers and what belongs to them
    if (lh + span <= (int)n) { sl.handL[0] = lh; sl.handL[1] = lh + span; }
    if (rh + span <= (int)n) { sl.handR[0] = rh; sl.handR[1] = rh + span; }
}
static bool inHand(const Slot& sl, uint32_t b) {
    return (sl.handL[0] >= 0 && b >= (uint32_t)sl.handL[0] && b < (uint32_t)sl.handL[1]) || (sl.handR[0] >= 0 && b >= (uint32_t)sl.handR[0] && b < (uint32_t)sl.handR[1]);
}
static bool handQuat(const float* e, Quat& q) {  // the turn of an entry, looked at for being one
    for (int k = 0; k < 4; k++) if (!std::isfinite(e[k])) return false;
    float n2 = e[0] * e[0] + e[1] * e[1] + e[2] * e[2] + e[3] * e[3];
    if (!(n2 > 0.25f && n2 < 4.f)) return false;
    q = normalize(Quat{e[0], e[1], e[2], e[3]});
    return std::isfinite(q.w);
}
// The taking, and the measure with the diagnostics: every capture of a recording since build 83 (seen in the log of 2026-12-24: the bones
// are posed in the skeleton other than the model rests, up to 45 and 121 degrees, and they move). They are written to a stand-in only with
// the test "hands" (write).
static void handTake(Slot& sl, Frame& f, uint32_t bone, const Quat& q) {
    if ((size_t)((bone >> 3) + 1) > sl.taken.size()) sl.taken.resize((size_t)((bone >> 3) + 1), 0);
    sl.taken[bone >> 3] |= (uint8_t)(1 << (bone & 7));
    f.bones[bone].q = q;
    f.bones[bone].qs = kValue;
    f.layout.taken = sl.taken;
}
static void handLook(Slot& sl, uintptr_t st, const Skel& s, const uint16_t* rec, const Uses& u, Frame& f) {
    if (sl.handL[0] < 0 && sl.handR[0] < 0) return;
    uintptr_t arr = game::rd<uintptr_t>(st);
    if (!arr) return;
    if (sl.handPrev.size() != s.bones) { sl.handPrev.assign(s.bones, Quat{}); sl.handPrevHas = false; }
    sl.handLooks++;
    for (int side = 0; side < 2; side++) {
        int32_t from = side ? sl.handR[0] : sl.handL[0], to = side ? sl.handR[1] : sl.handL[1];
        for (int32_t i = std::max(0, from); i < to && i < (int32_t)s.bones && i < (int32_t)f.bones.size(); i++) {
            Bone& o = f.bones[i];
            if (o.qs == kValue || s.slots[i] < 0) continue;  // a channel of its own in this frame, or not posed
            sl.handBones++;
            uint16_t qc = rec[i * 6 + 1];
            if (qc & 0x8000) sl.handNone++;
            else if (u.shared(qc)) sl.handShared++;
            else sl.handMarker++;
            Quat q, rq;
            float e[4], rest[4];
            if (!game::safeRead((const void*)(arr + (uintptr_t)(uint16_t)s.slots[i] * 0x30), e, 16) || !handQuat(e, q)) continue;
            const float* r = boneRecord(st, i);
            if (r && game::safeRead((const void*)r, rest, 16) && handQuat(rest, rq)) {
                float turn = turnOf(q, rq);
                if (turn > 5.f) { sl.handOther++; if (turn > sl.handOtherMax) sl.handOtherMax = turn; }
            }
            if (sl.handPrevHas) {
                float moved = turnOf(q, sl.handPrev[i]);
                if (moved > 3.f) { sl.handMoved++; if (moved > sl.handMovedMax) sl.handMovedMax = moved; }
            }
            sl.handPrev[i] = q;
            handTake(sl, f, (uint32_t)i, q);
            sl.handTaken++;
        }
    }
    sl.handPrevHas = true;
}
// With the test "hands": the bones of the hands the capture had no channel for, from another evaluation of the same skeleton in that
// frame which has them (the job of the expressions among them): the frame's own values, not a frame late
static uint32_t handFill(Slot& sl, const Skel& s, const uint16_t* rec, Uses& u, uint8_t* frame) {
    uint32_t n = 0;
    Frame& f = sl.frame;
    const float* fr = (const float*)frame;
    for (int side = 0; side < 2; side++) {
        int32_t from = side ? sl.handR[0] : sl.handL[0], to = side ? sl.handR[1] : sl.handL[1];
        for (int32_t i = std::max(0, from); i < to && i < (int32_t)s.bones && i < (int32_t)f.bones.size(); i++) {
            Bone& o = f.bones[i];
            uint16_t qc = rec[i * 6 + 1];
            if (o.qs == kValue || s.slots[i] < 0 || (qc & 0x8000) || u.shared(qc)) continue;
            const float* c = fr + qc;
            Quat q;
            if (isDefault(c) || !handQuat(c, q)) continue;
            handTake(sl, f, (uint32_t)i, q);
            n++;
        }
    }
    return n;
}
static void capture(Slot& sl, uintptr_t st, uint8_t* frame, const uint16_t* rec, Uses& u) {
    Skel s;
    if (!skel(st, s)) return;
    countUses(s, rec, u);
    Frame& f = sl.frame;
    f.layout.groups.resize(s.groups);
    f.layout.ids.resize(s.groups);
    for (uint32_t g = 0; g < s.groups; g++) {
        uintptr_t part = game::rd<uintptr_t>(st + 0x18 + 8 * g);
        f.layout.groups[g] = game::rd<uint16_t>(part + 0x6C);
        f.layout.ids[g] = part;  // which garment: another one of the same size has other bone data
    }
    f.layout.bones = s.bones;
    if (sl.hashGroups != f.layout.groups || sl.hashOf.size() != s.bones) {  // the names of the bones, once a layout: read again only when the groups change
        sl.hashGroups = f.layout.groups;
        sl.hashOf.assign(s.bones, 0);
        for (uint32_t b = 0; b < s.bones; b++) {
            const float* r = boneRecord(st, b);
            if (r) game::safeRead((const void*)((uintptr_t)r + 0x1C), &sl.hashOf[b], 4);
        }
        handRanges(sl, sl.hashOf.data(), s.bones);
        if (sl.taken.size() != (size_t)((s.bones + 7) / 8)) sl.taken.assign((size_t)((s.bones + 7) / 8), 0);  // a bit a bone of this skeleton: another count of bones, another set
    }
    f.layout.hashes = sl.hashOf;
    f.bones.assign(s.bones, Bone{});
    const float* fr = (const float*)frame;
    for (uint32_t b = 0; b < s.bones; b++) {
        if (s.slots[b] == -1) continue;
        uint16_t pc = rec[b * 6], qc = rec[b * 6 + 1];
        Bone& o = f.bones[b];
        if (!(qc & 0x8000) && !u.shared(qc)) {
            const float* c = fr + qc;
            if (isDefault(c)) o.qs = kDefault;
            else if (std::isfinite(c[0]) && std::isfinite(c[1]) && std::isfinite(c[2]) && std::isfinite(c[3])) { o.q = normalize(Quat{c[0], c[1], c[2], c[3]}); o.qs = kValue; }
        }
        if (!(pc & 0x8000) && !u.shared(pc)) {
            const float* c = fr + pc;
            if (isDefault(c)) o.ps = kDefault;
            else if (std::isfinite(c[0]) && std::isfinite(c[1]) && std::isfinite(c[2])) { o.p = {c[0], c[1], c[2]}; o.ps = kValue; }
        }
    }
    handLook(sl, st, s, rec, u, f);
}

// Which group of the recording each group of a skeleton is. The body's own (the first) by index as far as both reach.
// A body in OTHER clothes than the recording's gets no garment's pose (a recording that knows its garments by their bone data's
// address, ids, matches by that and by nothing else: the same body, one that was recorded and plays itself; for another body the
// pose of one garment on another's bones is what stretched clothes and hair). A body DRESSED as the recording's (look.cpp) goes by
// size: by index when every size lines up, otherwise by size in order, the most bones matched. Seen in game on 2026-12-22: a
// stand-in dressed as recorded had groups of the very same sizes in the very same order, two addresses alike and six not, and
// the six were left without a pose: clothes standing on a body lying down. A clip without ids goes by size, in order, as before.
// A garment the recording has no counterpart for gets -1.
void mapGroups(uint32_t n, const uint32_t* pg, const uint64_t* ids, const Layout& L, int32_t* to, bool dressed, const uint32_t* names) {
    uint32_t m = (uint32_t)L.groups.size();
    for (uint32_t g = 0; g < n; g++) to[g] = -1;
    if (m && n) to[0] = 0;
    if (m < 2 || n < 2) return;
    if (L.ids.size() == m && !dressed) {
        uint8_t used[kMostGroups] = {};
        for (uint32_t g = 1; g < n; g++) {
            if (!ids || !ids[g]) continue;
            for (uint32_t r = 1; r < m; r++)
                if (!used[r] && L.ids[r] == ids[g] && L.groups[r] == pg[g]) { to[g] = (int32_t)r; used[r] = 1; break; }
        }
        // In another run of the game the addresses say nothing, and until build 79 nothing paired a stand-in's garments there (170
        // stand-ins in the log of 2026-12-24, not one garment, though some had every size the same as the recording's): their sleeves
        // and jackets stood as the model rests while the body moved inside. A garment whose bones are named as a recorded one's, and
        // as many, is that garment (clips of version 11): paired by the names, wherever it comes in the look. A clip without names:
        // the garments that line up by size, one after another from the first, are paired; from the first that differs nothing more.
        if (names && L.hashes.size() == L.bones) {
            uint32_t roff[kMostGroups], at = 0;
            for (uint32_t r = 0; r < m && r < kMostGroups; r++) { roff[r] = at; at += L.groups[r]; }
            uint32_t goff[kMostGroups];
            at = 0;
            for (uint32_t g = 0; g < n && g < kMostGroups; g++) { goff[g] = at; at += pg[g]; }
            for (uint32_t g = 1; g < n && g < kMostGroups; g++) {
                if (to[g] >= 0 || !pg[g]) continue;
                for (uint32_t r = 1; r < m && r < kMostGroups; r++) {
                    if (used[r] || L.groups[r] != pg[g]) continue;
                    if (memcmp(L.hashes.data() + roff[r], names + goff[g], (size_t)pg[g] * 4) == 0) { to[g] = (int32_t)r; used[r] = 1; break; }
                }
            }
            return;
        }
        for (uint32_t g = 1; g < n && g < m && pg[g] == L.groups[g]; g++)
            if (to[g] < 0 && !used[g]) { to[g] = (int32_t)g; used[g] = 1; }
        return;
    }
    if (L.ids.size() == m) {
        if (n == m) {
            bool same = true;
            for (uint32_t g = 1; g < n && same; g++) same = pg[g] == L.groups[g];
            if (same) {
                for (uint32_t g = 1; g < n; g++) to[g] = (int32_t)g;
                return;
            }
        }
    }
    static thread_local uint32_t best[kMostGroups][kMostGroups];  // bones matched: the first i recorded garments, the first j of this body
    uint32_t a = m - 1, c = n - 1;
    for (uint32_t j = 0; j <= c; j++) best[0][j] = 0;
    for (uint32_t i = 0; i <= a; i++) best[i][0] = 0;
    for (uint32_t i = 1; i <= a; i++)
        for (uint32_t j = 1; j <= c; j++) {
            uint32_t w = L.groups[i];
            best[i][j] = std::max(best[i - 1][j], best[i][j - 1]);
            if (w == pg[j]) best[i][j] = std::max(best[i][j], best[i - 1][j - 1] + w);
        }
    uint32_t i = a, j = c;
    while (i && j) {
        uint32_t w = L.groups[i];
        if (w == pg[j] && best[i][j] == best[i - 1][j - 1] + w) { to[j] = (int32_t)i; i--; j--; }
        else if (best[i - 1][j] >= best[i][j - 1]) i--;
        else j--;
    }
}
// The map for the skeleton a slot follows, against a layout; false if there is no skeleton to read
static bool mapSkeleton(Slot& s, const Layout& L) {
    __try {
        uintptr_t st = s.state.load(std::memory_order_relaxed);
        Skel k;
        if (!skel(st, k) || k.groups >= kMostGroups || L.groups.size() >= kMostGroups) { s.groups = 0; return false; }
        for (uint32_t g = 0; g < k.groups; g++) {
            s.pid[g] = game::rd<uintptr_t>(st + 0x18 + 8 * g);
            s.pg[g] = game::rd<uint16_t>(s.pid[g] + 0x6C);
        }
        s.names.assign(k.bones, 0);  // the hash of each bone's name: the bone records of a group (0x50 bytes), the hash at +0x1C
        {
            uint32_t at = 0;
            for (uint32_t g = 0; g < k.groups && at < k.bones; g++) {
                uintptr_t records = game::rd<uintptr_t>(s.pid[g] + 0x28);
                for (uint32_t i = 0; i < s.pg[g] && at < k.bones; i++, at++)
                    if (records) game::safeRead((const void*)(records + (uintptr_t)i * 0x50 + 0x1C), &s.names[at], 4);
            }
        }
        handRanges(s, s.names.data(), k.bones);
        mapGroups(k.groups, s.pg, s.pid, L, s.to, s.dressed, s.names.data());
        s.groups = k.groups;
        s.arr.store(game::rd<uintptr_t>(st), std::memory_order_relaxed);
        s.bones = k.bones;
        s.roots.clear();
        {  // the bones without a parent: the table after the entries (a bone's entry, then its parent's entry, as snapshot and skeletonDump read it)
            uintptr_t arr = game::rd<uintptr_t>(st);
            const int16_t* table = arr ? (const int16_t*)(arr + (uintptr_t)k.posed * 0x60 + 0x30) : nullptr;
            if (table) {
                // The table is indexed by entries, not by bones: entry e holds table[e] (its bone) and table[posed + e] (its parent's
                // entry). A bone with no parent is the one whose parent entry is -1, whatever bone the dump names as the root.
                static int16_t parentEntry[8192];
                for (uint32_t e = 0; e < k.posed && e < 8192; e++) parentEntry[e] = table[k.posed + e];
                for (uint32_t e = 0; e < k.posed && e < 8192; e++) {
                    if (parentEntry[e] < 0) {
                        int16_t bone = table[e];
                        if (bone >= 0 && (uint32_t)bone < k.bones) s.roots.push_back((uint32_t)bone);
                    }
                }
            }
            if (s.roots.empty() || s.roots.size() > 8) {  // the root of the body alone, and at most a few of garments: more is not a reading of parents
                s.roots.clear();
                s.roots.push_back(0);
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        s.groups = 0;
        return false;
    }
}
static std::string groupList(const auto* g, uint32_t n) {  // the log
    std::string s;
    for (uint32_t i = 0; i < n && i < 16; i++) s += (i ? " " : "") + std::to_string(g[i]);
    return n > 16 ? s + " ..." : s;
}

// A bone's record in the skeleton data (0x50 bytes: its rest rotation, translation and scale at +0, +0x10, +0x20): what the
// pose routine puts where a channel is "unset".
static const float* boneRecordUnguarded(uintptr_t st, uint32_t bone) {
    uint32_t groups = game::rd<uint32_t>(st + 0x14), at = 0;
    for (uint32_t g = 0; g < groups && g < kMostGroups; g++) {
        uintptr_t part = game::rd<uintptr_t>(st + 0x18 + 8 * g);
        uint32_t n = game::rd<uint16_t>(part + 0x6C);
        if (bone < at + n) {
            uintptr_t records = game::rd<uintptr_t>(part + 0x28);
            return records ? (const float*)(records + (size_t)(bone - at) * 0x50) : nullptr;
        }
        at += n;
    }
    return nullptr;
}
static const float* boneRecord(uintptr_t st, uint32_t bone) {
    __try { return boneRecordUnguarded(st, bone); } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
// The bone's rest rotation and translation from its record, each looked at for being numbers: what a copy out of the pose
// frame may get where the recording has nothing (the test "eraw 1")
static void restOf(uintptr_t st, uint32_t bone, float* q, float* p) {
    static const float iq[4] = {0.f, 0.f, 0.f, 1.f}, ip[4] = {0.f, 0.f, 0.f, 1.f};
    memcpy(q, iq, 16);
    memcpy(p, ip, 16);
    const float* r = boneRecord(st, bone);
    if (!r) return;
    float v[8];
    memcpy(v, r, 32);
    for (int i = 0; i < 4; i++) if (!std::isfinite(v[i]) || std::abs(v[i]) > 4.f) return;  // a rotation is within [-1, 1]
    for (int i = 4; i < 7; i++) if (!std::isfinite(v[i]) || std::abs(v[i]) > 16.f) return;
    memcpy(q, v, 16);
    memcpy(p, v + 4, 12);
}
// `unset`: what a channel takes where the recording has nothing for its bone: 0 the "unset" marker, by which the pose routine
// poses the bone as the model rests; 1 the bone's rest pose; 2 what the engine has put there (what a simulation drives). A bone
// of a garment the recording has no counterpart for takes the rest pose in every write but the routine's
// With the test "hands": a bone of the hands whose channel the frame has none for, or shares with other bones, takes the recorded turn
// after the pose routine, in the skeleton's own entries; the engine's own rebuilding of the object transforms makes the body of them
struct Post { uint32_t n = 0; uint32_t bone[96]; Quat q[96]; };
static thread_local Post t_post;
std::atomic<uint32_t> g_posted{0};
static void write(const Slot& sl, uintptr_t st, uint8_t* frame, const uint16_t* rec, Uses& u, int unset = 0) {
    Skel s;
    if (!skel(st, s) || s.groups >= kMostGroups || sl.frame.layout.groups.size() >= kMostGroups) return;
    countUses(s, rec, u);
    const Frame& f = sl.frame;
    const Layout& L = f.layout;
    const bool turned = sl.turned && !sl.roots.empty();  // the test "tilt"
    float* fr = (float*)frame;
    static const uint32_t ones[4] = {~0u, ~0u, ~0u, ~0u};
    static const float g_identityQuat[4] = {0.f, 0.f, 0.f, 1.f};
    uint32_t pg[kMostGroups];
    uint64_t pid[kMostGroups];
    for (uint32_t g = 0; g < s.groups; g++) {
        pid[g] = game::rd<uintptr_t>(st + 0x18 + 8 * g);
        pg[g] = game::rd<uint16_t>(pid[g] + 0x6C);
    }
    int32_t fresh[kMostGroups];
    const int32_t* to = sl.to;
    bool same = s.groups == sl.groups;  // the map made for this skeleton still goes for it while its parts are the same: a stand-in that got its
    for (uint32_t g = 0; same && g < s.groups; g++) same = pid[g] == sl.pid[g];  // outfit since (look.cpp) has others at the same count
    if (!same) { mapGroups(s.groups, pg, pid, L, fresh, sl.dressed, sl.names.data()); to = fresh; }  // no map made for this skeleton yet: one now
    uint32_t at = 0;
    uint32_t roff[kMostGroups];
    for (size_t g = 0; g < L.groups.size(); g++) { roff[g] = at; at += L.groups[g]; }
    uint32_t b = 0;
    for (uint32_t g = 0; g < s.groups; g++) {
        uint32_t n = pg[g];
        int32_t r = to[g];
        uint32_t take = 0, src = 0;
        if (r >= 0 && (size_t)r < L.groups.size() && (g == 0 || L.groups[r] == n)) {  // a garment only while it is still the one mapped
            take = std::min<uint32_t>(n, L.groups[r]);
            src = roff[r];
            if ((size_t)(src + take) > f.bones.size()) take = 0;
        }
        for (uint32_t i = 0; i < take; i++) {
            uint32_t bi = b + i;
            if (s.slots[bi] == -1) continue;
            Bone turnedBone;
            const Bone* op = &f.bones[src + i];
            if (turned && std::find(sl.roots.begin(), sl.roots.end(), bi) != sl.roots.end()) {  // the test "tilt": a bone that hangs off the entity takes the turn the engine took off its matrix
                turnedBone = *op;
                turnedBone.q = mul(sl.tilt, op->q);
                turnedBone.p = rotate(sl.tilt, op->p);
                op = &turnedBone;
            }
            const Bone& o = *op;
            uint16_t pc = rec[bi * 6], qc = rec[bi * 6 + 1];
            if (g == 0 && !g_cfg.hands && takenFrom(L, src + i)) continue;  // taken from the skeleton at the recording: only with the test "hands"
            if (g == 0 && g_cfg.hands && o.qs == kValue && (qc & 0x8000 || u.shared(qc)) && t_post.n < 96 && inHand(sl, bi)) { t_post.bone[t_post.n] = bi; t_post.q[t_post.n] = o.q; t_post.n++; }
            if (o.qs && !(qc & 0x8000) && !u.shared(qc)) {
                if (g_cfg.mark && g >= 1) {  // the dev command "mark": every bone of every garment turned the same way, to see what follows them
                    const float turned[4] = {0.f, 0.f, 0.966f, 0.259f};
                    memcpy(fr + qc, turned, 16);
                } else if (o.qs == kDefault && unset == 1) {
                    float q[4], p[4];
                    restOf(st, bi, q, p);
                    memcpy(fr + qc, q, 16);
                } else if (o.qs == kDefault && g_cfg.keepDefault) {  // left as the engine has it: what it simulates on the bone (hair, cloth, springs) writes into these channels before the pose
                } else memcpy(fr + qc, o.qs == kDefault ? (const void*)ones : &o.q, 16);
            }
            if (o.ps && !(pc & 0x8000) && !u.shared(pc)) {
                if (o.ps == kDefault && unset == 1) {
                    float q[4], p[4];
                    restOf(st, bi, q, p);
                    memcpy(fr + pc, p, 16);
                } else if (o.ps == kDefault && g_cfg.keepDefault) {  // the same
                } else if (o.ps == kDefault) memcpy(fr + pc, ones, 16);
                else {
                    if (isDefault(fr + pc)) fr[pc + 3] = 0;
                    V3 lifted = o.p;
                    // The root bone of the body: the whole recording raised by a few centimetres, so the feet of a
                    // standing or walking body do not sink into the ground (p.4, 2026-12-27). The pose is written
                    // into the entity's matrix by the pose routine, so raising the root raises the body, not the
                    // feet alone. The lift is 3 cm by default, and the dev command "lift" overrides it.
                    if (bi == 0) lifted.z += g_cfg.lift != 0.f ? g_cfg.lift : 0.03f;
                    memcpy(fr + pc, &lifted, 12);
                }
            }
        }
        if (g_cfg.garmentBind)  // bones the recording has no counterpart for are left unset, which makes the game pose them
            for (uint32_t i = take; i < n; i++) {  // as the model rests, with this body: not to its own animation, which goes with another
                uint32_t bi = b + i;
                if (s.slots[bi] == -1) continue;
                uint16_t pc = rec[bi * 6], qc = rec[bi * 6 + 1];
                if (unset == 0) {  // the pose routine's write: the marker, by which the routine poses the bone as the model rests
                    if (!(qc & 0x8000) && !u.shared(qc)) memcpy(fr + qc, ones, 16);
                    if (!(pc & 0x8000) && !u.shared(pc)) memcpy(fr + pc, ones, 16);
                } else {  // a copy out of the frame: the rest pose, as the routine poses the bone (what the engine has there goes with
                    // the stand-in's own animation, and a shirt hung from a body in another pose: a belly through the shirt, in game 2026-12-23)
                    float q[4], p[4];
                    restOf(st, bi, q, p);
                    if (!(qc & 0x8000) && !u.shared(qc)) memcpy(fr + qc, q, 16);
                    if (!(pc & 0x8000) && !u.shared(pc)) memcpy(fr + pc, p, 16);
                }
            }
        b += n;
    }
}

static Slot* find(uintptr_t st) {
    int top = g_top.load(std::memory_order_acquire);
    for (int i = 0; i < top; i++)
        if (g_slots[i].state.load(std::memory_order_relaxed) == st) return &g_slots[i];
    return nullptr;
}
static std::atomic<uint32_t> kindreded{0};
// ---- the jobs of a skeleton's pass (the image, 2026-12-23: the scheduler game+0x48B4840, the enqueuers 0x48ADBA0 and 0x48AA100,
// the copy job 0x48ADB00, the pose job 0x48AB3F0)
// The frames of a pass are cut from a pool in one block (0x55D4450: each of a frame's bytes), and a copy job makes one of them
// from another (its job: the destination +0x28, the source +0x30, a table of pairs source > destination +0x38, "the whole buffer"
// +0x40, "filled first" +0x48, the size +0x50). The pose job's frame (+0x28) is one of them; the job goes with its skeleton
// (+0x30) and channel table (+0x38) into the pose routine. A job names its body by the record its timing goes to (the pointer
// +0x58 or +0x40, less 0xB0).
// Nothing is written through an address remembered from an earlier pass. The block goes back to the pool and is cut again, and an
// early write through a remembered frame wrote a body's pose over the engine's job structures: their pointers became floats, and the
// game went down seven times (larp's crashes.log: a read in the pose job at +0x1E, in the copy job at +0x2E, in the pose routine at
// +0x49). A copy job's own source and the pose job's own table are exact for the body's frame of the pass, and only those are
// written through, and only to the source of a copy the pass makes out of its pose frame (the job trace, 2026-12-23).
static bool handleGuarded(Slot* s, uintptr_t st, uint8_t* frame, const uint16_t* rec, bool kindred, int unset, bool replayOnly);
// ---- jjerk: a write of the recording into a frame of the body looked at, said with the call of the engine that poses it (the
// place in the engine the routine was called from: the pose job, or the calls that pose a scratch copy of the skeleton to read a
// matrix from it); the second evaluation (which does not go through the routine) says itself
static const uint32_t kPoseCallers[4] = {0x48AB43B, 0x4DA56C8, 0x2BB4569, 0x329766};  // the pose job, 4DA5670, 2BB4390, 329710
static thread_local uint32_t t_poseCaller;  // the place in the engine the pose routine was called from, this call
static void jerkNote(const Slot* s, bool copy, uint32_t rva) {
    if (nowSec() > jerkUntil.load(std::memory_order_relaxed)) return;
    if (!copy && s->state.load(std::memory_order_relaxed) != jerkSkel.load(std::memory_order_relaxed)) return;
    const char* by = rva == 0xFFFFFFFFu ? "the second evaluation" : rva == kPoseCallers[0] ? "the pose job" : rva == kPoseCallers[1] ? "4DA5670" : rva == kPoseCallers[2] ? "2BB4390" : rva == kPoseCallers[3] ? "329710" : "another call";
    jerkWrites.fetch_add(1, std::memory_order_relaxed);
    logf("jerk:   the recording written into a frame by %s at %.4f%s", by, nowSec(), copy ? " (a scratch copy of the skeleton)" : "");
}
std::atomic<int> earlyOn{1};        // earlyc: 1 the recording goes into the copies a pass made out of the pose frame, at the pose job (the commit: the frame's own table); 2 before the copies too, by the table of the pass before (the test); 0 off. In game, 2026-12-23: with the recording in the copies the hair and the cloth sit as they should
std::atomic<bool> poseRest{false};   // the test prest: the pose routine's write puts the rest pose where the recording has nothing, not the "unset" marker
std::atomic<int> earlyUnset{2};     // the test eraw: what a channel takes there where the recording has nothing for the bone (2 what the engine has: the default; 1 the rest pose; 0 the marker)
// Where the table of a pass comes from (the image, seen in game 2026-12-23): the pose job's table is `*(body + 0x88) + 0x20`
// (0x5089470 gives body + 0x88), and it is made again by the enqueuer of the pose job, after the copy jobs are put on: at every copy
// of every body the animation component still held the state that has it made again (199,491 of about 214,000). So a copy job can
// know the table of the pass before only, and a body's table gives way to another of another layout (of 626 channels 2 alike and 332
// moved) 73 times in three minutes: a write before the copies scattered the recording over other channels, and the body's frame kept
// it. The recording goes into the copies at the pose job therefore, by the frame's own table.
static void noteJob(Slot& s, uintptr_t st, uintptr_t frame, uintptr_t rec, uint32_t bytes) {  // behind a count: the copy job's hook reads on another thread
    s.jobSeq.fetch_add(1, std::memory_order_acq_rel);
    s.jobSt.store(st, std::memory_order_relaxed);
    s.jobFrame.store(frame, std::memory_order_relaxed);
    s.jobRec.store(rec, std::memory_order_relaxed);
    s.jobBytes.store(bytes, std::memory_order_relaxed);
    s.jobSeq.fetch_add(1, std::memory_order_release);
}
static bool jobFrameOf(const Slot& s, uintptr_t& st, uintptr_t& frame, uintptr_t& rec, uint32_t& bytes) {
    for (int tries = 0; tries < 16; tries++) {
        uint32_t a = s.jobSeq.load(std::memory_order_acquire);
        if (a & 1) { YieldProcessor(); continue; }
        st = s.jobSt.load(std::memory_order_relaxed);
        frame = s.jobFrame.load(std::memory_order_relaxed);
        rec = s.jobRec.load(std::memory_order_relaxed);
        bytes = s.jobBytes.load(std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_acquire);
        if (s.jobSeq.load(std::memory_order_acquire) == a) return st && frame && rec && bytes;
    }
    return false;
}
static Slot* findByOwner(uintptr_t owner) {
    if (!owner) return nullptr;
    int top = g_top.load(std::memory_order_acquire);
    for (int i = 0; i < top; i++)
        if (g_slots[i].owner.load(std::memory_order_relaxed) == owner) return &g_slots[i];
    return nullptr;
}
// ---- the look at the jobs (the dev command "jtrace"): a line for each job of a body held, the first n after the command
std::atomic<int> g_jtrace{0};
std::atomic<uint32_t> animLodFixed{0};  // lod.cpp: the detail of an animation object set back to 0
std::atomic<uint32_t> g_jobs[16]{};  // counted since the command: [0] pose jobs; [1] passes with a fill, found at the pose job; [2] the
                                     // others; [3] fills known as they ran; [4] whole copies a pass makes out of its pose frame; [5] of them
                                     // written before the copy (the test earlyc 2); [6] passed by, another way; [7] not known as they ran;
                                     // [8] copies by a table; [9] passed by: the frame is not as large as the one the table is for; [10] passed
                                     // by: no table yet; [11] passed by: the body is not replaying; [12] passes committed at the pose job;
                                     // [13] copies committed; [14] the pose job's table not the one read from the body (0, or the reading is
                                     // wrong); [15] a table gives way
static bool traceTake() {
    int left = g_jtrace.load(std::memory_order_relaxed);
    while (left > 0)
        if (g_jtrace.compare_exchange_weak(left, left - 1, std::memory_order_relaxed)) return true;
    return false;
}
void jtraceStatus() {
    logf("jobs of the bodies held since the count began: pose jobs %u, of the passes %u with a fill and %u without, the fill known as it ran %u; whole copies made out of the pose frame before the pose job %u: not known as they ran %u, passed by: the frame of another size than the table's %u, no table yet %u, the body not replaying %u, another way %u, written before the copy %u (the test); passes committed at the pose job %u, copies committed %u; copies by a table %u; tables giving way %u, the body's table not the pose job's %u; unset channels in the copies take %s; in the pose routine's write %s; skeletons seen holding a value that is no number or too large %u",
         g_jobs[0].load(), g_jobs[1].load(), g_jobs[2].load(), g_jobs[3].load(), g_jobs[4].load(), g_jobs[7].load(), g_jobs[9].load(), g_jobs[10].load(), g_jobs[11].load(), g_jobs[6].load(), g_jobs[5].load(),
         g_jobs[12].load(), g_jobs[13].load(), g_jobs[8].load(), g_jobs[15].load(), g_jobs[14].load(),
         earlyUnset.load() == 1 ? "the rest pose" : earlyUnset.load() == 2 ? "what the engine has" : "the marker", poseRest.load() ? "the rest pose" : "the unset marker", g_badBones.load());
}
// ---- what the bodies' passes cost (the dev command "jslots"): since the count began, per body the pose jobs a second and the
// detail its animation object goes by. A pass is where the recording goes into the frame and the copies; the expressions of a body
// held are let run every frame (its detail held at 0), and a body posed twice or five times a second gives them a pose that jumps.
std::atomic<double> g_countSince{0};
// Where the engine measures a body's detail from: its viewer (the packed place at game+0xA02CF70, unpacked by hand as lod.cpp does)
static bool viewerOf(float* out) {
    uint8_t b[16];
    if (!game::safeRead(game::base + 0xA02CF70, b, 16)) return false;
    float f[4];
    int16_t sec[4];
    memcpy(f, b, 16);
    memcpy(sec, b + 12, 8);
    out[0] = f[0] + 32.f * sec[0];
    out[1] = f[1] + 32.f * sec[1];
    out[2] = f[2];
    out[3] = 0.f;
    return std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2]);
}
static double g_slotsSince = 0;
static std::atomic<uint32_t> g_farLet{0};  // scene.cpp: the people on stage let to the engine's own detail (posed by it at detail 2 or 3)
void farLet() { g_farLet.fetch_add(1, std::memory_order_relaxed); }
void countBegin() {
    double now = nowSec();
    g_countSince.store(now, std::memory_order_relaxed);
    g_slotsSince = now;
    int top = g_top.load(std::memory_order_acquire);
    for (int i = 0; i < top; i++) g_slots[i].poses.store(0, std::memory_order_relaxed);
}
void jslotsStatus() {
    double now = nowSec(), since = g_slotsSince > 0 ? g_slotsSince : g_countSince.load(std::memory_order_relaxed);
    double seconds = since > 0 ? now - since : 0.0;
    if (seconds < 0.5) seconds = 0.5;
    static const char* bands[5] = {"under 5", "5 to 10", "10 to 20", "20 to 40", "40 and more"};
    uint32_t table[5][5] = {}, away[4][5] = {};
    float viewer[4];
    bool haveViewer = viewerOf(viewer);
    int top = g_top.load(std::memory_order_acquire), bodies = 0;
    float worst = 0.f;
    for (int i = 0; i < top; i++) {
        uint32_t n = g_slots[i].poses.load(std::memory_order_relaxed);
        if (!n) continue;
        float hz = (float)(n / seconds);
        g_slots[i].hz.store(hz, std::memory_order_relaxed);
        bodies++;
        int band = hz < 5.f ? 0 : hz < 10.f ? 1 : hz < 20.f ? 2 : hz < 40.f ? 3 : 4, lod = g_slots[i].animLod.load(std::memory_order_relaxed);
        if (lod > 4) lod = 4;
        table[band][lod]++;
        worst = std::max(worst, hz);
        if (haveViewer) {  // how far the body is from the engine's viewer: the person's own place (its record at +0x70, the sector at +0x7C)
            __try {
                uintptr_t body = g_slots[i].owner.load(std::memory_order_relaxed);
                V3 p, q3;
                Quat q;
                if (body) {
                    game::transformOf(body, p, q);
                    float m = length(p - V3{viewer[0], viewer[1], viewer[2]});
                    away[std::isfinite(m) ? (m < 10.f ? 0 : m < 20.f ? 1 : m < 40.f ? 2 : 3) : 3][lod]++;
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) {}
        }
    }
    logf("the bodies' passes in %.0f s: %d bodies with pose jobs; passes a second by the detail of their animation object (0 best):", seconds, bodies);
    for (int band = 0; band < 5; band++)
        logf("  %-10s a second: detail 0 %3d, 1 %3d, 2 %3d, 3 %3d, 4 %3d", bands[band], table[band][0], table[band][1], table[band][2], table[band][3], table[band][4]);
    logf("  the most: %.0f a second", worst);
    {  // where the engine measures from, where the camera of the editor is and where the player is
        V3 cam = game::cameraPos();
        uintptr_t me = 0;
        __try { me = game::localPed(); } __except (EXCEPTION_EXECUTE_HANDLER) { me = 0; }
        V3 p = V3{};
        Quat q;
        bool got = false;
        if (me) __try { game::transformOf(me, p, q); got = true; } __except (EXCEPTION_EXECUTE_HANDLER) {}
        logf("  the engine's viewer %s; the camera of the editor at %.1f %.1f %.1f; the player %s%s", haveViewer ? "read" : "could not be read", (double)cam.x, (double)cam.y, (double)cam.z,
             got ? "at " : "not read", got ? "" : "");
        if (haveViewer) logf("  the viewer at %.1f %.1f %.1f; the camera %.0f m from it%s", (double)viewer[0], (double)viewer[1], (double)viewer[2], (double)length(cam - V3{viewer[0], viewer[1], viewer[2]}), got ? "" : "");
        if (got) logf("  the player at %.1f %.1f %.1f, %.0f m from the viewer", (double)p.x, (double)p.y, (double)p.z, haveViewer ? (double)length(p - V3{viewer[0], viewer[1], viewer[2]}) : -1.0);
        logf("  the engine's focus follows the camera: %d", g_cfg.followFocus ? 1 : 0);
    }
    if (haveViewer) {
        static const char* metres[4] = {"under 10 m", "10 to 20 m", "20 to 40 m", "40 m and more"};
        for (int m = 0; m < 4; m++)
            logf("  %-12s from the engine's viewer: detail 0 %3d, 1 %3d, 2 %3d, 3 %3d, 4 %3d", metres[m], away[m][0], away[m][1], away[m][2], away[m][3], away[m][4]);
    } else
        logf("  the engine's viewer could not be read");
    int said = 0;
    for (int i = 0; i < top && said < 16; i++) {
        uint32_t n = g_slots[i].poses.load(std::memory_order_relaxed);
        uint32_t lod = g_slots[i].animLod.load(std::memory_order_relaxed);
        if (!n || !lod) continue;
        said++;
        logf("  slot %d: %.0f passes a second, its animation detail %u, it replays %d", i, (double)(n / seconds), lod, g_slots[i].replay.load(std::memory_order_acquire) ? 1 : 0);
    logf("  let to the engine's own detail by their detail (lodnear): %u ticks", g_farLet.exchange(0, std::memory_order_relaxed));
    }
    g_slotsSince = now;
    for (int i = 0; i < top; i++) g_slots[i].poses.store(0, std::memory_order_relaxed);
}
// ---- jrate: per body how often its pose job ran in the last two seconds and how even that was, and how often another call of the
// engine posed it since the count began. A stand-in without an animation of its own is posed by the engine about thirty times a
// second, so whatever it does quickly steps; the player is posed every frame (the user, 2026-12-24). Build 95: a body with a single
// job in the window is said too — R1 (29.12) wanted the sparse interval of a distant car's pose job (~0.5 s and fewer), and the old
// "two or more" threshold left exactly those bodies unsaid, which read as "the probes are silent" while a recording ran.
static std::atomic<double> g_rateSince{0};
void rateStatus() {
    double now = nowSec(), since = g_rateSince.exchange(now, std::memory_order_relaxed);
    double span = since > 0 ? std::min(10.0, now - since) : 0.0;
    logf("the bodies' pose jobs in the last 2 s, and other calls of the engine's pose routine since the count began (%.1f s ago):", span);
    logf("  %5s %7s %7s %7s %7s   %s", "slot", "in 2 s", "med ms", "max ms", "pairs", "other calls: 4DA5670, 2BB4390, 329710");
    int top = g_top.load(std::memory_order_acquire), said = 0, bodies = 0;
    uint32_t jobs = 0;
    for (int i = 0; i < top && said < 16; i++) {
        Slot& s = g_slots[i];
        uint32_t n = s.stampN.load(std::memory_order_relaxed);
        if (!n) continue;
        double ages[256];  // microseconds, newest first
        uint32_t k = 0, pairs = 0;
        for (uint32_t j = 0; j < 256 && j < n; j++) {
            double at = s.stamps[(n - 1 - j) & 255];
            if (at < now - 2.0) break;
            if (k && (ages[k - 1] - (now - at)) * 1e6 < 50.0) { pairs++; continue; }  // the job ran twice at one stroke: one pass
            ages[k++] = now - at;
        }
        if (!k) continue;
        bodies++;
        jobs += k;
        uint32_t gaps[255], g = 0;
        for (uint32_t j = 0; j + 1 < k; j++) {
            uint32_t d = (uint32_t)((ages[j] - ages[j + 1]) * 1000.0);
            if (d > 0 && d < 100000) gaps[g++] = d;
        }
        std::sort(gaps, gaps + g);
        uint32_t med = g ? gaps[g / 2] : 0, mx = g ? gaps[g - 1] : 0;
        uint32_t o[3];
        for (int q = 0; q < 3; q++) o[q] = s.sites[q + 1].exchange(0, std::memory_order_relaxed);
        s.sites[0].store(0, std::memory_order_relaxed);
        said++;
        logf("  %5d %7u %7u %7u %7u   %u, %u, %u%s", i, k, med, mx, pairs, o[0], o[1], o[2], i == 0 ? "  (the first slot: the player's, as a rule)" : "");
    }
    logf("  %d bodies had a pose job in the last 2 s (%u jobs between them); med/max ms are the gaps of one body's jobs, 0 for a single one", bodies, jobs);
    logf("  the engine asked to update the animation of the people on stage: %u times (fupdate)", askedUpdate.load());
}
// ---- jjerk: what the engine does with one body while it jerks. The dev command takes the seconds (three) and the person's track
// (the stand-in nearest the camera by default); a tick a line from scene.cpp (the body's place as an entity, the place of its first
// posed bone in the skeleton, local and object), and here a line a write of the recording, with the call that posed it.
void jerkBegin(uintptr_t skel, double seconds) {
    jerkSkel.store(skel, std::memory_order_relaxed);
    jerkUntil.store(nowSec() + seconds, std::memory_order_relaxed);
    jerkWrites.store(0, std::memory_order_relaxed);
}
bool jerkOn() { return nowSec() <= jerkUntil.load(std::memory_order_relaxed); }
uint32_t jerkSaid() { return jerkWrites.load(std::memory_order_relaxed); }
bool replaying(int slot) { return slot >= 0 && slot < kSlots && g_slots[slot].replay.load(std::memory_order_acquire); }
// ---- jcatch: the skeleton of a body against the recording ------------------------------------------------------------------
// A copy of the local transforms of a skeleton's entries (0x30 bytes a bone: its turn, its place, its scale) and of its table
// "bone -> entry", taken under a guard on the tick thread: the array a skeleton's bones are in moves over a ring of buffers from
// frame to frame, and at the tick it holds what the frame before drew.
static std::vector<uint8_t> g_snap;  // posed * 0x30 bytes of the entries, then posed * 4 bytes of the table
bool snapshot(uintptr_t st) {
    g_snap.clear();
    __try {
        uint32_t groups = game::rd<uint32_t>(st + 0x14), posed = game::rd<uint32_t>(st + 0x1D8);
        uintptr_t arr = game::rd<uintptr_t>(st);
        if (!arr || !groups || groups > 54 || !posed || posed > 8192) return false;
        g_snap.resize((size_t)posed * 0x34);
        memcpy(g_snap.data(), (const void*)arr, (size_t)posed * 0x30);
        memcpy(g_snap.data() + (size_t)posed * 0x30, (const void*)(arr + (uintptr_t)posed * 0x60 + 0x30), (size_t)posed * 4);  // the table: a bone's entry, then its parent's entry
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { g_snap.clear(); return false; }
}
// How far the bones of a skeleton's snapshot are from the recording: a bone against one sample or against two (the smaller of
// the two). The bones of the body's own group go by index, as the write does. The worst bone by place and by turn, the four
// farthest, those off (moved more than 5 cm or turned more than 20 degrees: for the log), the root's own place against the first
// sample (with a frame of motion in it, when that is the sample of the tick).
static float turnOf(const Quat& a, const Quat& b) {
    float n = std::sqrt((a.x * a.x + a.y * a.y + a.z * a.z + a.w * a.w) * (b.x * b.x + b.y * b.y + b.z * b.z + b.w * b.w));
    if (!(n > 0.f)) return 0.f;
    float d = std::min(1.f, std::abs((a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w) / n));
    return (float)(2.0 * std::acos(d) * 57.295779513);
}
static void diffOne(const float* e, uint32_t i, const Bone* a, const Bone* b, Diff& d) {  // e: the entry of the bone in the snapshot
    if (!std::isfinite(e[0]) || !std::isfinite(e[3]) || !std::isfinite(e[4]) || !std::isfinite(e[6])) return;
    V3 at{e[4], e[5], e[6]};
    float dp = 1e9f, dq = 1e9f;
    if (a && a->ps == kValue) dp = length(at - a->p);
    if (b && b->ps == kValue) dp = std::min(dp, length(at - b->p));
    if (a && a->qs == kValue) dq = turnOf(Quat{e[0], e[1], e[2], e[3]}, a->q);
    if (b && b->qs == kValue) dq = std::min(dq, turnOf(Quat{e[0], e[1], e[2], e[3]}, b->q));
    if (dp > 1e8f && dq > 1e8f) return;
    d.compared++;
    if (dp > 1e8f) dp = 0.f;  // no recorded place for the bone: not a measure (until build 76 this gave 1e9 as the farthest)
    if (dq > 1e8f) dq = 0.f;
    if (dp > d.dp) { d.dp = dp; d.boneP = i; }
    if (dp > 0.02f)
        for (int k = 0; k < 4; k++)
            if (dp > d.topD[k]) {
                for (int m = 3; m > k; m--) { d.top[m] = d.top[m - 1]; d.topD[m] = d.topD[m - 1]; }
                d.top[k] = i;
                d.topD[k] = dp;
                break;
            }
    if (i == 0 && a && a->ps == kValue) { d.rootOff = length(at - a->p); memcpy(d.root, e, 28); d.rootHas = true; }
    if (dq > d.dq) { d.dq = dq; d.boneQ = i; }
    if (dp > 0.05f || dq > 20.f) {  // off: moved more than 5 cm or turned more than 20 degrees
        if (d.offN < 24) { d.off[d.offN] = i; d.offP[d.offN] = dp; d.offQ[d.offN] = dq; }
        d.offN++;
    }
}
uint32_t bonesOf(int slot) { return slot >= 0 && slot < kSlots ? g_slots[slot].bones : 0; }
bool deviation(int slot, const std::vector<Bone>* before, Diff& d) {
    d = {};
    if (slot < 0 || slot >= kSlots || g_snap.size() < 0x34) return false;
    Slot& s = g_slots[slot];
    if (!s.replay.load(std::memory_order_acquire) || !s.groups || !s.pg[0]) return false;
    uint32_t posed = (uint32_t)(g_snap.size() / 0x34);
    const uint8_t* entries = g_snap.data();
    const int16_t* slots = (const int16_t*)(g_snap.data() + (size_t)posed * 0x30);
    AcquireSRWLockShared(&s.lock);
    const Frame& f = s.frame;
    if (!s.replay.load(std::memory_order_relaxed) || f.bones.empty() || f.layout.groups.empty()) { ReleaseSRWLockShared(&s.lock); return false; }
    uint32_t take = std::min({s.pg[0], (uint32_t)f.layout.groups[0], (uint32_t)f.bones.size(), posed});
    for (uint32_t i = 0; i < take; i++) {
        if (slots[i] < 0) continue;
        const Bone* b2 = before && i < before->size() ? &(*before)[i] : nullptr;
        diffOne((const float*)(entries + (size_t)(uint32_t)slots[i] * 0x30), i, &f.bones[i], b2, d);
    }
    ReleaseSRWLockShared(&s.lock);
    return d.compared > 0;
}
// A recording: the frame just captured against the skeleton it was captured in, as that stands at the tick (what the passes after
// the pose routine left in it): the hands and the face are laid over the base pose there, and the capture holds the base pose only.
bool afterCapture(int slot, const Frame& f, Diff& d) {
    d = {};
    if (slot < 0 || slot >= kSlots) return false;
    Slot& s = g_slots[slot];
    uintptr_t st = s.state.load(std::memory_order_relaxed);
    if (!st || !snapshot(st) || f.bones.empty() || f.layout.groups.empty()) return false;
    uint32_t posed = (uint32_t)(g_snap.size() / 0x34);
    const int16_t* slots = (const int16_t*)(g_snap.data() + (size_t)posed * 0x30);
    uint32_t take = std::min({(uint32_t)f.layout.groups[0], (uint32_t)f.bones.size(), posed});
    for (uint32_t i = 0; i < take; i++) {
        if (slots[i] < 0) continue;
        diffOne((const float*)(g_snap.data() + (size_t)(uint32_t)slots[i] * 0x30), i, &f.bones[i], nullptr, d);
    }
    return d.compared > 0;
}
// ---- jsync: the timeline of one body (the dev command, scene.cpp) ------------------------------------------------------
std::atomic<int> g_syncSlot{-1};
std::atomic<double> g_syncUntil{0};
void syncBegin(int slot, double seconds) {
    g_syncSlot.store(slot, std::memory_order_relaxed);
    g_syncUntil.store(nowSec() + seconds, std::memory_order_relaxed);
    logf("sync: the body in slot %d looked at for %.1f s: a line a tick of the mod, a line a pose job of it, a line a time the engine asks where its bones are (the sample of the recording each read, the engine's frame number)", slot, seconds);
}
bool syncOn() { return nowSec() < g_syncUntil.load(std::memory_order_relaxed); }
bool syncIs(int slot) { return slot >= 0 && slot == g_syncSlot.load(std::memory_order_relaxed) && syncOn(); }
int syncSlot() { return g_syncSlot.load(std::memory_order_relaxed); }
uint32_t frameNo() {  // the engine's counter of frames
    uint32_t f = 0;
    __try { f = game::rd<uint32_t>((uintptr_t)game::base + 0xABBEEF40); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return f;
}
uint32_t sampleOf(int slot) { return slot >= 0 && slot < kSlots ? g_slots[slot].sampleSeq.load(std::memory_order_relaxed) : 0; }

// ---- jstack, jconv: who asks of a body's bones, and what the last job before the drawing reads ----------------------------------
// A stack is taken in the hook of the pose routine for every call that is not a pose job's (the engine asking where the bones
// of a body are: 4DA5670 and its kin, the expressions, 329710) and in the hook of the conversion job (48AB550: the frame by a
// table into what the drawing reads), for bodies that replay, as long as the command armed it. The places in the engine are
// logged as RVAs, a way up once with how many times it came.
struct Chain { uint32_t site; uint8_t n; uint32_t count; uint32_t at[14]; };
static Chain g_chains[64];
static uint32_t g_chainN = 0, g_chainOther = 0;
static SRWLOCK g_chainLock = SRWLOCK_INIT;
static std::atomic<uint32_t> g_stackLeft{0}, g_convLeft{0};
static bool g_convHooked = false;  // whether the conversion before the drawing is hooked in this game
static void chainReset() {
    AcquireSRWLockExclusive(&g_chainLock);
    g_chainN = 0;
    g_chainOther = 0;
    ReleaseSRWLockExclusive(&g_chainLock);
}
static void chainLog(const char* what) {
    AcquireSRWLockExclusive(&g_chainLock);
    for (uint32_t i = 0; i < g_chainN; i++) {
        std::string line;
        for (int k = 0; k < g_chains[i].n; k++) line += (k ? " > " : "") + std::to_string(g_chains[i].at[k]);
        logf("%s: from %X, %u times: %s", what, g_chains[i].site, g_chains[i].count, line.c_str());
    }
    logf("%s: %u ways up; %u of what was taken was not of a body that replays", what, g_chainN, g_chainOther);
    ReleaseSRWLockExclusive(&g_chainLock);
}
static void stackTake(const char* what, uint32_t site, std::atomic<uint32_t>& left) {
    void* f[32];
    USHORT n = CaptureStackBackTrace(2, 32, f, nullptr);  // this function and the hook that called it left out
    Chain c{};
    c.site = site;
    uintptr_t lo = (uintptr_t)game::base, hi = lo + 0x8000000;
    for (USHORT k = 0; k < n && c.n < 14; k++) {
        uintptr_t a = (uintptr_t)f[k];
        if (a >= lo && a < hi) c.at[c.n++] = (uint32_t)(a - lo);
    }
    AcquireSRWLockExclusive(&g_chainLock);
    uint32_t i;
    for (i = 0; i < g_chainN; i++) {
        const Chain& o = g_chains[i];
        if (o.site == c.site && o.n == c.n && !memcmp(o.at, c.at, c.n * 4)) { g_chains[i].count++; break; }
    }
    if (i == g_chainN && g_chainN < 64) g_chains[g_chainN++] = c;
    ReleaseSRWLockExclusive(&g_chainLock);
    if (left.fetch_sub(1, std::memory_order_relaxed) == 1) chainLog(what);
}
void stackArm(uint32_t takes) { chainReset(); g_stackLeft.store(takes, std::memory_order_relaxed); logf("jstack: the next %u times the engine asks where the bones of a body that replays are, their ways up are logged (as RVAs)", takes); }
void convArm(uint32_t takes) {
    chainReset();
    g_convLeft.store(takes, std::memory_order_relaxed);
    if (g_convHooked) logf("jconv: the next %u conversions before the drawing (55D45C0) are logged: those of bodies that replay with where their source and destination lie, and their ways up (as RVAs)", takes);
    else logf("jconv: the conversion before the drawing is not hooked in this game (MinHook makes no trampoline for it, as the log said as the mod started): nothing to look at");
}

// The conversion job (game+0x48AB550) calls game+0x55D45C0(dst, src, a table, a count, a flag): planes of quaternions read
// from src, turned and clamped, written to dst: what the drawing copies read are filled by it (a page guard showed that). The job
// itself starts with AVX and MinHook makes no trampoline for it; this function does. Hooked for the dev command "jconv" (a stack
// of it, and where its source and its destination lie for a body that replays) and for the timeline of jsync.
using ConvFn = void (*)(uintptr_t, uintptr_t, uintptr_t, uint32_t, uint8_t);
static ConvFn g_origConv;
static bool convReady() {
    static int ready = -1;
    if (ready < 0) ready = game::siteOk(S_CONVERT) ? 1 : 0;
    return ready != 0;
}
static void convLook(uintptr_t dst, uintptr_t src, uint32_t count, uint8_t flag, bool any, bool sync) {
    int top = std::min(g_top.load(std::memory_order_relaxed), kSlots);
    int want = g_syncSlot.load(std::memory_order_relaxed);
    for (int i = 0; i < top; i++) {
        if (!any && i != want) continue;
        Slot& s = g_slots[i];
        if (!s.replay.load(std::memory_order_relaxed)) continue;
        uintptr_t jf = s.jobFrame.load(std::memory_order_relaxed), bytes = s.jobBytes.load(std::memory_order_relaxed), arr = s.arr.load(std::memory_order_relaxed);
        uintptr_t end = arr + 0x60ULL * s.bones;
        const char *ws = "elsewhere", *wd = "elsewhere";
        long so = 0, od = 0;
        for (int k = 0; k < 4; k++) {  // where the planes of the source lie, and those of the destination
            uintptr_t p = game::rd<uintptr_t>(src + 8 * (uintptr_t)k);
            if (jf && bytes && p >= jf && p < jf + bytes) { ws = "in the frame its pose job last posed"; so = (long)(p - jf); break; }
            if (arr && p >= arr && p < end) { ws = "in its bones"; so = (long)(p - arr); break; }
        }
        for (int k = 0; k < 4; k++) {
            uintptr_t p = game::rd<uintptr_t>(dst + 8 * (uintptr_t)k);
            if (jf && bytes && p >= jf && p < jf + bytes) { wd = "in the frame its pose job last posed"; od = (long)(p - jf); break; }
            if (arr && p >= arr && p < end) { wd = "in its bones"; od = (long)(p - arr); break; }
        }
        if (so == 0 && od == 0 && !strcmp(ws, "elsewhere") && !strcmp(wd, "elsewhere")) continue;
        logf("conv%s: %.4f the body in slot %d: %u by a table, the flag %d; the source %s (%+ld), the destination %s (%+ld)", sync ? " (sync)" : "", nowSec(), i, count, (int)flag, ws, so, wd, od);
        return;
    }
    if (any) {
        AcquireSRWLockExclusive(&g_chainLock);
        g_chainOther++;
        ReleaseSRWLockExclusive(&g_chainLock);
    }
}
static void hkConv(uintptr_t dst, uintptr_t src, uintptr_t table, uint32_t count, uint8_t flag) {
    uint32_t left = g_convLeft.load(std::memory_order_relaxed);
    bool sync = g_syncSlot.load(std::memory_order_relaxed) >= 0 && syncOn();
    if ((left > 0 || sync) && g_top.load(std::memory_order_relaxed)) {
        __try { convLook(dst, src, count, flag, left > 0, sync); } __except (EXCEPTION_EXECUTE_HANDLER) {}
        if (left > 0) stackTake("conv", 0x55D45C0, g_convLeft);
    }
    g_origConv(dst, src, table, count, flag);
}
// The dev command "skel": the bones of a body's own group as the engine keeps them, six a line: the bone, its parent (-1 none),
// the length of its rest place, the hash of its name. The parent is read from the second half of the table (4DA4E20 does: a bone's
// parent's entry is the word at table[bone + posed]).
void skeletonDump(uintptr_t st) {
    if (!snapshot(st)) { logf("skel: no skeleton to read"); return; }
    uint32_t posed = (uint32_t)(g_snap.size() / 0x34);
    const int16_t* table = (const int16_t*)(g_snap.data() + (size_t)posed * 0x30);
    const int16_t* entry = table;
    const int16_t* parent = table + posed;
    static int32_t boneOf[8192];
    for (uint32_t k = 0; k < posed && k < 8192; k++) boneOf[k] = -1;
    for (uint32_t k = 0; k < posed && k < 8192; k++)
        if (entry[k] >= 0 && (uint32_t)entry[k] < posed) boneOf[entry[k]] = (int32_t)k;
    logf("skel: %u bones of the body's own group (bone<parent, the length of the rest place, the hash of the name)", posed);
    char line[900];
    for (uint32_t i = 0; i < posed; i++) {
        int32_t pa = parent[i] >= 0 && (uint32_t)parent[i] < posed ? boneOf[parent[i]] : -1;
        const float* r = boneRecord(st, i);
        float len = r ? std::sqrt(r[4] * r[4] + r[5] * r[5] + r[6] * r[6]) : -1.f;
        uint32_t hash = 0;
        if (r) __try { hash = game::rd<uint32_t>((uintptr_t)r + 0x1C); } __except (EXCEPTION_EXECUTE_HANDLER) { hash = 0; }
        size_t at = i % 6 ? strlen(line) : (size_t)snprintf(line, sizeof line, "skel: %3u:", i);
        snprintf(line + at, sizeof line - at, " %3u<%d %.3f %08X", i, (int)pa, (double)len, hash);
        if (i % 6 == 5 || i + 1 == posed) logf("%s", line);
    }
}
static const char* roleNames(int role) {
    static const char* names[5] = {"other", "its fill", "out of its pose frame (the fill named it)", "out of the last pose frame", "out of a buffer a whole copy wrote this pass"};
    return role >= 0 && role < 5 ? names[role] : "?";
}
using JobFn = uintptr_t (*)(uintptr_t);
static JobFn g_origCopyJob, g_origPoseJob;
// A look at the skeleton as a pass and what came after it left it (on with the diagnostics). A skeleton's array is its posed bones'
// entries twice over, 0x30 an entry, with 0x30 between: the first set is no place (one and the same word in one bone of many bodies,
// words that count down: bone data); the second is looked at as the matrices. Said: a float that is no number or farther than 50 m,
// with the bones' names (a bone thrown off: the stretched skin and cloth of the user's pictures, 2026-12-23). A sample of both sets
// of one body is said once, that the layout is read from it.
std::atomic<uint32_t> g_badBones{0};
static void bonesLook(Slot& s, uintptr_t st) {
    Skel k;
    if (!skel(st, k) || !k.posed) return;
    uintptr_t arr = game::rd<uintptr_t>(st);
    if (!arr) return;
    const uint8_t* a = (const uint8_t*)arr;
    static std::atomic<bool> sampled{false};
    if (k.posed >= 8 && !sampled.exchange(true)) {  // the layout, read from a body once: the first two entries of each set
        char line[1500];
        int at = snprintf(line, sizeof line, "a skeleton's entries, the body in slot %d (posed %u): the first set, entry 0:", (int)(&s - g_slots), k.posed);
        for (int set = 0; set < 2 && at > 0 && (size_t)at < sizeof line; set++) {
            for (uint32_t e = 0; e < 2 && at > 0 && (size_t)at < sizeof line; e++) {
                const float* m = (const float*)(a + (uint64_t)set * ((uint64_t)k.posed * 0x30 + 0x30) + (uint64_t)e * 0x30);
                at += snprintf(line + at, sizeof line - at, "%s entry %u:", set && !e ? "; the second set" : "", e);
                for (uint32_t w = 0; w < 12 && at > 0 && (size_t)at < sizeof line; w++) at += snprintf(line + at, sizeof line - at, " %s%.4g", w ? "" : "(", (double)m[w]);
            }
        }
        if (at > 0 && (size_t)at < sizeof line) logf("%s )", line);
    }
    uint32_t found[3] = {}, n = 0, all = 0;
    uint32_t begin = k.posed * 0x30 + 0x30, end = k.posed * 0x60 + 0x30;
    for (uint32_t e = 0; e < k.posed && all < 4096; e++) {
        bool bad = false;
        const float* m = (const float*)(a + begin + (uint64_t)e * 0x30);
        for (uint32_t w = 0; w < 12; w++) {
            float f = m[w];
            if (!std::isfinite(f) || std::abs(f) > 50.f) bad = true;
        }
        if (!bad) continue;
        all++;
        if (n < 3) found[n++] = e;
    }
    (void)end;
    if (!all) return;
    g_badBones.fetch_add(1, std::memory_order_relaxed);
    if (s.animLod.load(std::memory_order_relaxed) >= 2) return;  // posed with few bones by the engine: said no more of it
    static std::atomic<double> saidAt{0};
    double now = nowSec(), was = saidAt.load(std::memory_order_relaxed);
    if (now - was < 0.5 || !saidAt.compare_exchange_strong(was, now)) return;
    char line[900];
    int at = snprintf(line, sizeof line, "the skeleton of the body in slot %d (posed %u, %.0f passes a second of late, its animation detail %u) has %u bones' matrices no place:", (int)(&s - g_slots), k.posed,
                      (double)s.hz.load(std::memory_order_relaxed), (unsigned)s.animLod.load(std::memory_order_relaxed), all);
    for (uint32_t j = 0; j < n && at > 0 && (size_t)at < sizeof line; j++) {
        uint32_t e = found[j], b = 0, c = 0, name = 0;
        const float* m = (const float*)(a + begin + (uint64_t)e * 0x30);
        while (b < k.bones && c <= e) c += k.slots[b++] != -1;
        if (c > e && b) {
            b--;
            const float* r = boneRecord(st, b);
            if (r) memcpy(&name, (const uint8_t*)r + 0x1C, 4);
        }
        at += snprintf(line + at, sizeof line - at, " entry %u (bone %u, name 0x%08X: %.4g %.4g %.4g %.4g);", e, c > e ? b : 0xFFFFFFFFu, name, (double)m[0], (double)m[1], (double)m[2], (double)m[3]);
    }
    logf("%s it replays %d", line, s.replay.load(std::memory_order_acquire) ? 1 : 0);
}
// The pass makes its copies out of the pose frame before the pose job, and hair, lashes and cloth are worked out from such copies
// (Modmee hooks this job for the same reason): with the recording written into the frame inside the pose job only, they held the
// stand-in's own animation ("nopose 1 and everything is in its place", the user, 2026-12-23). So the recording goes into them at the
// pose job (the commit, hkPoseJob). Here the pass is only known and counted, and with the test earlyc 2 the recording is written into
// the frame before the copies, by the table of the pass before.
static uintptr_t hkCopyJob(uintptr_t job) {
    if (!g_top.load(std::memory_order_relaxed)) return g_origCopyJob(job);
    Slot* s = nullptr;
    uintptr_t dst = 0, st = 0;
    uint32_t size = 0;
    const uint16_t* use = nullptr;
    bool after = false;
    int role = 0;
    __try {
        dst = *(uintptr_t*)(job + 0x28);
        uintptr_t src = *(uintptr_t*)(job + 0x30), map = *(uintptr_t*)(job + 0x38), perf = *(uintptr_t*)(job + 0x58);
        size = *(uint32_t*)(job + 0x50);
        bool full = *(uint8_t*)(job + 0x40) != 0, zero = *(uint8_t*)(job + 0x48) != 0;
        s = findByOwner(perf ? perf - 0xB0 : 0);
        if (!s) return g_origCopyJob(job);
        uintptr_t last = 0, rec = 0;
        uint32_t tbytes = 0;
        bool have = jobFrameOf(*s, st, last, rec, tbytes);  // the skeleton, the frame, the table and its frame's bytes, of the body's last pose job
        bool own = have && rec && st == s->state.load(std::memory_order_relaxed);
        // What the copy is in the pass: 0 other; 1 its fill (a whole copy out of the buffer the frame was filled from the pass
        // before); 2 out of the pose frame as the fill named it; 3 out of the last pose frame, as large as a frame; 4 out of a buffer
        // a whole copy of the body wrote since its last pose job.
        if (src && dst != src) {
            AcquireSRWLockExclusive(&s->jobLock);
            if (full && src == s->fromBuffer) {
                role = 1;
                s->passFill = dst;
            } else if (src == s->passFill) {
                role = 2;
            } else if (full && own && src == last && tbytes == size) {
                role = 3;
            }
            for (uint32_t k = 0; !role && k < s->ringN && k < 8; k++) {
                const Slot::Whole& w = s->ring[k];
                if (own && w.dst == src && w.size == tbytes && (full ? w.size == size : true)) role = 4;
            }
            if (full) {
                Slot::Whole& w = s->ring[s->ringN & 7];
                w.dst = dst;
                w.src = src;
                w.size = size;
                w.role = role;
                s->ringN = (s->ringN + 1) & 7;
            } else {
                g_jobs[8].fetch_add(1, std::memory_order_relaxed);
            }
            ReleaseSRWLockExclusive(&s->jobLock);
        }
        bool out = role >= 2 && role <= 4;
        bool fits = own && tbytes && (full ? tbytes == size : true);
        bool replay = s->replay.load(std::memory_order_acquire);
        bool test = earlyOn.load(std::memory_order_relaxed) == 2;
        use = (const uint16_t*)rec;
        bool written = false;
        if (out && full) g_jobs[4].fetch_add(1, std::memory_order_relaxed);
        if (out && fits && replay && test) {
            written = handleGuarded(s, st, (uint8_t*)src, use, false, earlyUnset.load(std::memory_order_relaxed), true);
            if (written) g_jobs[5].fetch_add(1, std::memory_order_relaxed);
        }
        if (out) g_jobs[!replay ? 11 : !have ? 10 : !fits ? 9 : 6].fetch_add(1, std::memory_order_relaxed);
        if (role == 1 && fits && replay && test) after = true;
        if (traceTake()) {
            char pairs[200] = "";
            if (map && !full) {  // the table: its count (u16), then 8 u16 an entry, four pairs source > destination, then one more count
                const uint16_t* m = (const uint16_t*)map;
                uint32_t n = m[0];
                int at = 0;
                for (uint32_t e = 0; e < n && e < 2; e++)
                    for (int p = 0; p < 4; p++)
                        at += snprintf(pairs + at, sizeof pairs - at, "%s%x>%x", p || e ? "," : "", m[1 + e * 8 + p * 2], m[2 + e * 8 + p * 2]);
                logf("job: copy of the body in slot %d: dst %p, src %p, %s the pose frame; the table %p of %u entries (then %u), its pairs %s; size %u (the table's frame %u); the whole buffer %d, filled first %d; the pass: %s%s%s",
                     (int)(s - g_slots), (void*)dst, (void*)src, have ? (src == last ? "src is" : dst == last ? "dst is" : "neither is") : "not known against",
                     (void*)map, n, m[1 + n * 8], pairs, size, tbytes, full ? 1 : 0, zero ? 1 : 0, roleNames(role),
                     written ? ", the recording written into the source first" : "", after ? ", the recording goes into it after the fill" : "");
            } else
                logf("job: copy of the body in slot %d: dst %p, src %p, %s the pose frame; the table %p; size %u (the table's frame %u); the whole buffer %d, filled first %d; the pass: %s%s%s",
                     (int)(s - g_slots), (void*)dst, (void*)src, have ? (src == last ? "src is" : dst == last ? "dst is" : "neither is") : "not known against",
                     (void*)map, size, tbytes, full ? 1 : 0, zero ? 1 : 0, roleNames(role),
                     written ? ", the recording written into the source first" : "", after ? ", the recording goes into it after the fill" : "");
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    uintptr_t r = g_origCopyJob(job);
    if (after) {  // the test earlyc 2: the frame of the pass is filled
        __try {
            if (s->replay.load(std::memory_order_acquire) && use && handleGuarded(s, st, (uint8_t*)dst, use, false, earlyUnset.load(std::memory_order_relaxed), true)) g_jobs[5].fetch_add(1, std::memory_order_relaxed);
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    return r;
}
// The body's own pose jobs only. A body known by its bones (findKindred) was taken for it until build 60, and that knew any pose
// job that reads a frame of the address a body's pose frame had (frames are pooled) and has as many groups: in 13 s of the trace
// of 2026-12-23 (the camera turning) it gave 40 pose jobs of other skeletons to three bodies, with their tables and their records,
// and the copies of those bodies were written by a table of another frame: stretched polygons, and a write past a smaller frame.
static uintptr_t hkPoseJob(uintptr_t job) {
    t_post.n = 0;  // a write never waits past the job it was made in
    if (!g_top.load(std::memory_order_relaxed)) return g_origPoseJob(job);
    __try {
        uintptr_t frame = *(uintptr_t*)(job + 0x28), st = *(uintptr_t*)(job + 0x30), perf = *(uintptr_t*)(job + 0x40);
        const uint16_t* rec = (const uint16_t*)*(uintptr_t*)(job + 0x38);
        Slot* s = frame && rec && st ? find(st) : nullptr;
        if (s) {
            face::onPoseJob((int)(s - g_slots), job);  // the face beside this body (task 2а): its pose step reads and writes with this hook — MinHook allows one detour per address
            if (syncIs((int)(s - g_slots))) logf("sync: pose job %.4f frame %u sample %u clip %.4f", nowSec(), frameNo(), s->sampleSeq.load(std::memory_order_relaxed), (double)s->clipAt.load(std::memory_order_relaxed));
            if (perf) s->owner.store(perf - 0xB0, std::memory_order_relaxed);
            g_jobs[0].fetch_add(1, std::memory_order_relaxed);
            s->poses.fetch_add(1, std::memory_order_relaxed);
            s->stamps[s->stampN.fetch_add(1, std::memory_order_relaxed) & 255] = nowSec();
            if (g_countSince.load(std::memory_order_relaxed) == 0) g_countSince.store(nowSec(), std::memory_order_relaxed);  // before the first count: from the first pass
            if (perf) {  // the detail its animation object goes by: the jobs of a pass are made by it (0x74780 reads it at +0x10 of the object)
                uintptr_t anim = perf - 0xB0 - 0x38;
                if (anim > 0x40) s->animLod.store(*(const uint8_t*)(anim + 0x10), std::memory_order_relaxed);
            }
            if (g_cfg.diagnostics) bonesLook(*s, st);  // the skeleton as the pass before and what followed it left it
            if (perf) {  // the table of the pass is the body's: *(body + 0x88) + 0x20 (0 if not: then the reading of it is wrong)
                uintptr_t cur = game::rd<uintptr_t>(perf - 0xB0 + 0x88);
                if (cur + 0x20 != (uintptr_t)rec) g_jobs[14].fetch_add(1, std::memory_order_relaxed);
            }
            // The pass is done. Its frame is known for certain now: what filled it (the last whole copy that wrote it) names the
            // buffer the next pass is filled from and the bytes of its frame, and the whole copies made out of it are counted,
            // known as they ran or not.
            bool found = false;
            uint32_t fillKnown = 0, drains = 0, drainsKnown = 0, bytes = s->jobBytes.load(std::memory_order_relaxed);
            uintptr_t made[8] = {};
            uint32_t madeBytes[8] = {}, madeN = 0;
            AcquireSRWLockExclusive(&s->jobLock);
            for (uint32_t n = 0; n < s->ringN && n < 8; n++) {
                const Slot::Whole& w = s->ring[n];
                if (w.src == frame && w.dst != frame && w.size) {
                    drains++;
                    if (w.role >= 2 && w.role <= 4) drainsKnown++;
                    if (madeN < 8) {
                        made[madeN] = w.dst;
                        madeBytes[madeN] = w.size;
                        madeN++;
                    }
                }
                if (w.dst == frame && w.src && w.src != frame) {
                    s->fromBuffer = w.src;
                    bytes = w.size;
                    found = true;
                    if (w.role == 1) fillKnown++;
                }
            }
            s->passFill = 0;
            s->ringN = 0;
            ReleaseSRWLockExclusive(&s->jobLock);
            uintptr_t oldRec = s->jobRec.load(std::memory_order_relaxed);
            uint32_t oldBytes = s->jobBytes.load(std::memory_order_relaxed);
            noteJob(*s, st, frame, (uintptr_t)rec, bytes);
            g_jobs[found ? 1 : 2].fetch_add(1, std::memory_order_relaxed);
            g_jobs[3].fetch_add(fillKnown, std::memory_order_relaxed);
            g_jobs[7].fetch_add(drains - drainsKnown, std::memory_order_relaxed);
            bool replay = s->replay.load(std::memory_order_acquire);
            // The commit: the copies the pass made out of this frame are what hair, lashes and cloth are worked out from, and they
            // were made before this job. The frame's table is known for certain now: every such copy, as large as the frame, is
            // written where it was made, with the recording. Nothing is written by a table of another pass.
            uint32_t committed = 0;
            if (replay && bytes && earlyOn.load(std::memory_order_relaxed) >= 1)
                for (uint32_t n = 0; n < madeN; n++)
                    if (madeBytes[n] == bytes && handleGuarded(s, st, (uint8_t*)made[n], rec, false, earlyUnset.load(std::memory_order_relaxed), true)) committed++;
            if (committed) {
                g_jobs[12].fetch_add(1, std::memory_order_relaxed);
                g_jobs[13].fetch_add(committed, std::memory_order_relaxed);
                earlyBy.fetch_add(committed, std::memory_order_relaxed);
            }
            if (g_cfg.diagnostics && oldRec && ((uintptr_t)rec != oldRec || bytes != oldBytes)) {  // a body's table gives way to another: said once a second
                g_jobs[15].fetch_add(1, std::memory_order_relaxed);
                static std::atomic<double> saidAt{0};
                double now = nowSec(), was = saidAt.load(std::memory_order_relaxed);
                if (now - was > 1 && saidAt.compare_exchange_strong(was, now))
                    logf("the table of the body in slot %d gives way to another: %p (a frame of %u bytes) to %p (%u)", (int)(s - g_slots), (void*)oldRec, oldBytes, (void*)rec, bytes);
            }
            if (traceTake())
                logf("job: pose of the body in slot %d: skeleton %p, frame %p, table %p (a frame of %u bytes), its record %p; it replays %d, the fill of its pass %s, its whole copies out of the frame %u (%u known as they ran), committed %u",
                     (int)(s - g_slots), (void*)st, (void*)frame, (void*)rec, bytes, (void*)(perf ? perf - 0xB0 : 0), replay ? 1 : 0,
                     found ? "found" : "not found", drains, drainsKnown, committed);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return g_origPoseJob(job);
}
static void handle(Slot* s, uintptr_t st, uint8_t* frame, const uint16_t* rec, bool kindred = false, int unset = 0, bool replayOnly = false) {
    thread_local std::unique_ptr<Uses> uses;
    if (!uses) uses = std::make_unique<Uses>();
    if (kindred && !s->replay.load(std::memory_order_acquire)) return;  // a copy is only played into, never taken a pose from
    if (s->replay.load(std::memory_order_acquire)) {
        if (kindred && kindreded.fetch_add(1, std::memory_order_relaxed) == 0) logf("the engine poses this body's bones once more in copies: the recording's pose goes into them too");
        AcquireSRWLockShared(&s->lock);
        if (s->replay) {
            s->frameAddr.store((uintptr_t)frame, std::memory_order_relaxed);
            write(*s, st, frame, rec, *uses, unset);
            replayed++;
            jerkNote(s, kindred, t_poseCaller);
        }
        ReleaseSRWLockShared(&s->lock);
    } else if (!replayOnly && s->want.load(std::memory_order_acquire)) {  // an early write never takes a capture
        AcquireSRWLockExclusive(&s->lock);
        if (s->want) { s->frameAddr.store((uintptr_t)frame, std::memory_order_relaxed); capture(*s, st, frame, rec, *uses); s->want = false; s->done = true; captured++; }
        ReleaseSRWLockExclusive(&s->lock);
    } else if (!replayOnly && !kindred && (g_cfg.hands || g_cfg.diagnostics) && s->done.load(std::memory_order_acquire) && (uintptr_t)frame != s->frameAddr.load(std::memory_order_relaxed)) {
        // Another evaluation of the same skeleton after the capture of this frame (before the recorder takes it): its frame may hold
        // channels for the bones of the hands the first had none (pose.cpp, the measure and the test "hands")
        Skel s2;
        if (skel(st, s2)) {
            AcquireSRWLockExclusive(&s->lock);
            if (!s->replay.load(std::memory_order_relaxed) && !s->want.load(std::memory_order_relaxed) && s->done.load(std::memory_order_relaxed) && (uintptr_t)frame != s->frameAddr.load(std::memory_order_relaxed)) {
                s->handLater++;
                s->handLaterBones += handFill(*s, s2, rec, *uses, frame);
            }
            ReleaseSRWLockExclusive(&s->lock);
        }
    }
}
static bool handleGuarded(Slot* s, uintptr_t st, uint8_t* frame, const uint16_t* rec, bool kindred, int unset, bool replayOnly) {
    __try { handle(s, st, frame, rec, kindred, unset, replayOnly); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// ---- task 18, from Vice Editor's feedCloth (posehook.cpp): the cloth and hair of a body are worked out from their own job, and
// left to the engine they followed the body's idle while the recording held it — worst on a body aloose let the freeze go of (the
// cloth and hair of an unfrozen body broke, tasks.md 18/19). The recording is written into the cloth frame too when the job is the
// body's own: its layout the component's, as many bytes as the frame the body's last pose job named. Off unless "acloth 1".
static std::atomic<uint32_t> g_clothJobs{0}, g_clothFed{0}, g_clothOdd{0};
static std::atomic<bool> g_clothFault{false};
void onClothJob(uintptr_t job) {
    if (!g_cfg.actorClothFeed || g_clothFault.load(std::memory_order_relaxed)) return;
    __try {
        uintptr_t frame = *(uintptr_t*)(job + 0x28);
        const uint8_t* layout = *(const uint8_t**)(job + 0x30);
        const uint8_t* component = *(const uint8_t**)(job + 0x38);
        if (!frame || !layout || !component) return;
        const uint8_t* a = *(const uint8_t**)(component + 0x98);
        const uint8_t* b = a ? *(const uint8_t**)(a + 0x80) : nullptr;
        uintptr_t st = b ? *(uintptr_t*)(b + 0x40) : 0;
        if (!st) return;
        Slot* s = find(st);
        uintptr_t jst = 0, jframe = 0, jrec = 0;
        uint32_t tbytes = 0;
        bool mine = s && s->replay.load(std::memory_order_acquire) && jobFrameOf(*s, jst, jframe, jrec, tbytes) && jst == st && jrec && tbytes;
        bool same = mine && *(uint64_t*)(layout + 0x28) == *(uint64_t*)(component + 8 + 0x28) && *(uint32_t*)(layout + 0x34) == tbytes && *(uint32_t*)(layout + 0x34) == *(uint32_t*)(component + 8 + 0x34);
        if (!same) {  // not a body on stage, or its layout is not the component's: left to the game, as Vice Editor leaves them too
            uint32_t n = g_clothOdd.fetch_add(1, std::memory_order_relaxed) + 1;
            if (n == 200 && g_cfg.diagnostics && !g_clothFed.load(std::memory_order_relaxed))
                logf("200 cloth jobs are not of the bodies on stage (their layout is not the component's, or no replay of them): nothing fed to the cloth (the test acloth)");
            return;
        }
        g_clothJobs.fetch_add(1, std::memory_order_relaxed);
        if (handleGuarded(s, st, (uint8_t*)frame, (const uint16_t*)jrec, false, earlyUnset.load(std::memory_order_relaxed), true)) {
            if (g_clothFed.fetch_add(1, std::memory_order_relaxed) == 0 && g_cfg.diagnostics)
                logf("cloth job of the body in slot %d: the recording is fed to the cloth frame too (the test acloth)", (int)(s - g_slots));
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (!g_clothFault.exchange(true)) logf("a cloth job faulted: the feeding of the cloth is off for good (the test acloth)");
    }
}
// The engine poses the same bones once more into copies (the animation director's own frame among them), and hair, lashes and cloth
// are worked out from those: left to the engine they showed the body's own idle animation while the body stood in the clip's pose
// ("two bodies at once", seen in game, 2026-12-23). The first argument of such an evaluation is not the skeleton the slot follows,
// but it holds the same groups' bone data: by them the body is known.
// ... but it holds the same groups' bone data (their addresses), by which alone it is known since build 61: by the sizes of the
// groups and the frame's address it was known before, and frames are pooled.
static Slot* findKindred(uintptr_t st, uintptr_t frame) {
    uint32_t n = 0;
    if (!game::safeRead((void*)(st + 0x14), &n, 4) || !n || n >= kMostGroups) return nullptr;
    uintptr_t id[kMostGroups];
    if (!game::safeRead((void*)(st + 0x18), id, n * 8)) return nullptr;
    int top = g_top.load(std::memory_order_acquire);
    for (int i = 0; i < top; i++) {
        Slot& s = g_slots[i];
        if (!s.replay.load(std::memory_order_acquire) || s.groups != n) continue;
        bool same = true;
        for (uint32_t g = 0; same && g < n; g++) same = s.pid[g] == id[g];
        if (same) return &s;
    }
    return nullptr;  // not by the frame's address alone: frames are pooled, and that gave other bodies' evaluations a body's recording (builds 41 to 60)
}
// ---- the trace: what evaluates and copies the bones of the bodies held (the dev command "ptrace")
static std::atomic<double> g_traceUntil{0};
static std::atomic<bool> g_traceOn{false};
static std::atomic<uint32_t> g_eval[5][3];   // per place the pose routine is called from: not a body held, the body, a copy of it
static std::atomic<uint32_t> g_copy[4][3];   // per place the copying is called from: of other bones, from a held body's bones, into them
// The sources the copies read from (the trace): each place met, how often, and whether the body's skeleton or its bones are
// named near it (which container of the body's it is)
struct Source { std::atomic<uintptr_t> at{0}; std::atomic<uint32_t> n{0}; };
static Source g_sources[16384];
static size_t sourceSlot(uintptr_t src) {
    size_t h = (size_t)((src >> 6) * 2654435761u) & 16383;
    for (int k = 0; k < 32; k++, h = (h + 1) & 16383) {
        uintptr_t cur = g_sources[h].at.load(std::memory_order_relaxed);
        if (cur == src) return h;
        if (cur == 0 && g_sources[h].at.compare_exchange_strong(cur, src)) return h;
    }
    return 16383;
}
static std::atomic<uintptr_t> g_traceBody{0}, g_traceArr{0}, g_traceFrame{0}, g_traceRec{0};
static const uint32_t kPoseSites[4] = {0x48AB43B, 0x4DA56C8, 0x2BB4569, 0x329766};  // the pose job, 4DA5670, 2BB4390, 329710
static const uint32_t kCopySites[3] = {0x48ADB6E, 0x2BB3F47, 0x907D9};               // the copy job, the job of the expressions, 90720
static int siteOf(uint32_t rva, const uint32_t* sites, int n) {
    for (int i = 0; i < n; i++)
        if (sites[i] == rva) return i;
    return n;
}
using CopyFn = void (*)(uintptr_t, uintptr_t, uintptr_t, uint32_t, int8_t, int8_t);
static CopyFn g_origCopy;
static void hkCopy(uintptr_t dst, uintptr_t src, uintptr_t map, uint32_t size, int8_t full, int8_t zero) {
    if (g_traceOn.load(std::memory_order_relaxed)) {
        if (src) g_sources[sourceSlot(src)].n.fetch_add(1, std::memory_order_relaxed);
        int site = siteOf((uint32_t)((uintptr_t)_ReturnAddress() - (uintptr_t)game::base), kCopySites, 3);
        int what = 0;
        for (int i = 0; i < g_top.load(std::memory_order_relaxed) && !what; i++) {
            Slot& s = g_slots[i];
            if (!s.replay.load(std::memory_order_relaxed) || !s.groups) continue;
            uintptr_t arr = s.arr.load(std::memory_order_relaxed);
            if (src >= arr && src < arr + 0x60ULL * s.bones) what = 1;
            else if (dst >= arr && dst < arr + 0x60ULL * s.bones) what = 2;
        }
        g_copy[site][what].fetch_add(1, std::memory_order_relaxed);
    }
    g_origCopy(dst, src, map, size, full, zero);
}
static void traceDone() {
    logf("trace: evaluations of bones in %.0f s: the pose job %u (a body held %u, a copy of it %u), 4DA5670 %u (%u, %u), 2BB4390 %u (%u, %u), 329710 %u (%u, %u), other %u (%u, %u)",
         nowSec() - (g_traceUntil.load(std::memory_order_relaxed) - g_cfg.traceSeconds), g_eval[0][0].load(), g_eval[0][1].load(), g_eval[0][2].load(), g_eval[1][0].load(), g_eval[1][1].load(), g_eval[1][2].load(),
         g_eval[2][0].load(), g_eval[2][1].load(), g_eval[2][2].load(), g_eval[3][0].load(), g_eval[3][1].load(), g_eval[3][2].load(), g_eval[4][0].load(), g_eval[4][1].load(), g_eval[4][2].load());
    {  // where the copies read from: the body followed by the trace names its skeleton and its bones near a source, or not
        uintptr_t S = g_traceBody.load(std::memory_order_relaxed), arr = g_traceArr.load(std::memory_order_relaxed);
        static std::atomic<uint32_t> saidHits{0};
        uint32_t distinct = 0, said = 0;
        for (auto& t : g_sources) {
            uintptr_t src = t.at.load(std::memory_order_relaxed);
            uint32_t n = t.n.load(std::memory_order_relaxed);
            if (!src || !n || n < 3) continue;
            distinct++;
            if (said >= 14) continue;
            intptr_t off = 0;
            int kind = 0;
            for (intptr_t d = -0x3000; d <= 0x3000 && !kind; d += 0x1000) {  // a page of the source's surroundings at a time
                uint8_t b[0x1000 + 8];
                bool ok = false;
                __try { memcpy(b, (void*)(src + d), sizeof b); ok = true; } __except (EXCEPTION_EXECUTE_HANDLER) {}
                if (!ok) continue;
                for (size_t q = 0; q + 8 <= sizeof b; q += 8) {
                    uintptr_t v;
                    memcpy(&v, b + q, 8);
                    if ((S && v == S) || (arr && v == arr)) { kind = v == S ? 1 : 2; off = d + (intptr_t)q; break; }
                }
            }
            if (kind) {
                said++;
                float mean[2] = {0.f, 0.f};
                int cnt[2] = {0, 0};
                for (int lay = 0; lay < 2; lay++)
                    for (int r = 0; r < 48; r++) {  // the heights of the first 48 transforms, read two ways: a position each 32 bytes, and one at +16
                        float f[4];
                        if (game::safeRead((void*)(src + r * 32 + lay * 16), f, 16) && std::isfinite(f[0]) && std::isfinite(f[1]) && std::isfinite(f[2]) && std::abs(f[0]) < 50.f && std::abs(f[1]) < 50.f && std::abs(f[2]) < 50.f) { mean[lay] += f[2]; cnt[lay]++; }
                    }
                logf("trace: a copy reads from %p, %u times: the body's %s is at that %+.0f bytes; the mean height of its first transforms: %.2f (as pos each 32 B), %.2f (at +16); the lift now %.1f", (void*)src, n, kind == 1 ? "skeleton" : "bones", (double)off,
                     cnt[0] ? mean[0] / cnt[0] : 0.f, cnt[1] ? mean[1] / cnt[1] : 0.f, (double)g_cfg.lift);
            }
        }
        logf("trace: the body %p, its bones %p, posed from the frame %p and the table %p; %u places the copies read from (%u name this body)", (void*)S, (void*)arr, (void*)g_traceFrame.load(), (void*)g_traceRec.load(), distinct, said);
    }
    logf("trace: copies of bones: the copy job %u (from a held body's bones %u, into them %u), the expressions job %u (%u, %u), 90720 %u (%u, %u), other %u (%u, %u)",
         g_copy[0][0].load(), g_copy[0][1].load(), g_copy[0][2].load(), g_copy[1][0].load(), g_copy[1][1].load(), g_copy[1][2].load(), g_copy[2][0].load(), g_copy[2][1].load(), g_copy[2][2].load(),
         g_copy[3][0].load(), g_copy[3][1].load(), g_copy[3][2].load());
}
// The engine's second evaluation of a pose (game+0x48AB040): a job that reads the same animation frame, skeleton and channel
// table as the pose routine, in the same places of its job (+0x28, +0x30, +0x38), without going through that routine. It reads
// the frame as the animation left it unless the recording is written there first: that is done here as it is in the routine.
// (The copies that draw a body's hair and cloth from were seen to be made from what it leaves: "another body", 2026-12-23.)
using JobFn = uintptr_t (*)(uintptr_t);
static bool siteOk2() {
    static int ready = -1;
    if (ready < 0) ready = game::siteOk(S_POSE_JOB2);
    return ready != 0;
}
static JobFn g_origJob2;
static std::atomic<uint32_t> job2ed{0};
static uintptr_t hkPoseJob2(uintptr_t job) {
    t_post.n = 0;
    if (!g_top.load(std::memory_order_relaxed)) {
        __try {
            uintptr_t st = *(uintptr_t*)(job + 0x30), frame = *(uintptr_t*)(job + 0x28);
            const uint16_t* rec = (const uint16_t*)*(uintptr_t*)(job + 0x38);
            if (st && frame && rec) {
                Slot* s = find(st);
                bool kindred = false;
                if (!s && g_cfg.poseCopies) { s = findKindred(st, frame); kindred = true; }
                if (s && (!kindred || s->replay.load(std::memory_order_acquire))) {
                    if (handleGuarded(s, st, (uint8_t*)frame, rec, kindred, poseRest.load(std::memory_order_relaxed) ? 1 : 0, false)) jerkNote(s, true, 0xFFFFFFFFu);
                    if (kindred) {  // how much of the bodies goes through the second evaluation: said every ten seconds
                        if (job2ed.fetch_add(1, std::memory_order_relaxed) == 0) logf("the second evaluation of a pose takes the recording's pose too");
                        static std::atomic<double> at{0};
                        double a = at.load(std::memory_order_relaxed), now = nowSec();
                        if (now - a > 10 && at.compare_exchange_strong(a, now)) logf("the second evaluation of a pose: %u evaluations of bodies held took the recording's pose in %.0f s", job2ed.exchange(0, std::memory_order_relaxed), now - a);
                    }
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    return g_origJob2(job);
}
// After the pose routine: the bones of the hands the write could not reach by a channel (the test "hands"), and the engine's own
// rebuilding of the object transforms out of all the local ones, as 0x4DA4D50 does after a pose. On the job's thread, while the job
// holds the skeleton.
static void postHands(uintptr_t st) {
    Post p = t_post;
    t_post.n = 0;
    static int ready = -1;
    if (ready < 0) ready = game::siteOk(S_POSE_OBJECTS) ? 1 : 0;
    if (!ready) return;
    __try {
        Skel s;
        if (!skel(st, s)) return;
        uintptr_t arr = game::rd<uintptr_t>(st);
        if (!arr) return;
        uint32_t wrote = 0;
        for (uint32_t k = 0; k < p.n; k++) {
            uint32_t b = p.bone[k];
            if (b >= s.bones || s.slots[b] < 0) continue;
            memcpy((void*)(arr + (uintptr_t)(uint16_t)s.slots[b] * 0x30), &p.q[k], 16);
            wrote++;
        }
        if (wrote) game::fn<void (*)(uintptr_t)>(S_POSE_OBJECTS.rva)(st);
        g_posted.fetch_add(wrote, std::memory_order_relaxed);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
static void hkEvalPose(uintptr_t st, uint8_t* frame, const uint16_t* rec) {
    calls.fetch_add(1, std::memory_order_relaxed);
    t_post.n = 0;
    t_poseCaller = jerkUntil.load(std::memory_order_relaxed) > 0 ? (uint32_t)((uintptr_t)_ReturnAddress() - (uintptr_t)game::base) : 0;
    if (g_top.load(std::memory_order_relaxed)) {
        Slot* s = find(st);
        if (s) {  // by which call of the engine: the pose job stamps its own passes (jrate), the other three are counted here
            uint32_t rva = (uint32_t)((uintptr_t)_ReturnAddress() - (uintptr_t)game::base);
            for (int k = 0; k < 4; k++)
                if (kPoseSites[k] == rva) { s->sites[k].fetch_add(1, std::memory_order_relaxed); break; }
        }
        bool kindred = false;
        if (!s && g_cfg.poseCopies) { s = findKindred(st, (uintptr_t)frame); kindred = s != nullptr; }
        if (s) {  // jsync, jstack: an asking where the bones are (not the pose job's call: it has its line of its own)
            uint32_t rva = (uint32_t)((uintptr_t)_ReturnAddress() - (uintptr_t)game::base);
            if (rva != kPoseSites[0]) {
                if (syncIs((int)(s - g_slots))) logf("sync: asked    %.4f frame %u sample %u clip %.4f from %X", nowSec(), frameNo(), s->sampleSeq.load(std::memory_order_relaxed), (double)s->clipAt.load(std::memory_order_relaxed), rva);
                if (g_stackLeft.load(std::memory_order_relaxed) > 0) stackTake("stack", rva, g_stackLeft);
            }
        }
        if (g_traceOn.load(std::memory_order_relaxed)) {
            double until = g_traceUntil.load(std::memory_order_relaxed);
            if (nowSec() > until) { if (g_traceOn.exchange(false)) traceDone(); }
            else {
                g_eval[siteOf((uint32_t)((uintptr_t)_ReturnAddress() - (uintptr_t)game::base), kPoseSites, 4)][s ? (kindred ? 2 : 1) : 0].fetch_add(1, std::memory_order_relaxed);
                if (s && !kindred && (uintptr_t)st == g_traceBody.load(std::memory_order_relaxed)) { g_traceFrame = (uintptr_t)frame; g_traceRec = (uintptr_t)rec; }
            }
        }
        if (kindred && g_cfg.diagnostics) {  // how much of the body is posed in copies: said every ten seconds
            static std::atomic<uint32_t> n{0};
            static std::atomic<double> at{0};
            if (n.fetch_add(1, std::memory_order_relaxed) == 0) at.store(nowSec(), std::memory_order_relaxed);
            double a = at.load(std::memory_order_relaxed), now = nowSec();
            if (now - a > 10 && at.compare_exchange_strong(a, now)) { logf("the recording's pose went into other evaluations of the bodies' bones: %u in %.0f s", n.exchange(0, std::memory_order_relaxed), now - a); }
        }
        if (s && (!kindred || s->replay.load(std::memory_order_acquire)))
            if (!handleGuarded(s, st, frame, rec, kindred, poseRest.load(std::memory_order_relaxed) ? 1 : 0, false)) {
                s->state = 0;  // the lock may be left held: this slot is retired
                static std::atomic<int> said{0};
                if (said++ < 5) logf("the pose of a skeleton faulted: left to the game");
            }
    }
    g_orig(st, frame, rec);
    if (t_post.n) postHands(st);
}

bool install() {
    void* t = game::base + S_EVAL_POSE.rva;
    MH_STATUS a = MH_CreateHook(t, (void*)&hkEvalPose, (void**)&g_orig), b = a == MH_OK ? MH_EnableHook(t) : a;
    logf("pose hook: %s", MH_StatusToString(b));
    {  // the jobs with it: the look at what copies a body's frames (jtrace), and the test earlyc
        static int ready = -1;
        if (ready < 0) ready = game::siteOk(S_COPY_JOB) && game::siteOk(S_POSE_JOB);
        MH_STATUS c = MH_ERROR_NOT_CREATED, d = MH_ERROR_NOT_CREATED;
        if (ready) {
            c = MH_CreateHook(game::base + S_COPY_JOB.rva, (void*)&hkCopyJob, (void**)&g_origCopyJob);
            if (c == MH_OK) c = MH_EnableHook(game::base + S_COPY_JOB.rva);
            d = MH_CreateHook(game::base + S_POSE_JOB.rva, (void*)&hkPoseJob, (void**)&g_origPoseJob);
            if (d == MH_OK) d = MH_EnableHook(game::base + S_POSE_JOB.rva);
            if (d == MH_OK) face::poseStepOn();  // the faces' pose step runs with this hook (face.cpp): the cloth step yields to it, as in Vice Editor
        }
        logf("the copy job of a skeleton, hooked: %s; the pose job: %s", MH_StatusToString(c), MH_StatusToString(d));
        logf("the recording goes into the pose frame of a body held before the copies are made out of it (earlyc 0 turns it off)");
    }
    {  // the conversion before the drawing, for the dev command "jconv" and the timeline of jsync
        MH_STATUS c = convReady() ? MH_CreateHook(game::base + S_CONVERT.rva, (void*)&hkConv, (void**)&g_origConv) : MH_ERROR_NOT_CREATED;
        if (c == MH_OK) c = MH_EnableHook(game::base + S_CONVERT.rva);
        g_convHooked = c == MH_OK;
        logf("the conversion of a skeleton before the drawing (55D45C0), hooked: %s", MH_StatusToString(c));
    }
    {  // the second evaluation with it
        MH_STATUS c = siteOk2() ? MH_CreateHook(game::base + S_POSE_JOB2.rva, (void*)&hkPoseJob2, (void**)&g_origJob2) : MH_ERROR_NOT_CREATED;
        if (c == MH_OK) c = MH_EnableHook(game::base + S_POSE_JOB2.rva);
        logf("the second evaluation of a pose, hooked: %s", MH_StatusToString(c));
    }
    return b == MH_OK;
}

uintptr_t bodyOf(int slot) { return slot >= 0 && slot < kSlots ? g_slots[slot].owner.load(std::memory_order_relaxed) : 0; }
int animDetail(int slot) {
    if (slot < 0 || slot >= kSlots || !g_slots[slot].owner.load(std::memory_order_relaxed)) return -1;
    return g_slots[slot].animLod.load(std::memory_order_relaxed);
}
HandStat handStat(int slot) {
    HandStat h;
    if (slot < 0 || slot >= kSlots) return h;
    Slot& s = g_slots[slot];
    AcquireSRWLockShared(&s.lock);
    h.looks = s.handLooks; h.bones = s.handBones; h.none = s.handNone; h.shared = s.handShared; h.marker = s.handMarker;
    h.other = s.handOther; h.otherMax = s.handOtherMax; h.moved = s.handMoved; h.movedMax = s.handMovedMax; h.taken = s.handTaken;
    h.later = s.handLater; h.laterBones = s.handLaterBones;
    ReleaseSRWLockShared(&s.lock);
    return h;
}

int acquire() {
    for (int i = 0; i < kSlots; i++)
        if (!g_slots[i].used) {
            Slot& s = g_slots[i];
            s.used = true;
            s.state = 0;
            s.dressed = false;
            s.want = s.done = s.replay = false;
            s.groups = 0;
            s.owner = s.jobFrame = s.jobRec = s.jobSt = 0;  // a slot takes no job's knowledge of the body that was in it
            s.fromBuffer = s.passFill = 0;
            s.ringN = 0;
            s.jobBytes = 0;
            s.handLooks = s.handBones = s.handNone = s.handShared = s.handMarker = s.handOther = s.handMoved = s.handTaken = s.handLater = s.handLaterBones = 0;
            s.handOtherMax = s.handMovedMax = 0.f;
            s.handL[0] = s.handL[1] = s.handR[0] = s.handR[1] = -1;
            s.handPrev.clear();
            s.taken.clear();
            s.handPrevHas = false;
            s.told = {};
            s.tilt = Quat{};
            s.turned = false;
            s.roots.clear();
            if (i >= g_top) g_top = i + 1;
            return i;
        }
    return -1;
}
void release(int i) {
    if (i < 0) return;
    face::unbind(i);  // the face beside the body goes with it (task 2а)
    g_slots[i].replay = g_slots[i].want = false;
    g_slots[i].state = 0;
    g_slots[i].owner = 0;
    g_slots[i].fromBuffer = g_slots[i].passFill = 0;
    g_slots[i].ringN = 0;
    g_slots[i].used = false;
}
void setSkeleton(int i, uintptr_t st) {
    if (i >= 0 && g_slots[i].state != st) {  // asked every tick; only a change binds the face again (task 2а)
        g_slots[i].state = st;
        face::bind(i, st, g_slots[i].replay.load(std::memory_order_relaxed));
    }
}
void setDressed(int i, bool on) { if (i >= 0) { g_slots[i].dressed = on; if (on) g_slots[i].told = {}; } }  // told of the map again once dressed
void requestCapture(int i) { if (i >= 0) { g_slots[i].done = false; g_slots[i].want.store(true, std::memory_order_release); } }
bool takeCapture(int i, Frame& out) {
    if (i < 0 || !g_slots[i].done) return false;
    Slot& s = g_slots[i];
    if (!TryAcquireSRWLockExclusive(&s.lock)) return false;
    std::swap(out, s.frame);
    s.done = false;
    ReleaseSRWLockExclusive(&s.lock);
    return !out.bones.empty();
}
void setReplay(int i, const Layout& l, std::vector<Bone>& bones, float at, const Quat* tilt) {
    if (i < 0) return;
    Slot& s = g_slots[i];
    for (int n = 0; !TryAcquireSRWLockExclusive(&s.lock); n++) {
        if (n > 2000) return;  // this frame keeps the last pose
        YieldProcessor();
    }
    if (!(s.frame.layout == l)) s.frame.layout = l;
    s.frame.bones.swap(bones);
    s.sampleSeq.fetch_add(1, std::memory_order_relaxed);
    s.clipAt.store(at, std::memory_order_relaxed);
    s.tilt = tilt ? *tilt : Quat{};
    s.turned = tilt && !(tilt->x == 0.f && tilt->y == 0.f && tilt->z == 0.f);
    if (s.turned && !s.rootsSaid && g_cfg.diagnostics) {  // once a slot: which bones take the turn
        s.rootsSaid = true;
        std::string r;
        for (uint32_t b : s.roots) r += (r.empty() ? "" : " ") + std::to_string(b);
        logf("pose slot %d: the bones that hang off the entity, to take the turn the engine took off the matrix: [%s] (%u bones in all)", i, r.c_str(), s.bones);
    }
    bool mapped = mapSkeleton(s, l);  // this skeleton's groups against the layout
    s.replay.store(true, std::memory_order_release);
    ReleaseSRWLockExclusive(&s.lock);
    face::bind(i, s.state.load(std::memory_order_relaxed), true);  // the face of this body is driven from now on (task 2а); not under the slot's lock: bind may wait for a pass
    if (mapped && s.dressed && !s.dressTold && s.groups > 1) {  // once dressed: which garment of the recording each of its garments takes
        s.dressTold = true;
        std::string m;
        for (uint32_t g = 1; g < s.groups; g++) m += (g > 1 ? " " : "") + (s.to[g] >= 0 ? std::to_string(l.groups[s.to[g]]) + "@" + std::to_string(s.to[g]) : "-");
        logf("pose slot %d dressed: its garments [%s] take the recording's [%s]", i, groupList(s.pg, s.groups).c_str(), m.c_str());
    }
    if (g_cfg.diagnostics && mapped && !(s.told == l)) {  // said once per slot and layout, when some of it has no counterpart
        s.told = l;
        int missing = 0;
        for (uint32_t g = 1; g < s.groups; g++) missing += s.to[g] < 0;
        bool body = l.groups.empty() || l.groups[0] != s.pg[0];
        if (missing || body)
            logf("pose slot %d: the recording's layout has %u groups [%s], this skeleton %u [%s]: %d of its garments have no counterpart%s", i, (unsigned)l.groups.size(),
                 groupList(l.groups.data(), (unsigned)l.groups.size()).c_str(), s.groups, groupList(s.pg, s.groups).c_str(), missing, body ? "; the body differs in size and goes by index" : "");
    }
}
void clearReplay(int i) { if (i >= 0) { g_slots[i].replay = false; face::unbind(i); } }  // the face is left to the game with the body (task 2а); the next setReplay binds it again
void trace(float seconds) {
    static bool tried = false;
    if (!tried) {
        tried = true;
        MH_STATUS a = game::siteOk(S_POSE_COPY) ? MH_CreateHook(game::base + S_POSE_COPY.rva, (void*)&hkCopy, (void**)&g_origCopy) : MH_ERROR_NOT_CREATED;
        if (a == MH_OK) a = MH_EnableHook(game::base + S_POSE_COPY.rva);
        logf("copy hook: %s", MH_StatusToString(a));
        if (a != MH_OK) return;
    }
    for (auto& row : g_eval)
        for (auto& c : row) c = 0;
    for (auto& row : g_copy)
        for (auto& c : row) c = 0;
    for (auto& t : g_sources) { t.at = 0; t.n = 0; }
    g_traceBody = g_traceArr = g_traceFrame = g_traceRec = 0;
    for (int i = 0; i < g_top.load(std::memory_order_relaxed); i++) {  // the first body held whose bones are known
        Slot& s = g_slots[i];
        if (s.replay.load(std::memory_order_relaxed) && s.groups && s.arr.load(std::memory_order_relaxed)) { g_traceBody = s.state.load(std::memory_order_relaxed); g_traceArr = s.arr.load(std::memory_order_relaxed); break; }
    }
    g_cfg.traceSeconds = seconds;
    g_traceUntil = nowSec() + seconds;
    g_traceOn = true;
    logf("the trace of what evaluates and copies the bones of the bodies held: %.0f s", seconds);
}

// ---- pose track: quantised, only what differs from the reference pose -------------------------------------
static void packQuat(Quat q, uint8_t* o) {  // smallest three, 15 bits each
    float c[4] = {q.x, q.y, q.z, q.w};
    int m = 0;
    for (int i = 1; i < 4; i++) if (std::abs(c[i]) > std::abs(c[m])) m = i;
    float s = c[m] < 0 ? -1.f : 1.f;
    uint64_t v = m;
    for (int i = 0, sh = 2; i < 4; i++)
        if (i != m) {
            float f = std::clamp(c[i] * s / 0.70710678f, -1.f, 1.f);
            v |= uint64_t(std::lround((f * 0.5f + 0.5f) * 32766.f)) << sh;  // 32767 stays free: "default"
            sh += 15;
        }
    memcpy(o, &v, 6);
}
static Quat unpackQuat(const uint8_t* p) {
    uint64_t v = 0;
    memcpy(&v, p, 6);
    int m = v & 3;
    float c[4], sum = 0;
    for (int i = 0, sh = 2; i < 4; i++)
        if (i != m) {
            c[i] = (float((v >> sh) & 0x7FFF) / 32766.f * 2 - 1) * 0.70710678f;
            sum += c[i] * c[i];
            sh += 15;
        }
    c[m] = std::sqrt(std::max(0.f, 1 - sum));
    return {c[0], c[1], c[2], c[3]};
}

// A key's bytes: the masks of the bones whose turn and whose place differ from the layout's reference pose, then those turns (six bytes
// each) and those places (twelve each); "unset" is six or twelve 0xFF, and the largest of the three numbers of a turn is never written
static void buildKey(const Layout& layout, const std::vector<Bone>& bones, const std::vector<Bone>& ref, std::vector<uint8_t>& data) {
    uint32_t n = layout.bones, mb = (n + 7) / 8;
    size_t at = data.size();
    data.resize(at + 2 * mb + n * 18);
    uint8_t *qm = &data[at], *pm = qm + mb, *o = pm + mb;
    memset(qm, 0, 2 * mb);
    n = (uint32_t)std::min<size_t>({n, bones.size(), ref.size()});
    for (uint32_t i = 0; i < n; i++) {
        const Bone &b = bones[i], &r = ref[i];
        if (!b.qs) continue;
        bool same = b.qs == r.qs;
        if (same && b.qs == kValue) {
            float d = b.q.x * r.q.x + b.q.y * r.q.y + b.q.z * r.q.z + b.q.w * r.q.w, s = d < 0 ? -1.f : 1.f;
            same = std::abs(b.q.x - s * r.q.x) < 4e-4f && std::abs(b.q.y - s * r.q.y) < 4e-4f && std::abs(b.q.z - s * r.q.z) < 4e-4f && std::abs(b.q.w - s * r.q.w) < 4e-4f;
        }
        if (same) continue;
        qm[i >> 3] |= 1 << (i & 7);
        if (b.qs == kDefault) memset(o, 0xFF, 6);
        else packQuat(b.q, o);
        o += 6;
    }
    for (uint32_t i = 0; i < n; i++) {
        const Bone &b = bones[i], &r = ref[i];
        if (!b.ps) continue;
        if (b.ps == r.ps && (b.ps == kDefault || (std::abs(b.p.x - r.p.x) < 2e-4f && std::abs(b.p.y - r.p.y) < 2e-4f && std::abs(b.p.z - r.p.z) < 2e-4f))) continue;
        pm[i >> 3] |= 1 << (i & 7);
        if (b.ps == kDefault) memset(o, 0xFF, 12);
        else memcpy(o, &b.p, 12);
        o += 12;
    }
    data.resize(o - data.data());
}

void Track::add(float t, const Frame& f) {
    size_t s = 0;
    while (s < layouts.size() && !(layouts[s] == f.layout)) s++;
    if (s == layouts.size()) {  // a layout not met before: its first frame is the reference pose
        if (layouts.size() >= kMostLayouts) { misses++; return; }
        layouts.push_back(f.layout);
        refs.push_back(f.bones);
    }
    offsets.push_back(data.size());
    times.push_back(t);
    seg.push_back((uint8_t)s);
    buildKey(layouts[s], f.bones, refs[s], data);
}
uint32_t Track::owned(size_t k) const {
    static const uint8_t ff[6] = {255, 255, 255, 255, 255, 255};
    if (k >= times.size() || k >= offsets.size() || k >= seg.size()) return 0;
    uint32_t s = seg[k];
    if (s >= layouts.size() || s >= refs.size()) return 0;
    uint32_t n = layouts[s].bones, mb = (n + 7) / 8;
    const std::vector<Bone>& ref = refs[s];
    size_t a = offsets[k], b = k + 1 < offsets.size() ? offsets[k + 1] : data.size();
    if (a > b || a + 2 * mb > b || b > data.size()) return 0;
    const uint8_t *qm = &data[a], *o = qm + 2 * mb;
    uint32_t count = 0;
    for (uint32_t i = 0; i < n; i++) {  // the turns come first, a kept one after another
        bool kept = (qm[i >> 3] >> (i & 7) & 1) != 0 && o + 6 <= data.data() + b;
        if (kept) {
            if (memcmp(o, ff, 6) != 0) count++;  // a value written in the key
            o += 6;
        } else if (i < ref.size() && ref[i].qs == kValue) count++;  // as the reference pose: a value of its own, only not written out
    }
    return count;
}
bool Track::rekey(size_t k, const std::vector<Change>& put) {
    if (k >= times.size() || k >= offsets.size() || k >= seg.size() || seg[k] >= layouts.size() || put.empty()) return false;
    std::vector<Bone> all;
    decode(k, all);
    for (const Change& c : put) {
        if (c.bone >= all.size()) continue;
        if (c.place ? all[c.bone].ps == kNone : all[c.bone].qs == kNone) continue;  // no channel in the frame for this bone: nothing to give
        if (c.place) { all[c.bone].p = c.v.p; all[c.bone].ps = kValue; }
        else { all[c.bone].q = c.v.q; all[c.bone].qs = kValue; }
    }
    std::vector<uint8_t> fresh;
    fresh.reserve((size_t)(offsets[std::min(k + 1, offsets.size() - 1)] - offsets[k]) + 18 * put.size());
    buildKey(layouts[seg[k]], all, refs[seg[k]], fresh);
    size_t a = offsets[k], b = k + 1 < offsets.size() ? offsets[k + 1] : data.size();
    if (a > b || b > data.size()) return false;
    data.erase(data.begin() + (std::ptrdiff_t)a, data.begin() + (std::ptrdiff_t)b);
    data.insert(data.begin() + (std::ptrdiff_t)a, fresh.begin(), fresh.end());
    for (size_t i = k + 1; i < offsets.size(); i++) offsets[i] += fresh.size() - (b - a);
    return true;
}
void Track::erase(size_t k) {
    if (k >= times.size()) return;
    size_t a = offsets[k], b = k + 1 < offsets.size() ? offsets[k + 1] : data.size();
    if (b < a || b > data.size()) return;
    data.erase(data.begin() + (std::ptrdiff_t)a, data.begin() + (std::ptrdiff_t)b);
    times.erase(times.begin() + (std::ptrdiff_t)k);
    seg.erase(seg.begin() + (std::ptrdiff_t)k);
    offsets.erase(offsets.begin() + (std::ptrdiff_t)k);
    for (size_t i = k; i < offsets.size(); i++) offsets[i] -= b - a;
}

size_t Track::bytes() const {
    size_t n = data.size() + times.size() * 12;
    for (auto& r : refs) n += r.size() * sizeof(Bone);
    return n;
}

void Track::decode(size_t k, std::vector<Bone>& out) const {
    uint8_t s = seg[k];
    out = refs[s];
    uint32_t n = layouts[s].bones, mb = (n + 7) / 8;
    const uint8_t *qm = &data[offsets[k]], *pm = qm + mb, *o = pm + mb;
    static const uint8_t ff[12] = {255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255};
    for (uint32_t i = 0; i < n; i++)
        if (qm[i >> 3] >> (i & 7) & 1) {
            if (memcmp(o, ff, 6) == 0) out[i].qs = kDefault;
            else { out[i].q = unpackQuat(o); out[i].qs = kValue; }
            o += 6;
        }
    for (uint32_t i = 0; i < n; i++)
        if (pm[i >> 3] >> (i & 7) & 1) {
            if (memcmp(o, ff, 12) == 0) out[i].ps = kDefault;
            else { memcpy(&out[i].p, o, 12); out[i].ps = kValue; }
            o += 12;
        }
}

bool Track::sample(float t, std::vector<Bone>& out, Layout* layout) const {
    if (times.empty()) return false;
    size_t b = std::upper_bound(times.begin(), times.end(), t) - times.begin();
    if (b == 0) { decode(0, out); if (layout) *layout = layouts[seg[0]]; return true; }
    if (b == times.size()) { decode(b - 1, out); if (layout) *layout = layouts[seg[b - 1]]; return true; }
    decode(b - 1, out);
    if (layout) *layout = layouts[seg[b - 1]];
    float gap = times[b] - times[b - 1], f = gap > 1e-5f ? (t - times[b - 1]) / gap : 0;
    if (f <= 0.001f || gap > 1.0f || seg[b] != seg[b - 1]) return true;  // another layout at the next key: this one holds until then
    static thread_local std::vector<Bone> next;
    decode(b, next);
    for (size_t i = 0; i < out.size(); i++) {
        Bone &x = out[i], &y = next[i];
        if (x.qs == kValue && y.qs == kValue) {  // keys are close: a normalised lerp is enough
            float d = x.q.x * y.q.x + x.q.y * y.q.y + x.q.z * y.q.z + x.q.w * y.q.w, g = d < 0 ? -f : f, h = 1 - f;
            x.q = normalize(Quat{x.q.x * h + y.q.x * g, x.q.y * h + y.q.y * g, x.q.z * h + y.q.z * g, x.q.w * h + y.q.w * g});
        }
        if (x.ps == kValue && y.ps == kValue) x.p = lerp(x.p, y.p, f);
    }
    return true;
}
}  // namespace pose
