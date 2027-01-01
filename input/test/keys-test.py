#!/usr/bin/env python3
"""Offline test of the input relay's key combinations and modifier taps, of which keys and
mouse buttons reach the desktop (ft-screens), of dictation (Frametop Voice): the keys that
start and stop it, and the text it has the relay type, and of Full Keyboard's typing.

Runs the relay's main() against a fake pass-through keyboard, a fake mouse, and two fake nodes
with volume keys, a keyboard's Consumer Control node and the headset's gpio-keys (pipes), with
every socket it sends to renamed, no uinput devices (they record what they're sent), no grabs,
no volume changes, and ft-steam swapped for a logger. Pausing (game_pause.py) is a stub: no
threads, state file, or services. Nothing reaches the live desktop, SteamVR, or the running
relay, so it's safe next to them. Rules come from the test, not ~/.config/frametop-input.json.

  input/test/keys-test.py [RELAY]   (default: input/input-relay.py next to this folder)
"""
import fcntl
import importlib.util
import json
import os
import select
import shutil
import socket
import struct
import sys
import tempfile
import threading
import time
os.environ["FT_KWIN_EI"] = "0"  # the relay's wheel sender stays off the live desktop's KWin

HERE = os.path.dirname(os.path.abspath(__file__))
os.environ["FT_STEAM_PIN_LOCK"] = "0"   # Steam's PIN lock off, whatever this machine's setting
relay_path = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "..", "input-relay.py")
tag = f"ft_keys_test_{os.getpid()}"
with open(relay_path) as f:
    src = f.read().replace('"\\0frametop_relay"', f'"\\0{tag}_relay"')
screens_socket = "screens_sock = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM | socket.SOCK_NONBLOCK)"
assert src.count(screens_socket) == 1, "relay's screens socket constructor changed"
src = src.replace(screens_socket, "screens_sock = _test_screens_sender")
relay = importlib.util.module_from_spec(importlib.util.spec_from_loader("relay", loader=None))
relay.__file__ = os.path.abspath(relay_path)
sys.path.insert(0, os.path.dirname(os.path.abspath(relay_path)))  # its game_pause and vrws
exec(compile(src, relay_path, "exec"), relay.__dict__)


class StubPause:
    """game_pause.GamePause without its threads, state file, or services."""
    paused = False
    game = False
    settings = {"sound": False}

    def __init__(self, log, on_change, buttons):
        self.on_change = on_change
        stub["pause"] = self

    def toggle(self, reason, now):
        self.paused = not self.paused
        self.on_change(self.paused)

    def set(self, on, reason, now):
        if on != self.paused:
            self.toggle(reason, now)

    def status(self):
        return {"t": "pause", "paused": self.paused}

    def timeout(self, now):
        return 3600.0

    def configure(self, *args):
        pass

    def set_pad(self, on):
        stub.setdefault("pad", []).append(on)

    game_state = tick = helper_started = controllers_changed = set_hands = dashboard_state = screens_seen = configure


stub = {}
relay.game_pause.GamePause = StubPause

for name in ("SCREENS", "HELPER", "FLOAT", "GAZED", "VOICE", "FRUNNER"):
    setattr(relay, name, f"\0{tag}_{name.lower()}")
OUT = tempfile.mkdtemp(prefix="ft-keys-test-")
# Native Desktop's focus is the test's, not the live gamescope's, and its layout a file of its own.
FOCUS = {"native": False}


class FakeFocus:
    def __init__(self, log):
        pass

    def native(self, now):
        return FOCUS["native"]


relay.GamescopeFocus = FakeFocus
relay.NATIVE_KXKBRC = os.path.join(OUT, "native-kxkbrc")
relay.pc_game.LAYOUT_PATH = os.path.join(OUT, "layout.json")
steam_log, cmd_log = f"{OUT}/steam.log", f"{OUT}/cmd.log"
relay.FT_STEAM = f"{OUT}/ft-steam"
with open(relay.FT_STEAM, "w") as f:
    f.write(f'#!/bin/sh\necho "$@" >> {steam_log}\n')
os.chmod(relay.FT_STEAM, 0o755)


EMITTED = []  # (virtual device, code, value): what the virtual mouse and keyboard were sent
VOLUME = []  # (code, value): volume keys the relay handled itself (no wpctl here)


class NoDevice:
    """A virtual device that only records what it's sent."""

    def __init__(self, name, *args, **kwargs):
        self.name = name.split()[-1]  # mouse or keyboard

    reused = False  # made new, not from the fd store

    def emit(self, etype, code, value):
        EMITTED.append((self.name, code, value))

    def sync(self):
        pass


RealVirtual = relay.Virtual
relay.Virtual = NoDevice
relay.Volume.key = lambda self, fd, code, value, now: VOLUME.append((code, value))
LOG = []  # the relay's own log
relay.log = lambda *args: LOG.append(" ".join(map(str, args)))
bindings = {"now": None}  # the rules' key_bindings; None: the relay's defaults
devices = {"roles": {}, "buttons": {}, "controller": {}}  # the rules' roles, per-device "buttons", controller_buttons
vr_keyboard = {"mode": None}  # the rules' vr_keyboard; None: the default
meta_tap = {"on": None}  # the rules' meta_tap (Meta taps do their binding); None: not in the file
shortcut_focus = {"now": None}  # the rules' shortcut_focus (who gets the shortcuts); None: not in the file
MOUSE_ID = "usb:0003:0004:test mouse"  # the fake mouse's id (Node.id)


def read_rules(path=None):
    rules = {"devices": {i: {"role": r} for i, r in devices["roles"].items()},
             "buttons": {i: dict(b) for i, b in devices["buttons"].items()},
             "controller_buttons": dict(devices["controller"])}
    rules["key_bindings"] = dict(relay.DEFAULT_KEY_BINDINGS if bindings["now"] is None else bindings["now"])
    if vr_keyboard["mode"]:
        rules["vr_keyboard"] = vr_keyboard["mode"]
    if meta_tap["on"] is not None:
        rules["meta_tap"] = meta_tap["on"]
    if shortcut_focus["now"] is not None:
        rules["shortcut_focus"] = shortcut_focus["now"]
    return rules


real_read_rules = relay.read_rules  # the file reader, for the renamed-actions check
relay.read_rules = read_rules
conf = {"POINTER": "0"}  # ~/.config/frametop.conf, as the relay reads it
relay.read_config = lambda path=None: dict(conf)

# The fake devices, each a pipe: /dev/input/event900 (keyboard), event901 (mouse), event902 (the
# keyboard's Consumer Control node: media and volume keys), event903 (the headset's gpio-keys).
kb_r, kb_w = os.pipe()
ms_r, ms_w = os.pipe()
cc_r, cc_w = os.pipe()
gp_r, gp_w = os.pipe()
for fd in (kb_r, ms_r, cc_r, gp_r):
    os.set_blocking(fd, False)
FAKE = {"/dev/input/event900": kb_r, "/dev/input/event901": ms_r, "/dev/input/event902": cc_r,
        "/dev/input/event903": gp_r}
READ_END = {kb_w: kb_r, ms_w: ms_r, cc_w: cc_r, gp_w: gp_r}
HELD = {kb_r: set(), ms_r: set(), cc_r: set(), gp_r: set()}  # what EVIOCGKEY says each holds
BUS_HOST = 0x19


class Inode:
    st_ino = 1


fake_os = type(os)("os")
fake_os.__dict__.update(os.__dict__)
fake_os.listdir = lambda path: [p.split("/")[-1] for p in FAKE] if path == "/dev/input" else os.listdir(path)
fake_os.stat = lambda path, *a, **k: Inode() if path in FAKE else os.stat(path, *a, **k)
fake_os.access = lambda path, mode, *a, **k: path in FAKE or os.access(path, mode, *a, **k)
relay.os = fake_os


def ioctl(fd, request, arg=0, *rest):
    if fd in HELD and request == relay.EVIOCGKEY:
        for c in HELD[fd]:
            arg[c // 8] |= 1 << (c % 8)
        return 0
    return fcntl.ioctl(fd, request, arg, *rest)


fake_fcntl = type(fcntl)("fcntl")
fake_fcntl.__dict__.update(fcntl.__dict__)
fake_fcntl.ioctl = ioctl
relay.fcntl = fake_fcntl


def probe(path):
    if FAKE[path] == kb_r:
        return relay.Node(path, kb_r, "test keyboard", relay.BUS_USB, 1, 2, "", False, True)
    if FAKE[path] == ms_r:
        return relay.Node(path, ms_r, "test mouse", relay.BUS_USB, 3, 4, "", True, False)
    # Nodes with volume keys (role "volume"). take_volume does nothing with --no-grab, so they
    # come as if it had remapped their volume keys to the stand-ins.
    if FAKE[path] == cc_r:
        node = relay.Node(path, cc_r, "test keyboard Consumer Control", relay.BUS_USB, 1, 2, "", False, False,
                          candidate=False)
    else:
        node = relay.Node(path, gp_r, "gpio-keys", BUS_HOST, 0, 0, "", False, False, candidate=False)
    node.remapped = True
    return node


relay.probe = probe

# A connected pair holds all 17 startup messages even when the kernel limits unconnected
# datagram queues to 10 messages. The relay still uses real sendto(), including other peers.
relay._test_screens_sender, screens = socket.socketpair(socket.AF_UNIX, socket.SOCK_DGRAM)
relay._test_screens_sender.setblocking(False)
screens.bind(relay.SCREENS)
screens.settimeout(0.05)
voice = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)  # Frametop Voice's socket
voice.bind(relay.VOICE)
voice.settimeout(0.05)
frunner = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)  # frunner's socket (frunner/ft-frunner)
frunner.bind(relay.FRUNNER)
frunner.settimeout(0.05)
floatd = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)  # ft-floatd's socket
floatd.bind(relay.FLOAT)
floatd.settimeout(0.05)
EVENT = struct.Struct("llHHi")


def send(fd, etype, code, value):
    os.write(fd, EVENT.pack(0, 0, etype, code, value) + EVENT.pack(0, 0, 0, 0, 0))
    time.sleep(0.03)


def key(code, value, fd=kb_w):
    held = HELD[READ_END[fd]]
    (held.add if value else held.discard)(code)
    send(fd, relay.EV_KEY, code, value)


def typed():
    """What the desktop was sent since the last call."""
    got = []
    while True:
        try:
            got.append(screens.recv(256).decode())
        except socket.timeout:
            return got


def frunner_got():
    """What frunner was sent since the last call."""
    got = []
    while True:
        try:
            got.append(frunner.recv(256).decode())
        except socket.timeout:
            return got


def float_got():
    """What ft-floatd was sent since the last call, each once in a row (the relay renews its word)."""
    got = []
    while True:
        try:
            message = floatd.recv(256).decode()
        except socket.timeout:
            return got
        if got[-1:] != [message]:
            got.append(message)


def dictation():
    """What Frametop Voice was sent since the last call."""
    got = []
    while True:
        try:
            got.append(voice.recv(256).decode())
        except socket.timeout:
            return got


def to_relay(text):
    c = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
    c.sendto(text.encode(), f"\0{tag}_relay")
    c.close()


def keys_for(text, keys=None):
    """The presses and releases that type text, as (code, value), modifiers included: on a US
    layout, or keys ({character: (code, modifiers)})."""
    out = []
    for ch in text:
        code, mods = (keys or relay.US_KEYS)[ch]
        out += [(m, 1) for m in mods] + [(code, 1), (code, 0)] + [(m, 0) for m in reversed(mods)]
    return out


def emitted():
    """What the virtual mouse and keyboard were sent since the last call."""
    got = []
    while EMITTED:
        got.append(EMITTED.pop(0))
    return got


def use(key_bindings):
    bindings["now"] = key_bindings
    c = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
    c.bind("")
    c.settimeout(2)
    c.sendto(b"reload", f"\0{tag}_relay")
    c.recv(4096)
    time.sleep(0.05)
    typed()


def pause(cmd):
    c = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
    c.bind("")
    c.settimeout(2)
    c.sendto(f"pause {cmd} test".encode(), f"\0{tag}_relay")
    c.recv(4096)
    time.sleep(0.05)


def lines(path, wait=0.3):
    time.sleep(wait)
    try:
        with open(path) as f:
            return f.read().split()
    except OSError:
        return []


failures = []


def check(label, got, want):
    ok = got == want
    print(("ok    " if ok else "FAIL  ") + label + ("" if ok else f": got {got!r}, want {want!r}"), flush=True)
    if not ok:
        failures.append(label)


META, RMETA, SHIFT, CTRL, RCTRL, ALT, A, C, F, J, P, TAB = 125, 126, 42, 29, 97, 56, 30, 46, 33, 36, 25, 15
D, W = 32, 17
F24 = ["key 194 1", "key 194 0"]


