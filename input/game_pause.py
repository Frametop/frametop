"""Pause Frametop for VR games, so it leaves the headset's CPU and GPU to the game. The input
relay (input-relay.py) runs this: it's the one part of Frametop that always runs.

Paused:
  - The gaze service stops (frametop-gaze: ft-gazed, ft-gaze, our own eye tracker ft-eyes, the
    gaze panel), and with it every read of SteamVR's eye tracking. Our frame grabber, the root
    service ft-eyegrab, goes idle by itself 3 seconds after ft-eyes stops asking for frames.
  - Hand tracking stops if it runs (frametop-camd, frametop-hands). With hand interaction on
    (POINTER_HANDS=1) it's parked instead (PARK_PATH: ft-hands stops processing and ft-camd stops
    copying, the models stay loaded), and it unparks while the dashboard is open, so the hands work
    there during the game. Without hand interaction the park still holds ft-cutouts' tracker,
    which pausing doesn't stop. With HANDS_MODE=always it keeps running, unparked: the hands show
    in the game (hands/handsmode.py), and with hand controllers on (HANDS_CONTROLLERS, on by
    default) the game gets them as Frame controllers (pointer/driver/hands/README.md).
  - The desktop, by "pause_desktop": "hide" (the default) hides every screen and floating window
    and slows the desktop down ("pause on" to ft-screens: KWin gets one frame callback a second
    instead of 90, so it and the apps on it hardly draw), and remote desktop stops if it runs
    (session/remote-ctl.sh: krdp, Xvnc, FreeRDP). Windows stay open. "close" closes the desktop
    (desktops.sh stop): its windows close, and resuming starts it again (about 12 seconds), in
    its start profile if it has one. A panel set to Float in World (screens/gamefloat.h) stays
    shown through a game, at its usual frame rate, so while one is set (screens_float) "close"
    hides the desktop instead: closing it would take that panel too.
  - In the relay: the 3D mouse lets go and the mouse is a plain mouse for SteamVR, typing goes to
    Steam, and mapped buttons and key combinations do nothing but PAUSED_ACTIONS and commands.
Resuming starts again only what pausing stopped. The pointer helper and ft-powerd keep running:
they cost little, and the helper is what says a VR game started.

Toggled by:
  - The pause_toggle action: a mouse button, a key combination, or a controller button outside
    games (the pointer helper only reads those outside games).
  - A controller gesture, by default both thumbsticks clicked together twice ("pause_gesture").
    It's read from vrserver's web socket (vrws.py), which works in games and takes nothing from
    them, so the game sees the clicks too. Once it goes off, it's ignored for GESTURE_COOLDOWN:
    on 2026-10-16 a resume was followed by a pause 2 s later, which left Frametop paused.
    A gesture on both controllers, with only one of them connected, is that controller's button
    alone, clicked twice (one_controller).
  - input/ft-pause on|off|toggle|status, which uses the relay's control socket
    ("pause on|off|toggle|?").
  - VR games, with "pause_auto" (on by default): the pointer helper says "vrgame 1|0" as a SteamVR
    scene app starts and ends (and every 5 seconds). A game starting pauses; a pause that starts
    while a game runs ends RESUME_DELAY after the game does, unless another game starts first.
    It can't be toggled back on during a game (user, 2026-12-08: resuming in a game "just kills
    performance and it's not reliable"): every way of resuming waits for the game's end, and a
    pause that starts during a game, by itself or toggled, ends with it. A pause that starts outside
    a game lasts until it's toggled off. Nor does the desktop start during a game ("game", which
    frametop-session.sh asks before it starts one).

Settings in ~/.config/frametop-input.json (Frametop Settings, Game optimization page): "pause_auto"
(bool), "pause_gesture" ({"buttons": one or two controller buttons, "presses": 1 or 2}, or null
for none; one button always takes two presses), "pause_desktop" ("hide" or "close"), and
"pause_sound" (a sound on pause and resume; bool). The state outlives a relay restart in
STATE_PATH, and a desktop that starts while paused is told (screens_seen), so it hides too. Its
session asks the relay to stop the hand tracking it starts ("pause enforce"), and to leave remote
access to the resume ("pause defer remote"). ft-screens says whether it's paused in its report
every second, and one out of step is told again (screens_report).
"""
import json
import os
import queue
import socket
import subprocess
import sys
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "conf"))
import ft_store  # noqa: E402  (files written by a temp file of their own and a rename)
import holdgrip  # noqa: E402
import padpace  # noqa: E402
import vrws  # noqa: E402

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DESKTOPS = os.path.join(REPO, "desktops.sh")
REMOTE_CTL = os.path.join(REPO, "session", "remote-ctl.sh")
RELAY = "\0frametop_relay"
SCREENS = "\0ft_screens"
HELPER = "\0ft_pointer_helper"
STATE_PATH = f"/run/user/{os.getuid()}/frametop-pause.json"
# User services that pausing stops, if they run.
UNITS = ("frametop-gaze.service", "frametop-hands.service", "frametop-camd.service")
# With hand interaction on (POINTER_HANDS=1), pausing parks hand tracking instead of stopping it, so
# the hands are there when the dashboard opens during the game: ft-hands stops processing while
# PARK_PATH exists (and ft-camd stops copying frames for it), and starts again within a palm search
# (about 200 ms) once it goes. The pointer helper says when the dashboard opens and closes ("vrdash").
# The park is written whenever Frametop is paused (but HANDS_MODE=always and the dashboard), so it
# also holds ft-cutouts' tracker, whose transient units aren't in UNITS.
HAND_UNITS = ("frametop-hands.service", "frametop-camd.service")
PARK_PATH = f"/run/user/{os.getuid()}/frametop-hands/park"
# There while hand controllers are on (HANDS_CONTROLLERS, on by default): the ft_pointer driver puts
# the hands into SteamVR as controllers whenever hand tracking runs (pointer/driver/hands/
# handcontrollers.h), and the pointer helper's hand ray then works only Frametop's panels.
CONTROLLERS_PATH = f"/run/user/{os.getuid()}/frametop-hands/controllers"
# A VR game runs: ft-handview stops drawing the hands (the game draws its own; user, 2026-12-06,
# Frametop's drawing with The Light Brigade running hung the GPU until the game lost its device).
IN_GAME_PATH = f"/run/user/{os.getuid()}/frametop-hands/in-game"
# ...and the dashboard is closed: the ft_pointer driver aims the hand controllers as held controllers,
# the hand's own turn, not the shoulder's ray (pointer/driver/hands/rayaim.h).
GAME_AIM_PATH = f"/run/user/{os.getuid()}/frametop-hands/game-aim"
# What still works while paused, besides commands ("command:CMD"): the toggle itself, Steam's menu,
# and dictation (Frametop Voice types into games too).
PAUSED_ACTIONS = ("pause_toggle", "steam_menu", "dictate", "dictate_hold", "release_keys")
DEFAULT_GESTURE = {"buttons": ["left/thumbstick", "right/thumbstick"], "presses": 2}
DESKTOP_MODES = ("hide", "close")
SOUNDS = {True: "/usr/share/sounds/ocean/stereo/device-removed.oga",
          False: "/usr/share/sounds/ocean/stereo/device-added.oga"}
