#!/usr/bin/env python3
"""Offline characterization test of the input relay's control socket protocol
(Relay.control_command): for each datagram, which of the relay's parts it reaches, with what,
what it replies, and which state it changes, from this user or another, from a bound address
or an unbound one.

The expected results are in control-golden.json, recorded from the relay, so a change to its
dispatch that isn't meant to change the protocol shows up here. A change that means to
change the protocol records them again with --record, and the diff of that file shows what
changed. Each case runs on a new Relay whose parts are recorders: no devices, sockets the relay
serves, services or the live relay.

  input/test/control-test.py [--record] [RELAY]   (default: input/input-relay.py next to this folder)
"""
import importlib.util
import json
import os
import socket
import sys
import tempfile
import types
os.environ["FT_KWIN_EI"] = "0"  # the relay's wheel sender stays off the live desktop's KWin

HERE = os.path.dirname(os.path.abspath(__file__))
GOLDEN = os.path.join(HERE, "control-golden.json")
args = sys.argv[1:]
record = "--record" in args
args = [a for a in args if a != "--record"]
relay_path = args[0] if args else os.path.join(HERE, "..", "input-relay.py")
relay = importlib.util.module_from_spec(importlib.util.spec_from_loader("relay", loader=None))
relay.__file__ = os.path.abspath(relay_path)
sys.path.insert(0, os.path.dirname(os.path.abspath(relay_path)))  # its game_pause and vrws
with open(relay_path) as f:
    exec(compile(f.read(), relay_path, "exec"), relay.__dict__)
gp = relay.game_pause

UID = os.getuid()
OTHER = UID + 1
NOW = 100.0
ADDR = b"\0ft_control_test_client"


class Stub:
    """Anything the relay may start in the background: does nothing."""

    connected = False
    busy = False
    keep = ()
    hands_with_desktop = False

    def __init__(self, *args, **kw):
        self.stopped = {"units": [], "remote": False, "desktop": None}

    def __getattr__(self, name):
        return lambda *a, **k: None

    def snapshot(self):
        return dict(self.stopped)


class FakeVirtual:
    def release_all(self):
        pass

    def emit(self, etype, code, value):
        pass

    def sync(self):
        pass


tag = "ft_control_test"  # fixed: the names are in the recorded results (nothing binds them)
for name in ("SCREENS", "HELPER", "FLOAT", "GAZED", "VOICE", "FRUNNER"):
    setattr(relay, name, f"\0{tag}_{name.lower()}")
OUT = tempfile.mkdtemp(prefix="ft-control-test-")
gp.STATE_PATH = os.path.join(OUT, "pause.json")
gp.SCREENS, gp.HELPER = relay.SCREENS, relay.HELPER
gp.PARK_PATH = os.path.join(OUT, "frametop-hands", "park")
gp.CONTROLLERS_PATH = os.path.join(OUT, "frametop-hands", "controllers")
gp.SOUNDS = {True: os.path.join(OUT, "no-pause.oga"), False: os.path.join(OUT, "no-resume.oga")}
gp.Worker, gp.ControllerWatch = Stub, Stub
LOG = []
relay.log = lambda *a: LOG.append(" ".join(map(str, a)))
relay.read_config = lambda path=None: {}
real_read_rules = relay.read_rules
relay.read_rules = lambda path=None: real_read_rules(os.path.join(OUT, "no-rules.json"))
relay.ft_palm_menu.PATH = os.path.join(OUT, "frametop-palm.txt")
with open(relay.ft_palm_menu.PATH, "w") as palm_file:
    palm_file.write("menu\t1\tscreens_toggle\tScreens\nmenu\t0\tdock_all\tHidden\nmenu\t1\trun:my-cmd\tMine\n"
                    "quick\t1\tprofile:Work desk\tDesk\nquick\t1\tno_such_action\tBad\neyes\t1\tgaze_quickcal\tEyes\n")
control = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
screens_sock = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM | socket.SOCK_NONBLOCK)


def plain(v):
    """v as JSON keeps it: bytes as text, tuples and deques as lists, sets sorted."""
    if isinstance(v, bytes):
        return v.decode(errors="replace")
    if isinstance(v, dict):
        return {str(plain(k)): plain(x) for k, x in v.items()}
    if isinstance(v, (set, frozenset)):
        return sorted(plain(x) for x in v)
    if isinstance(v, (list, tuple)) or type(v).__name__ == "deque":
        return [plain(x) for x in v]
    if isinstance(v, float):
        return round(v, 6)
    if isinstance(v, types.SimpleNamespace):
        return "the pointer"  # (new_relay's, handed to a recorded part)
    return v


