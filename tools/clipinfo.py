"""What a Rockstar Editor VI clip holds, per track: keys, poses (rate, pauses), layouts, doors, hands.

    python clipinfo.py "<clip>.rec" [--top N]
"""
import struct
import sys

sys.stdout.reconfigure(encoding="utf-8", errors="replace")  # a clip's name may hold anything: a Windows console's own code page would stop the output


class In:
    def __init__(self, data):
        self.d = data
        self.at = 0

    def v(self, fmt):
        v = struct.unpack_from("<" + fmt, self.d, self.at)
        self.at += struct.calcsize("<" + fmt)
        return v if len(v) > 1 else v[0]

    def vec(self, fmt):
        n = self.v("Q")
        out = struct.unpack_from("<" + (" " + fmt) * n, self.d, self.at)  # a space keeps the count off the next code
        self.at += n * struct.calcsize("<" + fmt)
        return out


def load(path):
    f = open(path, "rb").read()
    i = In(f)
    magic, ver = i.v("II")
    assert magic == 0x43365652, "not a clip"
    n = i.v("I")
    name = f[i.at:i.at + n].decode("utf-8")
    i.at += n
    duration = i.v("f")
    i.v("16s")
    peds, vehicles = i.v("ii")
    i.vec("I")
    i.v("Q")
    i.v("iii")
    i.v("II")
    i.v("f")
    cam = i.vec("9f")
    n = i.v("I")
    tracks = []
    for _ in range(n):
        t = {}
        t["type"], t["player"] = i.v("BB")
        t["model"] = i.v("Q")
        i.v("Q")
        i.v("I")
        t["x"] = i.vec("8f")
        i.vec("I")
        i.v("II")
        i.v("8s")
        i.vec("fi")
        if ver >= 4:
            d = i.vec("f4x8f")     # DoorKey, 40 bytes: time, count and padding, 8 ratios (9 figures each)
            t["doors"] = len(d) // 9
            h = i.vec("fI")        # HandKey: from when on, which key is in the hand
            t["hand"] = list(zip(h[0::2], h[1::2]))
        else:
            t["doors"], t["hand"] = 0, []
        if ver >= 12:
            t["worn"] = i.vec("12xI")  # what a person wears, piece by piece (build 82): a 12-byte key and a category a piece
        if ver >= 8:  # what a person did: time, state, seat, speed, the track of the vehicle
            t["states"] = [i.v("fBbfi") for _ in range(i.v("I"))]
        else:
            t["states"] = []
        layouts = []
        if ver >= 4:
            for _ in range(i.v("I")):
                layouts.append((i.vec("H"), i.v("I")))
                if ver >= 5:
                    i.vec("Q")  # each garment's bone data address when recorded: tells one from another of a size
                if ver >= 11:
                    i.vec("I")  # the hash of every bone's name, in order (build 79: pairs a stand-in's garments by it)
                if ver >= 13:
                    i.vec("B")  # a bit a bone: taken from the skeleton at the recording (build 83: the bones of the hands)
                i.vec("4f3fBB2x")
            seg = i.vec("B")
        else:  # one layout for the whole track
            layouts.append((i.vec("H"), i.v("I")))
            i.vec("4f3fBB2x")
            seg = ()
        times = i.vec("f")
        i.vec("Q")
        i.vec("B")
        t.update(layouts=layouts, seg=seg, pose=times)
        if ver >= 15:
            w = i.vec("f6f6fIB3x")  # WheelKey, 80 bytes: time, angles, spins, packed springs, suspension (20 figures each)
            t["wheels"] = len(w) // 20
            s = i.vec("ff")         # SteerKey: the driver's input
            t["steer"] = len(s) // 2
        else:
            t["wheels"], t["steer"] = 0, 0
        if ver >= 16:
            d = i.vec("fIf")        # DamageKey, 12 bytes: time, bits (windows | tyres << 8 | broken doors << 16 | siren << 24), dirt
            t["damage"] = list(zip(d[0::3], d[1::3], d[2::3]))
        else:
            t["damage"] = []
        tracks.append(t)
    bangs = []
    if ver >= 6:  # an explosion: time, place, kind, radius, far distance, two flags (30 bytes)
        for _ in range(i.v("I")):
            bangs.append(i.v("f3fiffBB"))
    wrecks = []
    if ver >= 7:  # for each track: from when on a vehicle is a wreck (-1: never)
        wrecks = [i.v("f") for _ in tracks]
    fxs = []
    if ver >= 9:  # a particle effect (82 bytes): time, place, turn as three rows, asset, name, class, scale, seed, when it ended, axis bits, what it was on, the track of it
        for _ in range(i.v("I")):
            fxs.append(i.v("f3f9fIIifIfBBi"))
    states = [t["states"] for t in tracks]
    faces = 0
    if ver >= 14:  # the faces blob (FAC1): its own format, read by the mod; counted and skipped here
        faces = i.v("I")
        i.at += faces
    assert i.at == len(f), "stopped %d bytes short of the file's end" % (len(f) - i.at)
    return dict(name=name, version=ver, duration=duration, peds=peds, vehicles=vehicles, cam=cam, tracks=tracks, bangs=bangs, wrecks=wrecks, states=states, fxs=fxs, faces=faces)