RESUME_DELAY = 5.0  # after a VR game ends: loading the next one can end one scene app and start another
GAME_STALE = 12.0  # the helper repeats "vrgame" every 5 s; silence this long means no game (or no SteamVR)
CHORD_WINDOW = 0.3  # a two-button gesture's buttons go down within this of each other
DOUBLE_WINDOW = 0.7  # a double press's second press comes within this of the first
GESTURE_COOLDOWN = 3.0  # once the gesture goes off, it's ignored this long (a triple press, a repeat)
LOOKUP_EVERY = 30.0  # the controllers are looked up again this often (and sooner when they may have changed)
LOOKUP_GAP = 3.0  # but not more often than this for a message from a device it doesn't know


def device_of(text):
    """A web socket message's "device", without parsing all of it (there are about 160 a second)."""
    at = text.find('"device"')
    if at < 0:
        return None
    start = text.find('"', text.find(":", at) + 1)
    end = text.find('"', start + 1)
    return text[start + 1:end] if 0 <= start < end else None


def gesture_of(rules, buttons):
    """The rules' pause gesture as (buttons, presses), or None for none. `buttons` are the
    controller buttons there are (the relay's VR_BUTTONS)."""
    spec = rules.get("pause_gesture", DEFAULT_GESTURE)
    if not isinstance(spec, dict) or not isinstance(spec.get("buttons"), list):
        return None
    chosen = tuple(dict.fromkeys(b for b in spec["buttons"] if b in buttons))[:2]
    if not chosen:
        return None
    return chosen, 1 if len(chosen) == 2 and spec.get("presses") == 1 else 2


def one_controller(buttons, sides):
    """A two-button gesture with a button on each controller, while only one of the two is connected
    (`sides`: the sides there are): that one's button alone, pressed twice, so a single controller
    can still pause. None otherwise."""
    by_side = {b.split("/", 1)[0]: b for b in buttons}
    if len(buttons) != 2 or len(by_side) != 2:
        return None
    there = [b for side, b in by_side.items() if side in sides]
    return (there[0],) if len(there) == 1 else None


def settings_of(rules, buttons):
    return {"auto": rules.get("pause_auto", True) is not False,
            "gesture": gesture_of(rules, buttons),
            "desktop": rules.get("pause_desktop") if rules.get("pause_desktop") in DESKTOP_MODES else "hide",
            "sound": rules.get("pause_sound", True) is not False}


class Gesture:
    """The pause gesture, from button presses and releases. A press of a two-button gesture is
    both buttons going down within CHORD_WINDOW of each other, so a button held for a while (to
    sprint, say) and the other clicked doesn't count. Two presses within DOUBLE_WINDOW make a
    double press. Once it goes off, it's ignored for GESTURE_COOLDOWN."""

    def __init__(self, buttons, presses):
        self.buttons, self.presses = tuple(buttons), presses
        self.down = {}  # button -> when it went down
        self.first = None  # when the first press of a double press was
        self.fired = None
        self.ignored = None  # a gesture the cooldown dropped: how long after the last one (for the log)

    def reset(self):
        self.down.clear()
        self.first = None

    def feed(self, button, pressed, now):
        """A button's state; True when it completes the gesture."""
        if button not in self.buttons:
            return False
        if not pressed:
            self.down.pop(button, None)
            return False
        if button in self.down:
            return False  # still down
        self.down[button] = now
        if len(self.down) < len(self.buttons) or now - min(self.down.values()) > CHORD_WINDOW:
            return False
        if self.presses == 2 and (self.first is None or now - self.first > DOUBLE_WINDOW):
            self.first = now
            return False
        self.first = None
        if self.fired is not None and now - self.fired < GESTURE_COOLDOWN:
            self.ignored = now - self.fired
            return False
        self.fired = now
        return True


class TouchTracker:
    """Who holds a controller, for the pointer helper's handoff arbiter (pointer/helper/handoff.h):
    per side, whether any touch sensor of that side's controller is touched, a button of it went
    down, or it's gone. Fed the web socket's messages; returns the datagrams for the helper, only
    on a change:
      ctl <side> touch 0|1   any touch component of that side's controller(s) is true
      ctl <side> press       a click component went down
      ctl <side> gone        no controller on that side any more
      ctl ws 0|1             the web socket is up or down (ControllerWatch sends these)
    A side can have more than one controller (the testbench's synthetic ones beside a real one):
    any of them counts. vrserver's first message for a subscription has every component, so the
    state is known from the start; its clicks aren't presses."""

    def __init__(self):
        self.sides = {}  # root path -> side
        self.touch = {}  # root path -> {component: bool}
        self.clicks = {}  # root path -> {component: bool}
        self.sent = {}  # side -> the touch value last sent

    def set_sides(self, sides):
        """The controllers there are now ({root path: side}); "gone" for a side that has none left."""
        out = []
        for path in list(self.sides):
            if path not in sides:
                self.touch.pop(path, None)
                self.clicks.pop(path, None)
        old = set(self.sides.values())
        self.sides = dict(sides)
        for side in sorted(old - set(self.sides.values())):
            self.sent.pop(side, None)
            out.append(f"ctl {side} gone")
        for side in sorted(set(self.sides.values())):  # a touched controller of a side went
            if side in self.sent and self.sent[side] != self.side_touched(side):
                self.sent[side] = self.side_touched(side)
                out.append(f"ctl {side} touch {int(self.sent[side])}")
        return out

    def side_touched(self, side):
        return any(v for p, comps in self.touch.items() if self.sides.get(p) == side for v in comps.values())

    def feed(self, path, components):
        side = self.sides.get(path)
        if side is None:
            return []
        out = []
        first = path not in self.clicks
        clicks = self.clicks.setdefault(path, {})
        touch = self.touch.setdefault(path, {})
        pressed = False
        for name, value in components.items():
            if name.endswith("/touch"):
                touch[name] = bool(value)
            elif name.endswith("/click"):
                if value and not clicks.get(name, False) and not first:
                    pressed = True
                clicks[name] = bool(value)
        if pressed:
            out.append(f"ctl {side} press")
        now = self.side_touched(side)
        if self.sent.get(side) != now:
            self.sent[side] = now
            out.append(f"ctl {side} touch {int(now)}")
        return out

    def snapshot(self):
        """Every side's touch state, as datagrams (for a helper that just started)."""
        return [f"ctl {side} touch {int(self.side_touched(side))}" for side in sorted(set(self.sides.values()))]


