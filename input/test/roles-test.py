#!/usr/bin/env python3
"""Offline test of the input relay's device roles (node_role): the defaults, a saved role
taking every node of a device, and "combo" (Keyboard + 3D pointer) splitting a keyboard with a
touchpad by node. And a keyboard's Alt and Meta swapped in its keymap ("swap_alt_meta"), through a
fake keymap. It loads input-relay.py without running it: no devices, sockets, or grabs.

  input/test/roles-test.py [RELAY]   (default: input/input-relay.py next to this folder)
"""
import importlib.util
import os
import sys
os.environ["FT_KWIN_EI"] = "0"  # the relay's wheel sender stays off the live desktop's KWin

HERE = os.path.dirname(os.path.abspath(__file__))
relay_path = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "..", "input-relay.py")
relay = importlib.util.module_from_spec(importlib.util.spec_from_loader("relay", loader=None))
relay.__file__ = os.path.abspath(relay_path)
sys.path.insert(0, os.path.dirname(os.path.abspath(relay_path)))  # its game_pause and vrws
with open(relay_path) as f:
    exec(compile(f.read(), relay_path, "exec"), relay.__dict__)

failures = []


def check(label, got, want):
    ok = got == want
    print(("ok    " if ok else "FAIL  ") + label + ("" if ok else f": got {got!r}, want {want!r}"), flush=True)
    if not ok:
        failures.append(label)


def node(name, uniq, is_mouse, is_keyboard, bus=relay.BUS_BLUETOOTH):
    return relay.Node("/dev/input/event999", -1, name, bus, 0x045E, 0x005F, uniq, is_mouse, is_keyboard)


def roles(rule, nodes):
    return [relay.node_role(rule, n, nodes) for n in nodes]


# The keyboard of 2026-10-16: "Bluetooth 5.1 Keyboard" and "... Keyboard Mouse" (its touchpad), one address.
combo = [node("Bluetooth 5.1 Keyboard", "d1:01:0b:5d:87:05", False, True),
         node("Bluetooth 5.1 Keyboard Mouse", "d1:01:0b:5d:87:05", True, False)]
check("one device: both nodes have the address as id", {n.id for n in combo}, {"d1:01:0b:5d:87:05"})
check("no rule: a keyboard with a mouse node keeps its keys (combo by default)", roles({}, combo),
      ["passthrough", "pointer"])
check("no rule: its device role says combo", relay.device_role({}, combo[0], combo), "combo")
check("combo: keys pass through, the touchpad is the pointer", roles({"role": "combo"}, combo),
      ["passthrough", "pointer"])
check("pointer saved: every node", roles({"role": "pointer"}, combo), ["pointer", "pointer"])
check("passthrough saved: every node", roles({"role": "passthrough"}, combo), ["passthrough", "passthrough"])
check("ignore saved: every node", roles({"role": "ignore"}, combo), ["ignore", "ignore"])
check("an unknown role: the default", roles({"role": "bogus"}, combo), ["passthrough", "pointer"])

# The Swiftpoint Z3: its keyboard node is its extra buttons, so it stays with its mouse by default.
z3 = [node("Z3 Mouse", "aa:bb:cc:dd:ee:ff", True, False), node("Z3 Keyboard", "aa:bb:cc:dd:ee:ff", False, True)]
check("Z3, no rule: both nodes pointer", roles({}, z3), ["pointer", "pointer"])

kb = [node("TK-KB006 Keyboard", "11:22:33:44:55:66", False, True)]
check("a plain keyboard: pass through", roles({}, kb), ["passthrough"])
check("combo on a plain keyboard: still pass through", roles({"role": "combo"}, kb), ["passthrough"])
mouse = [node("Some Mouse", "77:88:99:aa:bb:cc", True, False)]
check("combo on a plain mouse: still the pointer", roles({"role": "combo"}, mouse), ["pointer"])
check("a plain mouse, no rule: the pointer", roles({}, mouse), ["pointer"])
onekb = [node("Mini Keyboard Mouse", "dd:ee:ff:00:11:33", True, True)]
check("one node named a keyboard's mouse, no rule: the pointer (nothing to split)", roles({}, onekb), ["pointer"])
both = [node("One Node Combo", "dd:ee:ff:00:11:22", True, True)]
check("combo on one node with keys and motion: the pointer (keys go through its button map)",
      roles({"role": "combo"}, both), ["pointer"])