def main():
    path = sys.argv[1]
    top = 12
    if "--top" in sys.argv:
        top = int(sys.argv[sys.argv.index("--top") + 1])
    c = load(path)
    wk = sum(t["wheels"] for t in c["tracks"])
    dk = sum(len(t["damage"]) for t in c["tracks"])
    print("%s  version %u  %.1f s  %d people, %d vehicles  %d camera keys  %d explosions  %d wrecks  %d tracks with doings  %d effects  %d wheel keys  %d condition keys  faces blob %d B" % (c["name"], c["version"], c["duration"], c["peds"], c["vehicles"], len(c["cam"]) // 9, len(c["bangs"]), sum(1 for w in c["wrecks"] if w >= 0), sum(1 for s in c["states"] if s), len(c["fxs"]), wk, dk, c["faces"]))
    for k, w in enumerate(c["wrecks"]):
        if w >= 0:
            print("  vehicle %d: a wreck from %.2f s on" % (k, w))
    for k, t in enumerate(c["tracks"]):  # task 7: what condition was kept of each vehicle
        if not t["damage"]:
            continue
        last = t["damage"][-1]
        bits = last[1]
        print("  vehicle %d: %d condition keys, last at %.2f s: windows %s, tyres %s, broken doors %s, siren %d, dirt %.2f" % (k, len(t["damage"]), last[0], [i for i in range(8) if (bits >> i) & 1] or "none", [i for i in range(8) if (bits >> (8 + i)) & 1] or "none", [i for i in range(8) if (bits >> (16 + i)) & 1] or "none", (bits >> 24) & 1, last[2]))
    for b in c["bangs"][:12]:
        print("  explosion at %.2f s: kind %d at %.1f %.1f %.1f, radius %.1f, far %.1f, flags %d %d" % (b[0], b[4], b[1], b[2], b[3], b[5], b[6], b[7], b[8]))
    if c["fxs"]:
        a, e, k_, s, on, tr = 13, 14, 15, 16, 20, 21  # where the fields are in the tuple: asset, name, class, scale, what it was on, the track of it
        kinds = {}
        for f in c["fxs"]:
            key = (f[a], f[e], f[k_])
            kinds[key] = kinds.get(key, 0) + 1
        print("  effects by asset/name (class): " + ", ".join("%08X/%08X (%s) x%d" % (key[0], key[1], "keyed" if key[2] == -1 else "one-shot", n) for key, n in sorted(kinds.items(), key=lambda kv: -kv[1])[:10]))
        for f in c["fxs"][:6]:
            print("  effect at %.2f s: %08X of %08X at %.1f %.1f %.1f, scale %.2f, %s, on track %d" % (f[0], f[e], f[a], f[1], f[2], f[3], f[s], "an entity" if f[on] == 1 else "a place" if f[on] == 2 else "nothing in particular", f[tr]))
    kinds = {0: "person", 1: "vehicle", 2: "thing"}
    rows = []
    for k, t in enumerate(c["tracks"]):
        pt = t["pose"]
        g = sorted((b - a for a, b in zip(pt, pt[1:])), reverse=True)
        span = (pt[-1] - pt[0]) if len(pt) > 1 else 0.0
        rate = (len(pt) / span) if span > 0 else 0.0
        over = [x for x in g if x > 0.12]
        rows.append((kinds[t["type"]], t["player"], k, t["model"], len(t["x"]) // 8, len(pt), t["layouts"][0][1] if t["layouts"] else 0, len(t["layouts"]), t["doors"], len(t["hand"]), span, rate,
                     g[0] if g else 0.0, sum(g[:5]) / min(5, len(g)) if g else 0.0, len(over), over[:4]))
    for kind in ("person", "vehicle"):
        sel = sorted((r for r in rows if r[0] == kind), key=lambda r: (not r[1], -r[5]))
        print("\n%s: %d tracks" % (kind, len(sel)))
        print("  %4s %s %-18s %6s %6s %5s %3s %6s %7s %5s %7s %7s %5s  longest pauses (s)" % ("#", "P", "model", "keys", "poses", "bones", "lay", "doors", "span", "/s", "max gap", "top5", ">120ms"))
        for r in sel[:top]:
            print("  %4d %s %016X %6d %6d %5d %3d %6d %7.1f %5.1f %7.3f %7.3f %5d  %s" % (r[2], "*" if r[1] else " ", r[3], r[4], r[5], r[6], r[7], r[8], r[10], r[11], r[12], r[13], r[14], " ".join("%.2f" % x for x in r[15])))
    for r in rows:
        if not r[1]:
            continue
        t = c["tracks"][r[2]]
        pt = t["pose"]
        print("\nthe player's poses over time (a hex figure: poses in that quarter second, F = 15 or more; . = none):")
        step = 0.25
        buckets = int(c["duration"] / step) + 1
        counts = [0] * buckets
        for at in pt:
            k = int(at / step)
            if k < buckets:
                counts[k] += 1
        for start in range(0, buckets, 40):
            print("  %5.1f s |%s|" % (start * step, "".join(("%X" % min(15, v)) if v else "." for v in counts[start:start + 40])))
        if t["hand"]:
            print("the player's hand over time:")
            for k in range(0, len(t["hand"]), 6):
                print("  " + "  ".join("%.1fs:%08X" % (at, key) for at, key in t["hand"][k:k + 6]))


if __name__ == "__main__":
    main()