def remote_shortcut_tests(meta, use):
    """A remote display or an app panel typed in (ft-screens' sixth "keyboard" word, and which one it
    is after the eighth): on the list (conf/ft_shortcut_focus.py) it gets every key combination but the
    reserved ones; off it, Frametop's stay Frametop's and Meta never goes there."""
    SPACE, E_KEY, C_KEY, ESC, F_KEY = 57, 18, 46, 1, 33
    META_WAITS, META_FREE = "key 125 1 held", "key 125 0 held"
    with open(relay.pc_game.LAYOUT_PATH, "w") as f:
        json.dump({"hosts": [{"name": "dody", "address": "192.0.2.7", "displays": [{"id": "dody-1", "client": "frame-1"}]}]}, f)

    def typing_on(which, word=1, focus=None, key_bindings=None):
        shortcut_focus["now"] = focus
        use(key_bindings)
        to_relay(f"keyboard desktop 1 0 1 {word} 0 0 {which}".strip())
        time.sleep(0.4)  # (its pill)
        frunner_got()
        float_got()
        typed()

    on, off = {"computers": {"dody": True}}, {"computers": {"dody": False}}
    menus = len(lines(steam_log))
    for focus, what in ((None, "with nothing set"), (on, "switched on")):
        typing_on("computer frame-1", focus=focus)
        check(f"a computer {what}: Meta+Space is its own, typed through as it is",
              (meta(SPACE), frunner_got()), (["key 125 1", f"key {SPACE} 1", f"key {SPACE} 0", "key 125 0"], []))
        check(f"a computer {what}: so is a Meta tap, with no F24 and no Steam menu",
              (meta(), len(lines(steam_log))), (["key 125 1", "key 125 0"], menus))
    check("...and the gaze click, Meta+E and Meta+Shift+F",
          (meta(J), meta(E_KEY), meta(SHIFT, F_KEY), float_got()),
          (["key 125 1", f"key {J} 1", f"key {J} 0", "key 125 0"], ["key 125 1", f"key {E_KEY} 1", f"key {E_KEY} 0", "key 125 0"],
           ["key 125 1", f"key {SHIFT} 1", f"key {F_KEY} 1", f"key {F_KEY} 0", f"key {SHIFT} 0", "key 125 0"], []))
    typing_on("computer frame-1", key_bindings={"29+42+20": "frunner", "29+42+56+1": "release_keys"})
    key(CTRL, 1); key(SHIFT, 1); key(20, 1); key(20, 0); key(SHIFT, 0); key(CTRL, 0)
    check("...and a combination of the user's with no Meta in it", ("key 20 1" in typed(), frunner_got()), (True, []))
    key(META, 1); typed()
    to_relay("notap")
    time.sleep(0.05)
    key(META, 0)
    check("a laser's click with Meta held there: no F24 to the computer", typed(), ["key 125 0"])
    key(META, 1); key(CTRL, 1); key(ALT, 1); key(SHIFT, 1); key(ESC, 1); key(ESC, 0)
    key(SHIFT, 0); key(ALT, 0); key(CTRL, 0); key(META, 0)
    check("Ctrl+Alt+Shift+Esc with Meta held still lets every key go, and isn't typed there",
          [m for m in typed() if m in ("keys release", f"key {ESC} 1")], ["keys release"])
    typing_on("computer frame-1", key_bindings={"97": "dictate", "125": "dictate_hold"})
    key(RCTRL, 1); key(RCTRL, 0)
    check("dictation stays Frametop's: a Right Ctrl tap", dictation(), ["toggle keyboard"])
    key(META, 1)
    check("...and hold to talk, from the press", dictation(), ["start keyboard"])
    key(META, 0)
    check("...to the release", dictation(), ["stop keyboard"])
    # A tile focused: its keys are the computer's too.
    typing_on("computer frame-1")
    to_relay("tilefocus 2")
    time.sleep(0.05)
    check("its tile focused: Meta+Alt+Up is the computer's",
          [m for m in meta(ALT, 103) if m.startswith("tile ")], [])
    to_relay("tilefocus 0")

    # Switched off: what isn't Meta's is typed there, Frametop's combinations are Frametop's, and any
    # other with Meta is typed on the Frame's own desktop ("here").
    typing_on("computer frame-1", focus=off)
    check("switched off: Meta+Space is frunner's, and the computer hears nothing",
          (meta(SPACE), frunner_got()), ([META_WAITS, META_FREE], ["toggle keyboard"]))
    check("switched off: Meta+J is the gaze click", meta(J), [META_WAITS, META_FREE])
    key(META, 1); key(J, 1)
    check("...and Meta waits no longer once J is down: the gaze click isn't the computer's Meta+click",
          typed(), [META_WAITS, META_FREE])
    key(J, 0); key(META, 0)
    check("...so its release sends nothing more", typed(), [])
    menus = len(lines(steam_log))
    check("switched off: a Meta tap is the Steam menu", (meta(), len(lines(steam_log))), ([META_WAITS, META_FREE], menus + 1))
    check("switched off: Meta+E is the Frame's desktop's, the computer hears nothing",
          meta(E_KEY), [META_WAITS, "key 125 1 here", f"key {E_KEY} 1 here", f"key {E_KEY} 0 here", "key 125 0 here", META_FREE])
    key(META, 1); key(E_KEY, 1); typed()
    key(E_KEY, 2); key(E_KEY, 2)
    check("...held: its repeats are KWin's own, nothing is sent", typed(), [])
    key(E_KEY, 0); key(META, 0); typed()
    key(SHIFT, 1); key(META, 1); key(E_KEY, 1); key(E_KEY, 0); key(META, 0); key(SHIFT, 0)
    check("Shift first (the computer has it), then Meta+E: the Frame's desktop gets Shift too, and both let it go",
          typed(), [f"key {SHIFT} 1", META_WAITS, f"key {SHIFT} 1 here", "key 125 1 here", f"key {E_KEY} 1 here",
                    f"key {E_KEY} 0 here", "key 125 0 here", META_FREE, f"key {SHIFT} 0 here", f"key {SHIFT} 0"])
    key(CTRL, 1); key(C_KEY, 1); key(C_KEY, 0); key(CTRL, 0)
    check("switched off: Ctrl+C is typed there as ever",
          typed(), [f"key {CTRL} 1", f"key {C_KEY} 1", f"key {C_KEY} 0", f"key {CTRL} 0"])
    menus = len(lines(steam_log))
    typing_on("computer frame-1", focus=off)  # (ft-screens renews it; the checks above took a while)
    key(META, 1); typed()
    to_relay("notap")
    time.sleep(0.05)
    key(META, 0)
    check("a laser's click with Meta held back: no F24 (nothing has Meta down here), and its release is no tap",
          (typed(), len(lines(steam_log))), ([META_FREE], menus))
    key(META, 1); key(CTRL, 1); key(ALT, 1); key(SHIFT, 1); key(ESC, 1); key(ESC, 0)
    check("Ctrl+Alt+Shift+Esc with Meta held back: they wait no longer, and every key is let go",
          typed(),
          [META_WAITS, f"key {CTRL} 1 held", f"key {ALT} 1 held", f"key {SHIFT} 1 held", f"key {CTRL} 0 held",
           f"key {SHIFT} 0 held", f"key {ALT} 0 held", META_FREE, "keys release"])
    key(SHIFT, 0); key(ALT, 0); key(CTRL, 0); key(META, 0)
    typed()
    typing_on("computer frame-1", focus=off, key_bindings={})
    check("switched off, with no combinations of Frametop's: Meta+E is still the Frame's desktop's",
          meta(E_KEY), [META_WAITS, "key 125 1 here", f"key {E_KEY} 1 here", f"key {E_KEY} 0 here", "key 125 0 here", META_FREE])
    meta_tap["on"] = False
    typing_on("computer frame-1", focus=off)
    check("Meta taps off: tapped on the Frame's desktop", meta(), [META_WAITS, "key 125 1 here", "key 125 0 here", META_FREE])
    meta_tap["on"] = None

    # The typing changes hands while Meta is held: no tap of it lands anywhere.
    typing_on("computer frame-1", focus=off)
    menus = len(lines(steam_log))
    key(META, 1)
    to_relay("keyboard desktop 1 0 1 1 0 0 computer frame-2")
    time.sleep(0.05)
    key(META, 0)
    check("Meta held from a computer that's off to one that's on: no tap on the Frame's desktop, nor a Steam menu",
          (typed(), len(lines(steam_log))), ([META_WAITS, META_FREE], menus))
    typing_on("computer frame-1", focus=off)
    key(META, 1)
    to_relay("keyboard desktop 1 0 1 0 0 1")
    to_relay("appkeys 1 1 Helio")
    time.sleep(0.05)
    key(META, 0)
    check("...nor in a window on the desktop that gets the shortcuts", typed(), [META_WAITS, META_FREE])
    to_relay("appkeys 0")
    typing_on("computer frame-2", focus={"computers": {"frame-2": True, "dody": False}})
    key(META, 1)
    to_relay("keyboard desktop 1 0 1 1 0 0 computer frame-1")
    time.sleep(0.05)
    key(E_KEY, 1); key(E_KEY, 0); key(META, 0)
    check("...and from on to off, then Meta+E: no F24 to the one that never had Meta",
          typed(), ["key 125 1", "key 125 1 here", f"key {E_KEY} 1 here", f"key {E_KEY} 0 here",
                    "key 125 0 here", "key 125 0"])

    # The key in between for Frametop's own combinations goes by the same.
    typing_on("computer frame-2", focus={"computers": {"frame-2": True, "dody": False}}, key_bindings={"125+57": "frunner"})
    key(META, 1)
    to_relay("keyboard desktop 1 0 1 1 0 0 computer frame-1")
    time.sleep(0.05)
    key(SPACE, 1); key(SPACE, 0); key(META, 0)
    check("Meta down on one computer, then Meta+Space on another, that's off: frunner, and no F24 there",
          ([m for m in typed() if m in F24], frunner_got()), ([], ["toggle keyboard"]))
    typing_on("computer frame-1", focus=on)
    key(META, 1)
    to_relay("keyboard desktop 1 0 1 0 0 1")
    to_relay("keyboard desktop 1 0 1 1 0 0 computer frame-1")
    shortcut_focus["now"] = off
    use(None)
    key(E_KEY, 1); key(E_KEY, 0); key(META, 0)
    check("typing left the computer and came back, which let go of Meta there: no F24 either", [m for m in typed() if m in F24], [])

    # A panel that never gets them (3) has no name either: it isn't the desktop.
    typing_on("", word=0, focus=off, key_bindings={"125+57": "frunner"})
    key(META, 1)
    to_relay("keyboard desktop 1 0 1 3 0 0")
    time.sleep(0.05)
    key(E_KEY, 1); key(E_KEY, 0); key(META, 0)
    check("Meta down on the desktop, then Meta+E on a single window of a computer's: no F24 there", [m for m in typed() if m in F24], [])
    typing_on("computer frame-2", focus={"computers": {"frame-2": True, "dody": False}})
    for release in (False, True):
        key(META, 1)
        to_relay("keyboard desktop 1 0 1 1 0 0 computer frame-1")
        time.sleep(0.05)
        if not release:
            to_relay("notap")
            time.sleep(0.05)
        key(META, 0)
        check(f"Meta down on one computer, then {'let go' if release else 'a laser click'} on another: no F24 there",
              [m for m in typed() if m in F24], [])
        to_relay("keyboard desktop 1 0 1 1 0 0 computer frame-2")
        time.sleep(0.05)
    typing_on("computer frame-1", focus=on, key_bindings={"125+57": "frunner"})
    key(META, 1)
    to_relay("keyboard steam 0 0 1 0 0 0")
    time.sleep(0.05)
    key(SPACE, 1); key(SPACE, 0); key(META, 0)
    check("the screens hidden with Meta down on a computer, then Meta+Space: F24, for it still has Meta", [m for m in typed() if m in F24], F24)
    frunner_got()

    # An older ft-screens: 2, a computer the 3D mouse has left, and no word of which.
    typing_on("", word=2)
    check("an older ft-screens' 2: the computer has the typing and the shortcuts", (meta(SPACE), frunner_got()),
          (["key 125 1", f"key {SPACE} 1", f"key {SPACE} 0", "key 125 0"], []))

    # A single window of a computer's (3) is never on the list; an app panel starts off unless it asks.
    typing_on("", word=3, focus=on)
    check("a single window of a computer's: Meta+Space is frunner's", (meta(SPACE), frunner_got()),
          ([META_WAITS, META_FREE], ["toggle keyboard"]))
    for asks, focus, gets in ((0, None, False), (1, None, True), (1, {"apps": {"helio": False}}, False), (0, {"apps": {"helio": True}}, True)):
        typing_on(f"app helio {asks} Helio Glass", focus=focus)
        meta(SPACE)
        check(f"an app panel that {'asks' if asks else 'says nothing'}, {'switched' if focus else 'not switched'}: "
              f"Meta+Space is {'its own' if gets else 'frunner'}", frunner_got() == [], gets)

    # The pill, as they change hands.
    def pill(message):
        typed()
        to_relay(message)
        time.sleep(0.45)
        return [m for m in typed() if m.startswith("notice")]
    typing_on("computer frame-1")
    pill("keyboard desktop 1 0 1 0 0 1")
    check("the pill: onto a computer", pill("keyboard desktop 1 0 1 1 0 0 computer frame-1"), ["notice 1.5 Shortcuts: dody"])
    check("...again each second: nothing more", pill("keyboard desktop 1 0 1 1 0 0 computer frame-1"), [])
    check("...frunner's search over it: nothing", pill("keyboard desktop 1 0 1 0 0 2"), [])
    check("...back to it: nothing", pill("keyboard desktop 1 0 1 1 0 0 computer frame-1"), [])
    check("...and off it", pill("keyboard desktop 1 0 1 0 0 1"), ["notice 1.5 Shortcuts: Frametop"])
    check("...from one window of Frametop's to another: nothing", pill("keyboard steam 1 0 1 0 0 0"), [])
    to_relay("keyboard desktop 1 0 1 1 0 0 computer frame-1")
    time.sleep(0.1)
    check("...a click passing through one: nothing", pill("keyboard desktop 1 0 1 0 0 1"), [])
    check("...a \"|\" in a name isn't the pill's second line", pill("keyboard desktop 1 0 1 1 0 0 app x 1 Work | Home"),
          ["notice 1.5 Shortcuts: Work / Home"])

    # The switch in a panel's bar menu ("shortcuts N ask|on|off WHICH"): saved in the rules file, and at once.
    saved, relay.RULES_PATH = relay.RULES_PATH, os.path.join(OUT, "shortcuts.json")
    with open(relay.RULES_PATH, "w") as f:
        json.dump({"key_bindings": {"125+57": "frunner"}}, f)
    typing_on("computer frame-1")
    answers = []
    for verb in ("ask", "off", "ask", "on", "maybe"):
        to_relay(f"shortcuts 101 {verb} computer frame-1")
        time.sleep(0.05)
        answers.append([m for m in typed() if m.startswith("shortcuts")])
        if verb == "off":
            with open(relay.RULES_PATH) as f:
                check("switched off in its bar menu: saved, the rest of the file as it was", json.load(f),
                      {"key_bindings": {"125+57": "frunner"}, "shortcut_focus": {"computers": {"dody": False}}})
            meta(SPACE)
            check("...and Meta+Space is frunner's at once", frunner_got(), ["toggle keyboard"])
            typed()
    check("...and each is answered", answers, [["shortcuts 101 on"], ["shortcuts 101 off"], ["shortcuts 101 off"], ["shortcuts 101 on"], []])
    for held in ((), (SHIFT,)):
        to_relay("shortcuts 101 on computer frame-1")
        time.sleep(0.05)
        typed()
        for code in (META, *held):
            key(code, 1)
        to_relay("shortcuts 101 off computer frame-1")
        time.sleep(0.05)
        for code in (E_KEY, E_KEY, SPACE):
            key(code, 1); key(code, 0)
        for code in (*held, META):
            key(code, 0)
        check(f"...switched off with Meta{'+Shift' if held else ''} down there, then two keys and Meta+Space: "
              + ("no F24, Shift is in between already" if held else "one F24, so Meta coming up isn't a tap there"),
              [m for m in typed() if m in F24], [] if held else F24)
    to_relay("shortcuts 101 on computer frame-1")
    time.sleep(0.05)
    typed()
    key(META, 1)
    to_relay("shortcuts 101 off computer frame-1")
    time.sleep(0.05)
    key(E_KEY, 1); key(E_KEY, 0)
    got = [m for m in typed() if m.startswith("key 125")]
    key(META, 0)
    check("...and Meta comes up there before the Frame's desktop has it, so it can't stay down there", got, ["key 125 1", "key 125 0", "key 125 1 here"])
    typed()
    float_got()
    to_relay("shortcuts 101 off app helio 1 Helio")
    time.sleep(0.05)
    check("...and ft-floatd hears of it, for the app's windows", float_got(), ["shortcuts reload"])
    typing_on("app kate 0 Kate")
    with open(relay.RULES_PATH, "w") as f:
        json.dump({"shortcut_focus": {"apps": {"kate": True}}}, f)
    to_relay("shortcuts reload")
    time.sleep(0.05)
    check("a switch ft-floatd saved is in force here too", (meta(SPACE), frunner_got()),
          (["key 125 1", f"key {SPACE} 1", f"key {SPACE} 0", "key 125 0"], []))
    check("...and ft-floatd hears back", float_got(), ["shortcuts reload"])
    # A word of a saved switch that got lost, either way: made up for within the second.
    with open(relay.RULES_PATH, "w") as f:
        json.dump({"shortcut_focus": {"apps": {"kate": False, "more": True}}}, f)
    to_relay("keyboard desktop 1 0 1 1 0 0 app kate 0 Kate")
    time.sleep(0.05)
    check("...and without its word, by ft-screens' next", ([m for m in meta(SPACE) if "notice" not in m], frunner_got()), ([META_WAITS, META_FREE], ["toggle keyboard"]))
    check("...and ft-floatd is told, in case it didn't hear either", float_got(), ["shortcuts reload"])
    with open(relay.RULES_PATH, "w") as f:
        f.write("{broken")
    to_relay("keyboard desktop 1 0 1 1 0 0 app more 0 More")
    time.sleep(0.05)
    check("a rules file with a mistake in it: the switches stay as they were", ([m for m in meta(SPACE) if "notice" not in m], frunner_got()),
          (["key 125 1", f"key {SPACE} 1", f"key {SPACE} 0", "key 125 0"], []))
    with open(relay.RULES_PATH, "w") as f:
        f.write("{}")
    to_relay("keyboard desktop 1 0 1 1 0 0 app kate 0 Kate")
    time.sleep(0.05)
    there, relay.FLOAT = relay.FLOAT, relay.FLOAT + "-gone"
    to_relay("shortcuts 101 on app kate 0 Kate")
    time.sleep(0.05)
    relay.FLOAT = there
    float_got()
    for _ in range(2):
        to_relay("keyboard desktop 1 0 1 1 0 0 app kate 0 Kate")
    time.sleep(0.05)
    check("ft-floatd didn't get the word: it's sent again, once", float_got(), ["shortcuts reload"])
    relay.RULES_PATH = saved

    typing_on("computer frame-1")
    pause("on")
    to_relay("keyboard desktop 1 0 1 1 0 0 computer frame-1")
    time.sleep(0.05)
    typed()
    check("paused: Meta+Shift+Space is typed as it is",
          (meta(SHIFT, SPACE), frunner_got()),
          (["key 125 1", f"key {SHIFT} 1", f"key {SPACE} 1", f"key {SPACE} 0", f"key {SHIFT} 0", "key 125 0"], []))
    pause("off")
    shortcut_focus["now"] = None
    use(None)
    os.unlink(relay.pc_game.LAYOUT_PATH)