# Gamepad mode's pad (vrpad.py) from the raw components: each side's buttons as XInput's bits (the
# Frame controllers are a split pad: View, the d-pad, a bumper, trigger and stick on the left; Menu,
# A, B, X, Y, a bumper, trigger and stick on the right). The grips are no pad buttons: both squeezed
# for GRIPS_HOLD, then let go, is the way out of gamepad mode (GripsHeld). Let go first, because our
# lasers come back as the mode ends, and while SteamVR's laser is on a squeezed grip switches that
# hand into SteamVR's own gamepad mode (headset logs, 2026-12-10: the mode left with both grips, and
# 15 ms later SteamVR had the left hand in its own).
PAD_BUTTONS = {
    "left": {"/input/view/click": 0x0020, "/input/dpad_up/click": 0x0001, "/input/dpad_down/click": 0x0002,
             "/input/dpad_left/click": 0x0004, "/input/dpad_right/click": 0x0008,
             "/input/bumper/click": 0x0100, "/input/thumbstick/click": 0x0040},
    "right": {"/input/menu/click": 0x0010, "/input/a/click": 0x1000, "/input/b/click": 0x2000,
              "/input/x/click": 0x4000, "/input/y/click": 0x8000, "/input/bumper/click": 0x0200,
              "/input/thumbstick/click": 0x0080},
}
PAD_REPEAT = 0.25  # the pad's state again this often while nothing changes (vrpad.STALE)
PAD_SETTLE = 0.2  # a gamepad mode's first state goes out this long after its controllers were asked for
GRIP_SQUEEZED = 0.9  # a grip's value from here counts as its click
GRIP_LET_GO = 0.2  # ...and below here it's let go
GRIPS_HOLD = 0.3  # both grips squeezed this long leave gamepad mode (not a clench in passing)
GRIPS_LET_GO = 2.0  # ...once they're let go, or this long after that (one stuck, or no longer heard)


def _number(v):
    try:
        return float(v)
    except (TypeError, ValueError):
        return 0.0


class PadReader:
    """The pad's state from the controllers' raw components: feed() each message's, state() the
    "vrpad" line's values (buttons, LT, RT, LX, LY, RX, RY). A side with two devices (a leftover
    virtual one, say) gets the buttons of either, and the farther stick and trigger."""

    def __init__(self):
        self.devices = {}  # root path -> {component: value}

    def feed(self, device, components):
        self.devices.setdefault(device, {}).update(components)

    def keep(self, paths):
        self.devices = {p: c for p, c in self.devices.items() if p in paths}

    def state(self, sides):
        buttons, pull, stick = 0, {"left": 0, "right": 0}, {"left": (0, 0), "right": (0, 0)}
        for path, comps in self.devices.items():
            side = sides.get(path)
            if side not in PAD_BUTTONS:
                continue
            for comp, bit in PAD_BUTTONS[side].items():
                if comps.get(comp):
                    buttons |= bit
            pull[side] = max(pull[side], round(min(1.0, max(0.0, _number(comps.get("/input/trigger/value")))) * 255))
            xy = tuple(round(min(1.0, max(-1.0, _number(comps.get(f"/input/thumbstick/{a}")))) * 32767) for a in "xy")
            if abs(xy[0]) + abs(xy[1]) > abs(stick[side][0]) + abs(stick[side][1]):
                stick[side] = xy
        return (buttons, pull["left"], pull["right"], *stick["left"], *stick["right"])

    def squeeze(self, side, sides):
        """How hard that hand's grip is squeezed, 0 to 1."""
        return max((1.0 if comps.get("/input/grip/click") else _number(comps.get("/input/grip/value"))
                    for path, comps in self.devices.items() if sides.get(path) == side), default=0.0)

    def grips(self, sides):
        """Both hands' grips are squeezed (a side with two devices: either's)."""
        squeezed = {sides.get(path) for path, comps in self.devices.items()
                    if comps.get("/input/grip/click") or _number(comps.get("/input/grip/value")) >= GRIP_SQUEEZED}
        return {"left", "right"} <= squeezed

    def grip_down(self, sides):
        """A grip is still squeezed, however little."""
        return any(comps.get("/input/grip/click") or _number(comps.get("/input/grip/value")) >= GRIP_LET_GO
                   for path, comps in self.devices.items() if path in sides)


class GripsHeld:
    """Both grips held for GRIPS_HOLD, then let go: feed(both, down, now) is True once for each such
    squeeze, where down is that either is still squeezed at all."""

    def __init__(self):
        self.since = None  # both squeezed since then, or held long enough and being let go
        self.held = False  # ...for GRIPS_HOLD: waiting for them to be let go
        self.said = False

    def feed(self, both, down, now):
        if self.held:
            if down and now - self.since < GRIPS_HOLD + GRIPS_LET_GO:
                return False
            self.since, self.held, self.said = None, False, down
            return True
        if not both:
            self.since, self.said = None, False
            return False
        if self.said:
            return False  # still the squeeze that was said
        if self.since is None:
            self.since = now
        self.held = now - self.since >= GRIPS_HOLD
        return False


