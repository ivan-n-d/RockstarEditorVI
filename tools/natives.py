#!/usr/bin/env python3
"""Query the ViceHook natives database (the hub-root ViceHook repo) offline.

Usage:
  python tools/natives.py name <substring>      # names whose name contains substring (case-insensitive)
  python tools/natives.py hash <0xHASH>         # the name + table entry for a native id
  python tools/natives.py cluster <word>        # names containing word, with takes/gives/about/evidence
  python tools/natives.py rva <0xRVA>           # table entries whose handler RVA matches

Data (read-only, from the hub root):
  ../ViceHook/data/native-names.json        {about, build, names:[{id,name,confidence,takes,gives,about,evidence}]}
  ../ViceHook/data/natives-1794606036.json  the 6829-native table (id, handler RVA, cells, params, ret, namespace)

`takes`/`gives` are cell signatures: e=entity(2 cells), i=int, f=float, b=bool, h=hash, a=any/out pointer.
This is the reference the mod's N:: hashes and the damage/part/door/siren work are verified against.
"""
import json, sys, os

HUB = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))  # D:\Work\modding (tools -> RockstarEditorVI -> hub)
DATA = os.path.join(HUB, "ViceHook", "data")


def load_names():
    with open(os.path.join(DATA, "native-names.json"), encoding="utf-8") as f:
        return json.load(f)["names"]


def load_table():
    p = os.path.join(DATA, "natives-1794606036.json")
    if not os.path.exists(p):
        return {}
    with open(p, encoding="utf-8") as f:
        d = json.load(f)
    # table may be {natives:[...]} or a dict keyed by id; normalise to id->entry
    if isinstance(d, dict) and "natives" in d:
        d = d["natives"]
    out = {}
    if isinstance(d, list):
        for e in d:
            i = e.get("id") or e.get("hash")
            if i:
                out[i.lower()] = e
    elif isinstance(d, dict):
        for k, v in d.items():
            out[k.lower()] = v
    return out


def show(v, table=None, full=True):
    print(f"{v.get('name')}  id={v.get('id')}  conf={v.get('confidence')}")
    print(f"  takes={v.get('takes','?')}  gives={v.get('gives','?')}")
    if v.get("about"):
        print(f"  about: {v['about']}")
    if full:
        for e in v.get("evidence", []):
            print(f"  [{e.get('kind')}] {e.get('text')}")
    if table:
        t = table.get(str(v.get("id", "")).lower())
        if t:
            print(f"  table: {json.dumps(t, ensure_ascii=False)[:400]}")


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        return
    cmd, arg = sys.argv[1], sys.argv[2]
    names = load_names()
    table = load_table()
    if cmd == "hash":
        a = arg.lower()
        hit = [v for v in names if str(v.get("id", "")).lower() == a]
        if not hit:
            print(f"no name for {arg}; table entry:")
            print(json.dumps(table.get(a, {}), ensure_ascii=False)[:600])
        for v in hit:
            show(v, table)
    elif cmd == "rva":
        a = arg.lower().replace("0x", "")
        for k, t in table.items():
            r = str(t.get("handler") or t.get("rva") or t.get("handler_rva") or "").lower().replace("0x", "")
            if r == a:
                print(k, json.dumps(t, ensure_ascii=False)[:400])
                for v in names:
                    if str(v.get("id", "")).lower() == k:
                        show(v, full=False)
    else:  # name / cluster
        a = arg.upper()
        hits = [v for v in names if a in v.get("name", "").upper()]
        print(f"{len(hits)} name(s) containing {arg!r}:")
        for v in hits:
            print()
            show(v, table, full=(cmd == "cluster"))


if __name__ == "__main__":
    main()