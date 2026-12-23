"""Keys to the running game's window, as if pressed on the keyboard (SendInput): the game takes raw input from the focused window.

    python tools/gamekey.py enter            press Enter
    python tools/gamekey.py enter down down enter sleep:1.5 esc f1     a row of keys; sleep:<seconds> waits; key:<seconds> holds

Key names: letters, digits, f1..f12, enter, esc, up, down, left, right, space, tab, backspace, shift, ctrl, alt, mouse1..mouse3.
The window is found by the process that hosts the game (vodka.exe) and brought to the front first.
"""
import ctypes
import sys
import time

import pydirectinput

pydirectinput.PAUSE = 0.04
user32 = ctypes.windll.user32
kernel32 = ctypes.windll.kernel32


def game_pids():
    import subprocess

    out = subprocess.run(["tasklist", "/FI", "IMAGENAME eq vodka.exe", "/FO", "CSV", "/NH"], capture_output=True, text=True).stdout
    return {int(l.split(",")[1].strip('"')) for l in out.splitlines() if l.startswith('"vodka.exe"')}


class RECT(ctypes.Structure):
    _fields_ = [("l", ctypes.c_long), ("t", ctypes.c_long), ("r", ctypes.c_long), ("b", ctypes.c_long)]


user32.EnumWindows.argtypes = [ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p), ctypes.c_void_p]
user32.GetWindowThreadProcessId.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_ulong)]
user32.IsWindowVisible.argtypes = [ctypes.c_void_p]
user32.GetWindowRect.argtypes = [ctypes.c_void_p, ctypes.POINTER(RECT)]
user32.GetForegroundWindow.restype = ctypes.c_void_p
user32.SetForegroundWindow.argtypes = [ctypes.c_void_p]
user32.ShowWindow.argtypes = [ctypes.c_void_p, ctypes.c_int]
user32.GetWindowTextW.argtypes = [ctypes.c_void_p, ctypes.c_wchar_p, ctypes.c_int]


def game_window():
    """The game's window: the largest visible window of the process that hosts the game."""
    pids = game_pids()
    found = []

    @ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)
    def cb(h, _):
        pid = ctypes.c_ulong()
        user32.GetWindowThreadProcessId(h, ctypes.byref(pid))
        if pid.value in pids and user32.IsWindowVisible(h):
            r = RECT()
            user32.GetWindowRect(h, ctypes.byref(r))
            found.append(((r.r - r.l) * (r.b - r.t), h))
        return True

    user32.EnumWindows(cb, 0)
    return max(found)[1] if found else 0


def foreground():
    return user32.GetForegroundWindow() or 0


def focus():
    h = game_window()
    if not h:
        raise SystemExit("the game's window was not found (is the game running?)")
    for attempt in range(3):
        if foreground() == h:
            break
        if user32.IsIconic(h): user32.ShowWindow(h, 9)  # restored only when minimised: the game's layer closes the title when its window goes (seen once, 2026-12-23)
        time.sleep(0.2)
        pydirectinput.keyDown("alt")  # an ALT key lets a process give the foreground to a window
        pydirectinput.keyUp("alt")
        user32.SetForegroundWindow(h)
        time.sleep(0.3)
    if foreground() != h:
        raise SystemExit("the game's window could not be brought to the front (foreground is %s): the screen may be locked" % hex(foreground()))
    time.sleep(0.2)
    return h


NAMES = {"enter": "enter", "esc": "esc", "escape": "esc", "up": "up", "down": "down", "left": "left", "right": "right", "space": "space", "tab": "tab",
         "backspace": "backspace", "shift": "shift", "ctrl": "ctrl", "alt": "alt", "mouse1": "mouse1", "mouse2": "mouse2", "mouse3": "mouse3"}


def run(tokens):
    focus()
    for t in tokens:
        if t.startswith("sleep:"):
            time.sleep(float(t[6:]))
            continue
        if t.startswith("key:"):
            _, name, secs = t.split(":")
            pydirectinput.keyDown(NAMES.get(name, name))
            time.sleep(float(secs))
            pydirectinput.keyUp(NAMES.get(name, name))
            continue
        pydirectinput.press(NAMES.get(t, t))


if __name__ == "__main__":
    run(sys.argv[1:])
    print("ok")