class ControllerWatch(threading.Thread):
    """Follows the Frame controllers on vrserver's web socket for the pause gesture, and sends
    the relay "pause toggle gesture" when it's made. With the touch feed on (hand interaction,
    POINTER_HANDS=1), it also sends the pointer helper who holds a controller (TouchTracker).
    In gamepad mode (set_pad) it sends the relay the pad's state ("vrpad B LT RT LX LY RX RY",
    PadReader) on each change and every PAD_REPEAT, and "vrgrips" once both grips have been
    squeezed for GRIPS_HOLD and let go (the way out). Each gamepad mode reads the pad from nothing: it looks
    the controllers up as it starts and asks for each, which answers with its whole state, and
    sends its first "vrpad" PAD_SETTLE after that, with the answers in it. (One that follows
    another so closely that the reader never saw the mode off keeps the pad it was reading.)
    vrserver now and then stops answering for a controller (vrws.Hearing), so one that is
    connected and says nothing is asked for again at each lookup, and in gamepad mode each second.
    While a controller holds a panel it sends ft-screens that controller's grip (hold_grip, holdgrip.py).
    Reconnects every 5 seconds while SteamVR is away. With no gesture set, no touch feed, no
    gamepad mode and no panel held, it doesn't connect."""

    def __init__(self, log):
        super().__init__(name="pause-gesture", daemon=True)
        self.log = log
        self.lock = threading.Lock()
        self.gesture = None
        self.touch_feed = False
        self.pad = False
        self.pad_starts = 0  # the gamepad modes so far: one that ends and starts within a turn of the session is a new one too
        self.hold = holdgrip.Asked()
        self.tracker = TouchTracker()
        self.resend = False  # the helper (re)started: send it the touch state again
        self.changed = threading.Event()
        self.connected = False
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
        self.lookup_at = None  # look the controllers up again then (see recheck)

    def set_touch_feed(self, on):
        if on != self.touch_feed:
            self.touch_feed = on
            self.log(f"controller touch feed for the pointer helper {'on' if on else 'off'}")
            if not on:
                self.to_helper(["ctl ws 0"])
            self.changed.set()

    def set_pad(self, on):
        if on != self.pad:
            if on:
                self.pad_starts += 1  # (before pad: the session never sees a mode without its start)
            self.pad = on
            self.changed.set()

    def hold_grip(self, word, now):
        """ft-screens' "holdgrip left|right|off": the grip it wants (holdgrip.py)."""
        if self.hold.word(word, now):
            self.changed.set()

    def helper_started(self):
        self.resend = True

    def to_helper(self, msgs):
        for m in msgs:
            try:
                self.sock.sendto(m.encode(), HELPER)
            except OSError:
                pass  # the helper isn't running; it says vrhello when it starts

    def recheck(self, delay=1.5):
        """The controllers' root paths may change soon: the 3D mouse's virtual controller is taking
        or giving back its hand role. SteamVR takes a moment to hand the role over."""
        self.lookup_at = time.monotonic() + delay

    def set_gesture(self, spec):
        """(buttons, presses), or None for no gesture."""
        with self.lock:
            g = self.gesture
            if spec is None:
                self.gesture = None
            elif g is None or (g.buttons, g.presses) != spec:
                self.gesture = Gesture(*spec)
        self.changed.set()

    def current(self):
        with self.lock:
            return self.gesture

    def run(self):
        while True:
            if self.current() is None and not self.touch_feed and not self.pad and not self.hold.side(time.monotonic()):
                if self.connected:
                    self.log("controller reader: no pause gesture, touch feed, gamepad mode or held panel, "
                             "stopped reading the controllers")
                self.connected = False
                self.changed.wait()
                self.changed.clear()
                continue
            try:
                self.session()
            except (OSError, ValueError) as e:  # urllib's errors are OSErrors
                if self.connected:
                    self.log(f"controller reader: SteamVR's web socket went away ({e}); retrying")
                self.connected = False
            if self.touch_feed:
                self.to_helper(["ctl ws 0"])
            self.changed.wait(5)
            self.changed.clear()

    def session(self):
        ws = vrws.VrSocket()
        try:
            ws.open(f"frametop_pause_{os.getpid()}")
            sides = {}  # root path -> side
            next_poll = 0.0
            last_poll = 0.0
            self.tracker = TouchTracker()
            touch_was = False
            alone = None  # the one-controller gesture in use (one_controller), or None
            reader, pad_sent, pad_at, pad_from = PadReader(), None, 0.0, 0.0
            grips = GripsHeld()
            hearing, pad_seen, pad_was = vrws.Hearing(time.monotonic()), None, False
            hold_was, hold_said = None, None

            def ask(paths, at):
                # (again, too: a request is harmless to repeat, and one can stop being answered)
                for path in paths:
                    ws.subscribe(path)
                    hearing.ask(path, at)
            while True:
                g = self.current()
                touch = self.touch_feed
                pad, pad_starts = self.pad, self.pad_starts
                # (gamepad mode has the grips, and no laser to hold a panel with)
                hold = None if pad else self.hold.side(time.monotonic())
                if g is None and not touch and not pad and not hold:
                    return
                if touch and (not touch_was or self.resend):
                    # the feed just started, or the helper restarted: where things stand
                    self.resend = False
                    self.to_helper(["ctl ws 1"] + self.tracker.snapshot())
                touch_was = touch
                now = time.monotonic()
                lookup_at = self.lookup_at
                if lookup_at is not None and now >= lookup_at:
                    self.lookup_at = None
                    next_poll = now
                # A new mode, by count: one that ended and started again while this loop waited
                # for a message or a lookup is one too, though the reader never saw the mode off.
                again = pad and pad_starts != pad_seen
                starting, pad_was = again and not pad_was, pad
                if again:
                    # A squeeze in the last mode says nothing in this one, and the relay keeps
                    # from the game what is down in the first state it gets: that one goes at once.
                    pad_seen, pad_sent, grips = pad_starts, None, GripsHeld()
                if starting:
                    # vrserver tells changes only, and nothing is read with the mode off: a grip
                    # let go after the squeeze that left the last mode would still be down here,
                    # and leave this one, and a stick let go then would still be pushed. So the
                    # pad starts from nothing, and each controller is asked for below: its answer
                    # is its whole state. (A mode the reader never saw off was read all along: its
                    # pad stays, where one from nothing would wait on answers it already has, and
                    # a late answer would make a press of a button that is held: council,
                    # 2026-11-27.)
                    reader = PadReader()
                if starting or (pad and now - last_poll >= LOOKUP_GAP and hearing.quiet(sides, now)):
                    # Gamepad mode starts, or a controller says nothing in it: half a pad is none,
                    # and the grips are the way out. Who is there, and connected, now?
                    next_poll = now
                if now >= next_poll:
                    # A controller connects later, or changes its root path when the 3D mouse's
                    # virtual controller takes or gives back its hand role. Each lookup is an HTTP
                    # request to vrserver, so it's at connect, every LOOKUP_EVERY, when a message
                    # comes from a device not on the list, and when the relay says (recheck).
                    next_poll, last_poll = now + LOOKUP_EVERY, now
                    states = vrws.controller_states()
                    found = {path: side for path, (side, _) in states.items()}
                    hearing.looked_up({path for path, (_, connected) in states.items() if connected}, now)
                    if found != sides:
                        for path in sides.keys() - found.keys():
                            ws.subscribe(path, on=False)
                        # Every one that's left, not only the new: vrserver's cancel ends a
                        # device's subscription under its other path too (vrws.Hearing).
                        ask(found, now)
                        sides = found
                        reader.keep(sides)
                        if g is not None:
                            g.reset()
                        msgs = self.tracker.set_sides(sides)
                        if touch:
                            self.to_helper(msgs)
                    elif starting:
                        ask(sides, now)  # every one: the pad's state as it is now
                    else:
                        ask(hearing.quiet(hearing.on.keys() & sides.keys(), now), now)  # connected, and silent
                    if starting:
                        # The answers come after what vrserver had already sent, and the relay
                        # keeps from the game the buttons that are down in a mode's first state
                        # (vrpad.GamepadMode: they wait for their release). A first state sent
                        # before the answers has none down, and a button held as the mode starts
                        # is then a press in the game (council, 2026-11-27). So the first one
                        # waits for them.
                        pad_from = time.monotonic()
                    if not self.connected:
                        self.connected = True
                        self.log(f"controller reader: following "
                                 f"{' and '.join(sorted(sides.values())) or 'no'} "
                                 f"controller{'s' if len(sides) != 1 else ''} on SteamVR's web socket")
                if hold and hold != hold_was:
                    # Nothing was read of the grips till now: from nothing, and each controller's whole state
                    reader, hold_said = PadReader(), holdgrip.Said()
                    ask(sides, now)
                hold_was = hold
                if pad:
                    ask(hearing.quiet(sides, now), now)  # (whatever the lookup says of it: each QUIET)
                single = None if g is None else one_controller(g.buttons, set(sides.values()))
                if single is None:
                    if alone is not None and g is not None:
                        self.log(f"pause gesture: both controllers are there again, back to {' and '.join(g.buttons)}")
                    alone = None
                elif alone is None or alone.buttons != single:
                    alone = Gesture(single, 2)
                    self.log(f"pause gesture: only one controller, so {single[0]} clicked twice")
                use = alone or g
                wanted = {} if use is None else \
                    {b: (b.split("/", 1)[0], f"/input/{b.split('/', 1)[1]}/click") for b in use.buttons}
                states = []  # the pad's states in this batch, each press and release its own (padpace.merge)
                # (a squeeze under way is timed: looked at again as GRIPS_HOLD runs out)
                for text in ws.messages(timeout=(GRIPS_HOLD / 3 if grips.since is not None else PAD_REPEAT) if pad
                                        else holdgrip.REPEAT if hold else 1.0):
                    device = device_of(text)
                    if device and device not in sides:
                        next_poll = min(next_poll, last_poll + LOOKUP_GAP)  # its root path changed, maybe
                    elif device and (silent := hearing.message(device, time.monotonic())) is not None:
                        self.log(f"controller reader: the {sides[device]} controller had said nothing for "
                                 f"{silent:.0f} s with SteamVR having it connected; asked for its input "
                                 "again, and it's back")
                    # About 160 messages a second, nearly all capacitive sensing: parse only the
                    # few that carry one of the gesture's buttons, or with the touch feed on, the
                    # touch and click ones.
                    feed = touch and device in sides and ("/touch" in text or "/click" in text)
                    # (in gamepad mode, the sticks' and triggers' values too, and a panel's holder's grip)
                    pad_msg = (pad or hold) and device in sides and ("/click" in text or "/value" in text or "/thumbstick/" in text)
                    if not feed and not pad_msg and not any(c in text for _, c in wanted.values()):
                        continue
                    try:
                        msg = json.loads(text)
                    except ValueError:
                        continue
                    side = sides.get(msg.get("device"))
                    components = msg.get("components") or {}
                    if feed:
                        self.to_helper(self.tracker.feed(msg.get("device"), components))
                    if pad_msg:
                        reader.feed(msg.get("device"), components)
                        if pad:
                            padpace.merge(states, reader.state(sides))
                    for button, (s, component) in wanted.items():
                        if s == side and component in components:
                            if use.feed(button, bool(components[component]), time.monotonic()):
                                self.log("pause gesture")
                                try:
                                    self.sock.sendto(b"pause toggle gesture", RELAY)
                                except OSError:
                                    pass
                            elif g.ignored is not None:
                                self.log(f"pause gesture ignored: {g.ignored:.1f} s after the last one")
                                g.ignored = None
                if pad:
                    at = time.monotonic()
                    # (a mode's first state is where things stand: what led to it is no press of its own)
                    for st in states if states and pad_sent is not None else [reader.state(sides)]:
                        if at - pad_from >= PAD_SETTLE and (st != pad_sent or at - pad_at >= PAD_REPEAT):
                            pad_sent, pad_at = st, at
                            try:
                                self.sock.sendto(("vrpad %x %d %d %d %d %d %d" % st).encode(), RELAY)
                            except OSError:
                                pass
                    if grips.feed(reader.grips(sides), reader.grip_down(sides), at):
                        self.log("gamepad mode: both grips squeezed and let go")
                        try:
                            self.sock.sendto(b"vrgrips", RELAY)
                        except OSError:
                            pass
                else:
                    if hold and (line := hold_said.message(hold, reader.squeeze(hold, sides), time.monotonic())):
                        try:
                            self.sock.sendto(line.encode(), SCREENS)
                        except OSError:
                            pass
                    grips = GripsHeld()  # (a squeeze from the last gamepad mode says nothing in the next)
        finally:
            ws.close()