class Recorder:
    """A part of the relay (its pause, its gamepad mode, its screens socket) that records each
    call: "part.method(args)". returns: what a method gives back, by name."""

    def __init__(self, name, calls, returns=None, **attrs):
        self._name, self._calls, self._returns = name, calls, returns or {}
        self.__dict__.update(attrs)

    def __getattr__(self, method):
        if method.startswith("_"):
            raise AttributeError(method)

        def call(*a, **k):
            self._calls.append([f"{self._name}.{method}", plain(list(a)), plain(k)])
            return self._returns.get(method)
        return call


# The relay's own methods a command hands off to: recorded, not run.
HANDOFFS = ("vr_button", "vr_bind", "text_field", "host_message", "type_text", "kb_tell", "kb_gone", "reply",
            "load_config", "apply_roles")


def new_relay(gamepad_returns=None):
    r = relay.Relay(FakeVirtual(), FakeVirtual(), control, screens_sock, can_grab=False, stored={})
    r.floatd_owed = False  # (no ft-floatd here to hear of the list)
    calls = []
    r.pause = Recorder("pause", calls, returns={"status": {"t": "pause", "paused": False}}, paused=False,
                       game=False)
    r.gamepad = Recorder("gamepad", calls, returns=gamepad_returns)
    r.screens_sock = Recorder("screens_sock", calls)
    for name in HANDOFFS:
        setattr(r, name, (lambda n: lambda *a, **k: calls.append([n, plain(list(a)), plain(k)]))(name))
    r.lease.conf = None
    sent = []
    pointer = types.SimpleNamespace(active=False, last_used=0.0, gaze_awake_until=0.0,
                                    send=lambda *a: sent.append(plain(list(a))))
    r.lease.current = pointer
    return r, calls, pointer, sent


def state(r, pointer, sent):
    return {
        "desktop_until": r.desktop_until, "shown_until": r.shown_until,
        "text_input": plain(r.text_input), "text_input_until": r.text_input_until,
        "calpanel_until": r.calpanel_until, "vr_capture_until": r.vr_capture_until,
        "tile_focus_until": r.tile_focus_until,
        "app_keys_until": r.apps.until,
        "watchers": plain(r.watchers),
        "kb": [plain(r.kb.addr), r.kb.until, r.kb.said], "typing_queue": plain(r.typing.queue),
        "pointer": [pointer.active, pointer.last_used, pointer.gaze_awake_until, sent],
    }


def run(text, uid=UID, addr=ADDR, kb_addr=None, paused=False, game=False, no_pointer=False, gamepad_returns=None):
    """One datagram, text, on a new relay: what it did. gamepad_returns: what its gamepad mode's
    methods give back, by name (nothing, else)."""
    r, calls, pointer, sent = new_relay(gamepad_returns)
    r.pause.paused = paused
    r.pause.game = game
    if kb_addr is not None:
        r.kb.addr = kb_addr
    if no_pointer:
        r.lease.current = None
    # Programs and your commands: recorded, not run.
    relay.subprocess.Popen = lambda argv, **k: calls.append(["Popen", [str(a).replace(relay.REPO, "REPO") for a in argv]])
    relay.ft_commands.run_named = lambda name: (calls.append(["run_named", name]), (0, f"{name}: started"))[1]
    before = state(r, pointer, sent)
    data = text.encode()
    words = data.decode(errors="replace").split()
    cmd = words[0] if words else ""
    LOG.clear()
    try:
        r.control_command(cmd, words, data, addr, 4242, uid, NOW)
        raised = None
    except Exception as e:  # handle_control logs it and goes on; the type is what's kept
        raised = type(e).__name__
    after = state(r, pointer, sent)
    return {"calls": calls, "changed": {k: v for k, v in after.items() if before[k] != v},
            "log": list(LOG), "raised": raised}


# (label, datagram, options): every command and its main branches.
CASES = [("empty", "", {}), ("unknown, bound", "frobnicate 1", {}), ("unknown, unbound", "frobnicate 1", {"addr": b""})]
for w in ("keyboard desktop 1 0", "keyboard desktop 1 1", "keyboard steam 0", "keyboard desktop", "keyboard"):
    CASES += [(w, w, {}), (w + ", other user", w, {"uid": OTHER}), (w + ", paused", w, {"paused": True})]