def app_shortcut_tests(meta, use):
    """An app that keeps its own Super shortcuts (app_shortcuts.py): owned strictly while its
    desktop window has focus; clicking outside (empty space, another app, frunner, Steam) gives
    keyboard input and shortcuts straight back to Frametop, with no double-tap toggle."""
    SPACE, ESC = 57, 1
    PLAIN = ["key 125 1", "key 125 0"]
    MARKED = ["key 125 1"] + F24 + ["key 125 0"]

    said = {"keyboard": "keyboard desktop 1 0 1 0", "appkeys": "appkeys 0"}
    over = threading.Event()

    def renew():
        while not over.wait(0.5):
            for message in list(said.values()):
                to_relay(message)

    def says(word, message=None, target="desktop"):
        said["keyboard"] = f"keyboard {target} {word}"
        if message is not None:
            said["appkeys"] = message
        for text in said.values():
            to_relay(text)
        time.sleep(0.05)
        return typed()

    threading.Thread(target=renew, daemon=True).start()

    use({**relay.DEFAULT_KEY_BINDINGS, "125+57": "frunner", "125": "frunner"})
    says("1 0 1 0 0 1", "appkeys 0")
    float_got()
    RELAYS[0].handed_from = 0.0  # (nothing says whose they are as the relay starts: not news)
    check("app window focused: nothing at once",
          says("1 0 1 0 0 1", "appkeys 1 1 Helio Glass"), [])
    time.sleep(0.5)
    check("...and a pill says whose the shortcuts are, once", typed(), ["notice 1.5 Shortcuts: Helio Glass"])
    check("...and ft-floatd hears they're the app's", float_got(), ["appkeys 1"])
    check("a tap of Super is the app's, as it is", (meta(), frunner_got()), (PLAIN, []))
    check("Super+Space goes to the app, not frunner", (meta(SPACE), frunner_got()),
          (["key 125 1", f"key {SPACE} 1", f"key {SPACE} 0", "key 125 0"], []))
    got = meta(W)
    check("Super+W goes to the app while focused", (f"key {W} 1" in got, "close active" in float_got()), (True, False))

    # Tapping Super twice does NOT toggle shortcuts away from the app.
    key(META, 1); key(META, 0); key(META, 1); key(META, 0)
    got = typed()
    check("Super twice stays in the app with no pill",
          ([m for m in got if m.startswith("key")], [m for m in got if m.startswith("notice")], frunner_got()),
          (PLAIN * 2, [], []))

    # Ctrl+Alt+Shift+Esc (release_keys) always works.
    for c in (META, CTRL, ALT, SHIFT):
        key(c, 1)
    check("Ctrl+Alt+Shift+Esc still releases every key while app is focused", RELAYS[0].combo_for(ESC)[1], "release_keys")
    for c in (SHIFT, ALT, CTRL, META):
        key(c, 0)
    typed()

    # Clicking in empty space / outside (keyboard steam ... 0): Frametop immediately takes shortcuts.
    float_got()
    says("1 0 1 0 0 0", target="steam")
    check("click outside / empty space: app_keys is False", RELAYS[0].app_keys(time.monotonic()), False)
    check("...and ft-floatd hears appkeys 0", float_got(), ["appkeys 0"])
    check("...and a single Super tap fires immediately with no wait", (meta(), frunner_got()), (MARKED, ["toggle keyboard"]))

    # Clicking back on the app restores its focus immediately.
    says("1 0 1 0 0 1", "appkeys 1 1 Helio Glass", target="desktop")
    check("clicking back on app: app_keys is True again", RELAYS[0].app_keys(time.monotonic()), True)
    check("...and ft-floatd hears appkeys 1", float_got(), ["appkeys 1"])

    # Frunner open over the desktop (window_word == "2"): Frametop owns shortcuts immediately.
    says("1 0 1 0 0 2", "appkeys 1 1 Helio Glass", target="desktop")
    check("frunner open: app_keys is False", RELAYS[0].app_keys(time.monotonic()), False)
    check("...and ft-floatd hears appkeys 0", float_got(), ["appkeys 0"])

    # Gamescope app or PC display: Frametop owns shortcuts.
    says("1 0 1 0 0 0", "appkeys 1 1 Helio Glass", target="desktop")
    check("a gamescope app typed in: the shortcuts are Frametop's", RELAYS[0].app_keys(time.monotonic()), False)
    says("1 0 1 1 0 0", "appkeys 1 1 Helio Glass", target="desktop")
    check("a PC display typed in: the shortcuts are Frametop's", RELAYS[0].app_keys(time.monotonic()), False)

    # Another desktop window or wallpaper (appkeys 0): Frametop owns shortcuts, Super+W closes via ft-floatd.
    says("1 0 1 0 0 1", "appkeys 0", target="desktop")
    time.sleep(0.4)  # (its pill)
    typed()
    float_got()
    check("another window / wallpaper: Super tap fires immediately", (meta(), frunner_got()), (MARKED, ["toggle keyboard"]))
    meta(W)
    check("a window on the desktop: Super+W closes it through ft-floatd", float_got(), ["close active"])
    check("...with no Alt+F4", [m for m in typed() if m.split()[1] in ("56", "62")], [])
    for word, what in (("1 0 1 0 0 0", "a gamescope app"), ("1 0 1 0 0", "an older ft-screens")):
        says(word)
        got = meta(W)
        check(f"{what}: Super+W is Alt+F4 there", ("key 62 1" in got, float_got()), (True, []))
    says("1 0 1 1 0 0")
    meta(W)
    check("a PC: Super+W closes nothing on the desktop", float_got(), [])
    over.set()
    says("1 0 1 0")

