"""Does a recorded person's pose flicker: bones whose place in consecutive keys goes A, B, A (back and forth)?

    python flicker.py "<clip>.rec" <persons, separated by commas> <windows, "from-to" separated by commas>
"""
import inspect
import math
import struct
import sys

sys.path.insert(0, r'D:/Work/modding/RockstarEditorVI/tools')
sys.stdout.reconfigure(encoding='utf-8', errors='replace')
import clipinfo

# clipinfo.load, with the pose tracks' offsets and data kept (it drops them)
_src = inspect.getsource(clipinfo.load)
_old = '        times = i.vec("f")\n        i.vec("Q")\n        i.vec("B")\n        t.update(layouts=layouts, seg=seg, pose=times)'
if _old in _src:
    _src = _src.replace(_old, '        times = i.vec("f")\n        offsets = i.vec("Q")\n        data = i.vec("B")\n        t.update(layouts=layouts, seg=seg, pose=times, offsets=offsets, data=data)')
    _g = dict(clipinfo.__dict__)
    exec(compile(_src, 'clipinfo.load (keeping the data)', 'exec'), _g)
    clipinfo.load = _g['load']


def places(track, k):
    """{bone: (x, y, z)} for the bones the key k has a place of their own for."""
    L = track['layouts'][track['seg'][k]]
    n = L[1]
    mb = (n + 7) // 8
    o = track['offsets'][k]
    d = track['data']
    pm = d[o + mb:o + 2 * mb]
    qcount = sum(bin(d[o + i]).count('1') for i in range(mb))
    p = o + 2 * mb + 6 * qcount
    out = {}
    for i in range(n):
        if pm[i >> 3] >> (i & 7) & 1:
            raw = bytes(d[p:p + 12])
            if raw != b'\xff' * 12:
                out[i] = struct.unpack('<3f', raw)
            p += 12
    return out


def main():
    c = clipinfo.load(sys.argv[1])
    T = c['tracks']
    windows = [tuple(float(v) for v in w.split('-')) for w in sys.argv[3].split(',')]
    for P in [int(x) for x in sys.argv[2].split(',')]:
        t = T[P]
        pt = t['pose']
        print('person %d: %d bones, %d keys, %d layouts' % (P, t['layouts'][0][1], len(pt), len(t['layouts'])))
        for w0, w1 in windows:
            ks = [k for k, x in enumerate(pt) if w0 <= x <= w1]
            flick = moves = 0
            worst = []
            for a, b, e in zip(ks, ks[1:], ks[2:]):
                A, B, E = places(t, a), places(t, b), places(t, e)
                for i in A.keys() & B.keys() & E.keys():
                    d1 = math.dist(A[i], B[i])
                    d2 = math.dist(B[i], E[i])
                    d3 = math.dist(A[i], E[i])
                    if d1 > 0.02 and d3 < 0.25 * d1 and d2 > 0.02:
                        flick += 1
                        worst.append((round(d1, 3), i, round(pt[a], 2)))
                    elif d1 > 0.02:
                        moves += 1
            worst.sort(reverse=True)
            print('   %.1f to %.1f s: %d keys; a bone going A, B, A in three keys: %d times; plain moves over 2 cm: %d; the largest (metres, bone, at s): %s' % (w0, w1, len(ks), flick, moves, worst[:6]))


main()