CASES += [
    ("vrbtn ok", "vrbtn left/view 1", {}), ("vrbtn release", "vrbtn right/a 0", {}),
    ("vrbtn bad button", "vrbtn left/nose 1", {}), ("vrbtn bad value", "vrbtn left/view 2", {}),
    ("vrbtn short", "vrbtn left/view", {}),
    ("vrhello", "vrhello", {}), ("vrhello unbound", "vrhello", {"addr": b""}),
    ("vrgame 1", "vrgame 1", {}), ("vrgame 0", "vrgame 0", {}), ("vrgame bare", "vrgame", {}),
    ("vrdash 1", "vrdash 1", {}), ("vrdash 0", "vrdash 0", {}), ("vrdash long", "vrdash 1 2", {}),
    ("gamepad desktop", "gamepad desktop", {}), ("gamepad game", "gamepad game", {}), ("gamepad off", "gamepad off", {}),
    ("gamepad remote, other user", "gamepad remote", {"uid": OTHER}), ("gamepad bad", "gamepad nope", {}),
    ("gamepad game with its app", "gamepad game 2868840", {}), ("gamepad game, app no number", "gamepad game x", {}),
    ("gamepad remote with an app", "gamepad remote 2868840", {}),
    ("holdgrip left", "holdgrip left", {}), ("holdgrip off", "holdgrip off", {}),
    ("holdgrip bad", "holdgrip up", {}), ("holdgrip, other user", "holdgrip left", {"uid": OTHER}),
    ("vrpad ok", "vrpad 1 0 0 0 0 0 0", {}), ("vrpad other user", "vrpad 1 0 0 0 0 0 0", {"uid": OTHER}),
    ("vrpad junk", "vrpad a b c d e f g", {}), ("vrpad short", "vrpad 1 0", {}),
    ("vrgrips", "vrgrips", {}), ("vrgrips other user", "vrgrips", {"uid": OTHER}), ("vrgrips with more", "vrgrips 1", {}),
    ("pause on", "pause on", {}), ("pause off gesture", "pause off gesture", {}),
    ("pause toggle", "pause toggle", {}), ("pause ?", "pause ?", {}), ("pause ? unbound", "pause ?", {"addr": b""}),
    ("pause on, other user", "pause on", {"uid": OTHER}),
    ("pause enforce", "pause enforce", {}), ("pause defer remote", "pause defer remote", {}),
    ("pause enforce, other user", "pause enforce", {"uid": OTHER}),
    ("pause enforce unbound", "pause enforce", {"addr": b""}), ("pause bare", "pause", {}),
    ("pause bad", "pause sideways", {}),
    ("textfield 1", "textfield 1", {}), ("textfield 0", "textfield 0", {}),
    ("textfield 1 renew", "textfield 1 renew", {}), ("textfield 1 unbound", "textfield 1", {"addr": b""}),
    ("textfield 1, other user", "textfield 1", {"uid": OTHER}), ("textfield bad", "textfield 2", {}),
    ("remoteclick", "remoteclick", {}), ("remoteclick, other user", "remoteclick", {"uid": OTHER}),
    ("kbturn begin", "kbturn begin", {}), ("kbturn move", "kbturn move " + " ".join(["0.5"] * 12), {}),
    ("kbturn move, short", "kbturn move 1 2 3", {}), ("kbturn, other user", "kbturn begin", {"uid": OTHER}),
    ("tilefocus 1", "tilefocus 1", {}), ("tilefocus 0", "tilefocus 0", {}),
    ("tilefocus 1, other user", "tilefocus 1", {"uid": OTHER}), ("tilefocus bad", "tilefocus 3", {}), ("tilefocus 2", "tilefocus 2", {}),
    ("appkeys 1", "appkeys 1", {}), ("appkeys 1 with a session and a name", "appkeys 1 7 Helio Glass", {}), ("appkeys 0 with more", "appkeys 0 7", {}), ("appkeys 0", "appkeys 0", {}),
    ("shortcuts ask", "shortcuts 101 ask computer frame-1", {}), ("shortcuts on, other user", "shortcuts 101 on computer frame-1", {"uid": OTHER}),
    ("shortcuts for nothing", "shortcuts 101 ask window x", {}), ("shortcuts, arity", "shortcuts 101 ask", {}),
    ("keyboard with an app panel", "keyboard desktop 1 0 1 1 0 0 app helio 1 Helio Glass", {}),
    ("appkeys 1, other user", "appkeys 1", {"uid": OTHER}), ("appkeys bad", "appkeys 2", {}),
    ("action tile_left (the key list's)", "action tile_left", {}), ("action keys_list (not runnable)", "action keys_list", {}),
    ("hostdev ok", "hostdev pc.1 mouse x", {}), ("hostev keyboard", "hostev pc-2 keyboard 1 30 1", {}),
    ("hostbye", "hostbye pc mouse", {}), ("hostdev bad id", "hostdev pc/1 mouse", {}),
    ("hostdev bad kind", "hostdev pc pad", {}), ("hostdev other user", "hostdev pc mouse", {"uid": OTHER}),
    ("type", "type hello there", {}), ("type other user", "type hi", {"uid": OTHER}),
    ("kbhello first", "kbhello 1", {}), ("kbhello closed", "kbhello 0", {}),
    ("kbhello restarted", "kbhello", {"kb_addr": b"\0old_kb"}), ("kbhello same", "kbhello 1", {"kb_addr": ADDR}),
    ("kbhello unbound", "kbhello 1", {"addr": b""}), ("kbhello other user", "kbhello 1", {"uid": OTHER}),
    ("kbkey", "kbkey 30 1", {"kb_addr": ADDR}), ("kbkey not hello'd", "kbkey 30 1", {}),
    ("kbkey big", "kbkey 999 1", {"kb_addr": ADDR}), ("kbkey bad value", "kbkey 30 2", {"kb_addr": ADDR}),
    ("kbtext", "kbtext héllo  wörld", {"kb_addr": ADDR}), ("kbtext other user", "kbtext x", {"kb_addr": ADDR, "uid": OTHER}),
    ("kbpanel show", "kbpanel show", {}), ("kbpanel hide other", "kbpanel hide", {"uid": OTHER}),
    ("kbpanel bad", "kbpanel spin", {}),
    ("kbpoke hover", "kbpoke left hover", {}), ("kbpoke press xyz", "kbpoke right press 0.1 -0.25 1.5", {}),
    ("kbpoke bad coord", "kbpoke right press 0.1 x 1", {}), ("kbpoke bad side", "kbpoke up hover", {}),
    ("kbpoke other user", "kbpoke left hover", {"uid": OTHER}),
    ("calpanel 1", "calpanel 1", {}), ("calpanel 0", "calpanel 0", {}), ("calpanel other", "calpanel 1", {"uid": OTHER}),
    ("gazeawake 1", "gazeawake 1", {}), ("gazeawake 0", "gazeawake 0", {}),
    ("gazeawake no pointer", "gazeawake 1", {"no_pointer": True}),
    ("gazewoke", "gazewoke", {}), ("gazewoke no pointer", "gazewoke", {"no_pointer": True}),
    # (gamepad mode keeps the pointer aside: the relay's stays off, where the one above comes on)
    ("gazewoke, gamepad mode has the pointer aside", "gazewoke", {"gamepad_returns": {"gaze_woke": True}}),
    ("devices", "devices", {}), ("devices unbound", "devices", {"addr": b""}),
    ("watch", "watch", {}), ("watch 5", "watch 5", {}), ("watch long", "watch 9999", {}), ("watch junk", "watch x", {}),
    ("reload", "reload", {}), ("reload no pointer", "reload", {"no_pointer": True}),
    ("vrcapture", "vrcapture", {}), ("vrcapture 0", "vrcapture 0", {}), ("vrcapture long", "vrcapture 500", {}),
    ("action screens_toggle", "action screens_toggle", {}), ("action dock_all", "action dock_all", {}),
    ("action pause_toggle", "action pause_toggle", {}),
    ("action screens_toggle, paused", "action screens_toggle", {"paused": True}),
    ("action pause_toggle, paused", "action pause_toggle", {"paused": True}),
    ("action screens_toggle, other user", "action screens_toggle", {"uid": OTHER}),
    ("action not a menu one", "action left", {}), ("action run:", "action run:x", {}),
    ("action keys:", "action keys:125+32", {}), ("action unbound", "action dock_all", {"addr": b""}),
    ("action keyboard_toggle (Frametop Settings' button)", "action keyboard_toggle", {}),
    ("action gaze_quickcal (the palm's, not a menu one)", "action gaze_quickcal", {}),
    ("palm screens_toggle", "palm screens_toggle", {"addr": b""}),
    ("palm screens_toggle, paused", "palm screens_toggle", {"paused": True}),
    ("palm screens_toggle, other user", "palm screens_toggle", {"uid": OTHER}),
    ("palm dock_all (hidden there)", "palm dock_all", {}),
    ("palm dictate (not there)", "palm dictate", {}),
    ("palm run: not there", "palm run:other", {}),
    ("palm run:my-cmd", "palm run:my-cmd", {"addr": b""}),
    ("palm run:my-cmd, paused", "palm run:my-cmd", {"paused": True}),
    ("palm run:my-cmd, other user", "palm run:my-cmd", {"uid": OTHER}),
    ("palm profile: with a space", "palm profile:Work desk", {}),
    ("palm an unknown action there", "palm no_such_action", {}),
    ("palm gaze_quickcal", "palm gaze_quickcal", {"addr": b""}),
    ("palm gaze_quickcal, no pointer", "palm gaze_quickcal", {"addr": b"", "no_pointer": True}),
    ("palm gaze_quickcal, paused", "palm gaze_quickcal", {"paused": True}),
    # Open Frametop: ft-screens adds it to the card without the desktop, with no line in the file
    ("palm desktop_start (the card's own)", "palm desktop_start", {"addr": b""}),
    ("palm desktop_start, paused", "palm desktop_start", {"paused": True}),
    ("palm desktop_start, in a VR game (auto pause off)", "palm desktop_start", {"game": True}),
    ("palm desktop_start, other user", "palm desktop_start", {"uid": OTHER}),
]
# Wrong word counts: each command with a word too many or too few.
for w in ("vrbtn left/view 1 2", "vrhello 1", "vrgame 1 2", "vrdash", "gamepad", "gamepad desktop 1", "vrpad",
          "vrpad 1 0 0 0 0 0 0 0", "pause on off", "textfield", "textfield 1 renew 2", "hostdev pc", "hostev pc",
          "hostbye", "type", "kbhello 1 2", "kbkey 30", "kbkey 30 1 2", "kbtext", "kbpanel", "kbpanel show 1",
          "kbpoke left", "kbpoke right press 0.1 0.2", "calpanel", "calpanel 1 2", "gazeawake", "gazeawake 1 2",
          "gazewoke 1", "devices 1", "watch 5 6", "reload 1", "vrcapture 1 2", "action",
          "action dock_all 1", "palm"):
    CASES.append((w + ", arity", w, {"kb_addr": ADDR} if w.startswith("kb") else {}))


