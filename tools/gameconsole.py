"""Talk to the mod's developer console in the running game (src/research.cpp; config.ini [dev] console=1, console_port).

    python tools/gameconsole.py info                      where the editor is
    python tools/gameconsole.py nat <id> [cells...]       a native on the mod's tick; cells: 0x..., numbers, floats, x,y,z
    python tools/gameconsole.py call <rva> [ints...]     an engine function (game+<rva>) on the mod's tick
    python tools/gameconsole.py read <addr> <n>           n bytes at an address, in hex
    python tools/gameconsole.py write <addr> <hex>        bytes written
    python tools/gameconsole.py shot [out.png]            a picture of the screen (converted from the mod's bitmap)
    python tools/gameconsole.py dev <line>                a line of dev.txt's commands

As a module: `from gameconsole import ask, base` ; `ask("nat 0x...")` returns the reply without its "ok ".
The game's image base: `ask("info")` does not give it; read it from the mod's log ("game image at ...") with `base()`.
"""
import os
import re
import socket
import sys
import time

sys.stdout.reconfigure(encoding="utf-8", errors="replace")

PORT = int(os.environ.get("REVI_CONSOLE_PORT", "47213"))
LOG = os.path.join(os.environ.get("REVI_MOD_DIR", r"D:\Games\GTA\vodka-amd\mods\RockstarEditor"), "RockstarEditor.log")


def ask(line, timeout=15, port=None):
    s = socket.create_connection(("127.0.0.1", port or PORT), timeout=timeout)
    s.settimeout(timeout)
    s.sendall((line.strip() + "\n").encode("utf-8"))
    buf = b""
    while not buf.endswith(b"\n"):
        chunk = s.recv(65536)
        if not chunk:
            break
        buf += chunk
    s.close()
    return buf.decode("utf-8", "replace").strip()


def base():
    """Where the game's image is mapped, as the mod's log says at its start."""
    with open(LOG, "rb") as f:
        for _ in range(40):
            line = f.readline().decode("utf-8", "replace")
            m = re.search(r"game image at ([0-9A-Fa-f]+)", line)
            if m:
                return int(m.group(1), 16)
    raise SystemExit("the mod's log does not say where the game's image is (is the game running with the mod?)?")


def shot(out=None):
    r = ask("shot", timeout=20)
    if not r.startswith("ok "):
        raise SystemExit(r)
    path = r[3:].strip()
    if not path or not os.path.isfile(path):
        raise SystemExit("no picture came: " + r)
    if not out:
        return path
    from PIL import Image  # pip install pillow

    Image.open(path).convert("RGB").save(out)
    return out


def main():
    a = sys.argv[1:]
    if not a:
        print(__doc__)
        return 0
    if a[0] == "shot" and len(a) > 1:
        print(shot(a[1]))
        return 0
    print(ask(" ".join(a)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