def run(cmd, timeout=30):
    """A command's exit status (None if it couldn't run), its output going nowhere."""
    try:
        return subprocess.run(cmd, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                              stderr=subprocess.DEVNULL, timeout=timeout).returncode
    except (OSError, subprocess.TimeoutExpired):
        return None


def output(cmd, timeout=10):
    try:
        return subprocess.run(cmd, stdin=subprocess.DEVNULL, capture_output=True, text=True,
                              timeout=timeout).stdout
    except (OSError, subprocess.TimeoutExpired):
        return ""


def active(unit):
    """The unit runs, or is on its way up. "activating" is also a unit that systemd starts again
    after a crash (Restart=on-failure): `is-active -q` says no to it, so a pause used to leave
    it, and it came back during the game."""
    return output(["systemctl", "--user", "is-active", unit]).strip() in ("active", "activating", "reloading")


def steamvr_running():
    return active("steamvr.service")


def desktop_running():
    return run(["pgrep", "-x", "ft-screens"], timeout=5) == 0


class Worker(threading.Thread):
    """Does the slow part of pausing and resuming, in order, one job at a time: stopping and
    starting services, remote desktop, and closing or starting the desktop. `stopped` is what
    the last pause stopped, for the resume to start again."""

    def __init__(self, log, save):
        super().__init__(name="pause-worker", daemon=True)
        self.log, self.save = log, save
        self.jobs = queue.Queue()
        self.lock = threading.Lock()
        self.stopped = {"units": [], "remote": False, "desktop": None}
        self.busy = False
        self.keep = ()  # units pausing leaves running (hand tracking, parked instead)
        self.in_game = lambda: False  # a VR game runs, as the relay knows it (GamePause sets it)
        self.hands_with_desktop = False  # HANDS_MODE=frametop: hand tracking runs only with the desktop

    def submit(self, job, *args):
        self.busy = True
        self.jobs.put((job, args))

    def run(self):
        while True:
            job, args = self.jobs.get()
            try:
                job(*args)
            except Exception as e:  # one failure mustn't stop the next pause or resume
                self.log(f"pause: {job.__name__} failed: {e!r}")
            self.busy = not self.jobs.empty()
            self.save()

    def snapshot(self):
        with self.lock:
            return {"units": list(self.stopped["units"]), "remote": self.stopped["remote"],
                    "desktop": self.stopped["desktop"]}

    def restore(self, stopped):
        with self.lock:
            self.stopped = {"units": [u for u in stopped.get("units", []) if u in UNITS],
                            "remote": bool(stopped.get("remote")),
                            "desktop": stopped.get("desktop") if stopped.get("desktop") in ("hidden", "closed") else None}

    def stop_units(self):
        """Stop the UNITS that run, adding them to what the resume starts again."""
        units = [u for u in UNITS if u not in self.keep and active(u)]
        if units:
            run(["systemctl", "--user", "stop", *units], timeout=30)
            with self.lock:
                self.stopped["units"] += [u for u in units if u not in self.stopped["units"]]
            self.log(f"pause: stopped {', '.join(units)}")

    def pause(self, desktop):
        if desktop == "close":
            if desktop_running():
                run([DESKTOPS, "stop"], timeout=40)  # remote desktop goes with it
                with self.lock:
                    self.stopped["desktop"] = "closed"
                self.log("pause: desktop closed")
        else:
            if "running=1" in output([REMOTE_CTL, "status"]):
                run([REMOTE_CTL, "stop"])
                with self.lock:
                    self.stopped["remote"] = True
                self.log("pause: remote desktop stopped")
            with self.lock:
                self.stopped["desktop"] = "hidden"  # ft-screens was told already (or isn't running)
        self.stop_units()

    def enforce(self):
        """While paused: SteamVR restarted, and started the gaze service with it, or a desktop
        started (frametop-session.sh, "pause enforce"), and with it hand tracking."""
        self.stop_units()

    def defer_remote(self):
        """While paused: a desktop that starts leaves remote access to the resume ("pause defer
        remote" from frametop-session.sh), as if the pause had stopped it."""
        with self.lock:
            self.stopped["remote"] = True
        self.log("pause: remote desktop waits for the resume")

    def resume(self):
        stopped = self.snapshot()
        units = stopped["units"]
        # They need SteamVR: without it they start with it (or with the desktop) next time.
        # frametop-gaze has Requisite=steamvr.service, but camd and hands don't, so they'd start
        # with SteamVR off.
        if units and not steamvr_running():
            self.log(f"resume: SteamVR isn't running, so {', '.join(units)} start with it next time")
            units = []
        # With HANDS_MODE=frametop, hand tracking runs only with the desktop; a desktop the pause
        # closed starts it again itself (handsmode up).
        hands = [u for u in units if u in HAND_UNITS]
        if hands and self.hands_with_desktop and not desktop_running():
            self.log(f"resume: the desktop isn't running, so {', '.join(hands)} start with it")
            units = [u for u in units if u not in hands]
        if units:
            if run(["systemctl", "--user", "start", *units], timeout=30) == 0:
                self.log(f"resume: started {', '.join(units)}")
            else:
                self.log(f"resume: couldn't start {', '.join(units)} (SteamVR not running?)")
        if stopped["remote"]:
            # In a scope of its own, not this service's, so a relay restart doesn't end it.
            run(["systemd-run", "--user", "--scope", "--collect", "--quiet", REMOTE_CTL, "start"])
            self.log("resume: remote desktop started")
        desktop = None
        if stopped["desktop"] == "closed":
            if run([DESKTOPS, "start"], timeout=60) == 0:
                self.log("resume: desktop started")
            elif self.in_game():
                # Refused: the next VR game came first (frametop-session.sh). Still closed, so that
                # game's resume starts it (its pause finds no desktop to close).
                desktop = "closed"
                self.log("resume: a VR game started first, so the desktop starts as it ends")
            else:
                self.log("resume: the desktop didn't start (see /tmp/frametop-session.log)")
        with self.lock:
            self.stopped = {"units": [], "remote": False, "desktop": desktop}


