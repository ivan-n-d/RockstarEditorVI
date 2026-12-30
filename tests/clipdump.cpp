// Dumps a clip as the load repairs it -- the place keys of one track around a time, its state keys and the span of its pose -- so a
// repair (repairRebase and its kin in clip.cpp) can be seen without the game. The clip is found where the mod finds clips: the Clips
// directory beside this program (copy or move the .rec there).
//     clipdump "<clip id>" <track> <t0> <t1>
#include "common.h"
#include "clip.h"
#include <cstdio>
#include <cstdlib>

int main(int argc, char** argv) {
    if (argc < 5) { printf("usage: clipdump \"<clip id>\" <track> <t0> <t1>\n"); return 2; }
    auto c = loadClip(argv[1]);
    if (!c || argv[1][0] == 0) { printf("no clip \"%s\"\n", argv[1]); return 1; }
    size_t tr = (size_t)strtoul(argv[2], nullptr, 10);
    float t0 = (float)atof(argv[3]), t1 = (float)atof(argv[4]);
    printf("%s v%u %.2f s, %u tracks\n", c->name.c_str(), c->version, c->duration, (unsigned)c->tracks.size());
    if (tr >= c->tracks.size()) { printf("no track %u\n", (unsigned)tr); return 1; }
    auto& t = c->tracks[tr];
    printf("track %u: type %u%s, %u place keys (%.3f..%.3f), %u pose keys, %u state keys, %u wheels, %u damage\n", (unsigned)tr,
           (unsigned)t.type, t.player ? " player" : "", (unsigned)t.x.size(), t.x.empty() ? 0.f : t.x.front().t, t.x.empty() ? 0.f : t.x.back().t,
           (unsigned)t.pose.times.size(), (unsigned)t.states.size(), (unsigned)t.wheels.size(), (unsigned)t.damage.size());
    if (!t.pose.times.empty()) printf("pose times %.4f .. %.4f\n", t.pose.times.front(), t.pose.times.back());
    printf("place keys in [%.3f, %.3f]  (t | x y z | up from the quaternion):\n", t0, t1);
    for (const auto& k : t.x)
        if (k.t >= t0 && k.t <= t1) {
            V3 up = rotate(k.q, V3{0, 0, 1});
            printf("  %9.4f | %11.3f %11.3f %9.3f | %+.3f %+.3f %+.3f\n", k.t, k.p.x, k.p.y, k.p.z, up.x, up.y, up.z);
        }
    printf("state keys around:\n");
    for (const auto& s : t.states)
        if (s.t >= t0 - 1.f && s.t <= t1 + 1.f) printf("  %9.4f | state %u seat %d speed %.2f vehicle %d\n", s.t, (unsigned)s.state, s.seat, s.speed, s.vehicle);
    return 0;
}