# Alt and Meta swapped in a keyboard's keymap (ALT_META_SWAP, "swap_alt_meta" in its rule): a
# TK-KB006 sends Alt for its Cmd key and Meta for its Alt key, so no Meta shortcut worked on it.
class Keymap:
    """a device's keymap through EVIOCGKEYCODE_V2 / EVIOCSKEYCODE_V2, by index"""

    def __init__(self, codes):
        self.codes = list(codes)

    def ioctl(self, fd, request, arg, *rest):
        flags, length, index, code, scancode = relay.KEYMAP_ENTRY.unpack(bytes(arg))
        if index >= len(self.codes):
            raise OSError(22, "past the last entry")
        if request == relay.EVIOCGKEYCODE_V2:
            arg[:] = relay.KEYMAP_ENTRY.pack(flags, 4, index, self.codes[index], index.to_bytes(4, "little"))
        elif request == relay.EVIOCSKEYCODE_V2:
            self.codes[index] = code
        return 0


real_fcntl = relay.fcntl
try:
    A, M, RA, RM, SPACE = relay.KEY_LEFTALT, relay.KEY_LEFTMETA, relay.KEY_RIGHTALT, relay.KEY_RIGHTMETA, 57
    keymap = Keymap([SPACE, A, M, RA, RM, relay.KEY_MUTE])
    relay.fcntl = keymap
    relay.remap_keymap(-1, relay.ALT_META_SWAP)
    check("swap: Alt and Meta trade places, both sides, the rest stays", keymap.codes,
          [SPACE, M, A, RM, RA, relay.KEY_MUTE])
    relay.remap_keymap(-1, relay.ALT_META_SWAP)
    check("swap again: back as the keyboard sends them", keymap.codes, [SPACE, A, M, RA, RM, relay.KEY_MUTE])
    check("volume keys still counted through it", relay.remap_volume(-1), 1)
    check("...and moved to their stand-in", keymap.codes[5], relay.VOLUME_STANDIN[relay.KEY_MUTE])
    relay.fcntl = Keymap([])
    check("no keymap: None", relay.remap_keymap(-1, relay.ALT_META_SWAP), None)
finally:
    relay.fcntl = real_fcntl


class Fake:
    """the Relay's state that apply_roles and the swap read, its methods borrowed"""
    swap_alt_meta = relay.Relay.swap_alt_meta
    apply_roles = relay.Relay.apply_roles

    def __init__(self, nodes, devices, down=False):
        self.nodes = {i: n for i, n in enumerate(nodes)}
        self.rules = {"devices": devices}
        self.can_grab, self.desktop_until, self.typing_applied, self.down = True, 0.0, False, down
        self.swaps = []

    def role_of(self, node):
        return "ignore"  # nothing to grab: only the swap is looked at

    def keys_down(self, node):
        return self.down

    def apply_swap(self, node, want):
        self.swaps.append((node.name, want))
        node.swapped = want


relay.log = lambda *a: None
tk = node("TK-KB006 Keyboard", "d2:00:ff:30:06:13", False, True)
swap = {tk.id: {"role": "passthrough", "swap_alt_meta": True}}
f = Fake([tk], swap)
check("swap_alt_meta in its rule: swapped", (f.apply_roles(), f.swaps), (False, [("TK-KB006 Keyboard", True)]))
check("applied once", (f.apply_roles(), f.swaps), (False, [("TK-KB006 Keyboard", True)]))
f.rules["devices"] = {tk.id: {"role": "passthrough"}}
f.apply_roles()
check("taken out of its rule: swapped back", f.swaps[-1], ("TK-KB006 Keyboard", False))
held = node("Held Keyboard", "d2:00:ff:30:06:14", False, True)
f = Fake([held], {held.id: {"swap_alt_meta": True}}, down=True)
check("a key held: it waits (a modifier would come up as the other)", (f.apply_roles(), f.swaps), (True, []))
f.down = False
check("...and swaps once it's up", (f.apply_roles(), f.swaps), (False, [("Held Keyboard", True)]))
m = node("Some Mouse", "77:88:99:aa:bb:cd", True, False)
check("not on a mouse node", Fake([m], {m.id: {"swap_alt_meta": True}}).swap_alt_meta(m), False)
check("not as a string", Fake([tk], {tk.id: {"swap_alt_meta": "yes"}}).swap_alt_meta(tk), False)
check("not a rule that isn't a table", Fake([tk], {tk.id: "passthrough"}).swap_alt_meta(tk), False)
f = Fake([tk], swap)
f.can_grab = False
check("not under --no-grab", f.swap_alt_meta(tk), False)

print("FAILED: " + ", ".join(failures) if failures else "all passed", flush=True)
sys.exit(1 if failures else 0)
