"""Fast v16 clip track walker mirroring saveClip() in src/clip.cpp exactly.

    python clip_tracks.py "<clip>.rec" <t0> <t1> [nearx neary nearz]

With `near`, the person track whose place keys pass nearest to that point around t0 is dumped;
without it, the first person tracks in the window are dumped.
"""
import struct, sys, math

sys.stdout.reconfigure(encoding="utf-8", errors="replace")

STATE_NAMES = {0: "idle", 1: "walk", 2: "run", 3: "sprint", 4: "in veh", 5: "ragdoll", 6: "dead"}


class R:
    def __init__(self, d):
        self.d = d
        self.at = 0

    def u(self, fmt):
        v = struct.unpack_from("<" + fmt, self.d, self.at)
        self.at += struct.calcsize("<" + fmt)
        return v[0] if len(v) == 1 else v

    def skip(self, n):
        self.at += n

    def vecn(self):
        return self.u("Q")

    def vecskip(self, esize):
        n = self.vecn()
        self.skip(n * esize)
        return n


def quat_up(q):  # q = (x, y, z, w); up = R(q) * (0,0,1)
    x, y, z, w = q
    return (2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y))


def main():
    path, t0, t1 = sys.argv[1], float(sys.argv[2]), float(sys.argv[3])
    near = [float(x) for x in sys.argv[4:7]] if len(sys.argv) >= 7 else None
    r = R(open(path, "rb").read())
    magic, ver = r.u("II")
    assert magic == 0x43365652, "not a clip"
    nlen = r.u("I")
    name = r.d[r.at:r.at + nlen].decode()
    r.skip(nlen)
    duration = r.u("f")
    r.skip(16)                       # made: SYSTEMTIME
    peds, vehicles = r.u("ii")
    r.vecskip(4)                     # thumb (u32 elements)
    r.u("Q")                         # session
    r.u("iii")                       # h m s
    r.u("II"); r.u("f")              # w1 w2 wp
    ncam = r.vecskip(36)             # cam: CamKey {t, p3, q4, fov}
    ntracks = r.u("I")
    print("%s  v%u  %.2f s  %d people, %d vehicles, %d tracks, %d cam keys" % (name, ver, duration, peds, vehicles, ntracks, ncam))

    persons = []
    for k in range(ntracks):
        typ, ply = r.u("BB")
        r.u("QQ")                    # model, ptr
        r.u("I")                     # slot
        nx = r.vecn()
        x_at, x_data = r.at, None
        if typ == 0:
            x_data = [struct.unpack_from("<ffffffff", r.d, x_at + i * 32) for i in range(nx)]
        r.skip(nx * 32)              # XKey
        r.vecskip(4)                 # look.parts
        r.skip(16)                   # kit, preset (u32) + plate char[8]
        r.vecskip(8)                 # lights
        r.vecskip(40)                # door
        r.vecskip(8)                 # hand
        r.vecskip(16)                # worn
        ns = r.u("I")
        states = []
        for i in range(ns):
            st_t = r.u("f")
            state, seat = r.u("Bb")
            speed = r.u("f")
            vt = r.u("i")
            if typ == 0:
                states.append((st_t, state, seat, speed, vt))
        nl = r.u("I")
        for i in range(nl):
            r.vecskip(2)             # groups u16
            r.u("I")                 # bones
            r.vecskip(8)             # ids
            r.vecskip(4)             # hashes
            r.vecskip(1)             # taken
            nb = r.vecn()
            r.skip(nb * 32)          # refs: Bone[]
        r.vecskip(1)                 # seg
        ntime = r.vecn()
        times_at, times = r.at, None
        if typ == 0:
            times = struct.unpack_from("<%df" % ntime, r.d, times_at)
        r.skip(ntime * 4)
        r.vecskip(8)                 # offsets
        r.vecskip(1)                 # data
        r.vecskip(80)                # wheels
        r.vecskip(8)                 # steer
        ndmg = r.vecn()
        dmgs = None
        if typ == 0 or ndmg:
            dmgs = [struct.unpack_from("<fIf", r.d, r.at + i * 12) for i in range(ndmg)]
        r.skip(ndmg * 12)
        if typ == 0:
            persons.append((k, ply, x_data, states, times))

    assert r.at <= len(r.d), "ran past the file"
    chosen = []
    forced = None
    for a in sys.argv[7:]:
        if a.startswith("track="):
            forced = int(a.split("=")[1])
    if forced is not None:
        pick = [p for p in persons if p[0] == forced]
        if pick:
            chosen = [pick[0]]
    elif near:
        best = None
        for k, ply, xs, st, tm in persons:
            for row in xs:
                if t0 - 1.5 <= row[0] <= t0 + 1.5:
                    d = math.dist(row[1:4], near)
                    if best is None or d < best[0]:
                        best = (d, k, ply, xs, st, tm)
        if best:
            print("nearest to %s near %.1f s: track %d%s (%.3f m)" % (near, t0, best[1], " (player)" if best[2] else "", best[0]))
            chosen = [best]
    if not chosen:
        for p in persons[:3]:
            inwin = any(t0 <= row[0] <= t1 for row in p[2])
            if inwin:
                chosen.append(p)

    for k, ply, xs, st, tm in chosen:
        print("\n== track %d%s: %d place keys, %d pose keys, %d state keys" % (k, " (player)" if ply else "", len(xs), len(tm), len(st)))
        if len(tm):
            print("   pose times span %.4f .. %.4f" % (tm[0], tm[-1]))
        for a in sys.argv:  # ptimes=a,b -- every pose time in the band, and repairRebase's own numbers around the spike
            if a.startswith("ptimes="):
                lo, hi = [float(x) for x in a.split("=")[1].split(",")]
                gaps = sorted(xs[i][0] - xs[i - 1][0] for i in range(1, len(xs)) if 0.016 < xs[i][0] - xs[i - 1][0] < 0.2)
                step = gaps[len(gaps) // 10] if gaps else 0.033
                print("   place step (10th pct of own intervals): %.4f; 1.5*step = %.4f" % (step, 1.5 * step))
                import bisect
                for i, pt in enumerate(tm):
                    if lo <= pt <= hi:
                        print("   pose[%d] t=%.4f" % (i, pt))
                print("   around the spike (place key | next pose after k.t+0.5*step | gap | < 1.5*step ?):")
                tl = list(tm)
                for i2 in range(1, len(xs)):
                    p, kk = xs[i2 - 1], xs[i2]
                    if kk[3] - p[3] > 0.3 and lo <= kk[0] <= hi:
                        n = bisect.bisect_right(tl, kk[0] + 0.5 * step)
                        tn = tl[n] if n < len(tl) else float("nan")
                        print("   k=%.4f (dz %+.3f) p=%.4f -> pose[%d]=%.4f  gap %.4f  ok=%s" %
                              (kk[0], kk[3] - p[3], p[0], n, tn, tn - kk[0], bool(n < len(tl) and tn - kk[0] < 1.5 * step)))
        print("   place keys in [%.2f, %.2f]  (t | x y z | up ux uy uz from quaternion):" % (t0, t1))
        prev = None
        for row in xs:
            if t0 <= row[0] <= t1:
                up = quat_up(row[4:8])
                extra = ""
                if prev:
                    dz = row[3] - prev[3]
                    extra = "  dz %+.3f" % dz
                print("   %8.4f | %10.3f %10.3f %9.3f | %s%s" % (row[0], row[1], row[2], row[3],
                      " ".join("%+.3f" % v for v in up), extra))
                prev = row
        wst = [x for x in st if t0 - 1.0 <= x[0] <= t1 + 1.0]
        print("   state keys around (t | state | seat | speed | vtrack):")
        for x in wst:
            print("   %8.4f | %-9s | %+d | %6.2f | %d" % (x[0], STATE_NAMES.get(x[1], x[1]), x[2], x[3], x[4]))
        wt = [x for x in tm if t0 - 0.2 <= x <= t1 + 0.2]
        gaps = [b - a for a, b in zip(wt, wt[1:])]
        print("   pose keys in window: %d (rate %.1f/s), gaps min/med/max: %.4f/%.4f/%.4f" %
              (len(wt), len(wt) / max(1e-6, t1 - t0), min(gaps) if gaps else 0,
               sorted(gaps)[len(gaps) // 2] if gaps else 0, max(gaps) if gaps else 0))


if __name__ == "__main__":
    main()