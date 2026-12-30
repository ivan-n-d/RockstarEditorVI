"""Names of the game's hashes: joaat (32 bits, names) and model keys (64 bits, models), looked up in a name list.

    python tools/names.py <hash> [<hash> ...]        the name of each hash, as 8 or 16 hex digits
    python tools/names.py --native <hash> [<hash> ...]        the canonical native name and handler rva (profiles/natives.1.0.2.1.json)
    python tools/names.py --native-name <name>              the hash and rva of a canonical native name

The native catalog is the VISE bundle's `profiles/natives.1.0.2.1.json` (or the path in
NATIVE_MAP): 6829 canonical rage.tools names with handler RVAs for build 1.0.2.1.

The list is the Vice Viewer VI one (github.com/rpfexplorer/ViceViewerVI, src/names.txt, MIT; its names are mostly
OpenVI-CE's strings database): paths and bare names, many with a `#type` or a file extension. The game hashes the
lower-case name: joaat for names (weather, effects, assets, relationship groups), the low 64 bits of MurmurHash3 x64 128
(seed 0) for model keys (Kerosene's research, "Hashes and model keys"; player_story000_01, Jason, is 0xFBF1DAE41545B75D).
Every name is hashed as it is, without its extension, and as its last path part; the first name found for a hash is kept,
so one hash can have several names (a model and a file of that name): the list's order decides.

Where the list is: names.txt or names.txt.gz beside this script, or the folder of the environment variable NAMES_DIR.
"""
import gzip
import json
import os
import pickle
import struct
import sys

sys.stdout.reconfigure(encoding="utf-8", errors="replace")

M = 0xFFFFFFFFFFFFFFFF


def joaat(name):
    h = 0
    for b in name.lower().encode("utf-8"):
        h = (h + b) & 0xFFFFFFFF
        h = (h + (h << 10)) & 0xFFFFFFFF
        h ^= h >> 6
    h = (h + (h << 3)) & 0xFFFFFFFF
    h ^= h >> 11
    return (h + (h << 15)) & 0xFFFFFFFF


def _rotl(x, r):
    return ((x << r) | (x >> (64 - r))) & M


def _fmix(k):
    k ^= k >> 33
    k = (k * 0xFF51AFD7ED558CCD) & M
    k ^= k >> 33
    k = (k * 0xC4CEB9FE1A85EC53) & M
    return k ^ (k >> 33)


def model_key(name, seed=0):
    """The low 64 bits of MurmurHash3 x64 128 of the lower-case name: what the game knows a model by."""
    data = name.lower().encode("utf-8")
    c1, c2 = 0x87C37B91114253D5, 0x4CF5AD432745937F
    h1 = h2 = seed
    n = len(data) // 16
    for i in range(n):
        k1, k2 = struct.unpack_from("<QQ", data, i * 16)
        k1 = (_rotl((k1 * c1) & M, 31) * c2) & M
        h1 ^= k1
        h1 = (_rotl(h1, 27) + h2) & M
        h1 = (h1 * 5 + 0x52DCE729) & M
        k2 = (_rotl((k2 * c2) & M, 33) * c1) & M
        h2 ^= k2
        h2 = (_rotl(h2, 31) + h1) & M
        h2 = (h2 * 5 + 0x38495AB5) & M
    tail = data[n * 16:]
    k1 = k2 = 0
    for i in range(len(tail) - 1, -1, -1):
        if i >= 8:
            k2 ^= tail[i] << ((i - 8) * 8)
        else:
            k1 ^= tail[i] << (i * 8)
    if len(tail) > 8:
        k2 = (_rotl((k2 * c2) & M, 33) * c1) & M
        h2 ^= k2
    if len(tail) > 0:
        k1 = (_rotl((k1 * c1) & M, 31) * c2) & M
        h1 ^= k1
    h1 ^= len(data)
    h2 ^= len(data)
    h1 = (h1 + h2) & M
    h2 = (h2 + h1) & M
    return (_fmix(h1) + _fmix(h2)) & M


def _fast_model_key(name):
    """mmh3's, when it is installed: the same function, some fifty times faster."""
    return mmh3.hash64(name.lower().encode("utf-8"), 0)[0]


def _stripped(name):
    """A name without its `#type` or extension: `a_f_m_..._00.#kit` and `x.ydr` are `a_f_m_..._00` and `x`."""
    for cut in ("#", "."):
        i = name.rfind(cut)
        if i > 0:
            name = name[:i]
    return name


