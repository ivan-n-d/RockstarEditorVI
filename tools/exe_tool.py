"""The title image, offline: where each native's handler is, and what it does.

    python tools/exe_tool.py <game_scarlett_master.exe> natives <id> [<id> ...]    the handler's rva for each 64-bit native id
    python tools/exe_tool.py <exe> disasm <rva-hex> [size-hex]                     a listing from that rva
    python tools/exe_tool.py <exe> calls <rva-hex>                                the calls that function makes
    python tools/exe_tool.py <exe> callers <rva-hex>                              where that function is called from
    python tools/exe_tool.py <exe> refs <rva-hex>                                 the code that refers to that address (a minute)
    python tools/exe_tool.py <exe> find "<bytes with ? for any>"                   the rvas a byte pattern is found at
    python tools/exe_tool.py <exe> bytes <rva-hex> <n>                             n bytes as a Site line for src/sites.h
    python tools/exe_tool.py <exe> cat <hash> [<hash> ...]                        the native-map catalog entry for each id (name + rva)
    python tools/exe_tool.py <exe> catname <name> [<name> ...]                  the catalog entry by canonical name
    python tools/exe_tool.py <exe> verify                                       compare the catalog rvas with the scanned handlers

The native-map catalog (`profiles/natives.1.0.2.1.json` in the VISE bundle, or the path in
NATIVE_MAP) is the rage.tools/vi-natives list for build 1.0.2.1 with handler RVAs verified against the image.
It is read only when a command needs it; `natives` above keeps working from the scan alone.
"""
import os
import struct
import sys

import json
import pefile
from capstone import Cs, CS_ARCH_X86, CS_MODE_64

def catalog_path():
    """The native-map JSON: beside the VISE bundles, or the path in NATIVE_MAP."""
    here = os.path.dirname(os.path.abspath(__file__))
    cands = [os.environ.get("NATIVE_MAP", "")]
    for parent in (os.path.dirname(here), os.path.dirname(os.path.dirname(here))):
        for bundle in ("VISE-Runner-Bundle-1.1.0-windows-x64", "VISE-Offline-Luau-0.1.0-windows-x64"):
            cands.append(os.path.join(parent, bundle, "profiles", "natives.1.0.2.1.json"))
    for p in cands:
        if p and os.path.isfile(p):
            return p
    sys.exit("the native-map catalog was not found: set NATIVE_MAP to profiles/natives.1.0.2.1.json")

def load_catalog():
    with open(catalog_path(), encoding="utf-8") as f:
        d = json.load(f)
    by_hash, by_name = {}, {}
    for n in d["natives"]:
        by_hash[int(n["hash"], 16)] = n
        by_name[n["name"]] = n
    return by_hash, by_name


class Exe:
    def __init__(self, path):
        self.pe = pefile.PE(path, fast_load=True)
        self.data = open(path, "rb").read()
        self.sections = [(s.VirtualAddress, s.Misc_VirtualSize, s.PointerToRawData, s.SizeOfRawData, s.Name.rstrip(b"\0").decode(errors="replace")) for s in self.pe.sections]
        dd = self.pe.OPTIONAL_HEADER.DATA_DIRECTORY[3]
        self.pdata_rva, self.pdata_size = dd.VirtualAddress, dd.Size
        self.text_rva, _, self.text_off, self.text_raw, _ = self.sections[0]
        self.natives = None

    def off(self, rva):
        for va, vs, po, rs, name in self.sections:
            if va <= rva < va + max(vs, rs):
                return po + (rva - va)
        raise ValueError("rva %x is in no section" % rva)

    def read(self, rva, n):
        o = self.off(rva)
        return self.data[o:o + n]

    def scan_natives(self):
        """The mod's own method (src/game.cpp, scanNatives; ViceHook's before it): a native handler answers argc < 0 with
        its own id from a cold block: cmp dword [rcx+10h],0 / js -> mov r64, id. An id seen twice is left out."""
        if self.natives is not None:
            return self.natives
        t0, off, raw = self.text_rva, self.text_off, self.text_raw
        text = self.data[off:off + raw]
        t1 = t0 + raw
        cnt = self.pdata_size // 12
        po = self.off(self.pdata_rva)
        found = {}
        for i in range(cnt):
            b, e, _ = struct.unpack_from("<III", self.data, po + i * 12)
            if b < t0 or e > t1 or e - b < 0x10:
                continue
            ln = min(e - b, 0x50)
            for o in range(ln - 3):
                c = text[b - t0 + o:b - t0 + o + 4]
                if c[0] != 0x83 or c[1] != 0x79 or c[2] != 0x10 or c[3]:
                    continue
                t = None
                for k in range(o + 4, min(o + 16, ln)):
                    ck = text[b - t0 + k]
                    if ck == 0x78 and k + 2 <= ln:
                        t = b + k + 2 + struct.unpack("<b", text[b - t0 + k + 1:b - t0 + k + 2])[0]
                        break
                    if ck == 0x0F and k + 6 <= ln and text[b - t0 + k + 1] == 0x88:
                        t = b + k + 6 + struct.unpack_from("<i", text, b - t0 + k + 2)[0]
                        break
                if t is None or t < t0 or t + 24 > t1:
                    break
                tb = text[t - t0:t - t0 + 24]
                for k in range(14):
                    if tb[k] in (0x48, 0x49) and 0xB8 <= tb[k + 1] <= 0xBF:
                        nat = struct.unpack_from("<Q", tb, k + 2)[0]
                        found[nat] = None if nat in found else b  # seen twice: never bind
                        break
                break
        self.natives = found
        return found