def tests():
    time.sleep(1.5)  # the relay's first device scan
    check("a relay that starts releases the modifiers and mouse buttons on the desktop, then every key there",
          typed(),
          [f"key {c} 0" for c in sorted(relay.MODIFIERS)] + [f"key {c} 0" for c in range(0x110, 0x118)] + ["keys release"])

    # a virtual device from the fd store lets go of every key it has (the kernel drops
    # the ones that aren't down), and so does the gamepad, its sticks centred.
    def written(fd):
        data = os.read(fd, 65536)
        return [EVENT.unpack_from(data, i)[2:] for i in range(0, len(data), EVENT.size)]
    r, w = os.pipe()
    v = RealVirtual.__new__(RealVirtual)
    v.fd, v.keys, v.dirty = w, range(1, 4), False
    v.release_all()
    check("a reused virtual device lets go of every key, then syncs", written(r),
          [(relay.EV_KEY, 1, 0), (relay.EV_KEY, 2, 0), (relay.EV_KEY, 3, 0), (0, 0, 0)])
    vrpad = relay.vrpad
    vrpad.VirtualPad(lambda m: None, {vrpad.STORE_NAME: w}, lambda *a: None)
    check("a reused gamepad lets go of its buttons and centres its sticks", written(r),
          [(vrpad.EV_KEY, c, 0) for c in vrpad.KEYS.values()] + [(vrpad.EV_ABS, a[0], 0) for a in vrpad.AXES]
          + [(0, 0, 0)])
    os.close(r)
    os.close(w)
    key(META, 1); key(META, 0)
    check("Meta tap (default): Steam menu", lines(steam_log), ["menu"])
    check("Meta tap: the desktop gets F24 before Meta's release", typed(), ["key 125 1"] + F24 + ["key 125 0"])

    key(RMETA, 1); key(RMETA, 2); key(RMETA, 2); key(RMETA, 0)
    check("right Meta held (autorepeat), then released: a tap", lines(steam_log), ["menu", "menu"])
    typed()

    key(META, 1); key(A, 1); key(A, 0); key(META, 0)
    check("Meta+A: no tap", lines(steam_log), ["menu", "menu"])
    check("Meta+A (unbound) is typed as is", typed(), ["key 125 1", "key 30 1", "key 30 0", "key 125 0"])

    key(META, 1); key(relay.BTN_LEFT, 1, ms_w); key(relay.BTN_LEFT, 0, ms_w); key(META, 0)
    check("Meta+click: no tap", lines(steam_log), ["menu", "menu"])
    key(META, 1); send(ms_w, relay.EV_REL, relay.REL_WHEEL, 1); key(META, 0)
    check("Meta+scroll: no tap", lines(steam_log), ["menu", "menu"])
    key(META, 1); key(SHIFT, 1); key(SHIFT, 0); key(META, 0)
    check("Meta+Shift: no tap", lines(steam_log), ["menu", "menu"])
    typed()

    key(META, 1); key(J, 1); key(J, 0); key(META, 0)
    check("Meta+J (default gaze click): no tap", lines(steam_log), ["menu", "menu"])
    check("Meta+J: F24, Meta up early, its real release dropped", typed(), ["key 125 1"] + F24 + ["key 125 0"])

    # A Meta tap fires on the release only, and only with nothing else going down or up meanwhile.
    menus = len(lines(steam_log))
    key(META, 1)
    check("Meta pressed and still held: no Steam menu yet", len(lines(steam_log)), menus)
    key(META, 0)
    check("...its release, with nothing in between: the Steam menu", len(lines(steam_log)), menus + 1)
    typed()
    key(A, 1); key(META, 1); key(A, 0); key(META, 0)
    check("a key down before Meta, let go while it's held: no tap", len(lines(steam_log)), menus + 1)
    key(relay.BTN_LEFT, 1, ms_w); key(META, 1); key(relay.BTN_LEFT, 0, ms_w); key(META, 0)
    check("a mouse button down before Meta, let go while it's held: no tap", len(lines(steam_log)), menus + 1)
    key(A, 1); key(META, 1); key(A, 2); key(META, 0); key(A, 0)
    check("a key held from before Meta, repeating while it's held: no tap", len(lines(steam_log)), menus + 1)
    key(relay.BTN_LEFT, 1, ms_w); key(META, 1); key(META, 0)
    check("a mouse button held right through Meta's hold (a drag): no tap", len(lines(steam_log)), menus + 1)
    key(relay.BTN_LEFT, 0, ms_w)
    key(A, 1); key(META, 1); key(META, 0)
    check("a key held right through Meta's hold, no repeats: no tap", len(lines(steam_log)), menus + 1)
    key(A, 0)
    typed()
    key(META, 1); to_relay("notap"); time.sleep(0.1); key(META, 0)
    check("a laser click while Meta's held (ft-screens' notap, Super+drag): no tap", len(lines(steam_log)), menus + 1)
    check("...and the desktop gets F24 before Meta's release (no Plasma launcher)", typed(), ["key 125 1"] + F24 + ["key 125 0"])
    key(SHIFT, 1); key(META, 1); to_relay("notap"); time.sleep(0.1); key(META, 0); key(SHIFT, 0)
    check("...not with Shift held there too (a terminal would type it)", typed(),
          [f"key {SHIFT} 1", "key 125 1", "key 125 0", f"key {SHIFT} 0"])
    for _ in range(3):
        key(META, 1); key(META, 0)
    check("three Meta taps in a row: three Steam menus (a cancelled hold doesn't stop the next)",
          len(lines(steam_log)), menus + 4)
    typed()

    # "meta_tap": false (Input Settings) turns the tap's binding off, either side; combinations stay.
    meta_tap["on"] = False
    use(None)
    key(META, 1); key(META, 0); key(RMETA, 1); key(RMETA, 0)
    check("meta_tap off: Meta taps open nothing", len(lines(steam_log)), menus + 4)
    check("meta_tap off: Meta reaches the desktop as an unbound one (no F24)", typed(),
          ["key 125 1", "key 125 0", "key 126 1", "key 126 0"])
    LOG.clear()
    key(META, 1); key(SHIFT, 1); key(35, 1); key(35, 0); key(SHIFT, 0); key(META, 0)  # H
    check("meta_tap off: Meta+Shift+H still toggles the screens",
          [m for m in LOG if m.startswith("key combination")], ["key combination 42+125+35: screens_toggle"])
    typed()
    # A Meta combination that is none of Frametop's says so (codes only), so a report shows the keys came
    LOG.clear()
    key(META, 1); key(30, 1); key(30, 0); key(META, 0)  # A
    check("Meta+A, unbound: the log says the keys came and nothing was bound",
          [m for m in LOG if m.startswith("Meta combination")], ["Meta combination 125+30: nothing of Frametop's (none is bound to it)"])
    LOG.clear()
    key(30, 1); key(30, 0)
    check("...and a key without Meta says nothing", [m for m in LOG if m.startswith("Meta combination")], [])
    typed()
    meta_tap["on"] = True
    use(None)
    key(META, 1); key(META, 0)
    check("meta_tap back on: a Meta tap opens the Steam menu again", len(lines(steam_log)), menus + 5)
    typed()

    # Mouse buttons reach the desktop only when pointer mode passes them through as keys.
    emitted()
    key(relay.BTN_LEFT, 1, ms_w); key(relay.BTN_LEFT, 0, ms_w); key(relay.BTN_SIDE, 1, ms_w); key(relay.BTN_SIDE, 0, ms_w)
    check("POINTER=0: clicks don't reach the desktop", typed(), [])
    check("POINTER=0: clicks go to the virtual mouse", emitted(),
          [("mouse", relay.BTN_LEFT, 1), ("mouse", relay.BTN_LEFT, 0), ("mouse", relay.BTN_SIDE, 1),
           ("mouse", relay.BTN_SIDE, 0)])

    # A keyboard's Consumer Control node isn't grabbed, so gamescope has its keys already: its
    # media keys go to the desktop and nowhere else, its volume keys to the relay's volume
    # handling only. The headset's gpio-keys (BUS_HOST) send nothing on.
    PLAYPAUSE, SELECT, VOLUP = 164, 353, relay.KEY_VOLUMEUP
    key(PLAYPAUSE, 1, cc_w); key(PLAYPAUSE, 0, cc_w)
    check("media key: reaches the desktop", typed(), ["key 164 1", "key 164 0"])
    check("media key: no virtual device", emitted(), [])
    standin = relay.VOLUME_STANDIN[VOLUP]
    key(standin, 1, cc_w); key(standin, 0, cc_w)
    check("volume key (its stand-in): the relay's volume handling only", (typed(), emitted(), VOLUME[:]),
          ([], [], [(standin, 1), (standin, 0)]))
    VOLUME.clear()
    key(VOLUP, 1, cc_w); key(VOLUP, 0, cc_w)
    check("a volume key a remap missed reaches nothing", (typed(), emitted(), VOLUME[:]), ([], [], []))
    key(SELECT, 1, gp_w); key(SELECT, 0, gp_w)
    check("the headset's click button (gpio-keys, KEY_SELECT) reaches nothing", (typed(), emitted()), ([], []))
    key(PLAYPAUSE, 1, cc_w)
    time.sleep(1.2)  # the relay's once-a-second check (reconcile_desktop_keys)
    check("a media key held for over a second stays down on the desktop", typed(), ["key 164 1"])
    HELD[cc_r].discard(PLAYPAUSE)  # its node lets go, and the release never comes
    time.sleep(1.2)
    check("...and comes up there once its node doesn't hold it", typed(), ["key 164 0"])

    use({"29+42+33": f"command:echo combo >> {cmd_log}", "125": "none"})
    key(CTRL, 1); key(SHIFT, 1); key(F, 1); key(F, 0); key(SHIFT, 0); key(CTRL, 0)
    check("Ctrl+Shift+F runs its command", lines(cmd_log), ["combo"])
    check("the combination's last key isn't typed", [k for k in typed() if k.startswith("key 33 ")], [])
    key(META, 1); key(META, 0)
    check("Meta tap bound to none: nothing", len(lines(steam_log)), menus + 5)
    check("Meta tap bound to none: no F24", typed(), ["key 125 1", "key 125 0"])

    use({"29": f"command:command -v ft-steam ft-layout ft-float ft-voice | wc -l >> {cmd_log}"})
    key(RCTRL, 1); key(RCTRL, 0)
    check("right Ctrl tap runs its command, which finds Frametop's tools", lines(cmd_log), ["combo", "4"])
    check("Ctrl tap: F24 before Ctrl's release", typed(), ["key 97 1"] + F24 + ["key 97 0"])

    use({"125+36": "gaze_left", "29": f"command:echo paused >> {cmd_log}", "42+125+25": "pause_toggle"})
    pause("on")
    check("pause on: paused", stub["pause"].paused, True)
    key(META, 1); key(J, 1); key(J, 0); key(META, 0)
    check("paused: Meta+J (gaze click) does nothing and is typed as is", typed(),
          ["key 125 1", "key 36 1", "key 36 0", "key 125 0"])
    key(RCTRL, 1); key(RCTRL, 0)
    check("paused: a command still runs", lines(cmd_log), ["combo", "4", "paused"])
    # Your commands (run:NAME): a plain process here (FT_COMMANDS_NO_SYSTEMD), the list in OUT.
    relay.ft_commands.COMMANDS_PATH = f"{OUT}/commands.json"
    os.environ["FT_COMMANDS_NO_SYSTEMD"] = "1"
    relay.ft_commands.save([{"name": "note-it", "run": f"echo named >> {cmd_log}"}], aliases=False)
    use({"125+36": "gaze_left", "29": "run:note-it", "42+125+25": "pause_toggle"})
    key(RCTRL, 1); key(RCTRL, 0)
    for _ in range(40):
        if lines(cmd_log)[-1:] == ["named"]:
            break
        time.sleep(0.05)
    check("paused: your command (run:NAME) runs too, in the background", lines(cmd_log), ["combo", "4", "paused", "named"])
    typed()
    key(SHIFT, 1); key(META, 1); key(P, 1); key(P, 0); key(META, 0); key(SHIFT, 0)
    check("paused: Meta+Shift+P (pause_toggle) resumes", stub["pause"].paused, False)
    check("Meta+Shift+P isn't typed", [k for k in typed() if k.startswith("key 25 ")], [])
    key(META, 1); key(J, 1); key(J, 0); key(META, 0)
    check("resumed: Meta+J is a combination again", typed(), ["key 125 1"] + F24 + ["key 125 0"])

    # The game keys (game_pose_keys.py): only while a VR game runs, and then before key_bindings,
    # paused too. A game's first nudge starts from frametop.conf's trim.
    poses = relay.game_pose_keys.ft_game_poses
    poses.PATH, poses.GAME_APP = f"{OUT}/hand-game-poses.conf", f"{OUT}/game-app"
    with open(poses.GAME_APP, "w") as f:
        f.write("steam.app.1\tTest Game\n")
    open(f"{OUT}/{poses.IN_GAME}", "w").close()   # (the relay's flag, which the stub doesn't write)
    conf["HANDS_GAME_TILT"] = "10"
    use({"42+125+32": "desktopless_toggle"})
    key(META, 1); key(ALT, 1); key(W, 1); key(W, 0); key(ALT, 0); key(META, 0)
    check("no VR game: Meta+Alt+W nudges nothing", os.path.exists(poses.PATH), False)
    typed()
    pause("on")
    stub["pause"].game = True
    key(SHIFT, 1); key(META, 1); key(D, 1); key(D, 0); key(META, 0); key(SHIFT, 0)
    check("a VR game, paused: Meta+Shift+D turns the right hand's aim right (desktopless waits)", poses.load(),
          {"steam.app.1": {"name": "Test Game", "left": [10, 0, 0, 0, 0, 0], "right": [10, -2, 0, 0, 0, 0]}})
    check("... and D isn't typed", [k for k in typed() if k.startswith("key 32 ")], [])
    key(META, 1); key(ALT, 1); key(W, 1); key(W, 0); key(ALT, 0); key(META, 0)
    check("Meta+Alt+W tilts the left hand's aim down", poses.load()["steam.app.1"]["left"], [8, 0, 0, 0, 0, 0])
    typed()
    # release_keys, the way out of stuck keys (hazards.md), comes before the game keys: its own
    # combination, and one with more modifiers held (Alt may be the stuck one).
    use({"42+125+32": "desktopless_toggle", "125+17": "release_keys"})
    key(META, 1); key(ALT, 1); key(W, 1); key(W, 0); key(ALT, 0); key(META, 0)
    check("Meta+Alt+W with release_keys on Meta+W: released, not nudged", poses.load()["steam.app.1"]["left"],
          [8, 0, 0, 0, 0, 0])
    check("... the relay says release_keys", any("release_keys" in line for line in LOG[-6:]), True)
    # Meta+Alt+W bound to an action of its own: release_keys wouldn't fire on it, so the game key does.
    use({"42+125+32": "desktopless_toggle", "125+17": "release_keys", "56+125+17": "pause_toggle"})
    key(META, 1); key(ALT, 1); key(W, 1); key(W, 0); key(ALT, 0); key(META, 0)
    check("Meta+Alt+W bound to pause_toggle, release_keys on Meta+W: nudged", poses.load()["steam.app.1"]["left"],
          [6, 0, 0, 0, 0, 0])
    use({"42+125+32": "desktopless_toggle"})
    typed()
    stub["pause"].game = False
    pause("off")
    del conf["HANDS_GAME_TILT"]

    # Pointer mode: a click held into a pause comes up as it starts, then the pointer hides
    # (stand_down); the release that comes during the pause reaches no one.
    helper = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
    helper.bind(relay.HELPER)
    helper.settimeout(0.05)

    def clicks():
        """The helper's button commands and hides since the last call (not the claim pulse)."""
        got = []
        while True:
            try:
                m = helper.recv(256).decode()
            except socket.timeout:
                return got
            if m.startswith("hide") or (m.startswith("btn ") and not m.startswith("btn a ")):
                got.append(m)

    conf["POINTER"] = "1"
    use({})
    key(relay.BTN_LEFT, 1, ms_w)
    time.sleep(0.5)  # the claim pulse, 0.3 s after the pointer wakes
    check("pointer mode: a held left button reaches the helper", clicks(), ["btn trigger 1"])
    pause("on")
    check("pause with the left button held: it comes up, then the pointer hides", clicks(),
          ["btn trigger 0", "hide pause"])
    key(relay.BTN_LEFT, 0, ms_w)
    check("paused: its release reaches no one", clicks(), [])
    pause("off")
    key(relay.BTN_LEFT, 1, ms_w); key(relay.BTN_LEFT, 0, ms_w)
    check("resumed: a click goes to the helper again", clicks(), ["btn trigger 1", "btn trigger 0"])

    # a click pressed while paused went to the virtual mouse, and comes up there after
    # the resume, not on the helper.
    pause("on")
    clicks()
    emitted()
    key(relay.BTN_LEFT, 1, ms_w)
    pause("off")
    key(relay.BTN_LEFT, 0, ms_w)
    check("a click held through the resume comes up on the virtual mouse, not the helper",
          (emitted(), clicks(), typed()), ([("mouse", relay.BTN_LEFT, 1), ("mouse", relay.BTN_LEFT, 0)], [], []))
    # POINTER=0 with a click held lets go of it on the helper, and its release goes to
    # the virtual mouse (which never had it down: the kernel drops it).
    key(relay.BTN_LEFT, 1, ms_w)
    check("pointer mode: the click reaches the helper", clicks(), ["btn trigger 1"])
    conf["POINTER"] = "0"
    use({})
    check("POINTER=0 with the left button held: it comes up on the helper, then the pointer hides", clicks(),
          ["btn trigger 0", "hide pause"])
    key(relay.BTN_LEFT, 0, ms_w)
    check("...and its release goes to the virtual mouse only", (clicks(), emitted()), ([], [("mouse", relay.BTN_LEFT, 0)]))
    conf["POINTER"] = "1"
    use({})

    # Pointer mode: a click is the helper's alone. A side button mapped to "key" (Back on the
    # desktop) goes to the desktop too, and its release still does after a pause starts; paused,
    # clicks go to the virtual mouse only.
    check("pointer mode: a click doesn't reach the desktop", typed(), [])
    emitted()
    devices["buttons"] = {MOUSE_ID: {str(relay.BTN_SIDE): "key"}}
    use({})
    key(relay.BTN_SIDE, 1, ms_w)
    check("pointer mode: a side button mapped to key reaches the desktop", typed(), [f"key {relay.BTN_SIDE} 1"])
    check("...and the virtual mouse, not the helper", (emitted(), clicks()), ([("mouse", relay.BTN_SIDE, 1)], []))
    pause("on")
    clicks()
    key(relay.BTN_SIDE, 0, ms_w)
    check("paused: its release still reaches the desktop", typed(), [f"key {relay.BTN_SIDE} 0"])
    emitted()
    key(relay.BTN_SIDE, 1, ms_w); key(relay.BTN_SIDE, 0, ms_w); key(relay.BTN_LEFT, 1, ms_w); key(relay.BTN_LEFT, 0, ms_w)
    check("paused: clicks don't reach the desktop", typed(), [])
    check("paused: clicks go to the virtual mouse", emitted(),
          [("mouse", relay.BTN_SIDE, 1), ("mouse", relay.BTN_SIDE, 0), ("mouse", relay.BTN_LEFT, 1),
           ("mouse", relay.BTN_LEFT, 0)])
    pause("off")
    clicks()
    devices["roles"] = {MOUSE_ID: "passthrough"}
    use({})
    key(relay.BTN_LEFT, 1, ms_w); key(relay.BTN_LEFT, 0, ms_w); key(relay.BTN_SIDE, 1, ms_w); key(relay.BTN_SIDE, 0, ms_w)
    check("a pass-through mouse's clicks don't reach the desktop", typed(), [])
    check("...nor a virtual device or the helper", (emitted(), clicks()), ([], []))
    devices["roles"], devices["buttons"] = {}, {}
    conf["POINTER"] = "0"

    # Keyboard + 3D pointer ("combo") with its keys on its mouse node (one node for both, as a
    # keyboard with a mouse-key layer can be): key combinations work there. A plain 3D pointer's
    # keys and a key its button map has are left as they were.
    devices["roles"] = {MOUSE_ID: "combo"}
    use(None)
    emitted()
    menus = len(lines(steam_log))
    key(META, 1, ms_w); key(META, 0, ms_w)
    check("combo, keys on its mouse node: a Meta tap opens Steam's menu", len(lines(steam_log)), menus + 1)
    check("...and Meta still reaches the desktop, F24 first, and the virtual keyboard", (typed(), emitted()),
          (["key 125 1"] + F24 + ["key 125 0"], [("keyboard", META, 1), ("keyboard", META, 0)]))
    key(META, 1, ms_w); key(J, 1, ms_w); key(J, 0, ms_w); key(META, 0, ms_w)
    check("combo: Meta+J isn't typed, and Meta comes up on the desktop and the virtual keyboard",
          (typed(), emitted()), (["key 125 1"] + F24 + ["key 125 0"], [("keyboard", META, 1), ("keyboard", META, 0)]))
    conf["POINTER"] = "1"  # as a combo device is used: its mouse node drives the 3D pointer
    use(None)
    key(META, 1, ms_w); key(META, 0, ms_w)
    check("combo, pointer mode: a Meta tap opens Steam's menu", len(lines(steam_log)), menus + 2)
    check("...and Meta reaches the desktop and the virtual keyboard", (typed(), emitted()),
          (["key 125 1"] + F24 + ["key 125 0"], [("keyboard", META, 1), ("keyboard", META, 0)]))
    conf["POINTER"] = "0"
    key(META, 1, ms_w); key(J, 1, ms_w)
    devices["buttons"] = {MOUSE_ID: {str(J): "none"}}
    use(None)  # J mapped while Meta+J is held
    key(J, 0, ms_w); key(META, 0, ms_w)
    emitted()
    key(META, 1, ms_w); key(META, 0, ms_w)
    check("combo: a key mapped while held in a combination still lets the next Meta tap work",
          len(lines(steam_log)), menus + 3)
    typed(), emitted()
    devices["buttons"] = {MOUSE_ID: {str(META): "none"}}
    use(None)
    key(META, 1, ms_w); key(META, 0, ms_w)
    check("combo: a key its button map has keeps its map (none: no tap, nothing sent)",
          (len(lines(steam_log)), typed(), emitted()), (menus + 3, [], []))
    devices["roles"], devices["buttons"] = {}, {}
    use(None)
    emitted()
    key(META, 1, ms_w); key(META, 0, ms_w)
    check("a plain 3D pointer's Meta tap does nothing (it's typed)", (len(lines(steam_log)), emitted()),
          (menus + 3, [("keyboard", META, 1), ("keyboard", META, 0)]))
    typed()

    # A 3D pointer device with keys (a keyboard that has a mouse node): its keys go where typing goes,
    # and nowhere else. gamescope reads the virtual keyboard, so with typing on the desktop or a remote
    # display they went into its focused app as well.
    SPACE = 57

    def typing_goes(where):
        to_relay(f"keyboard {where}")
        time.sleep(0.05)

    for mode in ("0", "1"):
        conf["POINTER"] = mode
        use(None)
        for where in ("desktop 1 0 1 0", "desktop 1 0 1 1"):
            typing_goes(where)
            typed(), emitted()
            key(SPACE, 1, ms_w); send(ms_w, relay.EV_KEY, SPACE, 2); key(SPACE, 0, ms_w)
            check(f"POINTER={mode}, typing goes to '{where}': a pointer device's key goes there"
                  + (" alone" if mode == "1" else ", and on the virtual keyboard (a 2D mouse's clicks aren't seen)"),
                  (typed(), emitted()), (["key 57 1", "key 57 0"], [] if mode == "1" else
                                         [("keyboard", SPACE, 1), ("keyboard", SPACE, 2), ("keyboard", SPACE, 0)]))
        typing_goes("steam")
        typed(), emitted()
        key(SPACE, 1, ms_w); key(SPACE, 0, ms_w)
        check(f"POINTER={mode}, typing goes to Steam: it goes on the virtual keyboard",
              emitted(), [("keyboard", SPACE, 1), ("keyboard", SPACE, 0)])
    typing_goes("desktop 1 0 1 1")
    typed(), emitted()
    for code in sorted(relay.MEDIA_CODES):
        key(code, 1, ms_w); key(code, 0, ms_w)
        check(f"a pointer device's media key {code} while typing is on a remote display: Steam's side hears it too",
              ([t for t in typed() if t.startswith("key ")], emitted()), ([f"key {code} 1", f"key {code} 0"],
               [("keyboard", code, 1), ("keyboard", code, 0)]))
    key(A, 1, ms_w)
    typing_goes("steam")
    key(A, 0, ms_w)
    check("typing moves to Steam with its key down: it comes up on the desktop, where it went down",
          ([t for t in typed() if t.startswith("key ")], emitted()), (["key 30 1", "key 30 0"], []))
    key(A, 1, ms_w)
    typing_goes("desktop 1 0 1 1")
    key(A, 0, ms_w)
    check("...and to the desktop with one down: it comes up on the virtual keyboard",
          emitted(), [("keyboard", A, 1), ("keyboard", A, 0)])
    typed()
    key(A, 1, ms_w)
    devices["buttons"] = {MOUSE_ID: {str(A): "recenter"}}
    use(None)  # mapped to an action while it's held
    key(A, 0, ms_w)
    check("mapped to an action while down on the desktop: it still comes up there",
          ([t for t in typed() if t.startswith("key ")], emitted()), (["key 30 0"], []))
    devices["buttons"] = {}
    use(None)
    key(A, 1, ms_w)
    conf["POINTER"] = "0"
    use(None)  # the 3D mouse switched off while it's held
    key(A, 0, ms_w)
    check("POINTER=0 while a key is down on the desktop alone: it comes up there, and nowhere else",
          ([t for t in typed() if t.startswith("key ")], emitted()), (["key 30 0"], []))
    conf["POINTER"] = "1"
    devices["roles"] = {MOUSE_ID: "combo"}
    use(None)
    key(META, 1, ms_w); key(J, 1, ms_w); key(J, 0, ms_w); key(META, 0, ms_w)
    typing_goes("steam")
    typed(), emitted()
    key(META, 1, ms_w); key(META, 0, ms_w)
    check("a combination took Meta's release on the desktop: the next, for Steam, comes up on the virtual keyboard",
          emitted(), [("keyboard", META, 1), ("keyboard", META, 0)])
    typing_goes("desktop 1 0 1 0")
    typed(), emitted()
    key(relay.BTN_SIDE, 1, ms_w); key(relay.BTN_SIDE, 0, ms_w)
    check("typing on the desktop doesn't change its mouse buttons", [e for e in emitted() if e[0] == "keyboard"], [])
    typing_goes("steam")
    devices["roles"] = {}
    conf["POINTER"] = "0"
    use(None)
    typed(), emitted(), clicks()

    # "keys:CODES" taps a key combination where typing goes, from a controller button or a key
    # combination: all down in order, then up, on the press; the release sends nothing.
    check("keys: specs", [relay.keys_codes(a) for a in ("keys:125+32", "keys:", "keys:115", "keys:256",
                                                        "keys:1+2+3+4+5+6+7", "keys:a", "keys:１", "run:x", "keys:116",
                                                        "keys:" + "9" * 5000)],
          [[125, 32], None, None, None, None, None, None, None, None, None])
    devices["controller"] = {"right/b": "keys:125+32"}
    use({"29+56+32": "keys:125+32", "29+56+33": "keys:115", "29+56+20": "keys:29+20"})
    to_relay("keyboard desktop")
    emitted()
    to_relay("vrbtn right/b 1")
    time.sleep(0.1)
    meta_d = ["key 125 1", "key 32 1", "key 32 0", "key 125 0"]
    check("keys: on a controller button: Meta+D tapped on the desktop", (typed(), emitted()), (meta_d, []))
    to_relay("vrbtn right/b 0")
    time.sleep(0.1)
    check("...and its release sends nothing more", (typed(), emitted()), ([], []))
    to_relay("keyboard steam")
    key(CTRL, 1); key(ALT, 1); key(D, 1); key(D, 0); key(ALT, 0); key(CTRL, 0)
    check("keys: on a key combination, typing going to Steam: tapped on the virtual keyboard", emitted(),
          [("keyboard", META, 1), ("keyboard", D, 1), ("keyboard", D, 0), ("keyboard", META, 0)])
    typed()
    to_relay("keyboard desktop")
    key(CTRL, 1); key(ALT, 1); key(D, 1); key(D, 0); key(ALT, 0); key(CTRL, 0)
    check("keys: on a key combination on the desktop: its held modifiers come up for the tap, and stay up "
          "(put down again, each would be let go as a tap of its own: Alt's opens a menu)", typed(),
          ["key 29 1", "key 56 1", "key 29 0", "key 56 0"] + meta_d)
    T = 20
    key(CTRL, 1); key(ALT, 1); key(T, 1); key(T, 0); key(ALT, 0); key(CTRL, 0)
    check("...one the action has too stays down: Ctrl+T, Ctrl held throughout", typed(),
          ["key 29 1", "key 56 1", "key 56 0", "key 20 1", "key 20 0", "key 29 0"])
    key(CTRL, 1); key(ALT, 1); key(D, 1); key(D, 0); typed()
    key(A, 1); key(A, 0); key(ALT, 0); key(CTRL, 0)
    check("...still held, then a key that's typed: the desktop gets them back first, and their releases",
          typed(), ["key 29 1", "key 56 1", f"key {A} 1", f"key {A} 0", "key 56 0", "key 29 0"])
    key(CTRL, 1); key(ALT, 1); key(D, 1); key(D, 0); key(T, 1); key(T, 0); typed()
    key(A, 1); key(A, 0); key(ALT, 0); key(CTRL, 0)
    check("...a second tap that has one of them (Ctrl+T) in between: both still come back for the key",
          typed(), ["key 29 1", "key 56 1", f"key {A} 1", f"key {A} 0", "key 56 0", "key 29 0"])
    key(CTRL, 1); key(RCTRL, 1); key(ALT, 1); key(D, 1); key(D, 0); key(ALT, 0); key(RCTRL, 0); typed()
    HELD[kb_r].discard(CTRL)  # the keyboard lets go of Left Ctrl, and its release never comes
    time.sleep(1.2)  # the relay's once-a-second check (reconcile_desktop_keys)
    key(A, 1); key(A, 0)
    check("...one whose release never comes is forgotten: the next key is typed without it", typed(),
          [f"key {A} 1", f"key {A} 0"])
    key(CTRL, 1, ms_w); typed(), emitted()
    to_relay("vrbtn right/b 1"); to_relay("vrbtn right/b 0")
    time.sleep(0.1)
    check("a mouse's Ctrl held, the controller's keys: action: Ctrl comes up for the tap", typed(), ["key 29 0"] + meta_d)
    key(CTRL, 0, ms_w); typed(), emitted()
    key(A, 1); key(A, 0)
    check("...and once the mouse lets go of it, the next key is typed without it", typed(), [f"key {A} 1", f"key {A} 0"])
    key(CTRL, 1); key(ALT, 1); key(F, 1); key(F, 0); key(ALT, 0); key(CTRL, 0)
    check("a volume key in keys: makes it no action: the combination is typed", typed(),
          ["key 29 1", "key 56 1", "key 33 1", "key 33 0", "key 56 0", "key 29 0"])
    # A pointer helper that stopped with a button held can't say it was let go: its next hello does.
    devices["controller"] = {"right/b": "dictate_hold"}
    use({})
    dictation()
    to_relay("vrbtn right/b 1")
    time.sleep(0.1)
    check("a controller button held: dictation", dictation(), ["start right"])
    to_relay("vrhello"); to_relay("vrhello")
    time.sleep(0.1)
    check("...its helper started again: let go, once", dictation(), ["stop right"])
    to_relay("keyboard steam")
    devices["controller"] = {}
    typed()

    use(None)  # the defaults: Meta+Alt+Tab and Meta+Alt+Shift+Tab spin the panels (ft-screens)
    key(META, 1); key(ALT, 1); key(TAB, 1); key(TAB, 0); key(ALT, 0); key(META, 0)
    got = typed()
    check("Meta+Alt+Tab (default): spin next", [m for m in got if m.startswith("spin")], ["spin next"])
    check("Meta+Alt+Tab: Tab isn't typed", [m for m in got if m.startswith("key 15 ")], [])
    key(META, 1); key(ALT, 1); key(SHIFT, 1); key(TAB, 1); key(TAB, 0); key(SHIFT, 0); key(ALT, 0); key(META, 0)
    check("Meta+Alt+Shift+Tab (default): spin prev", [m for m in typed() if m.startswith("spin")], ["spin prev"])
    pause("on")
    key(META, 1); key(ALT, 1); key(TAB, 1); key(TAB, 0); key(ALT, 0); key(META, 0)
    check("paused: Meta+Alt+Tab doesn't spin", [m for m in typed() if m.startswith("spin")], [])
    pause("off")
    check("spinning works without pointer mode", (relay.needs_pointer("spin_next"), relay.needs_pointer("spin_prev")),
          (False, False))
    check("carry_toggle goes to ft-screens", (relay.needs_pointer("carry_toggle"), relay.SCREENS_ACTIONS["carry_toggle"]),
          (False, b"carry toggle"))

    # Meta+Space (a default): frunner's search opens or closes, told it came from a keyboard.
    SPACE = 57
    key(META, 1); key(SPACE, 1); key(SPACE, 0); key(META, 0)
    check("Meta+Space (default): frunner toggles", frunner_got(), ["toggle keyboard"])
    check("...Space isn't typed, and the desktop gets F24 and Meta's release first", typed(),
          ["key 125 1"] + F24 + ["key 125 0"])
    pause("on")
    key(META, 1); key(SPACE, 1); key(SPACE, 0); key(META, 0)
    check("paused: Meta+Space doesn't open frunner", frunner_got(), [])
    pause("off")
    typed()
    check("frunner works without pointer mode", relay.needs_pointer("frunner"), False)
    # os_menu (DEE-172; no default): frunner opens with Frametop's own actions listed, its OS menu.
    use({"42+125+57": "os_menu"})
    key(META, 1); key(SHIFT, 1); key(SPACE, 1); key(SPACE, 0); key(SHIFT, 0); key(META, 0)
    check("os_menu bound to Meta+Shift+Space: frunner toggles as the OS menu", frunner_got(), ["toggle keyboard actions"])
    use(None)
    check("os_menu works without pointer mode, has no default, and isn't paused-safe",
          (relay.known_action("os_menu"), relay.needs_pointer("os_menu"), "os_menu" in relay.DEFAULT_KEY_BINDINGS.values(),
           relay.works_paused("os_menu")), (True, False, False, False))
    check("every menu action is an action that works without pointer mode",
          [a for a in sys.modules["ft_input_actions"].MENU_ACTION_NAMES if not relay.known_action(a) or relay.needs_pointer(a)], [])

    # The dashboard tiling keys (defaults): Meta+Shift+Left goes to ft-screens as "tile left" only
    # while it says an anchored app's tile has the focus ("tilefocus 1", renewed every 2 s);
    # otherwise (a screen's or a remote display's tile too: those are dragged, "tilefocus 2"), and
    # once that lapses, it's the desktop's. Meta+Alt+Up/Down nudge any tile, a display's too. Meta+arrows alone move the app's tile too, unless the rules bind
    # them: on the desktop they'd quick-tile the window, which halves it. Meta+/ lists the key
    # combinations in frunner.
    LEFT, RIGHT, SLASH = 105, 106, 53
    to_relay("keyboard desktop")
    time.sleep(0.05)
    typed()

    def meta(*codes):
        for c in (META, *codes):
            key(c, 1)
        for c in reversed((META, *codes)):
            key(c, 0)
        return typed()

    got = meta(SHIFT, LEFT)
    check("Meta+Shift+Left, no tile focused: the desktop gets Left", ([m for m in got if m.startswith("tile ")],
                                                                      f"key {LEFT} 1" in got), ([], True))
    to_relay("tilefocus 1")
    time.sleep(0.05)
    got = meta(SHIFT, LEFT)
    check("Meta+Shift+Left, a tile focused: ft-screens moves it, the desktop doesn't get Left",
          ([m for m in got if m.startswith("tile ")], f"key {LEFT} 1" in got), (["tile left"], False))
    UP, DOWN = 103, 108
    got = [meta(c) for c in (LEFT, RIGHT, UP, DOWN)]
    check("Meta+arrows alone, a tile focused: ft-screens moves it, the desktop gets no arrow",
          ([m for g in got for m in g if m.startswith("tile ")],
           [c for c, g in zip((LEFT, RIGHT, UP, DOWN), got) if f"key {c} 1" in g]),
          (["tile left", "tile right", "tile up", "tile down"], []))
    check("Meta+Ctrl+Right: wider", [m for m in meta(CTRL, RIGHT) if m.startswith("tile ")], ["tile wider"])
    check("Meta+Alt+Up/Down: nudged", [m for c in (UP, DOWN) for m in meta(ALT, c) if m.startswith("tile ")],
          ["tile nudgeup", "tile nudgedown"])
    # A screen's or a remote display's tile ("tilefocus 2"): it's dragged, but nudged by the keys.
    to_relay("tilefocus 2")
    time.sleep(0.05)
    got = [meta(SHIFT, LEFT), meta(LEFT), meta(ALT, UP)]
    check("tilefocus 2: only the nudge is ft-screens', the moves the desktop's",
          ([m for g in got for m in g if m.startswith("tile ")], [f"key {LEFT} 1" in g for g in got[:2]]),
          (["tile nudgeup"], [True, True]))
    to_relay("tilefocus 0")
    time.sleep(0.05)
    check("tilefocus 0: Meta+Shift+Left is the desktop's again", [m for m in meta(SHIFT, LEFT) if m.startswith("tile ")], [])
    check("tilefocus 0: Meta+Alt+Up too", [m for m in meta(ALT, UP) if m.startswith("tile ")], [])
    lapse, relay.TILE_FOCUS_LAPSE = relay.TILE_FOCUS_LAPSE, 0.2
    to_relay("tilefocus 1")
    time.sleep(0.35)
    check("tilefocus lapses without renewal", [m for m in meta(SHIFT, LEFT) if m.startswith("tile ")], [])
    relay.TILE_FOCUS_LAPSE = lapse
    got = meta(LEFT)
    check("no tile focused: Meta+Left is the desktop's (KWin's snap, or a PC's)",
          ([m for m in got if m.startswith("tile ")], f"key {LEFT} 1" in got), ([], True))
    use({**relay.DEFAULT_KEY_BINDINGS, "125+105": "key"})
    to_relay("tilefocus 1")
    time.sleep(0.05)
    got = meta(LEFT)
    check("Meta+Left bound in the rules (pass through), a tile focused: the rules' own",
          ([m for m in got if m.startswith("tile ")], f"key {LEFT} 1" in got), ([], True))
    use(None)
    # An app that keeps its own Super shortcuts has the keyboard ("appkeys 1", from ft-floatd, renewed
    # every second): every Meta combination is typed there, and so is Meta's tap. Not what has no Meta,
    # and never the way out of stuck keys. Off, or once it lapses, they're Frametop's again.
    use({**relay.DEFAULT_KEY_BINDINGS, "125+57": "frunner", "125": "frunner"})
    ALT_KEY, ESC = 56, 1
    to_relay("keyboard desktop")
    to_relay("appkeys 1")
    to_relay("tilefocus 1")
    time.sleep(0.05)
    typed()  # (its pill)
    got = [meta(SPACE), meta(SHIFT, LEFT), meta()]
    check("an app with its own shortcuts: Meta+Space, the tiling keys and Meta's tap are typed there",
          (frunner_got(), [m for g in got for m in g if m.startswith("tile ")],
           got[0], f"key {LEFT} 1" in got[1], got[2]),
          ([], [], ["key 125 1", f"key {SPACE} 1", f"key {SPACE} 0", "key 125 0"], True, ["key 125 1", "key 125 0"]))
    to_relay("tilefocus 0")
    for c in (META, CTRL, ALT_KEY, SHIFT):
        key(c, 1)
    check("...but not the way out of stuck keys", RELAYS[0].combo_for(ESC)[1], "release_keys")
    for c in (SHIFT, ALT_KEY, CTRL, META):
        key(c, 0)
    to_relay("keyboard desktop 1 0 1 1")
    time.sleep(0.05)
    check("...nor on a PC that has the typing", RELAYS[0].app_keys(time.monotonic()), False)
    to_relay("keyboard steam")
    time.sleep(0.05)
    check("...nor while typing goes to Steam", RELAYS[0].app_keys(time.monotonic()), False)
    to_relay("keyboard desktop")
    to_relay("appkeys 0")
    time.sleep(0.05)
    typed()
    meta(SPACE)
    check("appkeys 0: Meta+Space is frunner's again", frunner_got(), ["toggle keyboard"])
    lapse, relay.app_shortcuts.LAPSE = relay.app_shortcuts.LAPSE, 0.2
    to_relay("appkeys 1")
    time.sleep(0.35)
    typed()
    meta(SPACE)
    check("appkeys lapses without renewal", frunner_got(), ["toggle keyboard"])
    relay.app_shortcuts.LAPSE = lapse
    app_shortcut_tests(meta, use)
    use(None)
    typed()
    # A PC's app window's tile (3: it never gets the shortcuts): the tiling keys are ft-screens'.
    to_relay("keyboard desktop 1 0 1 3")
    to_relay("tilefocus 1")
    time.sleep(0.05)
    got = [meta(SHIFT, LEFT), meta(LEFT)]
    check("a PC's app window has the typing, its tile focused: Meta+Shift+Left and Meta+Left move the tile",
          ([m for g in got for m in g if m.startswith("tile ")], [f"key {LEFT} 1" in g for g in got]),
          (["tile left", "tile left"], [False, False]))
    to_relay("keyboard desktop 1 0 1 0")
    to_relay("tilefocus 0")
    time.sleep(0.05)
    meta(SLASH)
    check("Meta+/ (default): frunner lists the key combinations", frunner_got(), ["toggle keyboard keys"])
    check("the tiling actions and keys_list work without pointer mode",
          [a for a in (*relay.TILE_ACTIONS, "keys_list") if not relay.known_action(a) or relay.needs_pointer(a)], [])

    # Meta+W (default) closes the app typing goes to: Alt+F4 tapped there, and W isn't typed.
    W_KEY, F4 = 17, 62
    to_relay("keyboard desktop")  # (ft-screens renews it; the checks above took a while)
    time.sleep(0.05)
    typed()
    got = meta(W_KEY)
    check("Meta+W (default): Alt+F4 tapped on the desktop, W not typed",
          ([m for m in got if m.split()[:2] in (["key", str(ALT)], ["key", str(F4)])], f"key {W_KEY} 1" in got),
          ([f"key {ALT} 1", f"key {F4} 1", f"key {F4} 0", f"key {ALT} 0"], False))
    check("close_app works without pointer mode, and not while paused",
          (relay.known_action("close_app"), relay.needs_pointer("close_app"), relay.works_paused("close_app")),
          (True, False, False))

    remote_shortcut_tests(meta, use)
    to_relay("keyboard steam 1 0 1 1")
    time.sleep(0.05)
    meta(SPACE)
    check("typing to Steam: the word means nothing, Meta+Space is frunner's", frunner_got(), ["toggle keyboard"])
    to_relay("keyboard desktop")
    time.sleep(0.05)
    typed()
    to_relay("keyboard steam")
    time.sleep(0.05)
    typed()

    # Meta+Shift+H (a default): ft-screens hides or shows the screens. Hidden, they give typing to
    # Steam and the keyboards aren't grabbed, but the relay still reads them, so a second press
    # brings the screens back; a repeat isn't one.
    H = 35
    logged = len(LOG)
    to_relay("keyboard desktop")
    key(META, 1); key(SHIFT, 1); key(H, 1); key(H, 2); key(H, 0); key(SHIFT, 0); key(META, 0)
    got = typed()
    check("Meta+Shift+H (default): the screens toggle once", [m for m in got if m == "toggle"], ["toggle"])
    check("...H isn't typed", [m for m in got if m.startswith(f"key {H} ")], [])
    to_relay("keyboard steam")
    key(META, 1); key(SHIFT, 1); key(H, 1); key(H, 0); key(SHIFT, 0); key(META, 0)
    check("Meta+Shift+H again, typing going to Steam: they toggle back", [m for m in typed() if m == "toggle"],
          ["toggle"])
    check("...and the relay did nothing else", [m for m in LOG[logged:] if m.startswith("key combination")],
          ["key combination 42+125+35: screens_toggle"] * 2)
    # Meta+Shift held, H twice (DEE-325, DEE-326): the desktop gets Meta and Shift, then Meta's
    # release, with no F24 (Shift held already keeps Meta's release from opening the launcher,
    # and a terminal typed Shift+F24), and nothing more for the second H: no Meta down again.
    typed()
    to_relay("keyboard desktop")
    key(META, 1); key(SHIFT, 1); key(H, 1); key(H, 0)
    check("Meta+Shift+H: Meta up on the desktop, no F24", typed(),
          ["key 125 1", "key 42 1", "key 125 0", "toggle"])
    to_relay("keyboard steam")
    key(H, 1); key(H, 0)
    check("...H again, Meta+Shift still held: the toggle alone", typed(), ["toggle"])
    key(H, 1); key(H, 0)
    check("...and a third time", typed(), ["toggle"])
    key(SHIFT, 0); key(META, 0)
    check("...letting go: Shift comes up, Meta's real release is dropped", typed(), ["key 42 0"])
    to_relay("keyboard desktop")
    key(META, 1); key(SHIFT, 1); key(H, 1); key(H, 0); key(SHIFT, 0)
    key(30, 1); key(30, 0); key(META, 0)  # A, no combination
    check("Meta+Shift+H, Shift let go, then A: Meta back first, and Meta+A typed", typed(),
          ["key 125 1", "key 42 1", "key 125 0", "toggle", "key 42 0", "key 125 1", "key 30 1", "key 30 0",
           "key 125 0"])
    pause("on")
    key(META, 1); key(SHIFT, 1); key(H, 1); key(H, 0); key(SHIFT, 0); key(META, 0)
    check("paused: Meta+Shift+H doesn't toggle", [m for m in typed() if m == "toggle"], [])
    pause("off")
    typed()
    check("screens_toggle works without pointer mode", relay.needs_pointer("screens_toggle"), False)
    use({"42+125+33": "float_toggle"})
    key(META, 1); key(SHIFT, 1); key(H, 1); key(H, 0); key(SHIFT, 0); key(META, 0)
    check("a key_bindings list of its own without it: Meta+Shift+H is typed",
          [m for m in typed() if m == "toggle" or m.startswith(f"key {H} ")], [f"key {H} 1", f"key {H} 0"])
    use(None)

    # Ctrl+Alt+Shift+Esc (a default): ft-screens lets go of every key, for a modifier stuck in KWin.
    # The relay reads it with the screens hidden too, with more modifiers held (a stuck
    # one), and paused; Esc isn't typed, and nothing else happens.
    ESC = 1
    to_relay("keyboard desktop")
    logged = len(LOG)
    key(CTRL, 1); key(ALT, 1); key(SHIFT, 1); key(ESC, 1); key(ESC, 2); key(ESC, 0)
    key(SHIFT, 0); key(ALT, 0); key(CTRL, 0)
    got = typed()
    check("Ctrl+Alt+Shift+Esc (default): ft-screens releases every key, once",
          [m for m in got if m == "keys release"], ["keys release"])
    check("...Esc isn't typed", [m for m in got if m.startswith(f"key {ESC} ")], [])
    check("...the modifiers still are, down and up",
          [m for m in got if m.startswith(("key 29 ", "key 56 ", "key 42 "))],
          ["key 29 1", "key 56 1", "key 42 1", "key 42 0", "key 56 0", "key 29 0"])
    check("...the relay logs it", [m for m in LOG[logged:] if "release" in m],
          ["release_keys: every key let go", "key combination 29+42+56+1: release_keys"])
    key(META, 1); key(CTRL, 1); key(ALT, 1); key(SHIFT, 1); key(ESC, 1); key(ESC, 0)
    key(SHIFT, 0); key(ALT, 0); key(CTRL, 0); key(META, 0)
    got = typed()
    check("with Meta held as well: it still fires", [m for m in got if m == "keys release"], ["keys release"])
    check("...and Esc still isn't typed", [m for m in got if m.startswith(f"key {ESC} ")], [])
    to_relay("keyboard steam")
    key(CTRL, 1); key(ALT, 1); key(SHIFT, 1); key(ESC, 1); key(ESC, 0); key(SHIFT, 0); key(ALT, 0); key(CTRL, 0)
    check("typing going to Steam (the screens hidden): it fires", [m for m in typed() if m == "keys release"],
          ["keys release"])
    pause("on")
    key(CTRL, 1); key(ALT, 1); key(SHIFT, 1); key(ESC, 1); key(ESC, 0); key(SHIFT, 0); key(ALT, 0); key(CTRL, 0)
    check("paused: it fires", [m for m in typed() if m == "keys release"], ["keys release"])
    pause("off")
    typed()
    to_relay("keyboard desktop")
    key(CTRL, 1); key(SHIFT, 1); key(ESC, 1); key(ESC, 0); key(SHIFT, 0); key(CTRL, 0)
    got = typed()
    check("Ctrl+Shift+Esc (fewer modifiers) is typed, not a release",
          ([m for m in got if m == "keys release"], [m for m in got if m.startswith(f"key {ESC} ")]),
          ([], [f"key {ESC} 1", f"key {ESC} 0"]))
    check("release_keys: no pointer mode needed, works paused, a known action",
          (relay.needs_pointer("release_keys"), relay.works_paused("release_keys"), relay.known_action("release_keys")),
          (False, True, True))
    use({"42+125+33": "float_toggle"})
    key(CTRL, 1); key(ALT, 1); key(SHIFT, 1); key(ESC, 1); key(ESC, 0); key(SHIFT, 0); key(ALT, 0); key(CTRL, 0)
    check("a key_bindings list of its own without it: Ctrl+Alt+Shift+Esc is typed",
          [m for m in typed() if m == "keys release" or m.startswith(f"key {ESC} ")], [f"key {ESC} 1", f"key {ESC} 0"])
    use({"29+x+1": "release_keys"})  # a hand-edited combination with a part that isn't a key code
    key(CTRL, 1); key(ESC, 1); key(ESC, 0); key(CTRL, 0)
    check("a combination with a part that isn't a key code never matches: Ctrl+Esc is typed",
          [m for m in typed() if m == "keys release" or m.startswith(f"key {ESC} ")], [f"key {ESC} 1", f"key {ESC} 0"])
    use(None)
    key(META, 1); key(SPACE, 1); key(META, 0)
    HELD[kb_r].discard(SPACE)  # Space gone with its keyboard, its release never read
    frunner_got(); typed()
    menus = len(lines(steam_log))
    key(META, 1); key(META, 0)
    check("a combination left down keeps Meta taps from working", len(lines(steam_log)), menus)
    key(CTRL, 1); key(ALT, 1); key(SHIFT, 1); key(ESC, 1); key(ESC, 0); key(SHIFT, 0); key(ALT, 0); key(CTRL, 0)
    key(META, 1); key(META, 0)
    check("...until Ctrl+Alt+Shift+Esc forgets it", len(lines(steam_log)), menus + 1)
    typed()
    use({"29+56+22": "release_keys"})  # Ctrl+Alt+U, one of the user's own
    key(CTRL, 1); key(ALT, 1); key(META, 1); key(22, 1); key(22, 0); key(META, 0); key(ALT, 0); key(CTRL, 0)
    check("a binding of the user's own: it fires with Meta held as well",
          [m for m in typed() if m == "keys release" or m.startswith("key 22 ")], ["keys release"])
    use(None)
    with tempfile.NamedTemporaryFile("w", suffix=".json") as old:
        json.dump({"buttons": {"mouse": {"275": "spotwatch"}}, "controller_buttons": {"left/view": "spotwatch"},
                   "key_bindings": {"125+57": "spotwatch", "125": "steam_menu"}}, old)
        old.flush()
        r = real_read_rules(old.name)
    check("a rules file from before the rename: spotwatch means frunner",
          (r["buttons"], r["controller_buttons"], r["key_bindings"]),
          ({"mouse": {"275": "frunner"}}, {"left/view": "frunner"}, {"125+57": "frunner", "125": "steam_menu"}))

    # Dictation: Right Ctrl alone (the default with Frametop Voice installed) starts and stops it.
    use({"97": "dictate"})
    dictation()
    key(RCTRL, 1); key(RCTRL, 0)
    check("Right Ctrl tap (dictate): Frametop Voice toggles", dictation(), ["toggle keyboard"])
    check("...and the desktop gets F24 before Ctrl's release", typed(), ["key 97 1"] + F24 + ["key 97 0"])
    key(CTRL, 1); key(CTRL, 0)
    check("a Left Ctrl tap isn't Right Ctrl's", dictation(), [])
    key(SHIFT, 1); key(RCTRL, 1); key(RCTRL, 0); key(SHIFT, 0)
    check("Shift held, then a Right Ctrl tap: not dictation", dictation(), [])
    key(RCTRL, 1); key(SHIFT, 1); key(SHIFT, 0); key(RCTRL, 0)
    check("Right Ctrl held, Shift pressed and released: not dictation", dictation(), [])
    key(RCTRL, 1); key(C, 1); key(C, 0); key(RCTRL, 0)
    check("Right Ctrl+C: not dictation", dictation(), [])
    key(RCTRL, 1); key(relay.BTN_LEFT, 1, ms_w); key(relay.BTN_LEFT, 0, ms_w); key(RCTRL, 0)
    check("Right Ctrl+click: not dictation", dictation(), [])
    use({"29": "dictate"})
    key(CTRL, 1); key(CTRL, 0); key(RCTRL, 1); key(RCTRL, 0)
    check("a Ctrl tap bound by its left code: either side", dictation(), ["toggle keyboard", "toggle keyboard"])
    use({"97": "dictate_hold"})
    key(RCTRL, 1)
    check("Right Ctrl bound to dictate_hold: starts on the press", dictation(), ["start keyboard"])
    key(RCTRL, 0)
    check("...and stops on the release", dictation(), ["stop keyboard"])
    key(CTRL, 1); key(CTRL, 0)
    check("...Left Ctrl doesn't", dictation(), [])
    key(RCTRL, 1); key(F, 1)
    check("Right Ctrl+F while held: a shortcut, so that dictation is cancelled quietly", dictation(),
          ["start keyboard", "cancel keyboard quiet"])
    key(F, 0); key(RCTRL, 0)
    check("...and its release does nothing more", dictation(), [])
    key(SHIFT, 1); key(RCTRL, 1); key(RCTRL, 0); key(SHIFT, 0)
    check("Right Ctrl with Shift held: not on its own, no dictation", dictation(), [])
    use({"29+42+33": "dictate_hold"})
    key(CTRL, 1); key(SHIFT, 1); key(F, 1)
    check("Ctrl+Shift+F held (dictate_hold): starts", dictation(), ["start keyboard"])
    key(F, 0); key(SHIFT, 0); key(CTRL, 0)
    check("...and its release stops", dictation(), ["stop keyboard"])
    use({"97": "dictate"})
    pause("on")
    key(RCTRL, 1); key(RCTRL, 0)
    check("paused: dictation still toggles", dictation(), ["toggle keyboard"])
    pause("off")
    check("dictation works without pointer mode",
          (relay.needs_pointer("dictate"), relay.needs_pointer("dictate_hold")), (False, False))
    unit = os.path.join(OUT, "frametop-voice.service")
    relay.VOICE_UNIT = unit
    check("defaults without Frametop Voice: no dictation key", "97" in relay.default_key_bindings(), False)
    open(unit, "w").close()
    check("defaults with Frametop Voice installed: Right Ctrl tap", relay.default_key_bindings().get("97"), "dictate")

    # Typing dictation's text: on the virtual keyboard while typing goes to Steam, to the desktop
    # while it goes there; held back while a modifier is held.
    use({})
    typed(), emitted()
    to_relay("type Hi, you!")
    time.sleep(0.3)
    check("type: to the virtual keyboard while typing goes to Steam", emitted(),
          [("keyboard", c, v) for c, v in keys_for("Hi, you!")])
    check("...and not to the desktop", typed(), [])
    to_relay("type caf\u00e9\tok")
    time.sleep(0.3)
    check("type: what a US layout can't type is dropped", emitted(), [("keyboard", c, v) for c, v in keys_for("cafok")])
    key(CTRL, 1)
    to_relay("type ab")
    time.sleep(0.3)
    check("type: waits while Ctrl is held", emitted(), [])
    key(CTRL, 0)
    time.sleep(0.3)
    check("...and types once it's released", emitted(), [("keyboard", c, v) for c, v in keys_for("ab")])
    typed()
    to_relay("keyboard desktop")
    to_relay("type Ok.")
    time.sleep(0.3)
    check("type: to the desktop while typing goes there", typed(), [f"key {c} {v}" for c, v in keys_for("Ok.")])
    check("...and not to the virtual keyboard", emitted(), [])

    use({"97": "dictate_hold"})
    dictation()
    key(RCTRL, 1)
    to_relay("type ok")
    time.sleep(0.3)
    check("held to talk: text reaches the desktop while Right Ctrl is held, without it",
          typed(), [f"key {c} {v}" for c, v in keys_for("ok")])
    key(RCTRL, 2); key(RCTRL, 0)
    check("...nor its repeats or release", typed(), [])
    check("...and dictation ran from press to release", dictation(), ["start keyboard", "stop keyboard"])
    key(RCTRL, 1); key(C, 1); key(C, 0); key(RCTRL, 0)
    check("held to talk, then C: the desktop gets Right Ctrl before C (a shortcut after all)", typed(),
          ["key 97 1", f"key {C} 1", f"key {C} 0", "key 97 0"])
    check("...and that dictation is cancelled quietly", dictation(), ["start keyboard", "cancel keyboard quiet"])
    key(RCTRL, 1); key(SHIFT, 1)
    check("held to talk, then Shift: cancelled, and the desktop gets both", (dictation(), typed()),
          (["start keyboard", "cancel keyboard quiet"], ["key 97 1", f"key {SHIFT} 1"]))
    key(SHIFT, 0); key(RCTRL, 0)
    typed()
    to_relay("keyboard steam")
    key(RCTRL, 1)
    to_relay("type ab")
    time.sleep(0.3)
    check("held to talk while typing goes to Steam (it sees the key itself): the text waits", emitted(), [])
    key(RCTRL, 0)
    time.sleep(0.3)
    check("...until the release", emitted(), [("keyboard", c, v) for c, v in keys_for("ab")])
    dictation()
    to_relay("keyboard desktop")
    use({})

    # The desktop's own layout (kxkbrc): German QWERTZ, through libxkbcommon.
    rc = os.path.join(OUT, "kxkbrc")
    with open(rc, "w") as f:
        f.write("[Layout]\nLayoutList=de,us\nUse=true\n")
    relay.KXKBRC = rc
    try:
        de = relay.layout_keys("de")
    except OSError as e:
        de = None
        print(f"skip  German layout typing: {e}")
    if de:
        check("German layout: z is the US Y key, y the US Z key, @ is AltGr+Q, < the ISO key",
              (de["z"], de["y"], de["@"], de["<"], de["\u00e4"]),
              ((21, ()), (44, ()), (16, (100,)), (86, ()), (40, ())))
        to_relay("type way @ f\u00fcr")
        time.sleep(0.3)
        check("type on a German desktop: its keys, AltGr and umlauts included", typed(),
              [f"key {c} {v}" for c, v in keys_for("way @ f\u00fcr", de)])
        to_relay("type a\u00e9b")
        time.sleep(0.3)
        check("...an accent its dead key types: the dead key (\u00b4), then the letter", typed(),
              ["key 30 1", "key 30 0", "key 13 1", "key 13 0", "key 18 1", "key 18 0", "key 48 1", "key 48 0"])
        to_relay("type a\u0436b")
        time.sleep(0.3)
        check("...a character it has no key for is dropped", typed(),
              [f"key {c} {v}" for c, v in keys_for("ab", de)])
        check("...and the log says which", [m for m in LOG if m.startswith("typing: 1 characters")][-1:],
              ["typing: 1 characters the desktop's layout (de), with no text field taking text from the input "
               "method, has no key for: \u0436"])
        to_relay("keyboard steam")
        to_relay("type way")
        time.sleep(0.3)
        check("...Steam and games still get a US layout", emitted(), [("keyboard", c, v) for c, v in keys_for("way")])
        to_relay("keyboard desktop")
    with open(rc, "w") as f:
        f.write("[Layout]\nLayoutList=de\nUse=false\n")
    to_relay("type way")
    time.sleep(0.3)
    check("layouts switched off in kxkbrc (Use=false): a US layout", typed(),
          [f"key {c} {v}" for c, v in keys_for("way")])
    relay.KXKBRC = os.path.join(OUT, "no-kxkbrc")
    to_relay("keyboard steam")

    check("an empty command isn't an action", relay.known_action("command:  "), False)
    check("run:NAME: an action that needs a name, no pointer mode, and works paused",
          (relay.known_action("run:  "), relay.known_action("run:x"), relay.needs_pointer("run:x"), relay.works_paused("run:x")),
          (False, True, False, True))
    check("steam_menu, pause_toggle, hands_toggle and commands work without pointer mode",
          (relay.needs_pointer("steam_menu"), relay.needs_pointer("pause_toggle"), relay.needs_pointer("hands_toggle"),
           relay.needs_pointer("command:ls")),
          (False, False, False, False))
    check("Meta+H toggles hand tracking by default", (relay.known_action("hands_toggle"),
                                                      relay.DEFAULT_KEY_BINDINGS.get("125+35")), (True, "hands_toggle"))

    # laser_floor_toggle: frametop.conf's POINTER_LASER_FLOOR, ft-pointer told to read it, a pill saying which
    floor_conf, real_conf, before = os.path.join(OUT, "floor.conf"), relay.ft_conf.PATH, bindings["now"]
    relay.ft_conf.PATH = floor_conf

    def told_to_reload():
        got = []
        while True:
            try:
                got.append(helper.recv(256))
            except socket.timeout:
                return got.count(b"reload")
    use({"125+38": "laser_floor_toggle"})
    told_to_reload()
    L = 38
    for want, title in (("1", "Laser height limit on|No laser from a hand more than 50 cm under your eyes"),
                        ("0", "Laser height limit off|A low hand has its laser too")):
        key(META, 1); key(L, 1); key(L, 0); key(META, 0)
        check(f"laser_floor_toggle: POINTER_LASER_FLOOR={want}", relay.ft_conf.read(floor_conf).get("POINTER_LASER_FLOOR"), want)
        check("... ft-pointer reads it again", told_to_reload(), 1)
        check("... and a pill says so", [m for m in typed() if m.startswith("notice ")], [f"notice 3 {title}"])
    relay.ft_conf.PATH = real_conf
    use(before)

    # A text field on the desktop got focus (ft-textinput): Frametop's keyboard by the Keyboard
    # setting, and a log line saying why, once per decision (scripts/report.sh reads them).
    def text_field():
        c = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
        c.sendto(b"textfield 1", f"\0{tag}_relay")
        time.sleep(0.1)
        return [m for m in typed() if m.startswith("vrkeyboard")]

    def said():
        got = [m for m in LOG if m.startswith("text field focused")]
        LOG.clear()
        return got

    typed(), said()
    check("text field, a keyboard connected (default setting): no keyboard", text_field(), [])
    check("...and the log says why", said(), [("text field focused: not opening Frametop's keyboard: a keyboard is "
                                               "connected (test keyboard), and the last press was a real "
                                               "mouse's or keyboard's")])
    check("the same again: not logged twice", (text_field(), said()), ([], []))
    to_relay("panelpress")
    time.sleep(0.1)
    check("...the last press a hand's, on a panel: it opens", text_field(), ["vrkeyboard show"])
    key(30, 1), key(30, 0)
    to_relay("panelpress")
    time.sleep(0.1)
    check("...a press right after a real one is that one's (the 3D mouse's)", text_field(), [])
    said()
    vr_keyboard["mode"] = "always"
    use(None)
    check("text field, setting always: it opens", text_field(), ["vrkeyboard show"])
    check("...logged", said(), ["text field focused: asking ft-screens to open Frametop's keyboard"])
    vr_keyboard["mode"] = "never"
    use(None)
    check("text field, setting never: no keyboard, logged",
          (text_field(), said()), ([], ["text field focused: not opening Frametop's keyboard (Keyboard setting: never)"]))
    vr_keyboard["mode"] = None
    use(None)

    # A character the desktop's layout (US here) has no key for goes to ft-textinput, the input
    # method, as "commit CHARACTER" while a text field is focused, between the keys around it.
    to_relay("keyboard desktop")
    im = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
    im.bind("")  # autobound, as ft-textinput's
    im.sendto(b"textfield 1", f"\0{tag}_relay")
    time.sleep(0.1)
    typed()
    to_relay("type a\u0105b")
    got, end = [], time.monotonic() + 0.5
    while time.monotonic() < end:  # both ways, in the order they arrive
        for sock in select.select([screens, im], [], [], 0.05)[0]:
            data, addr = sock.recvfrom(256)
            got.append(data.decode())
            if sock is im:
                check("...commit comes from the relay's own name", addr, f"\0{tag}_relay".encode())
    check("type a\u0105b on a US desktop: a and b as keys, \u0105 committed between them",
          [m for m in got if not m.startswith("vrkeyboard")],
          [f"key {c} {v}" for c, v in keys_for("a")] + ["commit \u0105"] + [f"key {c} {v}" for c, v in keys_for("b")])
    to_relay("keyboard steam")
    to_relay("type \u0105")
    time.sleep(0.3)
    im.settimeout(0.1)
    try:
        sent = im.recv(256)
    except socket.timeout:
        sent = None
    check("...typing going to Steam: dropped, not committed", (sent, emitted()), (None, []))
    to_relay("keyboard desktop")
    im.sendto(b"textfield 0", f"\0{tag}_relay")
    time.sleep(0.1)
    LOG.clear()
    to_relay("type \u0119")
    time.sleep(0.3)
    try:
        sent = im.recv(256)
    except socket.timeout:
        sent = None
    check("no text field focused: dropped, not committed", (sent, typed()), (None, []))
    check("...and the log says why", [m for m in LOG if m.startswith("typing: ")],
          ["typing: 1 characters the desktop's layout (us), with no text field taking text from the input "
           "method, has no key for: \u0119"])

    def commits(socks, wait=0.3):
        """What each socket got as "commit ...", after `wait`."""
        time.sleep(wait)
        got = []
        for sock in socks:
            sock.setblocking(False)
            mine = []
            while True:
                try:
                    mine.append(sock.recv(256).decode())
                except BlockingIOError:
                    break
            got.append(mine)
        return got

    # A relay that restarted knows no text field: ft-textinput's renewal finds it again, without a
    # focus change, and doesn't open the keyboard again. (After "textfield 0" the relay is as a
    # fresh one.)
    vr_keyboard["mode"] = "always"
    use(None)
    typed()
    im.sendto(b"textfield 1 renew", f"\0{tag}_relay")
    time.sleep(0.1)
    check("renewal: no keyboard opened", [m for m in typed() if m.startswith("vrkeyboard")], [])
    to_relay("type \u0119")
    check("...but its address is known again: \u0119 committed", commits([im]), [["commit \u0119"]])
    # A crashed ft-textinput, started again by KWin, renews from a new address: the relay follows it
    # and stops sending to the old one.
    im2 = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
    im2.bind("")
    im2.sendto(b"textfield 1 renew", f"\0{tag}_relay")
    time.sleep(0.1)
    to_relay("type \u0142")
    check("a restarted ft-textinput's new address: \u0142 goes there, not to the old one",
          commits([im, im2]), [[], ["commit \u0142"]])
    im2.sendto(b"textfield 0 renew", f"\0{tag}_relay")
    im2.sendto(b"textfield 1 again", f"\0{tag}_relay")
    time.sleep(0.1)
    check("...other textfield words: ignored", [m for m in typed() if m.startswith("vrkeyboard")], [])
    im2.sendto(b"textfield 0", f"\0{tag}_relay")
    time.sleep(0.1)
    vr_keyboard["mode"] = None
    use(None)
    typed()
    im2.close()
    im.close()

    # The gaze calibration panel (the helper's "calpanel 1"): Enter takes its dot ("calkey 1" to
    # the helper) and isn't typed, its press, repeats and release; with a modifier held, or once
    # the panel is gone or lapsed, Enter is typed again.
    ENTER, KPENTER = relay.KEY_ENTER, relay.KEY_KPENTER

    def cal_keys():
        got = []
        while True:
            try:
                m = helper.recv(256).decode()
            except socket.timeout:
                return got
            if m.startswith("calkey"):
                got.append(m)

    def panel(on):
        to_relay(f"calpanel {on}")
        time.sleep(0.1)

    use({})
    typed(), cal_keys()
    key(ENTER, 1); key(ENTER, 0)
    check("Enter without the panel: typed", (cal_keys(), typed()), ([], ["key 28 1", "key 28 0"]))
    panel(1)
    key(ENTER, 1); key(ENTER, 2); key(ENTER, 2); key(ENTER, 0)
    check("panel up: Enter takes the dot, once", cal_keys(), ["calkey 1"])
    check("...and its press, repeats and release aren't typed", typed(), [])
    key(KPENTER, 1); key(KPENTER, 0)
    check("panel up: keypad Enter too", (cal_keys(), typed()), (["calkey 1"], []))
    key(SHIFT, 1); key(ENTER, 1); key(ENTER, 0); key(SHIFT, 0)
    check("panel up, Shift held: Enter is typed", (cal_keys(), typed()),
          ([], ["key 42 1", "key 28 1", "key 28 0", "key 42 0"]))
    key(A, 1); key(A, 0)
    check("panel up: other keys are typed", (cal_keys(), typed()), ([], ["key 30 1", "key 30 0"]))
    key(ENTER, 1); panel(0); key(ENTER, 0)
    check("panel gone while Enter is held: it took the dot, and its release isn't typed",
          (cal_keys(), typed()), (["calkey 1"], []))
    key(ENTER, 1); key(ENTER, 0)
    check("panel gone: Enter is typed", (cal_keys(), typed()), ([], ["key 28 1", "key 28 0"]))
    panel(1)
    time.sleep(3.1)  # no renewal: the claim lapses after 3 s
    key(ENTER, 1); key(ENTER, 0)
    check("panel claim lapsed: Enter is typed", (cal_keys(), typed()), ([], ["key 28 1", "key 28 0"]))

    # Full Keyboard (keyboard/host/ft-kbhost): it says hello, hears where typing goes, whether
    # the screens show and whether Steam's fields may open it, and types on the desktop through
    # the relay.
    use({})
    kb = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
    kb.bind("")  # autobound, as Full Keyboard's
    kb.settimeout(0.05)

    def heard():
        """What Full Keyboard was sent since the last call."""
        got = []
        while True:
            try:
                got.append(kb.recv(256).decode())
            except socket.timeout:
                return got

    def from_kb(text, sock=kb):
        sock.sendto(text.encode(), f"\0{tag}_relay")
        time.sleep(0.1)

    # No Full Keyboard running (quit from its panel): Open/close keyboard starts it, and it opens.
    typed(), emitted()
    LOG.clear()
    to_relay("action keyboard_toggle")
    to_relay("action keyboard_toggle")
    time.sleep(0.1)
    check("keyboard_toggle with no Full Keyboard: its unit is started, once for two quick presses",
          (len(KB_STARTS), [m for m in typed() if m.startswith("vrkeyboard")]), (1, []))
    check("...logged", [m for m in LOG if m.startswith("keyboard_toggle")],
          ["keyboard_toggle: Full Keyboard isn't running (quit from its panel?): starting it"])
    from_kb("kbhello 0")
    check("...and its hello opens it, after ft-screens heard it's there",
          [m for m in typed() if m.startswith(("fullkb", "vrkeyboard"))], ["fullkb 0", "vrkeyboard show"])
    from_kb("kbhello 0")
    check("...once", [m for m in typed() if m.startswith("vrkeyboard")], [])
    to_relay("action keyboard_toggle")
    time.sleep(0.1)
    check("keyboard_toggle with Full Keyboard there: ft-screens' toggle, no start",
          (len(KB_STARTS), [m for m in typed() if m.startswith("vrkeyboard")]), (1, ["vrkeyboard toggle"]))
    heard()
    from_kb("kbhello 0")
    check("Full Keyboard's hello: the word back (Steam, not paused, Steam's own keyboard shut)", heard(), ["kb 0 1 1"])
    check("...and ft-screens hears it's there", [m for m in typed() if m.startswith("fullkb")], ["fullkb 0"])
    check("...logged", [m for m in LOG if m.startswith("Full Keyboard")][-1:], ["Full Keyboard connected"])
    to_relay("keyboard desktop 1")
    time.sleep(0.1)
    check("typing goes to the desktop, the screens show: it hears at once", heard(), ["kb 1 1 1"])
    from_kb("kbhello 1")
    check("a hello always gets the word", heard(), ["kb 1 1 1"])
    check("...and ft-screens hears it's up", [m for m in typed() if m.startswith("fullkb")], ["fullkb 1"])
    from_kb("kbkey 30 1")
    from_kb("kbkey 30 0")
    check("its keys reach the desktop", (typed(), emitted()), (["key 30 1", "key 30 0"], []))
    # A "keys:" action lifts the modifiers the desktop holds for its tap. A keyboard's stay up
    # (above); Full Keyboard's goes down again at once: its release, and the next key, are its own.
    devices["controller"] = {"right/b": "keys:125+32"}
    use({})
    to_relay("keyboard desktop 1")
    from_kb(f"kbkey {SHIFT} 1")
    typed()
    to_relay("vrbtn right/b 1")
    to_relay("vrbtn right/b 0")
    time.sleep(0.1)
    check("Shift held on Full Keyboard, a keys: action from a controller: Shift is up for the tap only",
          typed(), [f"key {SHIFT} 0", "key 125 1", "key 32 1", "key 32 0", "key 125 0", f"key {SHIFT} 1"])
    from_kb(f"kbkey {SHIFT} 0")
    check("...and its release still reaches the desktop", typed(), [f"key {SHIFT} 0"])
    devices["controller"] = {}
    use({})
    from_kb("kbhello 1")  # (it counts as running for a few seconds after a hello: this took a while)
    heard(), typed()
    LOG.clear()
    from_kb("kbtext a\u00e9b")
    from_kb(f"kbkey {ENTER} 1")
    from_kb(f"kbkey {ENTER} 0")
    check("its text through the desktop's layout, then its key, in order", typed(),
          [f"key {c} {v}" for c, v in keys_for("ab")] + ["key 28 1", "key 28 0"])
    check("...what the layout can't type isn't logged by name",
          [m for m in LOG if m.startswith("typing")], ["typing: 1 characters the desktop's layout (us), with no text field taking text from the input method, "
           "has no key for"])
    from_kb(f"kbkey {SHIFT} 1")
    to_relay("keyboard steam 1")
    time.sleep(0.1)
    check("typing goes to Steam: it hears", heard(), ["kb 0 1 1"])
    from_kb(f"kbkey {SHIFT} 0")
    from_kb("kbkey 30 1")
    from_kb("kbkey 30 0")
    check("a key held from before comes up on the desktop", typed(), [f"key {SHIFT} 1", f"key {SHIFT} 0"])
    check("...and new ones go to the virtual keyboard", emitted(), [("keyboard", 30, 1), ("keyboard", 30, 0)])
    other = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
    other.bind("")
    to_relay("keyboard desktop 1")
    from_kb("kbkey 30 1", other)
    from_kb("kbtext x", other)
    check("keys and text from another address are ignored", (typed(), emitted()), ([], []))
    other.close()
    # Its key right after a committed character waits the switch gap: the two go by different
    # ways, so Enter mustn't overtake the text it ends.
    im = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
    im.bind("")
    im.sendto(b"textfield 1", f"\0{tag}_relay")
    time.sleep(0.1)
    typed()
    for text in ("kbtext \u0105", f"kbkey {ENTER} 1", f"kbkey {ENTER} 0"):
        kb.sendto(text.encode(), f"\0{tag}_relay")
    got, end = [], time.monotonic() + 0.5
    while time.monotonic() < end:
        for sock in select.select([screens, im], [], [], 0.05)[0]:
            got.append((sock.recv(256).decode(), time.monotonic()))
    got = [(m, t) for m, t in got if not m.startswith(("vrkeyboard", "fullkb"))]
    check("Full Keyboard: \u0105 committed, then Enter as keys",
          [m for m, _ in got], ["commit \u0105", "key 28 1", "key 28 0"])
    check("...Enter the switch gap after the commit",
          len(got) == 3 and got[1][1] - got[0][1] >= relay.TYPE_SWITCH * 0.8, True)
    im.sendto(b"textfield 0", f"\0{tag}_relay")
    im.close()
    heard()
    to_relay("kbpanel show")
    check("ft-screens' kbpanel show: Full Keyboard opens", heard(), ["kb show"])
    to_relay("kbpanel hide")
    check("...and hide", heard(), ["kb hide"])
    pose = " ".join(["1.0000", "0.0000", "0.0000", "0.1000"] + ["0.0000", "1.0000", "0.0000", "1.6000"]
                    + ["0.0000", "0.0000", "1.0000", "-0.2000"])
    to_relay(f"kbpanel show head {pose}")
    to_relay(f"kbpanel show dash {pose}")
    check("...and where: the head's pose, or the dashboard's spot", heard(),
          [f"kb show head {pose}", f"kb show dash {pose}"])
    to_relay("kbpanel show head 1 2 3")
    to_relay(f"kbpanel show knee {pose}")
    to_relay("kbpanel show head " + " ".join(["1e9"] * 12))
    to_relay("kbpanel toggle")
    check("...malformed ones don't go on", heard(), [])
    typed()
    # Full Keyboard is the keyboard in Steam too: Steam's own stays shut wherever typing goes (the
    # third word), and what Steam asks it for comes from ft-kbhost as "kbsteam 1", opening Full
    # Keyboard by the Keyboard setting as a text field on the desktop would.
    to_relay("keyboard steam 1")
    time.sleep(0.1)
    heard(), typed()
    LOG.clear()
    steam_said = lambda: [m for m in LOG if m.startswith("Steam asked")]
    from_kb("kbsteam 1")
    check("Steam asks, a keyboard connected (default setting), nothing pressed on it just now: it opens",
          [m for m in typed() if m.startswith(("vrkeyboard", "click"))], ["click steam", "vrkeyboard show steam"])
    from_kb("kbhello 0")
    key(30, 1), key(30, 0)
    from_kb("kbhello 1")
    key(30, 1), key(30, 0)
    check("typing on a real keyboard closes an open one, once",
          [m for m in typed() if m.startswith("vrkeyboard")], ["vrkeyboard close"])
    heard()
    LOG.clear()
    from_kb("kbsteam 1")
    check("Steam asks just after a key on a connected keyboard: no keyboard, and the log says why",
          ([m for m in typed() if m.startswith("vrkeyboard")], steam_said()),
          ([], ["Steam asked for a keyboard: not opening Frametop's keyboard: a keyboard is connected (test keyboard), "
                "and the last press was a real mouse's or keyboard's"]))
    from_kb("kbsteam button")
    check("SteamOS's keyboard button, a keyboard connected (default setting): it opens all the same (issue 124)",
          [m for m in typed() if m.startswith("vrkeyboard")], ["vrkeyboard show steam"])
    from_kb("kbsteam button", other := socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM))
    check("...not from an address that isn't Full Keyboard's", [m for m in typed() if m.startswith("vrkeyboard")], [])
    other.close()
    was_allowed, relay.ft_pinlock.allowed = relay.ft_pinlock.allowed, lambda: False
    from_kb("kbsteam button")
    check("...nor over Steam's PIN screen", [m for m in typed() if m.startswith("vrkeyboard")], [])
    relay.ft_pinlock.allowed = was_allowed
    from_kb("kbhello 0")   # Full Keyboard's word lasts 3 s: say it again for what follows
    heard()
    vr_keyboard["mode"] = "always"
    use({})
    from_kb("kbsteam 1")
    check("Steam asks, setting always: ft-screens opens it over Steam",
          [m for m in typed() if m.startswith("vrkeyboard")], ["vrkeyboard show steam"])
    from_kb("kbsteam 1", other := socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM))
    check("...not from an address that isn't Full Keyboard's", [m for m in typed() if m.startswith("vrkeyboard")], [])
    other.close()
    from_kb("kbsteam 2")
    from_kb("kbsteam")
    check("...malformed ones do nothing", [m for m in typed() if m.startswith("vrkeyboard")], [])
    was_allowed, relay.ft_pinlock.allowed = relay.ft_pinlock.allowed, lambda: False
    from_kb("kbsteam 1")
    check("...and nothing opens over Steam's PIN screen", [m for m in typed() if m.startswith("vrkeyboard")], [])
    relay.ft_pinlock.allowed = was_allowed
    from_kb("kbsteam 0")
    check("Steam put its keyboard away: Frametop's stays (the default)", [m for m in typed() if m.startswith("vrkeyboard")], [])
    vr_keyboard["mode"] = "never"
    use({})
    from_kb("kbhello 0")
    check("the rule never: Steam's keyboard is Steam's", heard()[-1:], ["kb 0 1 0"])
    from_kb("kbsteam 1")
    from_kb("kbsteam button")
    check("...and an ask or the button opens nothing", [m for m in typed() if m.startswith("vrkeyboard")], [])
    vr_keyboard["mode"] = None
    use({})
    to_relay("keyboard desktop 1")   # ft-screens' word lasts 3 s: say it again for what follows
    time.sleep(0.1)
    heard(), typed()
    to_relay("kbpoke right press 0.1200 1.0500 -0.6500")
    to_relay("kbpoke left end")
    check("ft-screens' kbpoke: a fingertip's poke goes on to Full Keyboard", heard(),
          ["kb poke right press 0.1200 1.0500 -0.6500", "kb poke left end"])
    to_relay("kbpoke right press 1e9 0 0")
    to_relay("kbpoke middle hover 0 0 0")
    to_relay("kbpoke right type 0 0 0")
    check("...malformed ones don't", heard(), [])
    pause("on")
    time.sleep(0.1)
    check("paused: typing to Steam, and not over the screens", heard(), ["kb 0 0 1"])
    pause("off")
    # Native Desktop (SteamOS's own, in gamescope), focused, with a French layout: Full Keyboard's
    # typing comes through the relay and goes on the virtual keyboard, as that layout's keys.
    with open(relay.NATIVE_KXKBRC, "w") as f:
        f.write("[Layout]\nLayoutList=fr\nUse=true\n")
    try:
        fr = relay.layout_keys("fr")
    except OSError as e:
        fr = None
        print(f"skip  Native Desktop typing: {e}")
    if fr:
        to_relay("keyboard steam 1")
        time.sleep(0.1)
        heard()
        FOCUS["native"] = True
        from_kb("kbhello 1")
        check("Native Desktop focused: its typing goes through the relay", heard()[-1:], ["kb 1 1 1"])
        typed(), emitted()
        from_kb("kbtext aéê")
        from_kb(f"kbkey {ENTER} 1")
        from_kb(f"kbkey {ENTER} 0")
        time.sleep(0.3)
        check("...AZERTY keys (a on Q's key, é the 2 key, ê ^ then e), then its key, on the virtual keyboard",
              (emitted(), [m for m in typed() if not m.startswith("fullkb")]),
              ([("keyboard", c, v) for c in (16, 3, 26, 18, ENTER) for v in (1, 0)], []))
        to_relay("type ça")
        time.sleep(0.3)
        check("...dictation too", emitted(), [("keyboard", c, v) for c in (10, 16) for v in (1, 0)])
        # Its shortcuts name their letter (Ctrl+KeyA is Ctrl+A): AZERTY's A and Z keys. Z let go
        # after Ctrl comes up where it went down; a key with no shortcut modifier keeps its place.
        for text in ("kbkey 29 1", "kbkey 30 1", "kbkey 30 0", "kbkey 44 1", "kbkey 29 0", "kbkey 44 0",
                     "kbkey 30 1", "kbkey 30 0"):
            from_kb(text)
        time.sleep(0.2)
        check("...Ctrl+A and Ctrl+Z as AZERTY's A and Z keys", emitted(),
              [("keyboard", c, v) for c, v in ((29, 1), (16, 1), (16, 0), (17, 1), (29, 0), (17, 0), (30, 1), (30, 0))])
        from_kb(f"kbkey {SHIFT} 1")
        FOCUS["native"] = False
        from_kb("kbhello 1")
        check("focus elsewhere: Steam again", heard()[-1:], ["kb 0 1 1"])
        from_kb(f"kbkey {SHIFT} 0")
        time.sleep(0.1)
        check("...a key held from before comes up on the virtual keyboard", emitted(),
              [("keyboard", SHIFT, 1), ("keyboard", SHIFT, 0)])
        typed()
        # The Frametop desktop, its layout just made French and no text typed since: Ctrl+A goes
        # as AZERTY's A key, and one still held when typing moves to Steam comes up there.
        relay.KXKBRC = os.path.join(OUT, "kxkbrc-fr")
        with open(relay.KXKBRC, "w") as f:
            f.write("[Layout]\nLayoutList=fr\nUse=true\n")
        to_relay("keyboard desktop 1")
        from_kb("kbhello 1")
        heard(), typed()
        for text in ("kbkey 29 1", "kbkey 30 1", "kbkey 30 0", "kbkey 29 0", "kbkey 29 1", "kbkey 30 1"):
            from_kb(text)
        to_relay("keyboard steam 1")
        time.sleep(0.1)
        from_kb("kbkey 30 0")
        from_kb("kbkey 29 0")
        check("Frametop desktop, French, no text since: Ctrl+A as AZERTY's A key, let go there after a move to Steam",
              ([m for m in typed() if m.startswith("key")], emitted()),
              ([f"key {c} {v}" for c, v in ((29, 1), (16, 1), (16, 0), (29, 0), (29, 1), (16, 1), (16, 0), (29, 0))], []))
        relay.KXKBRC = os.path.join(OUT, "no-kxkbrc")
    to_relay("keyboard desktop 1")
    from_kb("kbhello 1")
    heard()
    from_kb("kbkey 30 1")
    time.sleep(1.2)  # the relay's once-a-second check (reconcile_desktop_keys)
    check("its held key stays down on the desktop past a second", typed(), ["fullkb 1", "key 30 1"])
    time.sleep(2.2)  # no hello for 3 s
    check("it stops saying hello: its held key comes up", typed(), ["key 30 0"])
    check("...logged", [m for m in LOG if m.startswith("Full Keyboard")][-1:],
          ["Full Keyboard stopped (no word for 3 seconds)"])
    from_kb("kbkey 30 1")
    check("gone: its keys reach nothing until it says hello again", (typed(), emitted()), ([], []))
    kb.close()

    # Gamepad mode (vrpad.py): ft-screens says "gamepad desktop|game|remote" while it is on (the
    # gamepad pill), and the controller reader's pad goes to that kind of panel.
    pads = []
    made = []  # each pad's identity

    class FakePad:
        def __init__(self, log, stored, notify, identity):
            self.sent = []
            pads.append(self.sent)
            made.append(identity)

        def send(self, pad_state):
            self.sent.append(pad_state)

        def close(self):
            self.sent.append("removed")

    relay.vrpad.VirtualPad = FakePad

    def reader():
        """What the controller reader was told since the last look (set_pad)."""
        time.sleep(0.05)
        got = stub.get("pad", [])
        stub["pad"] = []
        return got

    def pad_log():
        return [m for m in LOG if m.startswith("gamepad mode")][-1:]

    reader()
    typed()
    to_relay("vrpad 1001 0 0 0 0 0 0")
    time.sleep(0.05)
    check("gamepad mode off: the reader's pad reaches nothing", (pads, typed()), ([], []))
    to_relay("gamepad desktop")
    check("ft-screens: on for a desktop panel, the reader follows the controllers", (reader(), pad_log()),
          ([True], ["gamepad mode on: the controllers are a gamepad for a Frametop desktop panel"]))
    to_relay("vrpad 1001 0 255 0 32767 0 -100")
    to_relay("vrpad zz 0 0 0 0 0 0")
    to_relay("vrpad 1 0 999 0 0 0 0")
    time.sleep(0.05)
    check("the reader's state goes to the virtual pad (buttons held from before it came on wait for "
          "their release), malformed ones don't", pads, [[(0, 0, 255, 0, 32767, 0, -100)]])
    to_relay("vrpad 1000 0 0 0 0 0 0")
    to_relay("vrpad 1001 0 0 0 0 0 0")
    time.sleep(0.05)
    check("...and once let go, a press goes through", pads[-1][-2:], [(0, 0, 0, 0, 0, 0, 0), (0x0001, 0, 0, 0, 0, 0, 0)])
    to_relay("vrdash 1")
    to_relay("vrpad 1000 0 0 0 0 0 0")
    time.sleep(0.05)
    check("the dashboard is open: the pad lets go and takes nothing", pads[-1][-1:], [relay.vrpad.NEUTRAL])
    to_relay("vrdash 0")
    to_relay("vrpad 1000 0 0 0 0 0 0")
    to_relay("vrpad 0 0 0 0 0 0 0")
    to_relay("vrpad 1000 0 0 0 0 0 0")
    time.sleep(0.05)
    check("...and as it closes, what's held waits for its release, then the pad goes on", pads[-1][-1:],
          [(0x1000, 0, 0, 0, 0, 0, 0)])
    typed()
    to_relay("gamepad remote")
    time.sleep(0.05)
    check("now for a remote display: the desktop's pad lets go", (pads[-1][-1:], pad_log()),
          ([relay.vrpad.NEUTRAL], ["gamepad mode: now for a remote display"]))
    to_relay("vrpad 0 0 0 0 0 0 0")
    to_relay("vrpad 2000 0 0 0 0 0 0")
    time.sleep(0.05)
    check("...and ft-screens gets the pad", typed()[-1:], ["pad 2000 0 0 0 0 0 0"])
    time.sleep(1.2)
    check("no word from the reader for a second: it lets go", typed(), ["pad off"])
    # The way out: both grips squeezed (the reader's "vrgrips"). ft-screens is asked to end the
    # mode, and the pad takes nothing meanwhile; its "gamepad off" ends it here.
    to_relay("vrpad 2000 0 0 0 0 0 0")
    time.sleep(0.05)
    typed()
    to_relay("vrgrips")
    to_relay("vrpad 2000 0 0 0 0 0 0")
    to_relay("vrgrips")
    time.sleep(0.05)
    check("both grips: the pad lets go and ft-screens is asked to end gamepad mode, once",
          (typed(), pad_log(), reader()), (["pad off", "padmode off grips"], ["gamepad mode: leaving (grips)"], []))
    to_relay("gamepad off")
    check("ft-screens ended it: off", (reader(), pad_log()), ([False], ["gamepad mode off (ft-screens ended it)"]))
    typed()
    to_relay("vrgrips")
    time.sleep(0.05)
    check("grips with gamepad mode off: nothing", typed(), [])
    # Issue 105: on SteamOS 0.4.5 the helper still calls the dashboard open after the pill closed it.
    to_relay("vrdash 1")
    to_relay("gamepad remote")
    to_relay("vrpad 0 0 0 0 0 0 0")
    to_relay("vrpad 2000 0 0 0 0 0 0")
    time.sleep(0.05)
    check("a dashboard called open before gamepad mode came on doesn't hold the pad", typed()[-1:],
          ["pad 2000 0 0 0 0 0 0"])
    to_relay("vrdash 0")
    to_relay("vrdash 1")
    to_relay("vrpad 2000 0 0 0 0 0 0")
    time.sleep(0.05)
    check("...one that opens during it does", typed(), ["pad off"])
    to_relay("gamepad off")
    to_relay("vrdash 0")
    time.sleep(0.05)
    typed(), reader()
    to_relay("gamepad desktop")
    reader()
    time.sleep(3.2)
    check("ft-screens quiet for 3 s: off", (reader(), pad_log()), ([False], ["gamepad mode off (no word from ft-screens for 3 s)"]))
    for why, end in (("Frametop paused", lambda: pause("on")), ("a VR game started", lambda: to_relay("vrgame 1"))):
        to_relay("gamepad desktop")
        check(f"on again ({why} next)", reader(), [True])
        end()
        time.sleep(0.05)
        check(f"{why}: it ends", (reader(), pad_log()), ([False], [f"gamepad mode off ({why})"]))
        pause("off")
    # A gamescope app's panel (a Steam game on a Frametop panel): a pad of its own under Steam's
    # virtual gamepad's ids, there only while gamepad mode is on for it.
    reader()
    before = len(pads)
    to_relay("gamepad game")
    check("a gamescope app's panel: its own pad, made as gamepad mode comes on",
          (reader(), pad_log(), len(pads) - before, made[-1], made[0]),
          ([True], ["gamepad mode on: the controllers are a gamepad for a gamescope app's panel"], 1,
           relay.vrpad.STEAM, relay.vrpad.XBOX))
    to_relay("vrpad 0 0 0 0 0 0 0")
    to_relay("vrpad 1000 0 0 0 0 0 0")
    time.sleep(0.05)
    check("...gets the reader's state", pads[-1], [relay.vrpad.NEUTRAL, (0x1000, 0, 0, 0, 0, 0, 0)])
    to_relay("gamepad desktop")
    time.sleep(0.05)
    check("now for a desktop panel: the game's pad lets go and is removed, the desktop's is the one from before",
          (pads[-1][-2:], len(pads) - before, pad_log()),
          ([relay.vrpad.NEUTRAL, "removed"], 1, ["gamepad mode: now for a Frametop desktop panel"]))
    to_relay("gamepad game")
    time.sleep(0.05)
    check("back on the game's panel: a new pad", (len(pads) - before, made[-1]), (2, relay.vrpad.STEAM))
    to_relay("gamepad off")
    check("gamepad mode ended: the game's pad is removed", (reader(), pads[-1]),
          ([False], [relay.vrpad.NEUTRAL, "removed"]))
    # The pointer (vrpad.GamepadMode.pointer): it steps aside as gamepad mode comes on, since an
    # awake one keeps SteamVR's laser on, and the mouse waking it after that is the way out.
    said = []

    class FakePointer:
        def __init__(self, active, held=False):
            self.active, self.held, self.asked, self.again = active, held, [], []

        def aside_again(self, why):
            self.again.append(why)

        def step_aside(self, why):
            self.asked.append(why)
            if self.held:
                return False
            self.active = False
            return True

    mode = relay.vrpad.GamepadMode(lambda m: None, lambda to, m: said.append(m),
                                   lambda identity: FakePad(None, None, None, identity), lambda on: None, sound=False)
    ptr = FakePointer(active=True)
    mode.pointer(ptr, 0.0)
    check("gamepad mode off: the pointer is left alone", (ptr.asked, ptr.active), ([], True))
    mode.screens_word("remote", 10.0)
    ptr.held = True  # the mouse clicked the pill, its button still down
    mode.pointer(ptr, 10.0)
    check("on, a mouse button down: the pointer can't step aside yet, and that's no way out", (ptr.asked, said), (["gamepad"], []))
    ptr.held = False
    mode.pointer(ptr, 10.1)
    mode.pointer(ptr, 10.2)
    check("the button up: it steps aside, once", (ptr.asked, ptr.active, said), (["gamepad", "gamepad"], False, []))
    ptr.active = True  # the mouse moved on purpose: the relay woke it
    mode.pointer(ptr, 12.0)
    mode.pointer(ptr, 12.1)
    check("the mouse wakes it: ft-screens is asked to end gamepad mode, once", said, ["pad off", "padmode off mouse"])
    mode.pointer(ptr, 12.0 + relay.vrpad.LEAVING)
    check("no answer from ft-screens: asked anew", said[2:], ["pad off", "padmode off mouse"])
    mode.screens_word(None, 15.0)
    del said[:]
    mode.screens_word("desktop", 20.0)
    mode.pointer(ptr, 20.0)
    check("the next gamepad mode: the pointer steps aside again", (ptr.asked[2:], ptr.active, said), (["gamepad"], False, []))
    asleep = FakePointer(active=False)
    mode.screens_word(None, 21.0)
    mode.screens_word("desktop", 22.0)
    mode.pointer(asleep, 22.0)
    asleep.active = True
    mode.pointer(asleep, 23.0)
    check("a pointer that was off already: nothing to step aside, and its waking is the way out",
          (asleep.asked, said[-1:]), ([], ["padmode off mouse"]))
    mode.pointer(None, 24.0)
    check("no pointer mode: nothing", mode.aside, False)
    mode.screens_word(None, 25.0)
    # Gaze mode takes the pointer back by itself (the helper's "gazewoke"): no mouse, no way out.
    gazed = FakePointer(active=True)
    check("the gaze wakes the pointer with gamepad mode off: the relay's to wake", (mode.gaze_woke(gazed), gazed.again), (False, []))
    mode.screens_word("desktop", 26.0)
    check("...and in a mode whose pointer hasn't stepped aside yet", (mode.gaze_woke(gazed), gazed.again), (False, []))
    early = FakePointer(active=False)
    check("...but one that was off as the mode came on, before the relay's next turn: hidden again, and aside",
          (mode.gaze_woke(early), early.again, mode.aside), (True, ["gamepad"], True))
    mode.screens_word(None, 26.2)
    mode.screens_word("desktop", 26.5)
    mode.pointer(gazed, 26.5)
    del said[:]
    woke = [mode.gaze_woke(gazed), mode.gaze_woke(gazed)]
    mode.pointer(gazed, 31.0)
    check("the gaze takes the pointer back in gamepad mode: the helper hides it again each time, the relay's "
          "stays off, and the mode stays", (woke, gazed.again, gazed.active, mode.on, said),
          ([True, True], ["gamepad", "gamepad"], False, True, []))
    gazed.active = True
    check("...and never one that's on, aside or not: the mouse woke it, and that's the way out",
          (mode.gaze_woke(gazed), gazed.again), (False, ["gamepad", "gamepad"]))
    mode.screens_word(None, 32.0)
    # uinput refuses the pad: ft-screens is told, or it would keep its lasers off and say the mode
    # again each second.
    del said[:]

    def refused(identity):
        raise PermissionError(13, "Permission denied", "/dev/uinput")

    nopad = relay.vrpad.GamepadMode(lambda m: None, lambda to, m: said.append(m), refused, lambda on: None, sound=False)
    nopad.screens_word("game", 40.0)
    check("the pad can't be made: gamepad mode is off, and ft-screens is asked to end its own", (nopad.on, said), (False, ["padmode off nopad"]))
    # The grips (game_pause.py): either device of a side counts, by its click or its value, and
    # both sides must hold for GRIPS_HOLD.
    gp = relay.game_pause
    pad_reader = gp.PadReader()
    sides = {"/c/l": "left", "/c/r": "right"}
    pad_reader.feed("/c/l", {"/input/grip/click": True})
    check("one grip: not both", pad_reader.grips(sides), False)
    pad_reader.feed("/c/r", {"/input/grip/value": gp.GRIP_SQUEEZED})
    check("the other by its value: both", pad_reader.grips(sides), True)
    pad_reader.feed("/c/r", {"/input/grip/value": 0.5})
    check("half squeezed: not both", pad_reader.grips(sides), False)
    check("...and one still down", pad_reader.grip_down(sides), True)
    pad_reader.feed("/c/l", {"/input/grip/click": False})
    pad_reader.feed("/c/r", {"/input/grip/value": 0.1})
    check("let go: none down", pad_reader.grip_down(sides), False)
    held, hold = gp.GripsHeld(), gp.GRIPS_HOLD
    check("both grips, held past GRIPS_HOLD: said once they're let go, and once only",
          [held.feed(True, True, 0.0), held.feed(True, True, hold), held.feed(True, True, hold + 0.5),
           held.feed(False, True, hold + 0.6), held.feed(False, False, hold + 0.7), held.feed(False, False, hold + 0.8)],
          [False, False, False, False, True, False])
    check("squeezed again: said again",
          [held.feed(True, True, 6.1), held.feed(True, True, 6.2 + hold), held.feed(False, False, 7.0)], [False, False, True])
    check("a clench in passing: nothing",
          [held.feed(True, True, 7.1), held.feed(False, False, 7.2), held.feed(True, True, 9.0), held.feed(False, False, 9.1)],
          [False, False, False, False])
    late = 10.0 + hold + gp.GRIPS_LET_GO
    check("never let go: said all the same after GRIPS_LET_GO, and not again until it is",
          [held.feed(True, True, 10.0), held.feed(True, True, 10.0 + hold), held.feed(True, True, late), held.feed(True, True, late + 5)],
          [False, False, True, False])
    stub["pause"].game = True
    to_relay("gamepad desktop")
    check("a VR game runs: ft-screens' word doesn't start it", (reader(), pad_log()), ([], ["gamepad mode: not on (a VR game runs)"]))
    stub["pause"].game = False
    to_relay("keyboard steam")
    use(None)
    print("FAILED: " + ", ".join(failures) if failures else "all passed", flush=True)
    shutil.rmtree(OUT, ignore_errors=True)
    os._exit(1 if failures else 0)


RELAYS = []  # the relay main() makes, for the tests that set its state
KB_STARTS = []  # the times the relay started the keyboard's unit (kb_revive): never the real one here
_relay_init = relay.Relay.__init__


def _keep_relay(self, *a, **kw):
    RELAYS.append(self)
    _relay_init(self, *a, **kw)
    self.kb_revive = relay.kb_revive.KeyboardRevive(start=lambda: KB_STARTS.append(1))


relay.Relay.__init__ = _keep_relay
threading.Thread(target=tests, daemon=True).start()
sys.argv = [relay_path, "--no-grab"]
relay.KXKBRC = os.path.join(OUT, "no-kxkbrc")  # a US desktop until the layout tests
relay.main()
