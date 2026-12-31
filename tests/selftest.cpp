// Checks of the parts that need no game: maths, camera blending, timeline, files, pose compression.
#include "clip.h"
#include "facedata.h"
#include "facetrack.h"
#include "wheels.h"
#include "dust.h"
#include <cstdlib>
#include <limits>

static int bad;
#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); bad++; } } while (0)
static bool near_(float a, float b, float e = 1e-3f) { return std::abs(a - b) < e; }
static bool near3(V3 a, V3 b, float e = 1e-3f) { return length(a - b) < e; }
static float rnd() { return rand() / float(RAND_MAX) * 2 - 1; }
static Quat rq() { return normalize(Quat{rnd(), rnd(), rnd(), rnd()}); }
static float angle(Quat a, Quat b) { return 2 * std::acos(std::min(1.f, std::abs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w))); }

int main() {
    for (int i = 0; i < 1000; i++) {
        Quat q = rq();
        CHECK(angle(q, quatFromEuler(eulerFromQuat(q))) < 2e-3f);
        V3 r, f, u;
        basisFromQuat(q, r, f, u);
        CHECK(angle(q, quatFromBasis(r, f, u)) < 2e-3f);
        V3 d = normalize(V3{rnd(), rnd(), rnd() * 0.9f});
        CHECK(near3(rotate(lookRotation(d), {0, 1, 0}), d, 2e-3f));
    }
    // yaw turns left (counter-clockwise) and pitch looks up, as the game's camera does
    CHECK(near3(rotate(quatFromEuler({0, 0, kPi / 2}), {0, 1, 0}), {-1, 0, 0}));
    CHECK(near3(rotate(quatFromEuler({kPi / 2, 0, 0}), {0, 1, 0}), {0, 0, 1}));

    Clip c;
    c.id = "selftest";
    c.name = "Self \xC3\xB8 test";
    c.duration = 10;
    for (int i = 0; i <= 100; i++) c.cam.push_back({i * 0.1f, {float(i), 0, 0}, quatFromEuler({}), 50});
    Track t;
    t.player = true;
    for (int i = 0; i <= 300; i++) t.x.push_back({i / 30.f, {i / 30.f * 2, 5, 1}, quatFromEuler({0, 0, i * 0.01f})});
    // poses
    std::vector<pose::Frame> src;
    pose::Frame f;
    f.layout.groups = {100, 30, 7};
    f.layout.bones = 137;
    f.bones.resize(137);
    for (auto& b : f.bones) { b.q = rq(); b.p = {rnd(), rnd(), rnd()}; b.qs = pose::kValue; b.ps = rand() % 3 ? pose::kDefault : pose::kValue; }
    f.bones[5].qs = pose::kNone;
    f.layout.taken.assign(18, 0);
    f.layout.taken[0] = 5;  // bones 0 and 2 taken from the skeleton at the recording (the test "hands"): kept with the layout
    for (int i = 0; i < 60; i++) {
        for (int k = 0; k < 40; k++) { f.bones[k].q = normalize(mul(f.bones[k].q, quatFromEuler(V3{rnd(), rnd(), rnd()} * 0.05f))); }
        f.bones[50].p.x += 0.01f;
        f.bones[51].qs = i % 2 ? pose::kDefault : pose::kValue;
        src.push_back(f);
        t.pose.add(i / 30.f, f);
    }
    auto same = [&](const pose::Track& p) {
        std::vector<pose::Bone> o;
        for (int i = 0; i < 60; i++) {
            CHECK(p.sample(i / 30.f, o));
            for (int k = 0; k < 137; k++) {
                auto &a = src[i].bones[k], &b = o[k];
                CHECK(a.qs == b.qs && a.ps == b.ps);
                if (a.qs == pose::kValue) CHECK(angle(a.q, b.q) < 4e-3f);
                if (a.ps == pose::kValue) CHECK(near3(a.p, b.p, 4e-4f));
            }
        }
    };
    same(t.pose);
    {   // a key taken out (a pose that did not go with its place: the recorder takes it out, and the load of a clip): the others are as they were
        pose::Track e = t.pose;
        size_t was = e.data.size();
        e.erase(30);
        CHECK(e.times.size() == 59 && e.seg.size() == 59 && e.offsets.size() == 59 && e.data.size() < was && e.times[30] == t.pose.times[31] && e.offsets[30] == t.pose.offsets[30]);
        std::vector<pose::Bone> o, a;
        for (int i = 0; i < 60; i++) {
            if (i == 30) continue;
            CHECK(e.sample(i / 30.f, o) && t.pose.sample(i / 30.f, a));
            for (int k = 0; k < 137; k++) {
                CHECK(o[k].qs == a[k].qs && o[k].ps == a[k].ps);
                if (o[k].qs == pose::kValue) CHECK(angle(o[k].q, a[k].q) < 4e-3f);
                if (o[k].ps == pose::kValue) CHECK(near3(o[k].p, a[k].p, 4e-4f));
            }
        }
        e.erase(0);
        e.erase(e.times.size() - 1);
        CHECK(e.times.size() == 57 && e.times.front() == t.pose.times[1] && e.times.back() == t.pose.times[58] && e.offsets[0] == 0);
        // the holes of the capture: the root of a key lower than in both the keys next to it (the clip of 04:16, person 5: 21.234 s and 21.934 s)
        CHECK(pose::holeKey(28.94f, 28.08f, 28.81f) && pose::holeKey(28.73f, 27.89f, 28.73f));
        // not: the ragdoll's end where place and pose change together, a body lying, one going down, one coming up
        CHECK(!pose::holeKey(29.15f, 29.10f, 29.10f) && !pose::holeKey(29.0f, 28.75f, 28.7f) && !pose::holeKey(28.0f, 27.9f, 28.3f) && !pose::holeKey(28.76f, 27.97f, 28.2f));
    }
    printf("pose: %.0f bytes each of %d bones\n", t.pose.data.size() / 60.0, 137);
    // a body that changes its layout half way (a hat knocked off): both halves are kept, each in its own layout
    pose::Track two;
    Track hatless;
    {
        pose::Frame hat = src.front(), bare = src.front();
        bare.layout.groups = {100, 30};
        bare.layout.bones = 130;
        bare.bones.resize(130);
        bare.layout.taken.assign(17, 0);
        bare.layout.taken[0] = 8;  // a bit a bone of this layout: another count of bones, another set
        bare.layout.ids = {5555, 6666};  // what the recording knows its garments by
        if (hat.layout.ids.size() != hat.layout.groups.size()) hat.layout.ids.assign(hat.layout.groups.size(), 0);
        for (size_t k = 0; k < hat.layout.ids.size(); k++) hat.layout.ids[k] = 1000 + 11 * k;
        for (int i = 0; i < 60; i++) {
            pose::Frame& f = i >= 30 ? bare : hat;
            for (int k = 0; k < 40; k++) f.bones[k].q = normalize(mul(f.bones[k].q, quatFromEuler(V3{rnd(), rnd(), rnd()} * 0.05f)));
            two.add(i / 30.f, f);
        }
        std::vector<pose::Bone> o;
        pose::Layout lay;
        CHECK(two.layouts.size() == 2 && two.misses == 0);
        CHECK(two.sample(0.5f, o, &lay) && o.size() == 137 && lay.groups == hat.layout.groups);
        CHECK(two.sample(1.5f, o, &lay) && o.size() == 130 && lay.groups == bare.layout.groups);
        CHECK(two.sample(0.99f, o, &lay) && o.size() == 137);  // the last key of the first layout holds until the next
        hatless.type = 0;
        hatless.x = t.x;
        hatless.pose = two;
    }
    t.look.parts = {3, 7, 0xF2345678};
    t.look.kit = 5;
    t.outfit = 777;  // set as a recording would: the file must not keep it
    t.worn.push_back({{1, 2, 3, 4, 0, 0, 0, 0, 0, 0, 0x0F, 0xFF}, 7});  // what it wears, piece by piece: kept, and good in any session
    t.worn.push_back({{5, 6, 7, 8, 0, 0, 0, 0, 0, 0, 0x0F, 0xFF}, 9});
    memcpy(t.look.plate, "SHEEP 17", 8);
    t.lights = {{0.5f, 1}, {2, 3}, {3, 0}};
    t.door = {{0.5f, 8, {}, {0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f}}, {2.f, 8, {}, {0.3f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f}}, {2.08f, 8, {}, {0.6f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f}},
              {2.16f, 8, {}, {1.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f}}, {3.f, 8, {}, {1.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f}}};
    c.tracks.push_back(t);
    c.tracks.push_back(hatless);
    Track mute;  // a person the mod found no skeleton of: places, and no pose at all (the file must open with one such in it)
    mute.x = t.x;
    c.tracks.push_back(mute);
    c.bangs = {{0.5f, {1, 2, 3}, 7, 5.f, 1.f, 1, 0}, {3.f, {-1, 0, 2}, 12, 6.f, 0.f, 0, 1}};  // two explosions
    c.tracks[0].wrecked = -2.f;  // seen a wreck once: not kept
    c.tracks[0].states = {{0.5f, kWalk, -3, 1.2f, -1}, {3.f, kInVehicle, -1, 0.f, 1}};  // what the player did
    c.tracks[1].wrecked = 4.5f;
    c.fxs = {{1.5f, {2, 3, 4}, {1, 0, 0, 0, 1, 0, 0, 0, 1}, 0xE4DF46D5, 0x12345678, -1, 1.5f, 77, 2.5f, 3, 2, 0, 0}, {3.f, {-1, 0, 2}, {0, 1, 0, 1, 0, 0, 0, 0, -1}, 0, 0x87654321, 0, 1.f, 0, -1.f, 0, 0, 0, -1}};  // two effects, the first keyed, on the first track
    CHECK(saveClip(c));
    auto l = loadClip("selftest");
    CHECK(l && l->name == c.name && l->tracks.size() == 3 && l->cam.size() == 101);
    if (l) CHECK(l->tracks.size() == 3 && l->tracks[2].pose.layouts.empty() && l->tracks[2].pose.times.empty() && l->tracks[2].x.size() == t.x.size());
    if (l) CHECK(l->tracks[0].wrecked == -1.f && near_(l->tracks[1].wrecked, 4.5f) && l->tracks[2].wrecked == -1.f);  // from when a vehicle is a wreck
    if (l) CHECK(l->tracks[0].states.size() == 2 && l->tracks[0].states[1].state == kInVehicle && l->tracks[0].states[1].seat == -1 && l->tracks[0].states[1].vehicle == 1 && near_(l->tracks[0].states[0].speed, 1.2f) && l->tracks[1].states.empty());  // the doings survive the file
    if (l) CHECK(l->bangs.size() == 2 && l->bangs[0].type == 7 && near_(l->bangs[0].t, 0.5f) && l->bangs[1].p.x == -1 && l->bangs[1].b == 1 && l->bangs[0].a == 1);  // the explosions survive the file
    if (l) CHECK(l->fxs.size() == 2 && l->fxs[1] == c.fxs[1] && near_(l->fxs[0].end, 2.5f) && l->fxs[0].asset == 0xE4DF46D5 && l->fxs[0].cls == -1 && l->fxs[0].entity == 0 && l->fxs[0].attached == 2 && near_(l->fxs[0].m[4], 1.f));  // and the effects (a keyed one keeps when it ended)
    if (l) same(l->tracks[0].pose);
    if (l) {  // the look, the lights and the doors survive the file
        auto& k = l->tracks[0];
        CHECK(k.look == t.look && k.lightsAt(0) == 1 && k.lightsAt(2.5f) == 3 && k.lightsAt(9) == 0);
        CHECK(k.door.size() == 5 && k.doorsAt(0.6f) && k.doorsAt(0.6f)->ratio[0] == 0.f && k.doorsAt(2.5f) && k.doorsAt(2.5f)->ratio[0] == 1.f && k.doorsAt(9.f) && k.doorsAt(9.f)->ratio[0] == 1.f);
        // doorEnd is the current recorded sample (the next-sample look-ahead of build 106 stalled the door)
        CHECK(near_(k.doorEnd(0, 0), 0.f) && near_(k.doorEnd(1, 0), 0.3f) && near_(k.doorEnd(2, 0), 0.6f) && near_(k.doorEnd(4, 0), 1.f));
    }
    if (l && l->tracks.size() >= 2) {  // both layouts survive the file
        auto& p = l->tracks[1].pose;
        std::vector<pose::Bone> x, y;
        pose::Layout lay;
        CHECK(p.layouts.size() == 2 && p.sample(0.5f, x, &lay) && x.size() == 137 && p.sample(1.5f, x, &lay) && x.size() == 130 && lay.groups.size() == 2);
        CHECK(lay.ids.size() == 2 && lay.ids[0] == 5555 && lay.ids[1] == 6666 && pose::takenFrom(lay, 3) && !pose::takenFrom(lay, 2));  // and with them the garments' identity
        CHECK(l->tracks[0].outfit == 0);  // a collection's number is of one run of the game: never in a file
        CHECK(l->tracks[0].worn.size() == 2 && l->tracks[0].worn[0].category == 7 && l->tracks[0].worn[1].key[3] == 8 && l->tracks[0].worn[1].key[10] == 0x0F && l->tracks[0].worn[1].key[11] == 0xFF && l->tracks[1].worn.empty());
        CHECK(l->tracks[0].pose.layouts[0].taken.size() == 18 && l->tracks[0].pose.layouts[0].taken[0] == 5 && pose::takenFrom(l->tracks[0].pose.layouts[0], 0) && pose::takenFrom(l->tracks[0].pose.layouts[0], 2) && !pose::takenFrom(l->tracks[0].pose.layouts[0], 1) && !pose::takenFrom(l->tracks[0].pose.layouts[0], 137));
        for (float at : {0.5f, 1.5f}) {
            CHECK(p.sample(at, x) && two.sample(at, y) && x.size() == y.size());
            for (size_t k = 0; k < x.size(); k++) {
                CHECK(x[k].qs == y[k].qs && x[k].ps == y[k].ps);
                if (x[k].qs == pose::kValue) CHECK(angle(x[k].q, y[k].q) < 4e-3f);
            }
        }
    }
    {   // the holes of a capture mended at the load (clip.cpp): a key whose root is lower than in both the keys next to it
        Clip h;
        h.id = h.name = "selftest hole";
        h.duration = 0.3f;
        Track p;
        p.player = true;
        pose::Frame fr;
        fr.layout.groups = {3};
        fr.layout.bones = 3;
        fr.bones.resize(3);
        fr.bones[0].ps = pose::kValue;
        fr.bones[0].qs = pose::kValue;
        for (int i = 0; i < 10; i++) {
            float root = 0.f;             // the root's place under the origin
            if (i == 4) root = -0.72f;    // the first frame of a ragdoll: the place is the new one, the pose the old
            if (i == 7) root = -0.86f;    // a ragdoll that holds the animation's pose for one key
            p.x.push_back({i / 30.f, {float(i), 5, i < 4 ? 10.f : 9.2f}, quatFromEuler({})});
            fr.bones[0].p = {0, 0, root};
            p.pose.add(i / 30.f, fr);
        }
        h.tracks.push_back(p);
        CHECK(saveClip(h));
        auto l = loadClip("selftest hole");
        CHECK(l && l->tracks.size() == 1 && l->tracks[0].x.size() == 10 && l->tracks[0].pose.times.size() == 9);
        if (l && l->tracks.size() == 1) {  // the place of the first held where the body was (10 m); the pose key of the second taken out (7 / 30 s)
            CHECK(l->tracks[0].x[4].p.z == 10.f && l->tracks[0].x[5].p.z == 9.2f && l->tracks[0].pose.times[6] == 6 / 30.f && l->tracks[0].pose.times[7] == 8 / 30.f);
            std::vector<pose::Bone> o;
            CHECK(l->tracks[0].pose.sample(7 / 30.f, o) && o[0].ps == pose::kValue && near_(o[0].p.z, 0.f));
        }
    }
    {   // the end of a ragdoll where the origin is back at its standing height in one key while the pose is still the lying one (the clip of
        // 30.12, track 7, 45.68 s): the pose at half the rate of the place comes up two keys later; every place key up to that pose key is
        // held where the body lay, from it on the place and the pose go up together as recorded
        Clip h;
        h.id = h.name = "selftest rebase";
        h.duration = 0.4f;
        Track p;
        p.player = true;
        pose::Frame fr;
        fr.layout.groups = {3};
        fr.layout.bones = 3;
        fr.bones.resize(3);
        fr.bones[0].ps = pose::kValue;
        fr.bones[0].qs = pose::kValue;
        fr.bones[1].qs = pose::kValue;
        for (int i = 0; i < 12; i++) {
            p.x.push_back({i / 30.f, {5, 5, i >= 6 ? 5.8f : 5.f}, quatFromEuler({})});
            fr.bones[1].q = i >= 8 ? normalize(Quat{0, 0.7071f, 0, 0.7071f}) : Quat{};  // the limbs come up with the pose: a body that stands is no longer one that lay
            if (i % 2 == 0) {  // the pose every other place key: the one of the jump (6/30 s) is still the lying one, 8/30 s the standing
                fr.bones[0].p = i >= 8 ? V3{0, 0, -0.8f} : V3{0, 0.03f, 0};
                p.pose.add(i / 30.f, fr);
            }
        }
        h.tracks.push_back(p);
        CHECK(saveClip(h));
        auto l = loadClip("selftest rebase");
        CHECK(l && l->tracks.size() == 1 && l->tracks[0].x.size() == 12 && l->tracks[0].pose.times.size() == 6);
        if (l && l->tracks.size() == 1) {  // held at 5 m through 6/30 and 7/30 s, up to the pose key of 8/30 s; from 8/30 s as recorded
            CHECK(l->tracks[0].x[5].p.z == 5.f && l->tracks[0].x[6].p.z == 5.f && l->tracks[0].x[7].p.z == 5.f && l->tracks[0].x[8].p.z == 5.8f);
            CHECK(l->tracks[0].x[9].p.z == 5.8f && l->tracks[0].x[4].p.z == 5.f && l->tracks[0].pose.times[4] == 8 / 30.f);
        }
    }
    {   // a flash of the root (the clip of 05:01, person 41): for three keys the root alone is turned and moved, the origin back up; then its place is back
        Clip h;
        h.id = h.name = "selftest flash";
        h.duration = 0.4f;
        Track p;
        p.player = true;
        pose::Frame fr;
        fr.layout.groups = {3};
        fr.layout.bones = 3;
        fr.bones.resize(3);
        fr.bones[0].ps = pose::kValue;
        fr.bones[0].qs = pose::kValue;
        for (int i = 0; i < 12; i++) {
            bool flash = i >= 4 && i <= 6;
            p.x.push_back({i / 30.f, {float(i), 5, flash ? 5.9f : 5.f}, quatFromEuler({})});
            fr.bones[0].p = flash ? V3{0, 0, -0.9f} : V3{0, 0, 0.02f};
            fr.bones[0].q = i >= 4 ? normalize(Quat{1, 0, 0, 0.05f}) : Quat{};  // the root stays turned after the run, as in the clip
            p.pose.add(i / 30.f, fr);
        }
        h.tracks.push_back(p);
        CHECK(saveClip(h));
        auto l = loadClip("selftest flash");
        CHECK(l && l->tracks.size() == 1 && l->tracks[0].pose.times.size() == 9);
        if (l && l->tracks.size() == 1) {
            bool held = true;
            for (const auto& k : l->tracks[0].x) held = held && k.p.z == 5.f;
            CHECK(held && l->tracks[0].pose.times[3] == 3 / 30.f && l->tracks[0].pose.times[4] == 7 / 30.f);
        }
    }
    {   // a body that lay still after its ragdoll while the engine set it up as standing, the limbs kept (the clips of 11:38 and 11:53): the keys of
        // the run are left out and the place held where it lay, until its limbs move again
        Clip h;
        h.id = h.name = "selftest stale";
        h.duration = 0.4f;
        Track p;
        p.player = true;
        pose::Frame fr;
        fr.layout.groups = {3};
        fr.layout.bones = 3;
        fr.bones.resize(3);
        fr.bones[0].ps = pose::kValue;
        fr.bones[0].qs = pose::kValue;
        fr.bones[1].qs = pose::kValue;
        for (int i = 0; i < 11; i++) {
            bool up = i >= 4;
            p.x.push_back({i / 30.f, {float(i), 5, up ? 5.8f : 5.f}, quatFromEuler({})});
            fr.bones[0].p = up ? V3{0, 0, -0.8f} : V3{0, 0.03f, 0};  // the root at the origin as it lay, then 0.8 m under the origin set up as standing
            fr.bones[1].q = i == 10 ? normalize(Quat{0, 0, 0.7071f, 0.7071f}) : Quat{};  // the limbs move again in the last key
            p.pose.add(i / 30.f, fr);
        }
        h.tracks.push_back(p);
        CHECK(saveClip(h));
        auto l = loadClip("selftest stale");
        CHECK(l && l->tracks.size() == 1 && l->tracks[0].pose.times.size() == 5 && l->tracks[0].x.size() == 11);
        if (l && l->tracks.size() == 1) {
            bool held = true;
            for (int i = 0; i < 10; i++) held = held && l->tracks[0].x[i].p.z == 5.f;
            CHECK(held && l->tracks[0].x[10].p.z == 5.8f && l->tracks[0].pose.times[3] == 3 / 30.f && l->tracks[0].pose.times[4] == 10 / 30.f);
            std::vector<pose::Bone> o;
            // a short run: the pose goes over from lying to what follows in the gap (a long one, a second and more, holds: sample)
            CHECK(l->tracks[0].pose.sample(8 / 30.f, o) && o[0].p.z <= 0.031f && o[0].p.z >= -0.8f && o[1].qs == pose::kValue && l->tracks[0].pose.sample(9.9f / 30.f, o) && l->tracks[0].pose.sample(10.1f / 30.f, o) && o[1].qs == pose::kValue && angle(o[1].q, normalize(Quat{0, 0, 0.7071f, 0.7071f})) < 1e-2f);
        }
    }
    {   // a moment the engine left a body without its animation in the middle of a motion (the clip of 11:53, person 1, 18.3 to 19.8 s): half the bones "unset"
        // for a run of keys and valued again after it, and a channel that left its value two keys before the run and is back at it after. The first go
        // across the run from the limbs as they were before to those after; the other stands where it was
        Clip h;
        h.id = h.name = "selftest quiet";
        h.duration = 2.f;
        Track p;
        p.player = true;
        pose::Frame fr;
        fr.layout.groups = {40};
        fr.layout.bones = 40;
        fr.bones.resize(40);
        auto aboutX = [](float a) { return Quat{std::sin(a / 2), 0, 0, std::cos(a / 2)}; };
        for (int i = 0; i < 60; i++) {
            p.x.push_back({i / 30.f, {float(i), 5, 5.f}, quatFromEuler({})});
            for (int b = 0; b < 40; b++) {
                fr.bones[b].qs = fr.bones[b].ps = pose::kValue;
                fr.bones[b].p = {0.1f * i / 59.f, 0, 0};
                fr.bones[b].q = b < 20 ? aboutX(0.01f * i) : aboutX(0.02f * i);
            }
            fr.bones[7].q = i == 13 ? Quat{0, 0.7071f, 0, 0.7071f} : i > 13 && i < 45 ? Quat{0, 1, 0, 0} : Quat{};  // away for the keys 13 to 44, and back where it was
            if (i >= 15 && i < 45)
                for (int b = 20; b < 40; b++) fr.bones[b].qs = fr.bones[b].ps = pose::kDefault;
            p.pose.add(i / 30.f, fr);
        }
        h.tracks.push_back(p);
        CHECK(saveClip(h));
        auto l = loadClip("selftest quiet");
        CHECK(l && l->tracks.size() == 1 && l->tracks[0].pose.times.size() == 60);
        if (l && l->tracks.size() == 1) {
            pose::Track& q = l->tracks[0].pose;
            std::vector<pose::Bone> o;
            CHECK(q.read(14, o) && o[7].qs == pose::kValue && angle(o[7].q, Quat{}) < 1e-3f && angle(o[20].q, aboutX(0.28f)) < 1e-2f && o[20].ps == pose::kValue);  // the key before the run as it was, the other as it stands
            CHECK(q.read(30, o) && o[20].qs == pose::kValue && o[20].ps == pose::kValue && angle(o[20].q, aboutX(0.28f + 0.62f * 16.f / 31.f)) < 2e-2f && near_(o[20].p.x, 0.1f * 30.f / 59.f, 2e-3f));
            CHECK(q.read(44, o) && angle(o[20].q, aboutX(0.28f + 0.62f * 30.f / 31.f)) < 2e-2f);
            CHECK(q.read(45, o) && angle(o[20].q, aboutX(0.9f)) < 1e-2f && q.read(50, o) && angle(o[20].q, aboutX(1.f)) < 1e-2f && q.read(20, o) && angle(o[7].q, Quat{}) < 1e-3f);
        }
        {   // the same, a run that ends with the track: nothing to go over to, and the limbs stand as they were before it
            Clip h;
            h.id = h.name = "selftest quiet end";
            h.duration = 2.f;
            Track p;
            p.player = true;
            pose::Frame fr;
            fr.layout.groups = {40};
            fr.layout.bones = 40;
            fr.bones.resize(40);
            auto aboutX = [](float a) { return Quat{std::sin(a / 2), 0, 0, std::cos(a / 2)}; };
            for (int i = 0; i < 60; i++) {
                p.x.push_back({i / 30.f, {float(i), 5, 5.f}, quatFromEuler({})});
                for (int b = 0; b < 40; b++) {
                    fr.bones[b].qs = fr.bones[b].ps = pose::kValue;
                    fr.bones[b].p = {0.1f * i / 59.f, 0, 0};
                    fr.bones[b].q = b < 20 ? aboutX(0.01f * i) : aboutX(0.02f * i);
                }
                if (i >= 30)
                    for (int b = 20; b < 40; b++) fr.bones[b].qs = fr.bones[b].ps = pose::kDefault;
                p.pose.add(i / 30.f, fr);
            }
            h.tracks.push_back(p);
            CHECK(saveClip(h));
            auto l = loadClip("selftest quiet end");
            CHECK(l && l->tracks.size() == 1 && l->tracks[0].pose.times.size() == 60);
            if (l && l->tracks.size() == 1) {
                std::vector<pose::Bone> o;
                CHECK(l->tracks[0].pose.read(45, o) && o[20].qs == pose::kValue && o[20].ps == pose::kValue && angle(o[20].q, aboutX(0.58f)) < 1e-2f && near_(o[20].p.x, 0.1f * 29.f / 59.f, 2e-3f)
                      && l->tracks[0].pose.read(59, o) && angle(o[20].q, aboutX(0.58f)) < 1e-2f);
            }
        }
    }
    {   // a pose of one key that does not belong about a ragdoll (the clip of 00:36, person 1, 19.300 s): in one key the arms 80 degrees out and as much
        // back in the key after, the keys next to it the same; the key is given the middle between them
        Clip h;
        h.id = h.name = "selftest flash key";
        h.duration = 1.f;
        Track p;
        p.player = true;
        p.states = {{0.1f, kRagdoll, -3, 0.f, -1}, {0.9f, kIdle, -3, 0.f, -1}};
        pose::Frame fr;
        fr.layout.groups = {4};
        fr.layout.bones = 4;
        fr.bones.resize(4);
        auto aboutZ = [](float a) { return Quat{0, 0, std::sin(a / 2), std::cos(a / 2)}; };
        for (int i = 0; i < 30; i++) {
            p.x.push_back({i / 30.f, {float(i), 5, 5.f}, quatFromEuler({})});
            for (int b = 0; b < 4; b++) {
                fr.bones[b].qs = fr.bones[b].ps = pose::kValue;
                fr.bones[b].p = V3{0, 0, 0.02f * b};
                fr.bones[b].q = i == 15 ? aboutZ(1.4f) : aboutZ(0.02f * i);  // the key 15 turned out; back in the key after
            }
            fr.bones[3].q = aboutZ(0.02f * i);  // one bone that goes on evenly: not touched
            p.pose.add(i / 30.f, fr);
        }
        h.tracks.push_back(p);
        CHECK(saveClip(h));
        auto l = loadClip("selftest flash key");
        CHECK(l && l->tracks.size() == 1 && l->tracks[0].pose.times.size() == 30);
        if (l && l->tracks.size() == 1) {
            std::vector<pose::Bone> o;
            CHECK(l->tracks[0].pose.read(15, o) && angle(o[1].q, aboutZ(0.3f)) < 2e-2f && angle(o[3].q, aboutZ(0.3f)) < 1e-3f && l->tracks[0].pose.read(14, o) && angle(o[1].q, aboutZ(0.28f)) < 1e-3f && l->tracks[0].pose.read(16, o) && angle(o[1].q, aboutZ(0.32f)) < 1e-3f);
        }
    }
    for (auto& i : listClips()) if (i.id != "selftest") {  // whatever else lies there, of any version
        auto o = loadClip(i.id);
        CHECK(o && !o->tracks.empty());
        if (o) printf("clip %s: version %u, %zu tracks, %.1f s\n", i.id.c_str(), o->version, o->tracks.size(), o->duration);
    }
    CHECK(near3(c.gameCam(2.55f).pos, {25.5f, 0, 0}, 1e-2f));

    // timeline: half speed from 2 s to 4 s
    Entry e;
    e.clip = "selftest";
    e.in = 1;
    e.out = 6;
    Marker a, b, d;
    a.t = 2; a.speed = 0.5f; b.t = 4; b.speed = 1; d.t = 5; d.speed = 2;
    e.marks = {a, b, d};
    CHECK(near_(e.length(), 1 + 4 + 1 + 0.5f));
    for (float v = 0; v < e.length(); v += 0.07f) CHECK(near_(e.videoTime(e.clipTime(v)), v));
    CHECK(near_(e.clipTime(3), 3));

    // camera: through every marker, linear is straight and even, smooth is continuous in speed, cut holds
    for (int bl = 0; bl < kBlends; bl++) {
        e.marks.clear();
        for (int i = 0; i < 5; i++) {
            Marker m;
            m.t = 1 + i * (1 + 0.1f * i);
            m.free = true;
            m.blend = bl;
            m.pos = {i * 2.f, float(i * i), 3};
            m.rot = {0.1f * i, 0, 0.5f * i};
            m.fov = 40 + 5.f * i;
            e.marks.push_back(m);
        }
        for (auto& m : e.marks) {
            CamPose p = evalCamera(e, c, m.t, 0);
            CHECK(near3(p.pos, m.pos, 2e-3f) && near_(p.fov, m.fov, 1e-2f) && angle(p.rot, quatFromEuler(m.rot)) < 5e-3f);
        }
        if (bl == kCut) CHECK(near3(evalCamera(e, c, e.marks[2].t - 0.01f, 0).pos, e.marks[1].pos));
        if (bl == kLinear) CHECK(near3(evalCamera(e, c, (e.marks[1].t + e.marks[2].t) / 2, 0).pos, lerp(e.marks[1].pos, e.marks[2].pos, 0.5f)));
        if (bl == kSmooth) {
            float h = 0.005f, worst = 0;
            for (int i = 1; i < 4; i++) {
                float m = e.marks[i].t;
                V3 v0 = (evalCamera(e, c, m - 1e-4f, 0).pos - evalCamera(e, c, m - h, 0).pos) * (1 / h), v1 = (evalCamera(e, c, m + h, 0).pos - evalCamera(e, c, m + 1e-4f, 0).pos) * (1 / h);
                worst = std::max(worst, length(v1 - v0));
            }
            printf("smooth: speed jump at markers %.3f m/s\n", worst);
            CHECK(worst < 0.25f);
        }
    }
    // a clock read too early or too late is put right, and a car that came late was there before
    {
        Clip k;
        k.name = "jitter";
        k.duration = 8;
        for (int v = 0; v < 3; v++) { Track a; a.type = 1; k.tracks.push_back(a); }
        std::vector<float> real;
        float at = 0, off = 0;
        for (int i = 0; at < 8; i++) {
            at += 0.045f + 0.003f * rnd();
            off = 0.006f * rnd();
            real.push_back(at);
            k.cam.push_back({at + off, {at * 30, 0, 2}, {}, 50});
            k.tracks[0].x.push_back({at + off, {at * 30, 5, 0}, {}});
            WheelKey wk;
            wk.t = at + off;
            k.tracks[0].wheels.push_back(wk);
            k.tracks[0].steer.push_back({at + off, 0.f});
            k.tracks[1].x.push_back({at + off, {200 - at * 12, 10, 0}, {}});
            if (at > 4) k.tracks[2].x.push_back({at + off, {125, 15, 0}, {}});
        }
        auto worst = [&] { float w = 0; for (size_t i = 10; i + 10 < real.size(); i++) { float s = (k.tracks[0].x[i].t - k.tracks[0].x[i - 1].t) - (real[i] - real[i - 1]); w = std::max(w, std::abs(s)); } return w * 1000; };
        float before = worst();
        steadyTimes(k);
        printf("frame times off by up to %.2f ms, then %.2f ms\n", before, worst());
        CHECK(worst() < 1.2f && worst() < before / 5);
        for (size_t i = 0; i < k.tracks[0].x.size(); ++i) {
            CHECK(near_(k.tracks[0].wheels[i].t, k.tracks[0].x[i].t));
            CHECK(near_(k.tracks[0].steer[i].t, k.tracks[0].x[i].t));
        }
        V3 a;
        Quat b;
        CHECK(!k.tracks[2].at(2, a, b));
        extendTracks(k);
        CHECK(k.tracks[2].at(2, a, b) && near3(a, {125, 15, 0}) && k.tracks[2].begin() < 0.3f);
        // the way between two places is smooth
        V3 p0, p1, p2;
        float jump = 0;
        for (float s = 1; s < 7; s += 0.004f) if (k.tracks[0].at(s, p0, b) && k.tracks[0].at(s + 0.004f, p1, b) && k.tracks[0].at(s + 0.008f, p2, b)) jump = std::max(jump, length(p2 - p1 - (p1 - p0)) / 0.004f);
        printf("speed jump on the way %.2f m/s of 30\n", jump);
        CHECK(jump < 0.6f);
    }
    // look at and attach follow the target
    e.marks.resize(1);
    e.marks[0].t = 1;
    e.marks[0].lookAt = e.marks[0].attach = 0;
    e.marks[0].pos = {0, -3, 1};
    CamPose p = evalCamera(e, c, 3, 0);
    V3 tp;
    Quat ty;
    CHECK(trackTarget(c, 0, 3, tp, ty) && near_(length(p.pos - tp), std::sqrt(10.f), 1e-2f));
    CHECK(dot(rotate(p.rot, {0, 1, 0}), normalize(tp + V3{0, 0, 0.45f} - p.pos)) > 0.9999f);

    // garments are matched to the recording in order and by size, whatever comes or goes in a body
    {
        pose::Layout L;
        L.groups = {100, 30, 7, 12};
        L.bones = 149;
        uint32_t pg[8];
        int32_t to[8];
        pg[0] = 100, pg[1] = 30, pg[2] = 7, pg[3] = 12;
        pose::mapGroups(4, pg, nullptr, L, to);
        CHECK(to[0] == 0 && to[1] == 1 && to[2] == 2 && to[3] == 3);
        pg[2] = 12;  // the hat (7 bones) knocked off: the rest stay where they were
        pose::mapGroups(3, pg, nullptr, L, to);
        CHECK(to[0] == 0 && to[1] == 1 && to[2] == 3);
        pg[2] = 5, pg[3] = 7, pg[4] = 12;  // a garment more in this body
        pose::mapGroups(5, pg, nullptr, L, to);
        CHECK(to[0] == 0 && to[1] == 1 && to[2] == -1 && to[3] == 2 && to[4] == 3);
        pg[0] = 560, pg[1] = 69, pg[2] = 16, pg[3] = 5;  // another outfit: the body by index, no garment alike
        pose::mapGroups(4, pg, nullptr, L, to);
        CHECK(to[0] == 0 && to[1] == -1 && to[2] == -1 && to[3] == -1);
        pg[1] = 12, pg[2] = 30;  // alike ones in another order: the most bones match, in order
        pose::mapGroups(3, pg, nullptr, L, to);
        CHECK(to[0] == 0 && to[1] == -1 && to[2] == 1);
        // a recording that knows its garments by their bone data's address: the same body is told apart so, whatever it wears
        pose::Layout K;
        K.groups = {100, 24, 16, 16, 2};
        K.bones = 158;
        K.ids = {1111, 2222, 3333, 4444, 5555};
        uint64_t id[8];
        pg[0] = 100, pg[1] = 24, pg[2] = 16, pg[3] = 16, pg[4] = 2;
        id[0] = 1111, id[1] = 2222, id[2] = 4444, id[3] = 3333, id[4] = 5555;  // the two 16s the other way round: told apart all the same
        pose::mapGroups(5, pg, id, K, to);
        CHECK(to[0] == 0 && to[1] == 1 && to[2] == 3 && to[3] == 2 && to[4] == 4);
        id[1] = 9999, id[2] = 8888, id[3] = 7777, id[4] = 6666;  // another body, other addresses (every body has its own, seen in game)
        pose::mapGroups(5, pg, id, K, to);
        CHECK(to[0] == 0 && to[1] == 1 && to[2] == 2 && to[3] == 3 && to[4] == 4);  // a clip without names: the sizes line up one after another from the first: by index
        K.hashes.resize(K.bones);  // clips of version 11: every bone of the recording its own name here
        for (uint32_t b = 0; b < K.bones; b++) K.hashes[b] = b + 1;
        uint32_t names[158];
        for (uint32_t b = 0; b < 100; b++) names[b] = b + 1;  // the body: the same bones
        for (uint32_t i = 0; i < 24; i++) names[100 + i] = 101 + i;  // the garment of 24: the recording's first
        for (uint32_t i = 0; i < 16; i++) names[124 + i] = 141 + i;  // the two of 16 the other way round: known by their bones' names
        for (uint32_t i = 0; i < 16; i++) names[140 + i] = 125 + i;
        for (uint32_t i = 0; i < 2; i++) names[156 + i] = 157 + i;
        pose::mapGroups(5, pg, id, K, to, false, names);
        CHECK(to[0] == 0 && to[1] == 1 && to[2] == 3 && to[3] == 2 && to[4] == 4);
        names[156] = 900;  // another piece of the same size: not paired, though the sizes line up
        pose::mapGroups(5, pg, id, K, to, false, names);
        CHECK(to[0] == 0 && to[1] == 1 && to[2] == 3 && to[3] == 2 && to[4] == -1);
        names[156] = 157;
        names[100] = 901;  // a garment of another kind with as many bones: not paired either
        pose::mapGroups(5, pg, id, K, to, false, names);
        CHECK(to[0] == 0 && to[1] == -1 && to[2] == 3 && to[3] == 2 && to[4] == 4);
        pose::mapGroups(5, pg, id, K, to, true);
        CHECK(to[0] == 0 && to[1] == 1 && to[2] == 2 && to[3] == 3 && to[4] == 4);  // dressed as recorded, every size lining up: by index
        pg[0] = 100, pg[1] = 24, pg[2] = 5, pg[3] = 16, pg[4] = 16, pg[5] = 2;  // dressed as recorded, a garment more (a bag): the most bones match
        id[5] = 4242;
        pose::mapGroups(6, pg, id, K, to, true);
        CHECK(to[0] == 0 && to[1] == 1 && to[2] == -1 && to[3] == 2 && to[4] == 3 && to[5] == 4);
        pg[1] = 25;
        pose::mapGroups(5, pg, id, K, to);  // sizes that do not line up, in other clothes: nothing
        CHECK(to[0] == 0 && to[1] == -1 && to[2] == -1 && to[3] == -1 && to[4] == -1);
    }
    // a door is asked of the game only when it moves
    // re-ask when the target moved by > 0.001 (a 0.01 gate stalled the door: every following sample within
    // 0.01 of the first target was never re-asked)
    CHECK(doorAsk(0.f, 0.f, false) == kDoorNothing && doorAsk(0.3f, 0.f, false) == kDoorMove && doorAsk(0.49f, 0.3f, true) == kDoorMove && doorAsk(0.31f, 0.3f, true) == kDoorMove);
    CHECK(doorAsk(0.3005f, 0.3f, true) == kDoorNothing);
    CHECK(doorAsk(0.6f, 0.3f, true) == kDoorMove && doorAsk(1.f, 0.6f, true) == kDoorMove && doorAsk(0.f, 1.f, true) == kDoorShut && doorAsk(0.f, 0.f, true) == kDoorNothing);
    CHECK(doorAsk(0.01f, 0.5f, true) == kDoorShut && doorAsk(0.9f, 0.3f, true) == kDoorMove);

    // wheels (task 17): travel from the car's own keys, each wheel's recorded angle and spin, steering and suspension
    {
        Track v;
        v.type = 1;
        v.x = {{0.f, {0, 0, 0}, quatFromEuler({})}, {1.f, {0, 2, 0}, quatFromEuler({})}, {2.f, {0, 102, 0}, quatFromEuler({})}};  // the last is a teleport, not 100 m of rolling
        auto travel = wheels::travelOf(v);
        CHECK(travel.size() == 3 && near_(travel[0], 0) && near_(travel[1], 2) && near_(travel[2], 2));
        float rolled = 0, ahead = 0;
        CHECK(wheels::motionAt(v, travel, 1.5f, rolled, ahead) && near_(rolled, 2) && near_(ahead, 0));
        CHECK(wheels::motionAt(v, travel, 0.5f, rolled, ahead) && near_(rolled, 1) && near_(ahead, 2));
        Track extended = v;
        extended.from = -1; extended.to = 3; extended.vIn = {0, 2, 0}; extended.vOut = {0, 2, 0};
        CHECK(wheels::motionAt(extended, travel, -0.5f, rolled, ahead) && near_(rolled, -1) && near_(ahead, 2));
        CHECK(wheels::motionAt(extended, travel, 2.5f, rolled, ahead) && near_(rolled, 3) && near_(ahead, 2));
        v.wheels = {{0.f, {0, 0, 0, 0, 0, 0}, {1, 2, 3, 4, 5, 6}, {}, false},
                    {0.4f, {-2, -4, -6, -8, -10, -12}, {3, 4, 5, 6, 7, 8}, {wheels::packSpring(0.f, 1.f), wheels::packSpring(0.5f, 2.f), 0, 0, 0, 0}, true}};
        WheelKey w;
        Track sparse = v;
        sparse.wheels[1].t = 2.f;
        CHECK(!wheels::sampleWheel(sparse, 1.f, w));  // nobody drove it between these two looks: use travel, not a long wheel blend
        CHECK(wheels::sampleWheel(v, 0.2f, w) && near_(w.angle[0], -1) && near_(w.spin[0], 2) && near_(w.angle[5], -6) && near_(w.spin[5], 7));
        float up[2];
        wheels::unpackSpring(w.springs[1], up);
        CHECK(w.suspension && near_(up[0], 0.5f) && near_(up[1], 2.f));
        CHECK(wheels::sampleWheel(v, -0.1f, w) && near_(w.angle[0], 0) && near_(w.spin[0], 1));
        CHECK(wheels::sampleWheel(v, 0.5f, w) && near_(w.angle[0], -2) && near_(w.spin[0], 3));
        v.steer = {{0.f, -0.5f}, {2.f, 0.5f}};
        float steer = 0;
        CHECK(wheels::sampleSteer(v, 1.f, steer) && near_(steer, 0));
        CHECK(wheels::packSpring(-1.f, 3.f) == wheels::packSpring(0.f, 2.f));

        // task 7: the vehicle's condition — windows, a tyre, a torn door, the siren, and the dirt; picked by time, and through the file.
        // Build 104 (clip version 17): the second key carries the vehicle's own state too — whole damage, condition, deformation,
        // body and engine health, and two hurt parts by their ids; the first key keeps the old fields at their defaults
        DamageKey dk1{1.f, (1u << 2) | (1u << 9) | (1u << 18) | (1u << 24), 0.4f};
        dk1.dmg = 0.35f;
        dk1.cond = 0.6f;
        dk1.deform = 0.12f;
        dk1.body = 350.f;
        dk1.engine = 800.f;
        dk1.nParts = 2;
        dk1.parts[0] = {0xABCD1234u, 0.5f};
        dk1.parts[1] = {0x99u, 0.25f};
        v.damage = {{0.f, 0, 0.f}, dk1};
        CHECK(v.damageAt(0.5f) == &v.damage[0] && v.damageAt(1.5f) == &v.damage[1]);
        CHECK(v.damageAt(1.5f)->bits == ((1u << 2) | (1u << 9) | (1u << 18) | (1u << 24)) && near_(v.damageAt(1.5f)->dirt, 0.4f));
        CHECK(near_(v.damageAt(0.f)->cond, -1.f) && v.damageAt(0.f)->nParts == 0);  // a key of the old fields keeps its defaults

        dust::Rule r{0x11, 0x22, 0x33, 10, 2, 4, 1, 5, 20, 3, 8, 0.2f, 0.8f};
        CHECK(near_(dust::part(5, 2, 4), 1) && near_(dust::part(1, 2, 4), 0) && near_(dust::part(3, 2, 4), 0.5f));
        CHECK(dust::on(false, 2, 2) && !dust::on(false, 1.9f, 2) && dust::on(true, 1.6f, 2) && !dust::on(true, 1.5f, 2));
        CHECK(near_(dust::heading(0, 1), 0) && near_(dust::heading(1, 0), -90));
        float sliding[2];
        dust::sliding(1, 2, 3, 0.5f, sliding);
        CHECK(near_(sliding[0], 1) && near_(sliding[1], 0.5f));
        auto way = dust::way(false, 0, -1);
        CHECK(near_(way.a, 0) && near_(way.b, 1));
        way = dust::way(true, 0, -1);
        CHECK(near_(way.a, 0) && near_(way.b, 1));
        CHECK(near_(dust::camAngle(r, 0, 0, 1), 0) && near_(dust::camAngle(r, 0, 0, -1), 1));

        Clip wc;
        wc.id = wc.name = "selftest wheels";
        wc.duration = 2;
        wc.tracks.push_back(v);
        CHECK(saveClip(wc));
        auto wl = loadClip("selftest wheels");
        CHECK(wl && wl->version == 17 && wl->tracks.size() == 1 && wl->tracks[0].wheels.size() == 2 && wl->tracks[0].steer.size() == 2);
        if (wl && wl->tracks.size() == 1) {
            CHECK(wheels::sampleWheel(wl->tracks[0], 0.2f, w) && near_(w.angle[0], -1) && near_(w.spin[5], 7));
            CHECK(wheels::sampleSteer(wl->tracks[0], 1.f, steer) && near_(steer, 0));
            CHECK(wl->tracks[0].damage.size() == 2 && wl->tracks[0].damageAt(0.5f)->bits == 0);
            const DamageKey* dk = wl->tracks[0].damageAt(1.5f);
            CHECK(dk && dk->bits == ((1u << 2) | (1u << 9) | (1u << 18) | (1u << 24)) && near_(dk->dirt, 0.4f));
            CHECK(dk && near_(dk->dmg, 0.35f) && near_(dk->cond, 0.6f) && near_(dk->deform, 0.12f) && near_(dk->body, 350.f) && near_(dk->engine, 800.f));  // build 104: the vehicle's own state through the file
            CHECK(dk && dk->nParts == 2 && dk->parts[0].id == 0xABCD1234u && near_(dk->parts[0].ratio, 0.5f) && dk->parts[1].id == 0x99u && near_(dk->parts[1].ratio, 0.25f));
            const DamageKey* dk0 = wl->tracks[0].damageAt(0.5f);
            CHECK(dk0 && near_(dk0->cond, -1.f) && dk0->nParts == 0);  // a key of the old fields keeps its defaults through the file too
        }
        deleteClip("selftest wheels");
    }

    // faces (task 2а): the half-floats, the recorder's dedup and hold, the playback interpolation and the file block
    for (float f : {0.f, 1.f, -1.f, 0.5f, -0.25f, 3.14159f, -100.f, 65504.f, -65504.f, 6e-5f, 1e-6f}) {
        uint16_t h = face::pack(f);
        float u = face::unpack(h);
        CHECK(std::abs(u - f) <= 2e-3f * std::max(1.f, std::abs(f)) + 1e-6f);  // within a half-float's three digits
    }
    CHECK(face::pack(std::numeric_limits<float>::quiet_NaN()) == face::kRest && std::isnan(face::unpack(face::kRest)));
    CHECK(face::pack(1e30f) == uint16_t(0x7BFFu) && face::unpack(face::pack(-1e30f)) < 0.f);  // beyond the range: the largest, kept's sign
    CHECK(face::pack(std::numeric_limits<float>::infinity()) != face::kRest);

    face::Id a1{1u, 0u, 1u}, a2{2u, 0u, 2u};  // one number, then two (the second kind is two)
    face::Now n1{{a1, a2}, {face::pack(0.5f), face::pack(-0.5f), face::pack(0.25f)}};
    face::Now n2{{a1, a2}, {face::pack(0.75f), face::pack(-0.5f), face::pack(0.25f)}};  // one number changed
    face::Now n3{{a1}, {face::pack(0.5f)}};  // another set of ids: a new track
    face::Recorder fr;
    CHECK(face::width(n1.ids) == 3 && n1.v.size() == 3);
    fr.add(7, 0.f, n1);
    fr.add(7, 0.5f, n1);  // the same as the last: left out, but held for the next change
    CHECK(fr.tracks().size() == 1 && fr.tracks()[0].t.size() == 1);
    fr.add(7, 1.f, n2);  // the hold draws the last sample out over the gap
    CHECK(fr.tracks().size() == 1 && fr.tracks()[0].t.size() == 3);
    CHECK(fr.tracks()[0].v[0] == face::pack(0.5f) && fr.tracks()[0].v[1] == face::pack(-0.5f));
    CHECK(fr.tracks()[0].v[3] == face::pack(0.5f) && fr.tracks()[0].v[6] == face::pack(0.75f));  // the hold repeats the last, then the change lands
    fr.add(8, 0.f, n1);  // another person's face of the same ids: its own track
    CHECK(fr.tracks().size() == 2);
    fr.add(7, 2.f, n3);  // the ids changed under 7: a new track, the old one stays
    CHECK(fr.tracks().size() == 3 && fr.tracks()[0].ids == n1.ids && fr.tracks()[2].ids == n3.ids);
    face::Now empty;
    fr.add(9, 0.f, empty);  // nothing to say: left out
    CHECK(fr.tracks().size() == 3);

    face::Recorder fr2;  // for the playback: two samples, 0 and 2
    fr2.add(3, 0.f, face::Now{{a1}, {face::kRest}});
    fr2.add(3, 2.f, face::Now{{a1}, {face::pack(1.f)}});
    const auto& tr = fr2.tracks();
    face::Now got;
    CHECK(face::at(tr, 3, -1.f, got) && got.v[0] == face::kRest);  // before the first sample: it is held (as Vice Editor does)
    CHECK(!face::at(tr, 99, 1.f, got));  // another person
    CHECK(face::at(tr, 3, 0.9f, got) && got.ids == n3.ids);
    CHECK(got.v[0] == face::kRest);  // f < 0.5: the nearest is the not set one
    CHECK(face::at(tr, 3, 1.4f, got) && got.v[0] == face::pack(1.f));  // past the halfway: the set one
    fr2.add(3, 4.f, face::Now{{a1}, {face::pack(0.f)}});
    CHECK(face::at(fr2.tracks(), 3, 3.f, got) && std::abs(face::unpack(got.v[0]) - 0.5f) < 2e-3f);  // between 1 and 0: the middle
    CHECK(face::at(fr2.tracks(), 3, 5.f, got) && got.v[0] == face::pack(0.f));  // past the last sample: it is held (as Vice Editor does)

    auto blob = face::write(fr.tracks());  // three tracks, two sets of ids in the file
    std::vector<face::Track> back;
    CHECK(!blob.empty() && face::read(blob.data(), blob.size(), back));
    CHECK(back.size() == fr.tracks().size());
    for (size_t i = 0; i < back.size() && i < fr.tracks().size(); i++) {
        const auto& x = fr.tracks()[i];
        CHECK(back[i].entity == x.entity && back[i].ids == x.ids && back[i].t == x.t && back[i].v == x.v);
    }
    std::vector<face::Track> junk;
    CHECK(!face::read(blob.data(), 5, junk) && junk.empty());  // too short: nothing
    auto clip0 = face::write({});
    CHECK(face::read(clip0.data(), clip0.size(), back) && back.empty());

    // the layout's facial tracks (facetrack.h), read from a made-up table
    std::vector<uint8_t> table(12 * 4, 0), layout(0x38, 0);
    auto putU64 = [](std::vector<uint8_t>& b, size_t at, uint64_t v) { memcpy(&b[at], &v, 8); };
    auto putU32 = [](std::vector<uint8_t>& b, size_t at, uint32_t v) { memcpy(&b[at], &v, 4); };
    auto putU16 = [](std::vector<uint8_t>& b, size_t at, uint16_t v) { memcpy(&b[at], &v, 2); };
    uint64_t key0 = uint64_t(facetrack::kFacial) << 32 | 7u;  // a facial track, id 7
    putU64(table, 0, key0); table[8] = 4; putU16(table, 10, 3);  // one number, at 3
    uint64_t key1 = uint64_t(facetrack::kSecond) << 32 | 9u;
    putU64(table, 12, key1); table[20] = 3; putU16(table, 22, 10);  // two numbers, at 10
    uint64_t key2 = 0x1234ull << 32 | 1u;
    putU64(table, 24, key2); table[32] = 4; putU16(table, 34, 0);  // another kind of track: left out
    uint64_t key3 = uint64_t(facetrack::kFacial) << 32 | 8u;
    putU64(table, 36, key3); table[44] = 4; putU16(table, 46, 16);  // beyond the frame's numbers (at+width > floats): left out
    putU64(layout, 0, uint64_t(table.data()));
    putU32(layout, 0x30, 4);   // four entries
    putU32(layout, 0x34, 64);  // 64 bytes of numbers: 16 of them
    facetrack::Track found[facetrack::kMax];
    size_t nf = facetrack::find(layout.data(), found);
    CHECK(nf == 2 && found[0].id == uint32_t(key0) && found[0].floats == 1 && !found[0].second && found[0].at == 3);  // the id is the key's low half
    CHECK(found[1].id == uint32_t(key1) && found[1].floats == 2 && found[1].second && found[1].at == 10);
    std::vector<uint8_t> bare(0x38, 0);
    CHECK(facetrack::find(bare.data(), found) == 0);  // no table: nothing

    Project pr;
    pr.name = "Self test";
    e.marks[0].shake = kHandheld;
    pr.entries = {e, e};
    CHECK(saveProject(pr));
    Project q;
    CHECK(loadProject(pr.file, q) && q.entries.size() == 2 && q.entries[1].marks.size() == 1 && q.entries[1].marks[0].attach == 0 && near3(q.entries[1].marks[0].pos, e.marks[0].pos) && q.entries[0].marks[0].shake == kHandheld);
    int ei;
    float in;
    CHECK(q.find(e.length() + 1, ei, in) && ei == 1 && near_(in, 1));
    deleteProject(pr.file);
    if (!getenv("KEEP_SELFTEST_CLIP")) deleteClip("selftest");  // kept for tools/clipinfo.py when that is set
    printf(bad ? "%d FAILED\n" : "all passed\n", bad);
    return bad != 0;
}