def listing(exe, rva, size, stop_at_ret=True, max_insn=600):
    md = Cs(CS_ARCH_X86, CS_MODE_64)
    out = []
    for insn in md.disasm(exe.read(rva, size), rva):
        out.append(insn)
        if len(out) >= max_insn or (stop_at_ret and insn.mnemonic in ("ret", "int3")):
            break
    return out


def main():
    args = sys.argv[1:]
    if len(args) < 2:
        print(__doc__)
        return 1
    cmd, rest = args[1], args[2:]
    if cmd in ("cat", "catname", "verify"):
        # no title image needed: the catalog alone answers
        if cmd == "cat":
            by_hash, _ = load_catalog()
            for a in rest:
                nat = int(a, 16)
                n = by_hash.get(nat)
                print("%016X -> %s" % (nat, "%s rva %s" % (n["name"], n["rva"]) if n else "not in catalog"))
        elif cmd == "catname":
            _, by_name = load_catalog()
            for name in rest:
                n = by_name.get(name)
                print("%s -> %s" % (name, "%016X rva %s" % (int(n["hash"], 16), n["rva"]) if n else "not in catalog"))
        else:  # verify needs the image, loaded below
            pass
        if cmd != "verify":
            return 0
    if len(args) < 3 and cmd != "verify":
        print(__doc__)
        return 1
    exe = Exe(os.environ["GAME_EXE"] if args[0] == "-" else args[0])
    if cmd == "verify":
        by_hash, _ = load_catalog()
        found = exe.scan_natives()
        ok = bad = 0
        for h, n in by_hash.items():
            if h in found and found[h] == int(n["rva"], 16):
                ok += 1
            elif h in found:
                bad += 1
                print("mismatch: %016X %s catalog %s scan %X" % (h, n["name"], n["rva"], found[h]))
        print("%d catalog rvas agree with the scan, %d disagree, %d not scanned" % (ok, bad, len(by_hash) - ok - bad))
        return 0
    if cmd == "natives":
        found = exe.scan_natives()
        print("%d ids bound" % len(found))
        for a in rest:
            nat = int(a, 16)
            r = found.get(nat, "missing")
            print("%016X -> %s" % (nat, ("%X" % r) if isinstance(r, int) else r))
    if cmd == "bytes":
        rva, n = int(rest[0], 16), int(rest[1])
        b = exe.read(rva, n)
        print('inline constexpr Site S_{"NAME",0x%X,%d,{%s}};' % (rva, n, ",".join("0x%02x" % x for x in b)))
    elif cmd == "find":  # a pattern with ? or ?? for any byte, as ViceHook writes them: the rvas it is found at
        pat = [None if t in ("?", "??") else int(t, 16) for t in rest[0].split()]
        text = exe.data[exe.sections[0][2]:exe.sections[0][2] + exe.text_raw]
        best, run, at = 0, [], 0  # the longest run of fixed bytes: searched for with bytes.find
        start = 0
        while start < len(pat):
            if pat[start] is None:
                start += 1
                continue
            end = start
            while end < len(pat) and pat[end] is not None:
                end += 1
            if end - start > best:
                best, run, at = end - start, bytes(pat[start:end]), start
            start = end
        hits, pos = [], 0
        while len(hits) < 16:
            pos = text.find(run, pos)
            if pos < 0:
                break
            i = pos - at
            pos += 1
            if i < 0 or i + len(pat) > len(text):
                continue
            if all(b is None or text[i + k] == b for k, b in enumerate(pat)):
                hits.append(exe.text_rva + i)
        print("%d hit(s): %s" % (len(hits), " ".join("%X" % h for h in hits)))
    elif cmd == "callers":  # the rvas of the calls (E8 rel32) that reach the function
        text = exe.data[exe.sections[0][2]:exe.sections[0][2] + exe.text_raw]
        target = int(rest[0], 16) - exe.text_rva
        hits, pos = [], 0
        while True:
            pos = text.find(b"\xe8", pos)
            if pos < 0 or pos + 5 > len(text):
                break
            if int.from_bytes(text[pos + 1:pos + 5], "little", signed=True) + pos + 5 == target:
                hits.append(exe.text_rva + pos)
            pos += 1
        print("%d call(s): %s" % (len(hits), " ".join("%X" % h for h in hits[:64])))
    elif cmd == "refs":  # the rvas of the rip-relative references (a disp32, then 0, 1 or 4 bytes of operand) to an address
        import array
        text = exe.data[exe.sections[0][2]:exe.sections[0][2] + exe.text_raw]
        target = int(rest[0], 16) - exe.text_rva
        seen = {}
        for tail in (4, 5, 8):
            for align in range(4):
                n = (len(text) - align) // 4
                a = array.array("i")
                a.frombytes(text[align:align + n * 4])
                for k in range(n):
                    if k * 4 + align + tail + a[k] == target: seen[exe.text_rva + align + k * 4] = tail
        print("%d reference(s): %s" % (len(seen), " ".join("%X(%d)" % (r, t) for r, t in sorted(seen.items())[:64])))
    elif cmd in ("disasm", "calls"):
        rva = int(rest[0], 16)
        size = int(rest[1], 16) if len(rest) > 1 else 0x180
        for insn in listing(exe, rva, size):
            if cmd == "calls" and insn.mnemonic != "call":
                continue
            print("%08X  %-24s %-7s %s" % (insn.address, insn.bytes.hex(), insn.mnemonic, insn.op_str))
    else:
        print(__doc__)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