def any_uid(case):
    """The case with the other user's uid as OTHER: the fixture holds whoever runs the test."""
    text = json.dumps(case, ensure_ascii=False)
    text = text.replace(f'"uid": {OTHER}', '"uid": "OTHER"').replace(f"another user ({OTHER})", "another user (OTHER)")
    return json.loads(text)


def results():
    out = {}
    for label, text, opts in CASES:
        assert label not in out, label
        out[label] = any_uid({"datagram": text, **{k: plain(v) for k, v in opts.items()}, **run(text, **opts)})
    return out


got = results()
if record:
    with open(GOLDEN, "w") as f:
        json.dump(got, f, indent=1, sort_keys=True, ensure_ascii=False)
        f.write("\n")
    print(f"recorded {len(got)} cases in {GOLDEN}")
    sys.exit(0)
with open(GOLDEN) as f:
    want = json.load(f)
failures = []
for label in sorted(set(want) | set(got)):
    w, g = want.get(label), json.loads(json.dumps(got.get(label)))
    ok = w == g
    print(("ok    " if ok else "FAIL  ") + label + ("" if ok else f"\n  got  {g}\n  want {w}"), flush=True)
    if not ok:
        failures.append(label)
print(f"{len(got) - len(failures)} of {len(set(want) | set(got))} cases as recorded")

# The sender's pid and uid, from the kernel's credentials in a datagram's ancillary data.
peer_creds = getattr(relay, "peer_creds", None)
if peer_creds:
    for label, anc, want_creds in (
            ("credentials", [(socket.SOL_SOCKET, socket.SCM_CREDENTIALS, relay.CREDS.pack(41, 1000, 1000))], (41, 1000)),
            ("no ancillary data", [], (None, None)),
            ("other ancillary data only", [(socket.SOL_SOCKET, socket.SCM_RIGHTS, b"\0" * 4)], (None, None))):
        ok = peer_creds(anc) == want_creds
        print(("ok    " if ok else "FAIL  ") + "peer_creds: " + label, flush=True)
        if not ok:
            failures.append("peer_creds: " + label)
sys.exit(1 if failures else 0)
