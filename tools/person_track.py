"""Person-track dump around a clip time: place keys (t + 8f), state keys, pose-key times.

    python person_track.py "<clip>.rec" <t0> <t1> [posx posy posz]
With pos given, the track whose place keys pass nearest to that point at t0+ is chosen;
otherwise every person track in the window is dumped (first few only).
"""
import struct, sys, math

sys.path.insert(0, r"D:\Work\modding\RockstarEditorVI\tools")
from clipinfo import load  # noqa: E402

sys.stdout.reconfigure(encoding="utf-8", errors="replace")


def quat_up(q):
    # q = (x, y, z, w)? or (w,x,y,z)? — the mod stores the up of a key; try both and print raw
    return q


def main():
    path, t0, t1 = sys.argv[1], float(sys.argv[2]), float(sys.argv[3])
    near = [float(x) for x in sys.argv[4:7]] if len(sys.argv) >= 7 else None
    c = load(path)
    print("clip %s v%u %.1f s, %d tracks" % (c["name"], c["version"], c["duration"], len(c["tracks"])))
    persons = [(k, t) for k, t in enumerate(c["tracks"]) if t["type"] == 0]
    chosen = []
    if near:
        best = None
        for k, t in persons:
            xs = t["x"]
            for j in range(0, len(xs), 8):
                at = xs[j]
                if t0 - 1.0 <= at <= t0 + 1.0:
                    d = math.dist((xs[j + 1], xs[j + 2], xs[j + 3]), near)
                    if best is None or d < best[0]:
                        best = (d, k, j)
        if best:
            print("nearest track to %s at ~%.1f s: track %d (%.3f m away)" % (near, t0, best[1], best[0]))
            chosen = [best[1]]
    else:
        chosen = [k for k, _ in persons[:4]]
    for k in chosen:
        t = c["tracks"][k]
        print("\n== track %d (person, model %016X): %d place keys, %d pose keys, %d state keys" %
              (k, t["model"], len(t["x"]) // 8, len(t["pose"]), len(t["states"])))
        xs = t["x"]
        print("   place keys in [%.2f, %.2f] (t, x y z, then 4 more figures):" % (t0, t1))
        for j in range(0, len(xs), 8):
            if t0 <= xs[j] <= t1:
                print("   %8.4f  %10.3f %10.3f %10.3f | %s" % (xs[j], xs[j+1], xs[j+2], xs[j+3],
                      " ".join("%+.3f" % v for v in xs[j+4:j+8])))
        st = [s for s in t["states"] if t0 - 0.5 <= s[0] <= t1 + 0.5]
        print("   state keys around (t, state, seat, speed, vtrack):")
        for s in st:
            print("   %8.4f  state %d seat %d speed %.2f vtrack %d" % s)
        pt = [p for p in t["pose"] if t0 <= p <= t1]
        gaps = ["%.4f" % (b - a) for a, b in zip(pt, pt[1:])]
        print("   pose keys in window: %d, first gaps: %s" % (len(pt), " ".join(gaps[:12])))


if __name__ == "__main__":
    main()