class GamePause:
    """The pause state, its automatic side, and the relay's way in. `on_change(paused)` is
    called (from the relay's thread) when the state flips, for the relay's own part."""

    def __init__(self, log, on_change, buttons):
        self.log, self.on_change, self.buttons = log, on_change, buttons
        self.lock = threading.Lock()  # the state file, written from both threads
        self.paused = False
        self.reason = ""  # what paused it: gesture, button, key, controller, command, game
        self.since = 0.0  # wall clock
        self.ends_with_game = False  # resume when the VR game ends
        self.game = False
        self.game_seen = 0.0  # last "vrgame" from the helper
        self.resume_at = None
        self.settings = settings_of({}, buttons)
        self.hands = False  # hand interaction is on (set_hands)
        self.hands_always = False  # HANDS_MODE=always: hand tracking runs through games (set_hands)
        self.hand_controllers = False  # HANDS_CONTROLLERS: the hands are SteamVR's controllers (set_hands)
        self.controllers = None  # the hand controllers' file, as last applied (None: not yet)
        self.dashboard = False  # the SteamVR dashboard is open (the helper's "vrdash")
        self.parked = None  # hand tracking parked, as last applied (None: not yet)
        self.game_files = None  # (in-game, game-aim) as last written (None: not yet)
        self.screens_pid = None  # the ft-screens that last said where typing goes (screens_seen)
        self.floats = False  # a panel is set to stay shown in games (screens_float)
        self.screens = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM | socket.SOCK_NONBLOCK)
        self.worker = Worker(log, self.save)
        self.worker.in_game = lambda: self.game
        self.watch = ControllerWatch(log)
        self.worker.start()
        self.watch.start()
        self.load()

    # --- state file ---
    def save(self):
        with self.lock:
            state = {"paused": self.paused, "reason": self.reason, "since": self.since,
                     "ends_with_game": self.ends_with_game, "stopped": self.worker.snapshot()}
            try:
                ft_store.write_json(STATE_PATH, state, indent=None, newline=False)
            except OSError as e:
                self.log(f"pause: can't save {STATE_PATH}: {e}")

    def load(self):
        """A relay restarted while paused stays paused (the relay's part is applied by its first
        configure, and its pointer lets go: input-relay.py). One restarted after a resume, before
        the resume's job started what the pause stopped, starts it now."""
        try:
            with open(STATE_PATH) as f:
                state = json.load(f)
        except (OSError, ValueError):
            return
        if not isinstance(state, dict):
            return
        stopped = state.get("stopped") if isinstance(state.get("stopped"), dict) else {}
        if not state.get("paused"):
            if stopped.get("units") or stopped.get("remote") or stopped.get("desktop") == "closed":
                self.worker.restore(stopped)
                self.log("resuming what the last pause stopped: the relay restarted before it could")
                self.worker.submit(self.worker.resume)
            return
        self.paused = True
        self.reason = str(state.get("reason", ""))
        self.since = float(state.get("since", 0) or 0)
        self.ends_with_game = bool(state.get("ends_with_game"))
        # A game may run, or have ended while the relay was down. Taken as running, so nothing
        # resumes Frametop during one (resume), until the pointer helper's next "vrgame" (every
        # 5 s) or GAME_STALE of silence says otherwise; a game's end ends a pause tied to it.
        self.game, self.game_seen = True, time.monotonic()
        self.worker.restore(stopped)
        self.log(f"paused since before this relay started ({self.reason})")
        self.worker.submit(self.worker.enforce)

    # --- settings ---
    def configure(self, rules):
        self.settings = settings_of(rules, self.buttons)
        self.watch.set_gesture(self.settings["gesture"])

    # --- pausing and resuming ---
    def sound(self, paused):
        if self.settings["sound"] and os.path.exists(SOUNDS[paused]):
            try:
                subprocess.Popen(["pw-play", SOUNDS[paused]], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                 stderr=subprocess.DEVNULL, start_new_session=True)
            except OSError:
                pass

    def tell_screens(self, paused):
        try:
            self.screens.sendto(b"pause on" if paused else b"pause off", SCREENS)
        except OSError:
            pass  # the desktop isn't running

    def screens_report(self, paused):
        """From the relay: ft-screens' own pause flag, which it adds to its report every second.
        "pause on|off" is one datagram, dropped when its socket is full, and ft-screens' pause
        stays until it hears otherwise, so one that's out of step hears the state again.
        An older ft-screens doesn't say, and isn't told."""
        if paused != self.paused:
            self.log(f"ft-screens says it's {'paused' if paused else 'running'}: telling it again")
            self.tell_screens(self.paused)

    def screens_float(self, on):
        """From the relay: whether a panel is set to stay shown in games (Float in World), which
        ft-screens adds to its report every second."""
        self.floats = on

    def screens_seen(self, pid):
        """From the relay: ft-screens `pid` said where typing goes, as it does every second. One
        that started while paused never heard "pause on" and shows its screens, while the relay
        keeps the 3D mouse off: on 2026-10-16 an update restarted the desktop and the relay, the
        relay came back paused from STATE_PATH, and the desktop looked on with a dead pointer.
        So a new ft-screens hears the pause."""
        if not pid or pid == self.screens_pid:
            return
        self.screens_pid = pid
        self.floats = False  # the last one's; this one says its own right after
        if self.paused:
            self.log(f"telling ft-screens ({pid}) that Frametop is paused")
            self.tell_screens(True)

    def tell_helper(self):
        """The pointer helper's hand interaction runs in a VR game only while Frametop isn't paused
        or the dashboard is open: "paused 1|0", on a change and
        when the helper starts."""
        try:
            self.screens.sendto(b"paused 1" if self.paused else b"paused 0", HELPER)
        except OSError:
            pass  # the helper isn't running; it says vrhello when it starts

    def set_pad(self, on):
        """Gamepad mode (vrpad.py): read the controllers as a pad, and say it to the relay."""
        self.watch.set_pad(on)

    def hold_grip(self, word, now):
        """A controller holds a panel (holdgrip.py): its grip goes to ft-screens."""
        self.watch.hold_grip(word, now)

    def set_hands(self, on, always=False, with_desktop=False, controllers=False):
        """Hand interaction (POINTER_HANDS=1): feed the helper who holds a controller, and park hand
        tracking for games instead of stopping it. always (HANDS_MODE=always): neither.
        with_desktop (HANDS_MODE=frametop): a resume starts hand tracking only with the desktop.
        controllers (HANDS_CONTROLLERS, on by default): the hands are SteamVR's controllers
        whenever hand tracking runs, and it runs through games as with always: a game's play
        space setup comes after the game starts, and the hands are its controllers there."""
        self.hands, self.hands_always, self.hand_controllers = on, always, controllers
        kept = self.worker.keep
        self.worker.keep = HAND_UNITS if on or always or controllers else ()
        self.worker.hands_with_desktop = with_desktop
        self.watch.set_touch_feed(on)
        self.update_park()
        self.update_controllers()
        self.update_game_files()
        if self.paused and kept and not self.worker.keep:
            # Switched off mid-pause: what the pause kept for parking stops now, as the pause
            # would have stopped it.
            self.worker.submit(self.worker.enforce)

    def dashboard_state(self, on):
        """From the pointer helper: the dashboard opened or closed ("vrdash 1|0")."""
        self.dashboard = on
        self.update_park()
        self.update_game_files()

    def update_park(self):
        """Hand tracking is parked while Frametop is paused, unless the dashboard is open (hands
        work there during a game), HANDS_MODE=always or hand controllers are on. With hand interaction that's what keeps
        the hand units from the game; without it the pause stops them, and the park holds
        ft-cutouts' tracker, which the pause doesn't stop and whose cutouts show through the
        screens a pause hides."""
        want = self.paused and not self.hands_always and not self.hand_controllers and not self.dashboard
        if want == self.parked:
            return
        try:
            if want:
                # Made if hand tracking hasn't run since login, so a tracker that starts during
                # the pause finds the park (ft-camd and ft-hands make it 0700 the same way).
                os.makedirs(os.path.dirname(PARK_PATH), mode=0o700, exist_ok=True)
                with open(PARK_PATH, "w") as f:
                    f.write("parked by the input relay (Frametop paused for a VR game)\n")
            elif os.path.exists(PARK_PATH):
                os.remove(PARK_PATH)
        except OSError as e:
            self.log(f"hand tracking: can't {'park' if want else 'unpark'} it: {e}")
            return
        if self.parked is not None or want:
            self.log(f"hand tracking {'parked' if want else 'unparked'}"
                     f"{' (the dashboard is open)' if not want and self.paused else ''}")
        self.parked = want

    def update_controllers(self):
        """The hands are SteamVR's controllers whenever hand tracking runs, with hand controllers on
        (user, 2026-12-06: "Always on works"): the desktop, the dashboard, SteamVR's room setup and
        games alike. CONTROLLERS_PATH says so to the ft_pointer driver, which reads it twice a
        second and connects each hand while ft-hands tracks and no other controller is in it, and
        to the pointer helper, whose own hand ray then works only Frametop's panels."""
        want = self.hand_controllers
        if want == self.controllers:
            return
        try:
            if want:
                os.makedirs(os.path.dirname(CONTROLLERS_PATH), mode=0o700, exist_ok=True)
                with open(CONTROLLERS_PATH, "w") as f:
                    f.write("hand controllers on: HANDS_CONTROLLERS (the input relay)\n")
            elif os.path.exists(CONTROLLERS_PATH):
                os.remove(CONTROLLERS_PATH)
        except OSError as e:
            self.log(f"hand controllers: can't turn them {'on' if want else 'off'}: {e}")
            return
        if self.controllers is not None or want:
            self.log(f"hand controllers {'on' if want else 'off'}")
        self.controllers = want

    def update_game_files(self):
        """IN_GAME_PATH while a VR game runs, GAME_AIM_PATH while it runs with the dashboard closed."""
        want = (self.game, self.game and not self.dashboard)
        if want == self.game_files:
            return
        try:
            for path, on in zip((IN_GAME_PATH, GAME_AIM_PATH), want):
                if on:
                    os.makedirs(os.path.dirname(path), mode=0o700, exist_ok=True)
                    with open(path, "w") as f:
                        f.write("a VR game runs (the input relay)\n")
                elif os.path.exists(path):
                    os.remove(path)
        except OSError as e:
            self.log(f"game files: can't write them: {e}")
            return
        self.game_files = want

    def pause(self, reason, now):
        if self.paused:
            return
        self.paused, self.reason, self.since = True, reason, time.time()
        self.ends_with_game = self.game  # no resuming during it (resume), so the game's end does
        self.resume_at = None
        self.log(f"Frametop paused ({reason}{', until the game ends' if self.ends_with_game else ''})")
        self.sound(True)
        self.tell_screens(True)
        self.tell_helper()
        self.update_park()  # at once, even when the desktop is closing: that takes a while
        self.on_change(True)
        desktop = self.settings["desktop"]
        if desktop == "close" and self.game and self.floats:
            desktop = "hide"
            self.log("pause: the desktop hides instead of closing: a panel floats in the game (Float in World)")
        self.worker.submit(self.worker.pause, desktop)
        self.save()

    def resume(self, reason, now):
        if not self.paused:
            return
        if self.game:
            self.log(f"Frametop stays paused while the VR game runs ({reason})"
                     f"{': it resumes as the game ends' if self.ends_with_game else ''}")
            return
        self.paused, self.resume_at, self.ends_with_game = False, None, False
        self.log(f"Frametop resumed ({reason})")
        self.sound(False)
        self.tell_screens(False)
        self.tell_helper()
        self.update_park()
        self.on_change(False)
        self.worker.submit(self.worker.resume)
        self.save()

    def toggle(self, reason, now):
        """Paused, it resumes, but not during a VR game (resume)."""
        (self.resume if self.paused else self.pause)(reason, now)

    def set(self, on, reason, now):
        if on != self.paused:
            self.toggle(reason, now)

    # --- VR games ---
    def game_state(self, running, now):
        """From the pointer helper: a VR game runs or not (on a change and every 5 s)."""
        self.game_seen = now
        if running == self.game:
            return
        self.game = running
        self.log(f"a VR game {'started' if running else 'ended'}")
        self.update_game_files()
        if running:
            self.resume_at = None  # the next game came before the resume
            if self.settings["auto"]:
                self.pause("game", now)
        elif self.paused and self.ends_with_game:
            self.resume_at = now + RESUME_DELAY

    def tick(self, now):
        if self.game and now - self.game_seen > GAME_STALE:
            self.game_state(False, now)  # the helper went quiet: SteamVR (or the helper) stopped
        if self.resume_at is not None and now >= self.resume_at:
            self.resume("the game ended", now)

    def timeout(self, now):
        """How long the relay may wait before tick() has something to do."""
        if self.resume_at is not None:
            return max(0.05, self.resume_at - now)
        return 1.0 if self.game else 3600.0

    def controllers_changed(self):
        """The 3D mouse took or gave back its hand role, which changes a controller's root path."""
        self.watch.recheck()

    def helper_started(self):
        """The pointer helper (re)started, so SteamVR did too, maybe with the gaze service."""
        self.tell_helper()
        self.watch.helper_started()
        if self.paused:
            self.worker.submit(self.worker.enforce)

    def desktop_started(self):
        """From frametop-session.sh ("pause enforce"): a desktop started, and hand tracking with it
        (handsmode up). While paused, it stops again."""
        if self.paused:
            self.worker.submit(self.worker.enforce)

    def defer_remote(self):
        """From frametop-session.sh ("pause defer remote"), before it starts remote access: while
        paused it doesn't, and the resume does. True when paused."""
        if self.paused:
            self.worker.submit(self.worker.defer_remote)
        return self.paused

    def status(self):
        return {"t": "pause", "paused": self.paused, "reason": self.reason, "since": self.since,
                "ends_with_game": self.ends_with_game, "game": self.game,
                "busy": self.worker.busy, "stopped": self.worker.snapshot(),
                "gesture_reader": self.watch.connected, "auto": self.settings["auto"],
                "desktop": self.settings["desktop"]}