def list_path():
    here = os.path.dirname(os.path.abspath(__file__))
    for d in (here, os.environ.get("NAMES_DIR", "")):
        if not d:
            continue
        for f in ("names.txt", "names.txt.gz"):
            p = os.path.join(d, f)
            if os.path.isfile(p):
                return p
    sys.exit("the name list was not found: names.txt(.gz) beside the script or in NAMES_DIR")


def table():
    """{hash: name}, joaat and model keys in one: a 32-bit hash is looked up with its high half clear."""
    src = list_path()
    cache = src + ".cache.pkl"
    stamp = os.path.getmtime(src)
    if os.path.isfile(cache) and os.path.getmtime(cache) >= stamp:
        with open(cache, "rb") as f:
            return pickle.load(f)
    global mmh3
    mmh3 = None
    try:
        import mmh3  # pip install mmh3: optional
    except ImportError:
        pass
    key = _fast_model_key if mmh3 else model_key
    t = {}
    with open(src, "rb") as f:
        for line in (gzip.open(src, "rb") if src.endswith(".gz") else f):
            name = line.decode("utf-8", "replace").split("\t")[0].strip()
            if not name or name.startswith("#"):
                continue
            for form in (name, name.replace("\\", "/").rsplit("/", 1)[-1]):
                bare = _stripped(form)
                for s in {form, bare} - {""}:
                    low = s.lower()
                    t.setdefault(joaat(low), s)
                    t.setdefault(key(low), s)
    with open(cache, "wb") as f:
        pickle.dump(t, f, protocol=pickle.HIGHEST_PROTOCOL)
    return t


def native_catalog():
    """{hash: (name, rva)} and {name: (hash, rva)} from the VISE native-map JSON."""
    here = os.path.dirname(os.path.abspath(__file__))
    cands = [os.environ.get("NATIVE_MAP", "")]
    for parent in (os.path.dirname(here), os.path.dirname(os.path.dirname(here))):
        for bundle in ("VISE-Runner-Bundle-1.1.0-windows-x64", "VISE-Offline-Luau-0.1.0-windows-x64"):
            cands.append(os.path.join(parent, bundle, "profiles", "natives.1.0.2.1.json"))
    for p in cands:
        if p and os.path.isfile(p):
            with open(p, encoding="utf-8") as f:
                d = json.load(f)
            by_hash = {int(n["hash"], 16): (n["name"], n["rva"]) for n in d["natives"]}
            by_name = {n["name"]: (int(n["hash"], 16), n["rva"]) for n in d["natives"]}
            return by_hash, by_name
    sys.exit("the native-map catalog was not found: set NATIVE_MAP to profiles/natives.1.0.2.1.json")


def name_of(t, h):
    return t.get(h) or t.get(h & 0xFFFFFFFF) or ""


def main():
    args = sys.argv[1:]
    if args and args[0] == "--native":
        by_hash, _ = native_catalog()
        for a in args[1:]:
            h = int(a, 16)
            n = by_hash.get(h)
            print("%016X  %s" % (h, "%s (rva %s)" % n if n else "?"))
        return 0
    if args and args[0] == "--native-name":
        _, by_name = native_catalog()
        for name in args[1:]:
            n = by_name.get(name)
            print("%s  %s" % (name, "%016X (rva %s)" % n if n else "?"))
        return 0
    t = table()
    if args and args[0] == "--clip":
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        import clipinfo
        c = clipinfo.load(args[1])
        models = {}
        for k, tr in enumerate(c["tracks"]):
            models.setdefault(tr["model"], []).append(k)
        print("models:")
        for m, ks in sorted(models.items(), key=lambda kv: -len(kv[1])):
            print("  %016X  %-44s tracks %s" % (m, name_of(t, m) or "?", ",".join(str(k) for k in ks[:12]) + ("..." if len(ks) > 12 else "")))
        fx = {}
        for f in c["fxs"]:
            fx.setdefault(f[14], 0)
            fx[f[14]] += 1
        print("effects:")
        for h, n in sorted(fx.items(), key=lambda kv: -kv[1]):
            print("  %08X  %-44s x%d" % (h, name_of(t, h) or "?", n))
        return 0
    for a in args:
        h = int(a, 16)
        print("%s  %s" % (a.rjust(16), name_of(t, h) or "?"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
