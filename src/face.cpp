// Faces: reading and writing the numbers a ped's face is shaped from, in the steps of the game that touch them (face.h).
// Ported from Vice Editor by ttolerantss (MIT), ve/facehook.cpp of 0.1.5-test9 (2026-12-28): the steps, the slot pairing,
// the SEH guards and the counters are theirs. Ours: the hooks go through MinHook (the pose step runs with the pose job's
// own detour, pose.cpp — MinHook allows one detour per address), the slots are the pose slots of this mod (pose.h), and
// bind keeps what was read while the same body in the same mode goes on (setSkeleton is asked every tick).
#include "face.h"
#include "facetrack.h"
#include "common.h"
#include "game.h"
#include "sites.h"
#include "pose.h"
#include "MinHook.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace face {
namespace {

using facetrack::kMax;
static_assert(kMax == kMostIds, "a face fits");
constexpr int kSlots = pose::kSlots;

enum Step { Cloth = 0, Pose = 1, Shape = 2, kSteps = 3 };
std::atomic<bool> g_poseStep{false}, g_shapeStep{false}, g_clothStep{false};  // which steps run; a step that is not there is left out
std::atomic<bool> g_fault[kSteps]{};  // a step that met bad memory is left alone
std::atomic<int> g_bound{0};
std::atomic<uint32_t> g_read[kSteps]{}, g_written[kSteps]{}, g_missed{0}, g_noFrame{0};

int g_where = 7;  // faceStep: where a face is written, added up

struct Slot {
    std::atomic<uint64_t> state{0};
    std::atomic_flag busy = ATOMIC_FLAG_INIT;
    bool drive = false;
    // The frame's own layout in each step, and where its numbers are in v.
    uint64_t signature[kSteps] = {};
    bool known[kSteps] = {};
    size_t count[kSteps] = {};
    facetrack::Track tracks[kSteps][kMax];
    uint16_t from[kSteps][kMax] = {};  // drive: kNone = not in the recording
    // The face: as read, or to be written.
    size_t ids = 0;
    Id id[kMax];
    uint16_t v[kMax * 2] = {};
    uint32_t serial = 0;  // counts the reads
    uint32_t taken = 0;
    int close = 0;  // the next few pose steps have less to say: the face was just read where it is shaped
};
Slot g_slots[kSlots];

constexpr uint16_t kNone = 0xFFFF;

// Held for microseconds at a time. False: someone died holding it, or is very slow.
bool take(Slot& s) {
    for (int i = 0; i < 20000; ++i) {
        if (!s.busy.test_and_set(std::memory_order_acquire)) return true;
        YieldProcessor();
    }
    g_missed.fetch_add(1, std::memory_order_relaxed);
    return false;
}
void give(Slot& s) { s.busy.clear(std::memory_order_release); }

void mapTo(Slot& s, int step) {
    for (size_t i = 0; i < s.count[step]; ++i) {
        const facetrack::Track& k = s.tracks[step][i];
        s.from[step][i] = kNone;
        size_t at = 0;
        for (size_t j = 0; j < s.ids; at += s.id[j].floats, ++j)
            if (s.id[j].id == k.id && s.id[j].second == k.second && s.id[j].floats == k.floats) { s.from[step][i] = uint16_t(at); break; }
    }
}

// SEH-only body: no destructors in here. The slot is taken.
void atFrame(Slot& s, float* frame, const uint8_t* layout, int step) {
    __try {
        const uint64_t sig = facetrack::signature(layout);
        if (!s.known[step] || sig != s.signature[step]) {
            s.count[step] = facetrack::find(layout, s.tracks[step]);
            s.signature[step] = sig;
            s.known[step] = true;
            if (s.drive) mapTo(s, step);
        }
        const size_t n = s.count[step];
        if (!n) return;
        if (!s.drive) {
            if (step == Cloth && g_poseStep.load(std::memory_order_relaxed)) return;  // the later step has the last word
            if (step == Shape) s.close = 8;
            else if (s.close > 0) { --s.close; return; }
            size_t at = 0;
            for (size_t i = 0; i < n; ++i) {
                const facetrack::Track& k = s.tracks[step][i];
                s.id[i].id = k.id;
                s.id[i].second = k.second;
                s.id[i].floats = k.floats;
                for (int f = 0; f < k.floats; ++f) s.v[at++] = pack(frame[k.at + f]);
            }
            s.ids = n;
            ++s.serial;
            g_read[step].fetch_add(1, std::memory_order_relaxed);
            return;
        }
        if (!s.ids || !(g_where >> step & 1)) return;
        for (size_t i = 0; i < n; ++i) {
            if (s.from[step][i] == kNone) continue;  // not recorded: the stand-in's own
            const facetrack::Track& k = s.tracks[step][i];
            for (int f = 0; f < k.floats; ++f) {
                const float v = unpack(s.v[s.from[step][i] + f]);  // at rest: all ones, as the game has it
                memcpy(frame + k.at + f, &v, 4);
            }
        }
        g_written[step].fetch_add(1, std::memory_order_relaxed);
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        g_fault[step].store(true);
    }
}

void atState(uint64_t state, float* frame, const uint8_t* layout, int step) {
    for (Slot& s : g_slots) {
        if (s.state.load(std::memory_order_acquire) != state) continue;
        if (!take(s)) return;
        if (s.state.load(std::memory_order_acquire) == state) atFrame(s, frame, layout, step);
        give(s);
        return;
    }
}

template <class T> T at(const uint8_t* p, size_t off) { return *reinterpret_cast<const T*>(p + off); }

struct Found { uint64_t state; float* frame; const uint8_t* layout; };

bool fromCloth(const uint8_t* job, Found* o) {
    __try {
        o->frame = at<float*>(job, 0x28);
        o->layout = at<const uint8_t*>(job, 0x30);
        const uint8_t* component = at<const uint8_t*>(job, 0x38);
        const uint8_t* a = component ? at<const uint8_t*>(component, 0x98) : nullptr;
        const uint8_t* b = a ? at<const uint8_t*>(a, 0x80) : nullptr;
        o->state = b ? at<uint64_t>(b, 0x40) : 0;
        return o->frame && o->layout && o->state;
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        g_fault[Cloth].store(true);
        return false;
    }
}

// The pose job of the slot pose.cpp matched: +0x28 frame, +0x30 pose state, +0x40 component + 0xB0, and the layout at
// component+8. Sure it is the body's: the component leads to the same pose state (their fromPose, without the scan — the
// slot was found by its state already).
bool fromPose(const Slot& s, const uint8_t* job, Found* o) {
    __try {
        o->frame = at<float*>(job, 0x28);
        o->state = at<uint64_t>(job, 0x30);
        const uint8_t* inside = at<const uint8_t*>(job, 0x40);
        if (!o->frame || !o->state || !inside) return false;
        if (o->state != s.state.load(std::memory_order_relaxed)) return false;
        const uint8_t* component = inside - 0xB0;
        const uint8_t* a = at<const uint8_t*>(component, 0x98);
        const uint8_t* b = a ? at<const uint8_t*>(a, 0x80) : nullptr;
        o->layout = component + 8;
        return b && at<uint64_t>(b, 0x40) == o->state;
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        g_fault[Pose].store(true);
        return false;
    }
}

bool fromShape(const uint8_t* thing, const uint8_t* frame, Found* o) {
    __try {
        const uint8_t* b = thing ? at<const uint8_t*>(thing, 0x80) : nullptr;
        o->state = b ? at<uint64_t>(b, 0x40) : 0;
        if (!o->state) return false;
        bool ours = false;
        for (const Slot& s : g_slots) ours = ours || s.state.load(std::memory_order_relaxed) == o->state;
        if (!ours) return false;
        if (!frame) {
            g_noFrame.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        o->frame = at<float*>(frame, 0);
        o->layout = at<const uint8_t*>(frame, 8);
        return o->frame && o->layout;
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        g_fault[Shape].store(true);
        return false;
    }
}

// The step that shapes a close-up face from its frame, just before it is drawn (one call per set of shapes): the thing whose
// face it is, and the frame {numbers, layout}; no frame: at rest.
using ShapeFn = uint64_t (*)(uint64_t, const uint8_t*, const uint8_t*, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
ShapeFn g_shape = nullptr;
uint64_t shapeDetour(uint64_t a, const uint8_t* thing, const uint8_t* frame, uint64_t d, uint64_t e, uint64_t f, uint64_t g, uint64_t h) {
    if (g_bound.load(std::memory_order_acquire) > 0 && !g_fault[Shape].load(std::memory_order_relaxed)) {
        Found o{};
        if (fromShape(thing, frame, &o)) atState(o.state, o.frame, o.layout, Shape);
    }
    return g_shape(a, thing, frame, d, e, f, g, h);
}

using ClothFn = uint64_t (*)(uintptr_t);
ClothFn g_origCloth = nullptr;
uint64_t hkClothJob(uintptr_t job) {
    onCloth(job);
    pose::onClothJob(job);  // task 18, Vice Editor's feedCloth: the recording into the cloth frame (the test acloth); off unless it says on
    return g_origCloth(job);
}

}  // namespace

bool recording() { return g_cfg.recordFaces; }
bool playing() { return g_cfg.playFaces; }

void install() {
    static std::once_flag once;
    std::call_once(once, [] {
        g_where = g_cfg.faceStep & 7;
        if (game::siteOk(S_FACE_SHAPE)) {
            MH_STATUS a = MH_CreateHook(game::base + S_FACE_SHAPE.rva, (void*)&shapeDetour, (void**)&g_shape);
            if (a == MH_OK) a = MH_EnableHook(game::base + S_FACE_SHAPE.rva);
            g_shapeStep = a == MH_OK;
            logf("faces: the step that shapes a face up close (1C990): %s", MH_StatusToString(a));
        } else {
            logf("faces: the shape step isn't where it should be; the others are used");
        }
        if (game::siteOk(S_CLOTH_JOB)) {
            MH_STATUS a = MH_CreateHook(game::base + S_CLOTH_JOB.rva, (void*)&hkClothJob, (void**)&g_origCloth);
            if (a == MH_OK) a = MH_EnableHook(game::base + S_CLOTH_JOB.rva);
            g_clothStep = a == MH_OK;
            logf("faces: the cloth job (48B0590): %s", MH_StatusToString(a));
        } else {
            logf("faces: the cloth job isn't where it should be; the others are used");
        }
    });
}

void poseStepOn() { g_poseStep.store(true, std::memory_order_release); }  // pose.cpp: the pose job's detour asks for the pose step with it

void onPoseJob(int slot, uintptr_t job) {
    if (slot < 0 || slot >= kSlots || !job) return;
    if (!g_bound.load(std::memory_order_acquire) || g_fault[Pose].load(std::memory_order_relaxed)) return;
    Slot& s = g_slots[slot];
    Found o{};
    if (!fromPose(s, (const uint8_t*)job, &o)) return;
    if (!take(s)) return;
    if (s.state.load(std::memory_order_acquire) == o.state) atFrame(s, o.frame, o.layout, Pose);
    give(s);
}

void onCloth(uintptr_t job) {
    if (!job || !g_bound.load(std::memory_order_acquire) || g_fault[Cloth].load(std::memory_order_relaxed)) return;
    Found o{};
    if (fromCloth((const uint8_t*)job, &o)) atState(o.state, o.frame, o.layout, Cloth);
}

void bind(int slot, uint64_t state, bool drive) {
    if (slot < 0 || slot >= kSlots || !state) return;
    if (!(drive ? playing() : recording())) { unbind(slot); return; }  // turned off since the last bind: the face goes back to the game's own
    install();
    Slot& s = g_slots[slot];
    if (!take(s)) return;
    const bool was = s.state.load(std::memory_order_relaxed) != 0;
    if (s.state.load(std::memory_order_relaxed) != state || s.drive != drive) {  // another body, or watched and driven the other way: what was read of the old one is not kept
        s.drive = drive;
        for (int i = 0; i < kSteps; ++i) s.known[i] = false, s.count[i] = 0;
        s.close = 0;
        s.ids = 0;
        s.serial = s.taken = 0;
    }
    s.state.store(state, std::memory_order_release);
    give(s);
    if (!was) g_bound.fetch_add(1);
}

void unbind(int slot) {
    if (slot < 0 || slot >= kSlots) return;
    if (g_slots[slot].state.exchange(0) != 0) g_bound.fetch_sub(1);
}

bool latest(int slot, Now& out) {
    if (slot < 0 || slot >= kSlots) return false;
    Slot& s = g_slots[slot];
    if (!s.state.load(std::memory_order_acquire) || !take(s)) return false;
    const bool fresh = s.ids && s.serial != s.taken;
    if (fresh) {
        out.ids.assign(s.id, s.id + s.ids);
        out.v.assign(s.v, s.v + width(out.ids));
        s.taken = s.serial;
    }
    give(s);
    return fresh;
}

void set(int slot, const Now& now) {
    if (slot < 0 || slot >= kSlots || now.ids.empty() || now.ids.size() > kMax || now.v.size() != width(now.ids)) return;
    Slot& s = g_slots[slot];
    if (!s.state.load(std::memory_order_acquire) || !take(s)) return;
    if (s.drive) {
        const bool same = s.ids == now.ids.size() && std::equal(now.ids.begin(), now.ids.end(), s.id);
        memcpy(s.v, now.v.data(), now.v.size() * 2);
        if (!same) {
            std::copy(now.ids.begin(), now.ids.end(), s.id);
            s.ids = now.ids.size();
            for (int step = 0; step < kSteps; ++step)
                if (s.known[step]) mapTo(s, step);
        }
    }
    give(s);
}

std::string describe() {
    char b[384];
    snprintf(b, sizeof b, "faces (cloth/pose/shape step): read %u/%u/%u, written %u/%u/%u, shaped without a frame %u, too busy %u, bound %d%s%s%s%s%s%s", g_read[0].load(), g_read[1].load(),
             g_read[2].load(), g_written[0].load(), g_written[1].load(), g_written[2].load(), g_noFrame.load(), g_missed.load(), g_bound.load(), g_clothStep ? "" : "; no cloth step",
             g_poseStep ? "" : "; no pose step", g_shapeStep ? "" : "; no shape step", g_fault[0] ? "; cloth STOPPED after bad memory" : "", g_fault[1] ? "; pose STOPPED after bad memory" : "",
             g_fault[2] ? "; shape STOPPED after bad memory" : "");
    return b;
}

}  // namespace face
