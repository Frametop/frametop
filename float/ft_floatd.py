#!/usr/bin/env python3
"""ft-floatd: floating windows for the Frametop desktop (see docs/floating-windows.md).

Runs inside the desktop's Plasma session (its D-Bus and Wayland). It keeps the table of
which window floats on which spare output and panel, and connects three parts:
  - the KWin script frametop-float (float/frametop-float.js), which it loads into KWin. The
    script sends events over D-Bus (org.frametop.Float.Event) and fetches commands with a
    long poll (NextCommand).
  - ft-screens, through its control socket (@ft_screens): the spare output's size, and the
    floating panel's crop, density, place, and popups.
  - kscreen-doctor, to turn spare outputs on and off and place them in KWin's layout.
Commands and ft-screens' events arrive as datagrams on @frametop_float (ft-float is the
command-line side). Replies go to the sender:
  float [ID|active|pointer|all|keep]   dock [ID|active|all|desktopless]   close ID   list   quit
            (ft-float; "float all": every window on the screens, for desktopless mode -> "ok" and
            the panels with no remembered place, see float_all; "float keep" as the mode comes
            on remembers the windows floating already, and "dock desktopless" docks the others)
  launch APP.desktop [action=ACTION] [screen=N]   run ["argv", ...]
            (start an app, or one of its desktop file's actions, and float its first window;
            APP may hold spaces, as Steam's games' desktop files do, when it ends in .desktop;
            with screen=N its first window opens docked on screen N instead)
  dashlaunch CMDLINE   (ft-dashroute: an app picked in the SteamVR dashboard's Launch a program
            list, Steam's command line for it: launch it floating -> "ok", or "steamvr REASON"
            when it should be SteamVR's own window after all; see dash_launch)
  windows   (-> JSON: the open apps' windows and where they are, for a profile; ft-layout save)
  spotlist  (-> JSON: every app window, its title, panel, and when it was last active; frunner)
  activate ID   (make that window KWin's active one, unminimized; frunner)
  profile NAME   (open a profile's apps: move the matching windows, launch the missing ones)
  ("float pointer" is the float key: the window under the pointer, else the active one,
  floated or docked; the input relay sends it for float_toggle, and "dock all" for dock_all)
  close active   (the input relay's close_app: KWin closes the window with the keyboard)
  appkeys 1|0   (the input relay, every second while 1: whether the shortcuts are the active window's app's, ft_appmouse.py)
  shortcuts reload   (the input relay: the rules file changed, so which apps get the shortcuts may have, ft_appkeys.py)
  shortcuts N ask|on|off [NAME]   (ft-screens, for panel N's bar menu: whether the app there gets the shortcuts, or
            switch it; "shortcuts N on|off NAME", or "shortcuts N none" with no app's window, goes back to it)
  density-nm N NM   remember a corner drag at fixed resolution, in nanometres per pixel
  dock N | close N | resize N W H | scale N STEPS                      (ft-screens, N = its screen)
            (while a resize or scale changes the window, ft-screens holds its panel's picture:
            "hold N MS" to it, see hold)
  front N   (ft-screens: a spin brought panel N to the front: make its window, or the top one
            on a screen, KWin's active window)

Spare outputs are WL-<screens> .. WL-<screens + slots - 1>. A floating window's output is its
frame plus a margin on each side (FLOAT_MARGIN pixels), so menus have room; the panel shows
only the window. Spares are placed apart from the screens and from each other in KWin's
layout, within Xwayland's 32767-pixel limit at scales up to 1.6.

Usage: ft-floatd [--screens N] [--slots N] [--margin PX] [--control NAME] [--socket NAME]
Defaults: FT_SCREEN_COUNT (from the session) or the layout's count, FLOAT_SLOTS and
FLOAT_MARGIN from ~/.config/frametop.conf (16 and 300), @ft_screens, @frametop_float.

Launching floating: "launch" starts a desktop file's app (Gio), "run" a command. The next
normal window from that process (or a child), or of that desktop file (desktop_name: by its app
id, else its class, so Flatpak and X11 apps match too), within LAUNCH_SECONDS floats: where that app last floated, or in front of you. Single-instance and
D-Bus-activated apps open their window from a process that was already running, hence the
name. Each app's last floating place (its pose relative to the primary screen, so it moves
with the screens' layout), size in pixels, and scale are kept in PLACES_PATH, by desktop
file name, whenever one of its windows stops floating or changes its size.

Profiles (docs/profiles.md): "windows" lists every app window with where it is: on a screen
(its rectangle on that output, maximized or not) or floating (its pose relative to the primary
screen, size, scale). "profile NAME" takes a profile's windows from the layout file: the
windows of each app already open (oldest first) move to its entries, and for the entries
left the app is launched once, and again for each window still missing 3 seconds after its
first one shows up (a browser restores its own windows; a terminal opens one each time).
Nothing is ever closed.

Launch as Standalone (float/ft_apps.py): copies of the apps' desktop files with that action,
which only the Frametop desktop reads. ft-floatd rewrites them when apps change.
"""
import argparse
import json
import math
import os
import re
import shlex
import shutil
import socket
import subprocess
import sys
import time

import dbus
import dbus.mainloop.glib
import dbus.service
from gi.repository import Gio, GLib

HERE = os.path.dirname(os.path.realpath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "layout"))
import ft_layout  # noqa: E402  (config and layout)
from ft_layout import ft_conf  # noqa: E402  (frametop.conf's grammar, docs/config.md)
import ft_shortcut_focus  # noqa: E402  (which apps get the shortcuts; conf/, on the path from ft_layout)
import ft_store  # noqa: E402  (conf/ too)
import ft_appkeys  # noqa: E402  (apps that get the keyboard shortcuts)
import ft_appmouse  # noqa: E402  (...and what KWin and ft-screens leave alone then)
import ft_apps  # noqa: E402  (Launch as Standalone)
import ft_floatfit  # noqa: E402  (staying fitted to the spare)
import ft_floatprompt  # noqa: E402  (password prompts over a floating window)
import ftipc  # noqa: E402  (questions to the datagram sockets; conf/, on the path from ft_layout)
from ft_desktopapps import DesktopAppInfo  # noqa: E402  (GioUnix's or Gio's; conf/ too)

SERVICE = IFACE = "org.frametop.Float"
PATH = "/Float"
SCRIPT = "frametop-float"
POLL_SECONDS = 20        # NextCommand answers empty after this (KWin's D-Bus timeout is 25 s)
# Spares in KWin's layout: a grid 4 across, below the screens. X11 windows get Xwayland
# coordinates of the layout's times its largest scale, which wrap past 32767: a window there
# takes no clicks. 16 spares end at 20000, fine up to scale 1.6 (12000 across had the 4th
# column past it at 1.25).
SPARE_Y, SPARE_CELL = 4000, 4000
PULL_OUT = 0.3           # a floated window starts this far in front of its screen (metres), clear of it
DEFAULT_MPP = 1.6 / 1920  # metres per pixel when ft-screens can't say (no SteamVR)
NEW_APP_SCALE = 1.5      # a new app's least scale (KWin's output scale) until it has one of its own: readable in the headset
PLACES_PATH = os.path.expanduser("~/.config/frametop-float.json")  # each app's last floating place
KEEP_MS = 1000              # a changed size is kept once it stood this long (keep_soon)
LAUNCH_SECONDS = 30      # a launched app's window must show up within this
# Scroll on a floating window's corner tab (user, 2026-10-30): its panel bigger or smaller at the
# same pixels, 5% a notch, from half to twice its screen's density (metres per pixel).
DENSITY_STEP = 1.05
DENSITY_RANGE = (0.5, 2.0)
HOLD_MS = 700            # at most this long, a panel keeps its picture while its window changes ("hold")
IN_FRONT = 2.0           # at most this far in front of you, for an app with no remembered place
DEBUG = os.environ.get("FT_FLOAT_DEBUG") == "1"  # log every event from the script
# The SteamVR dashboard's Launch a program list (float/ft-dashroute): these stay SteamVR's, since
# they aren't apps with a window for the desktop: Steam, SteamVR, the desktops themselves, and
# Frametop's layout commands (a profile's entry, Reset Screen Layout, Hide/Show Screens), and
# the Frametop menu, which hands what it opens back here itself (menu/ft_menu.py).
STEAMVR_ONLY = {"steam", "vrurlhandler", "steamos-nested-desktop", "frametop-session.sh", "ft-layout",
                "ft-layout-reset", "ft-hide-show", "ft-menu"}
PAUSE_PATH = f"/run/user/{os.getuid()}/frametop-pause.json"  # input/game_pause.py's state
INPUT_RULES = os.path.expanduser("~/.config/frametop-input.json")  # Input Settings' rules (carry_on_float)


def whole(*scales):
    """The multiple a spare's size in pixels must be at these scales: KWin's nested backend gives
    the buffer a whole buffer scale (1.2 -> 2), and a buffer that isn't a multiple of it is a
    protocol error that disconnects KWin."""
    k = 1
    for s in scales:
        k = math.lcm(k, max(1, math.ceil(s - 1e-6)))
    return k


def kwin_size(px, scale, k):
    """What to ask ft-screens for so a spare comes out at least px pixels, a multiple of k. KWin
    makes a nested output the size it's configured to times its scale, rounded. Returns (the
    size to ask for, the pixels it comes out); the margin takes the extra pixels."""
    n = max(1, math.floor(px / scale))
    while True:
        exact = n * scale
        p = math.floor(exact + 0.5)
        if p >= px and p % k == 0 and abs(exact - math.floor(exact) - 0.5) > 1e-6:
            return n, p
        n += 1


def log(*args):
    print(time.strftime("%H:%M:%S"), *args, flush=True)


class Screens:
    """ft-screens' control socket."""

    def __init__(self, name):
        self.address = name
        self.client = ftipc.Client(timeout=2.0)

    def ask(self, text, quiet=False):
        reply = self.client.ask(self.address, text)
        if reply is None:
            reply = f"error no answer ({self.client.why})"
        if not reply.startswith("ok") and not quiet:
            log(f"ft-screens: {text}: {reply}")
        return reply


def kscreen(*args):
    try:
        r = subprocess.run(["kscreen-doctor", *args], capture_output=True, text=True, timeout=20)
        return r.stdout
    except (OSError, subprocess.TimeoutExpired) as e:
        log(f"kscreen-doctor: {e}")
        return ""


def output_rects():
    """Each output's place and size in KWin's layout (logical)."""
    try:
        data = json.loads(kscreen("-j") or "{}")
    except ValueError:
        return {}
    scales = ft_layout.kwin_scales()  # the screens' (kscreen-doctor shows 1 from KWin 6.6)
    out = {}
    for o in data.get("outputs", []):
        pos, size = o.get("pos") or {}, o.get("size") or {}
        scale = scales.get(o.get("name")) or float(o.get("scale", 1)) or 1.0
        if o.get("name") and size:
            out[o["name"]] = (pos.get("x", 0), pos.get("y", 0), size.get("width", 0) / scale, size.get("height", 0) / scale)
    return out


def output_scales():
    """Each output's scale in KWin: a screen's from the layout (ft_layout.kwin_scales), so a
    window floated off a screen at 200% floats at 200%; a spare's as kscreen-doctor shows it."""
    try:
        data = json.loads(kscreen("-j") or "{}")
    except ValueError:
        data = {}
    shown = {o["name"]: float(o.get("scale", 1)) for o in data.get("outputs", []) if o.get("name")}
    return {**shown, **ft_layout.kwin_scales()}


def facing_axes(pt, eye):
    """Right, up and front of a panel at pt facing the eye, upright: FacingPose in screens/posemath.h."""
    z = [eye[k] - pt[k] for k in range(3)]
    n = math.sqrt(sum(v * v for v in z)) + 1e-9
    z = [v / n for v in z]
    x = [z[2], 0.0, -z[0]]
    n = math.hypot(x[0], x[2])
    x = [1.0, 0.0, 0.0] if n < 1e-6 else [x[0] / n, 0.0, x[2] / n]
    y = [z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]]
    return x, y, z


def face_eye(axes, c, p, eye):
    """A screen's axes (right, up, front) as they meet the eye at its centre c, turned to meet it the same
    way at p: a window floated from near a big screen's edge faces you, as the screen does at its centre,
    instead of the screen's own way, turned away from you (DEE-336). A tilt the screen has stays."""
    fc, fp = facing_axes(c, eye), facing_axes(p, eye)
    # axis j = sum over i of fp_i (fc_i . axis_j): the screen's turn from facing, applied at p
    return tuple(tuple(sum(fp[i][k] * sum(fc[i][m] * a[m] for m in range(3)) for i in range(3)) for k in range(3))
                 for a in axes)


def load_places():
    try:
        with open(PLACES_PATH) as f:
            places = json.load(f)
        return places if isinstance(places, dict) else {}
    except (OSError, ValueError):
        return {}


def save_places(places):
    ft_store.write_json(PLACES_PATH, places, indent=1, newline=False)


def to_local(ref, g):
    """A panel's pose (ft_layout.parse_get) in the frame of another panel (ref): its centre
    and axes, 12 numbers."""
    axes = (ref["x"], ref["y"], ref["z"])
    d = [g["center"][k] - ref["center"][k] for k in range(3)]
    out = [ft_layout.dot(d, a) for a in axes]
    for v in (g["x"], g["y"], g["z"]):
        out += [ft_layout.dot(v, a) for a in axes]
    return [round(v, 5) for v in out]


def to_world(ref, local):
    """to_local's inverse: (centre, x, y, z) in the world."""
    axes = (ref["x"], ref["y"], ref["z"])

    def turn(v):
        return [sum(v[i] * axes[i][k] for i in range(3)) for k in range(3)]
    c = turn(local[0:3])
    c = [c[k] + ref["center"][k] for k in range(3)]
    return c, turn(local[3:6]), turn(local[6:9]), turn(local[9:12])


def pid_chain(pid):
    """A process and its ancestors, nearest first."""
    out = []
    while pid > 1 and len(out) < 32:
        out.append(pid)
        try:
            with open(f"/proc/{pid}/stat") as f:
                pid = int(f.read().rsplit(")", 1)[1].split()[1])
        except (OSError, ValueError, IndexError):
            break
    return out


# Windows a profile doesn't keep: Plasma's own, the login splash.
SKIP_APPS = ("org.kde.plasmashell", "org.kde.krunner", "org.kde.ksplashqml", "org.kde.polkit-kde-authentication-agent-1")
# Frametop Settings stays out of profiles, as Display Settings did: profiles are saved from it, so
# every one would open it (user, 2026-10-28). So do Frametop's other windows (recorders, the
# tour, its own panels). The settings apps it replaced, which profiles kept (user, 2026-10-28),
# are gone: a profile saved with one open leaves it out (open_profile and Frametop Settings' list
# of a profile's windows, with ft_layout.retired_entry). Their pages are in Frametop Settings.
def recordable(ev):
    """An app's top-level window, the kind a profile keeps."""
    if not ev.get("normal") or ev.get("popup") or ev.get("transient"):
        return False
    app, cls = ev.get("app", ""), ev.get("cls", "")
    return app not in SKIP_APPS and not any(n.startswith(("ft-", "frametop", "ksplash")) for n in (app, cls))


def listable(ev):
    """An app's top-level window, the kind frunner finds: every Frametop window too, which
    profiles mostly leave out (an open Input Settings launched a second copy, 2026-10-13)."""
    if not ev.get("normal") or ev.get("popup") or ev.get("transient"):
        return False
    return ev.get("app", "") not in SKIP_APPS and not any(n.startswith("ksplash") for n in (ev.get("app", ""), ev.get("cls", "")))


def exec_argv(info):
    """A desktop file's command, without its field codes (%U and the like), as Steam lists it."""
    try:
        argv = shlex.split(info.get_commandline() or "")
    except ValueError:
        return []
    return [a for a in argv if not re.fullmatch(r"%[a-zA-Z]", a)]


def app_of(argv):
    """The desktop file (its name, without .desktop) whose command is argv, or None. Steam's
    command line for an app is its Exec line without the field codes, each argument quoted."""
    if not argv:
        return None
    want = [shutil.which(argv[0]) or argv[0]] + argv[1:]
    for info in sorted(Gio.AppInfo.get_all(), key=lambda i: not i.should_show()):  # menu entries first
        got = exec_argv(info)
        if got and [shutil.which(got[0]) or got[0]] + got[1:] == want:
            return info.get_id().removesuffix(".desktop")
    return None


def paused():
    """Frametop is paused for a VR game: its windows don't show."""
    try:
        with open(PAUSE_PATH) as f:
            return json.load(f).get("paused") is True
    except (OSError, ValueError, AttributeError):
        return False


def cmdline(pid):
    try:
        with open(f"/proc/{int(pid)}/cmdline", "rb") as f:
            return [a.decode(errors="replace") for a in f.read().split(b"\0") if a]
    except (OSError, ValueError, TypeError):
        return []


_names = {}  # (app, cls) -> (desktop file name, when): desktop_name's answers for a minute


def desktop_name(app, cls):
    now = time.monotonic()
    hit = _names.get((app, cls))
    if hit and now - hit[1] < 60:
        return hit[0]
    if len(_names) > 512:
        _names.clear()
    name = _desktop_name(app, cls)
    _names[(app, cls)] = (name, now)
    return name


def _desktop_name(app, cls):
    """The desktop file name (without .desktop) for a window's app id and class, or "" when no
    desktop file is its. Most windows give their desktop file name as the app id. The others:
    - A Flatpak app's window can give an id with no desktop file: RustDesk's (an X11 window)
      says com.carriez.flutter_hbb, and its desktop file is com.rustdesk.RustDesk.
    - An X11 window can give no app id at all, only its class: Brave's Flatpak says
      "Brave-browser" (2026-10-13), and its desktop file is com.brave.Browser.
    Then, by the class (or the id), in this order: a desktop file's StartupWMClass; a desktop
    file whose name, or its last dotted part, is that name; the program a desktop file runs
    (Flatpak's --command=, else the Exec's own), by its name."""
    try:
        if app and DesktopAppInfo.new(app + ".desktop"):
            return app
    except TypeError:  # PyGObject raises for the NULL a missing desktop file returns
        pass
    names = {n.lower() for n in (app, cls) if n}
    if not names:
        return ""
    infos = [i for i in Gio.AppInfo.get_all() if isinstance(i, DesktopAppInfo) and i.get_id()]
    for info in infos:
        wm = info.get_startup_wm_class()
        if wm and wm.lower() in names:
            return info.get_id().removesuffix(".desktop")
    for info in infos:
        did = info.get_id().removesuffix(".desktop").lower()
        if did in names or did.rsplit(".", 1)[-1] in names:
            return info.get_id().removesuffix(".desktop")
    for info in infos:
        line = info.get_commandline() or ""
        m = re.search(r"--command=(\S+)", line)
        prog = os.path.basename(m.group(1) if m else (info.get_executable() or ""))
        if prog and prog.lower() not in ("flatpak", "env", "sh", "bash", "python3", "snap") and \
                any(n == prog.lower() or n.startswith(prog.lower() + "-") for n in names):
            return info.get_id().removesuffix(".desktop")
    return ""


def desktop_entry(app, cls):
    """The desktop file of a window's app (desktop_name), or None."""
    name = desktop_name(app, cls)
    try:
        return DesktopAppInfo.new(name + ".desktop") if name else None
    except TypeError:  # (gone since)
        return None


def run_program(argv, done):
    """Start a program of Frametop's; done() once it has ended."""
    try:
        proc = subprocess.Popen(argv, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL)
    except OSError as e:
        log(f"{argv[0]}: {e}")
        done()
        return
    GLib.child_watch_add(GLib.PRIORITY_DEFAULT, proc.pid, lambda *_: done())


def block_shortcuts(on, done):
    """Plasma's global shortcuts off (on True), or back: done(None), or done(error). KGlobalAccel's own switch
    (scripts/update-check.py)."""
    try:
        accel = dbus.SessionBus().get_object("org.kde.kglobalaccel", "/kglobalaccel")
        accel.blockGlobalShortcuts(on, dbus_interface="org.kde.KGlobalAccel", signature="b",
                                   reply_handler=lambda *_: done(), error_handler=done)
    except dbus.DBusException as e:
        done(e)


class Launch:
    """An app we started: its first window floats, or (for a profile) its windows go to the
    profile's entries for it, in order."""

    def __init__(self, app, pid, entries=None, argv=None):
        self.app = app            # its desktop file name, without .desktop ("" for a command)
        self.argv = argv          # the command, when it isn't a desktop file's app
        self.pids = [pid] if pid else []  # the processes we started (none when D-Bus started it)
        self.entries = entries    # a profile's entries still waiting for a window, or None
        self.relaunched = False
        self.dock = None          # its first window opens docked on this output (launch screen=N)
        self.until = time.monotonic() + LAUNCH_SECONDS


class Float:
    """A floating window."""

    def __init__(self, wid, slot, saved):
        self.id = wid
        self.slot = slot          # Slot
        self.saved = saved        # where it came from: output, frame, onAllDesktops
        self.scale = 1.0          # its output's scale (pixels per logical unit)
        self.mpp = DEFAULT_MPP    # metres per pixel on its panel
        self.frame = None         # last frame (logical, global)
        self.crop = None          # its panel's last crop (x, y, w, h) and title bar height, as sent
        self.title = 0
        self.client = None
        self.full = False         # full screen: no margin
        self.normal = None        # its size in pixels when last not full screen
        self.unfull_until = 0.0   # left full screen just now (see follow)
        self.move_from = None     # frame when a title-bar move started (put back after)
        self.resizing = False     # KWin's resize by the window's edge is going on (see follow)
        self.subs = {}            # popup or dialog id -> number on the panel
        self.steps = 0            # Meta+scroll notches not applied yet (scale_soon)
        self.keeping = 0          # GLib's timer of keep_soon (0: none)
        self.app = ""             # its desktop file name (for its remembered place)
        self.checking = 0         # GLib's timer of Fitter.soon (0: none)
        self.fixes = 0            # fixes in a row by Fitter.check (ft_floatfit.MAX_FIXES)
        self.restores = []        # when it went back on a spare KWin turned off (Fitter.restore)
        self.last = None          # the last event follow had of it
        self.kwin_scale = None    # its spare's scale as KWin last reported it (the script's outputScale)
        self.docking_until = 0.0  # dock sent it to a screen: leaving its spare until then is docking (Fitter.restore)
        self.placed = None        # its size in pixels as ft-floatd put it on its spare, and until when
        self.placed_until = 0.0   # that holds (ft_floatfit.resized_early)


class Slot:
    def __init__(self, k, screens):
        self.k = k
        self.output = f"WL-{screens + k}"
        self.index = screens + k + 1  # ft-screens' number (1-based)
        self.pos = ((k % 4) * SPARE_CELL, SPARE_Y + (k // 4) * SPARE_CELL)
        self.size = None              # its output's size in pixels, as last set
        self.want = None              # the size in pixels asked for (size is at least that)
        self.kscale = 1.0             # its output's scale in KWin, as last set
        self.window = None            # Float



def carry_on_float():
    """Input Settings' "carry_on_float": a window floated from the desktop starts carried by the
    3D mouse. Off unless the rules say true (and off if they can't be read)."""
    try:
        with open(INPUT_RULES, encoding="utf-8") as f:
            rules = json.load(f)
    except (OSError, ValueError):   # (no copy of a broken file: Input Settings says so itself)
        return False
    return isinstance(rules, dict) and rules.get("carry_on_float") is True

def launch_words(text):
    """A launch request's app and its options: (APP, [WORD, ...]). Steam names a game's desktop file
    after the game ("Slay the Spire 2.desktop"), so the app runs to the first ".desktop" a space or
    the end follows; without one, it's the first word."""
    m = re.match(r"(.+?\.desktop)(?=\s|$)(.*)", text.strip(), re.S)
    if m:
        return m.group(1), m.group(2).split()
    words = text.split()
    return words[0], words[1:]


class Daemon:
    def __init__(self, args):
        self.screens_n = args.screens
        self.margin = args.margin
        self.slots = [Slot(k, args.screens) for k in range(args.slots)]
        self.floats = {}         # window id -> Float
        self.kept = set()        # desktopless mode: windows that floated before it came on ("float keep")
        self.scaling = False     # scale_soon's idle call is due
        self.windows = {}        # window id -> last info from the script
        self.gone = set()        # ids of windows that closed (KWin's ids aren't reused)
        self.pending = []        # commands for the script
        self.waiter = None       # (reply callback, timeout source) while the script waits
        self.screens = Screens(args.control)
        self.sub_numbers = {}    # popup/dialog id -> (window id, number)
        self.prompt = ft_floatprompt.Prompts(self, log)  # password prompts over a floating window
        self.app_keys = ft_appkeys.AppKeys(desktop_entry, ft_shortcut_focus.Watched(INPUT_RULES), GLib.timeout_add_seconds, log)
        self.app_mouse = ft_appmouse.AppMouse(self.app_panel, lambda text: self.screens.ask(text, quiet=True),
                                              lambda: ft_layout.read_conf().get("WINDOW_DRAG_MOD", "meta"),
                                              ft_appmouse.KWinDrag(run_program),
                                              ft_appmouse.KWinShortcuts(block_shortcuts, GLib.timeout_add_seconds, log), GLib.timeout_add_seconds)
        self.menu_windows = {}   # panel -> the window its bar menu's Keyboard Shortcuts row was last for
        self.fit = ft_floatfit.Fitter(self, log, lambda *a: kscreen(*a), whole, GLib.timeout_add, GLib.source_remove)
        self.next_sub = 1
        self.launches = []       # Launch: apps we started, waiting for their window
        self.tear = None         # (window id, x, y): torn off its screen by a pull, held there (ft-screens' "tear")
        self.captures = {}       # token -> (sender, what): "windows" and "spotlist" requests waiting for the script's report
        self.next_token = 1
        self.sock = None         # our socket (set by main), for deferred replies
        self.places = load_places()  # app -> {"rel": pose by the primary screen, "pixels", "scale"}

    # ------------------------------------------------------------ the script

    def command(self, **cmd):
        self.pending.append(cmd)
        self.flush()

    def flush(self):
        if not self.waiter or not self.pending:
            return
        reply, source = self.waiter
        self.waiter = None
        GLib.source_remove(source)
        text, self.pending = json.dumps(self.pending), []
        reply(text)

    def wait(self, reply):
        if self.waiter:  # a stale poll (the script reloaded): let it go
            old, source = self.waiter
            GLib.source_remove(source)
            old("")

        def timeout():
            if self.waiter and self.waiter[0] is reply:
                self.waiter = None
                reply("")
            return False
        self.waiter = (reply, GLib.timeout_add_seconds(POLL_SECONDS, timeout))
        self.flush()

    def load_script(self, bus):
        kwin = dbus.Interface(bus.get_object("org.kde.KWin", "/Scripting"), "org.kde.kwin.Scripting")
        if kwin.isScriptLoaded(SCRIPT):
            kwin.unloadScript(SCRIPT)
        sid = int(kwin.loadScript(os.path.join(HERE, "frametop-float.js"), SCRIPT, signature="ss"))
        if sid < 0:
            raise RuntimeError("KWin didn't load the script")
        # Scripting.start runs every loaded script that isn't running. Not /Scripting/Script<id>'s
        # run: a reloaded script gets the old one's id while the old one is still being deleted,
        # so that path is still the old script's, and the new one would never run.
        kwin.start()
        log(f"script loaded ({sid})")
        # Older scripts registered the float key with KWin; the input relay owns it now. Drop
        # that shortcut, so System Settings doesn't list one that does nothing.
        try:
            accel = dbus.Interface(bus.get_object("org.kde.kglobalaccel", "/kglobalaccel"), "org.kde.KGlobalAccel")
            if accel.unregister("kwin", "Frametop Float Window"):
                log("dropped KWin's old float shortcut")
        except dbus.DBusException:
            pass

    # ------------------------------------------------------------ events from the script

    def on_event(self, ev):
        kind = ev.get("ev")
        if DEBUG:
            log("event", {k: v for k, v in ev.items() if k in ("ev", "id", "output", "frame", "fullScreen", "popup",
                                                                "parent", "move")})
        wid = ev.get("id", "")
        if kind == "hello":
            self.command(cmd="config", screens=self.screens_n)
            # The script reports every window after "config"; spares nothing floats on are off.
            GLib.timeout_add(1500, self.disable_unused)
            return
        if kind == "cursor":
            win = ev.get("win")
            where = " gone" if ev.get("gone") else " " + " ".join(f"{f:.5f}" for f in win) if win else ""
            self.screens.ask(f"mouselock cursor {1 if ev.get('moved') else 0}{where}", quiet=True)
            return
        if wid in self.gone:
            return  # an event that came after the window closed (it would bring it back)
        if kind == "screen-move":
            # (not the window's whole state: kept out of self.windows) ft-screens tears it off on a pull
            self.screens.ask(f"moving {wid} {1 if ev.get('moving') else 0}", quiet=True)
            return
        if kind == "removed":
            self.gone.add(wid)
            self.windows.pop(wid, None)
            if wid in self.floats:
                log(f"{wid[:9]} closed")
                self.release(self.floats.pop(wid))
            self.drop_sub(wid)
            self.prompt.forget(wid)
            self.app_keys.closed(wid)
            return
        if kind == "inactive":
            self.app_keys.none()
            return
        if wid:
            self.windows[wid] = ev
        if kind == "activated":
            self.prompt.activated(ev)
            self.app_keys.activated(ev)
            return
        f = self.floats.get(wid)
        if kind == "reported":
            self.captured(ev.get("token"))
            return
        if kind == "added" and not f and self.prompt.place(ev, output_rects):
            return   # (before a launch or a hidden screen could float it on its own)
        if kind == "added" and self.launches and not f:
            launch = self.launched(ev)
            if launch and launch.dock:
                log(f"{wid[:9]} ({ev.get('cls')}) opens docked on {launch.dock}")
                self.command(cmd="to-output", id=wid, output=launch.dock)
                self.seen(ev)
                return
            if launch and launch.entries is None:
                self.float_launched(ev, launch)
                return
            if launch:
                self.place_entry(ev, launch.entries.pop(0))
                if launch.entries and not launch.relaunched:
                    GLib.timeout_add_seconds(3, lambda: self.relaunch(launch) and False)
                return
        if kind == "added" and not f and self.on_hidden_screen(ev):
            # Nobody would see it there (a profile can hide every screen): it floats instead.
            log(f"{wid[:9]} ({ev.get('cls')}) opened on a hidden screen")
            self.float_launched(ev, None)
            return
        if kind == "float-request":
            # From the desktop to floating: with "carry_on_float" on (Input Settings, off by default:
            # DEE-328's audit), the 3D mouse carries it at once (ft-screens' carry_toggle, once its panel
            # shows; user, 2026-11-01: "auto-engage carry mode when a window transitions from desktop to
            # floating"). Not one torn off its screen: ft-screens carries that on already ("torn").
            torn = bool(self.tear and self.tear[0] == ev.get("id"))
            floated = self.float_window(ev, asked=True)
            if floated and not torn and carry_on_float():
                self.screens.ask(f"carry take {floated.slot.index}", quiet=True)
        elif kind == "dock-request":
            if f:
                self.dock(f)
        elif kind in ("added", "window", "output"):
            self.seen(ev)
        elif kind == "geometry":
            if f:
                self.follow(f, ev)
            else:
                self.sub(ev)
        elif kind == "move-start" and f and ev.get("move"):
            f.move_from = ev["frame"]
            self.screens.ask(f"carry {f.slot.index}", quiet=True)
        elif kind == "move-start" and f and ev.get("resize"):
            f.resizing, f.placed = True, None
        elif kind == "move-end" and f and f.resizing:
            f.resizing = False
            self.follow(f, ev)
        elif kind == "move-end" and f and f.move_from:
            # The panel carried the window; KWin may have slipped it a few pixels first.
            m, f.move_from = f.move_from, None
            if (m["x"], m["y"]) != (ev["frame"]["x"], ev["frame"]["y"]):
                self.command(cmd="geometry", id=f.id, x=m["x"], y=m["y"], w=ev["frame"]["w"], h=ev["frame"]["h"])
        elif kind == "fullscreen" and f:
            if not ev.get("fullScreen"):
                f.unfull_until = time.monotonic() + 1.0
            self.follow(f, ev)
        elif kind == "minimized" and f:
            self.screens.ask(f"minimized {f.slot.index} {1 if ev.get('minimized') else 0}", quiet=True)

    def spare_slot(self, output):
        for s in self.slots:
            if s.output == output:
                return s
        return None

    def seen(self, ev):
        """A window the script told us about: is it somewhere it shouldn't be?"""
        wid = ev["id"]
        slot = self.spare_slot(ev.get("output", ""))
        f = self.floats.get(wid)
        if not f and self.prompt.place(ev, output_rects):
            return
        if f and f.slot is not slot and ev["ev"] == "output":
            # Left its spare: docked (dock sent it), not floating any more. KWin moving it on its own
            # (its spare turned off and on as the session starts) isn't docking: back onto it (Fitter.restore).
            if slot is None:
                if self.fit.restore(f, ev):
                    return
                log(f"{wid[:9]} left its floating output")
                del self.floats[wid]
                self.release(f)
            return
        if slot is None or f:
            return
        if ev.get("popup") or (ev.get("transient") and ev.get("parent") in self.floats):
            self.sub(ev)
            return
        if not ev.get("normal"):
            return
        if slot.window is None:
            if ev.get("cls") == "ksplashqml":  # the login splash, on every output at first
                return
            # Floating when ft-floatd (re)started: take it over where it is.
            f = Float(wid, slot, None)
            f.app = desktop_name(ev.get("app", ""), ev.get("cls", "")) or ev.get("app", "")
            slot.window = f
            self.floats[wid] = f
            # at the scale KWin has it at (not kscreen-doctor's, 1 from KWin 6.6: it floated on at 1 then,
            # in an output sized for its old scale; user, 2026-12-07, Konsole "not fitted")
            f.scale = slot.kscale = ev.get("outputScale") or 1.0
            # Its panel's density as it is (follow below sets the panel again).
            g, px = self.panel_get(slot.index), round(ev["frame"]["w"] * f.scale)
            if g and g["metres"] > 0 and px > 0:
                f.mpp = g["metres"] / px
            log(f"{wid[:9]} ({ev.get('cls')}) already floats on {slot.output}")
            self.follow(f, ev)
            return
        # A new window that opened on a floating window's output: windows of floating apps
        # float too; anything else goes to the screens.
        if ev["ev"] == "added" and any(o.saved is not None and self.windows.get(o.id, {}).get("pid") == ev.get("pid")
                                       for o in self.floats.values()):
            self.float_window(ev)
        else:
            # Onto the first screen that shows (or floating, if none does).
            hidden = self.concealed()
            shown = [i for i in range(self.screens_n) if i + 1 not in hidden]
            if not shown:
                self.float_launched(ev, None)
                return
            name = f"WL-{shown[0]}"
            x0, y0, _, _ = output_rects().get(name, (0, 0, 0, 0))
            self.command(cmd="place", id=wid, output=name, x=x0 + ev["frame"]["x"] % 400 + 100,
                         y=y0 + ev["frame"]["y"] % 300 + 100, w=ev["frame"]["w"], h=ev["frame"]["h"])

    # ------------------------------------------------------------ floating and docking

    def sized(self, slot, size, timeout=1.0):
        """Wait (briefly) until KWin has taken the spare's new size, before a scale that needs it."""
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            for line in self.screens.ask("toplevels", quiet=True).splitlines()[1:]:
                f = line.split()
                if len(f) >= 2 and f[0] == str(slot.index) and f[1] == f"{size[0]}x{size[1]}":
                    return True
            time.sleep(0.03)
        log(f"{slot.output} didn't take {size[0]}x{size[1]} in time")
        return False

    def set_size(self, slot, want, k=None):
        """Size a spare's output to at least want (pixels) at its current scale in KWin."""
        if want == slot.want:
            return
        k = k or whole(slot.kscale)
        (w, pw), (h, ph) = kwin_size(want[0], slot.kscale, k), kwin_size(want[1], slot.kscale, k)
        slot.want, slot.size = want, (pw, ph)
        self.screens.ask(f"size {slot.index} {w} {h}")

    def disable_unused(self):
        off = [f"output.{s.output}.disable" for s in self.slots if s.window is None]
        if off:
            kscreen(*off)
        return False

    def free_slot(self):
        for s in self.slots:
            if s.window is None:
                return s
        return None

    def screen_mpp(self, output):
        """Metres per pixel on the screen showing this output, from ft-screens."""
        m = re.match(r"WL-(\d+)$", output or "")
        reply = self.screens.ask("screens", quiet=True)
        if m and reply.startswith("ok"):
            for part in reply.split()[2:]:
                idx, size, metres = part.split(":")
                if int(idx) == int(m.group(1)) + 1:
                    return float(metres) / max(1, int(size.split("x")[0]))
        return DEFAULT_MPP

    def density_range(self, output):
        """The densities a floating window may have, from its screen's (metres per pixel)."""
        base = self.screen_mpp(output)
        return base * DENSITY_RANGE[0], base * DENSITY_RANGE[1]

    def app_mpp(self, app, output):
        """The density an app last floated at (within the range for this screen), else the screen's."""
        lo, hi = self.density_range(output)
        known = (self.places.get(app) or {}).get("mpp") if app else None
        if isinstance(known, (int, float)) and known > 0:
            return min(max(known, lo), hi)
        return self.screen_mpp(output)

    def redensity(self, f, steps):
        """Scroll on the corner tab: the panel bigger (up) or smaller at the same pixels, so the window
        looks bigger or smaller and keeps its layout; remembered for the app when its panel goes."""
        if not f.crop or steps == 0 or self.floats.get(f.id) is not f:
            return
        lo, hi = self.density_range((f.saved or {}).get("output") or f"WL-{self.primary()}")
        mpp = min(max(f.mpp * DENSITY_STEP ** steps, lo), hi)
        if abs(mpp - f.mpp) < 1e-10:
            return
        log(f"{f.id[:9]} density {f.mpp * 1000:.4f} -> {mpp * 1000:.4f} mm a pixel")
        f.mpp = mpp
        self.set_panel(f, f.crop, f.title)
        self.keep_soon(f)

    def float_window(self, ev, place=None, mpp=None, scale=None, asked=False):
        """Float a window: its panel in front of where it was on its screen, or at place (centre
        and axes in the world), at the density of its screen, or mpp, and at its screen's scale,
        or scale (then ev's frame is the window's size at that scale). Returns its Float.
        asked: the user floated it off the desktop just now (the float key, its title bar's
        button, Float in VR, a tear-off), so its panel stays in the room: ft-screens doesn't put
        it on the dashboard tiles ("floatapp ... asked"), as it does a window that opens floating."""
        wid = ev["id"]
        if wid in self.floats:
            return self.floats[wid]
        tear = self.tear if self.tear and self.tear[0] == wid else None
        if tear:
            self.tear = None
        slot = self.free_slot()
        if slot is None:
            self.command(cmd="mark", id=wid)  # the title bar button set keep-below for nothing
            self.notify(f"All {len(self.slots)} floating windows are in use. Put one back on the desktop "
                        "to float another.")
            return None
        f = Float(wid, slot, {"output": ev["output"], "frame": ev["frame"], "onAllDesktops": ev.get("onAllDesktops")})
        f.app = desktop_name(ev.get("app", ""), ev.get("cls", "")) or ev.get("app", "")
        slot.window = f
        self.floats[wid] = f
        scales = output_scales()
        f.scale = scale or scales.get(ev["output"], 1.0)
        # (slot.kscale: the spare's scale as ft-floatd last set it. Not kscreen-doctor's, 1 from KWin 6.6
        # whatever it is; one set before ft-floatd started is unknown, hence the size asked again below.)
        # (the float key and the title bar button too: at the density the app last floated at)
        f.mpp = mpp or self.app_mpp(f.app, ev["output"])
        fr, s, m = ev["frame"], f.scale, self.margin
        w, h = round(fr["w"] * s), round(fr["h"] * s)
        log(f"{wid[:9]} ({ev.get('cls')}) floats on {slot.output}: {w}x{h} px, scale {s:g}")
        # The spare's size first (while it's off, so its first frame is right; it's sized at
        # its old scale, for pixels that suit the new one), then its panel, then turn it on,
        # then the window.
        slot.want = None
        self.set_size(slot, (w + 2 * m, h + 2 * m), whole(slot.kscale, s))
        self.set_panel(f, (m, m, w, h), title=round((ev["client"]["y"] - fr["y"]) * s))
        if place:
            self.pose(f, *place)
        else:
            self.place_panel(f, ev)
        if f.app:
            # whose window it is: on the dashboard again if that app's last one was (ft-screens' tiles)
            self.screens.ask(f"floatapp {slot.index} {re.sub(r'[^A-Za-z0-9._-]', '_', f.app)}" + (" asked" if asked else ""),
                             quiet=True)
        if tear:
            # torn off: ft-screens carries it on with the laser that held it, by where it held it (pixels in it)
            k, out = scales.get(ev["output"], 1.0) or 1.0, ev.get("outputRect") or {"x": 0, "y": 0}
            gx, gy = round((out["x"] + tear[1] / k - fr["x"]) * s), round((out["y"] + tear[2] / k - fr["y"]) * s)
            self.screens.ask(f"torn {slot.index} {gx} {gy}", quiet=True)
        kscreen(f"output.{slot.output}.enable", f"output.{slot.output}.scale.{s:g}",
                f"output.{slot.output}.position.{slot.pos[0]},{slot.pos[1]}")
        self.screens.ask(f"scale {slot.index} {s:g}")
        self.rescaled(slot, s, always=True)
        self.fit.put_on(f, (w, h))
        return f

    def pose(self, f, c, xa, ya, za):
        rows = [f"{xa[k]:.5f} {ya[k]:.5f} {za[k]:.5f} {c[k]:.4f}" for k in range(3)]
        self.screens.ask(f"pose {f.slot.index} {' '.join(rows)}")

    def set_panel(self, f, crop, title=0):
        x, y, w, h = crop
        f.crop, f.title = crop, title
        self.screens.ask(f"float {f.slot.index} {f.mpp:.7f} {x} {y} {w} {h} {title}")

    def place_panel(self, f, ev):
        """Put the panel where the window was on its screen, a little in front of it, facing you as the
        screen does (face_eye)."""
        m = re.match(r"WL-(\d+)$", ev["output"])
        reply = self.screens.ask(f"get {int(m.group(1)) + 1}", quiet=True) if m else ""
        if not reply.startswith("ok"):
            return
        g = ft_layout.parse_get(reply)
        c, xa, ya, za = g["center"], g["x"], g["y"], g["z"]
        out, fr, s = ev["outputRect"], ev["frame"], f.scale
        # The window's centre relative to the screen's, in panel pixels, then metres.
        dx = ((fr["x"] - out["x"]) + fr["w"] / 2 - out["w"] / 2) * s * f.mpp
        dy = ((fr["y"] - out["y"]) + fr["h"] / 2 - out["h"] / 2) * s * f.mpp
        p = [c[k] + xa[k] * dx - ya[k] * dy + za[k] * PULL_OUT for k in range(3)]
        head = self.screens.ask("head", quiet=True).split()
        if len(head) >= 4 and head[0] == "ok":
            xa, ya, za = face_eye((xa, ya, za), c, p, [float(v) for v in head[1:4]])
        self.pose(f, p, xa, ya, za)

    def follow(self, f, ev):
        """The window moved or resized on its output: crop the panel to it, and keep the
        output its size plus the margin. Full screen: no margin, and the output keeps the
        window's size from before, so the window fills its own panel."""
        slot, s = f.slot, f.scale
        if ev.get("output") and ev["output"] != slot.output:
            return   # (off its spare, on its way somewhere: seen decides whether it's docked)
        fr, cl, out = ev["frame"], ev["client"], ev["outputRect"]
        f.frame, f.client, f.last = fr, cl, ev
        f.kwin_scale = ev.get("outputScale") or f.kwin_scale
        # KWin sizes a window to its output before it reports it full screen; with a margin, a
        # window that fills its output is going full screen. (Not just after it left full
        # screen: then it fills the output until the output grows back.)
        fills = self.margin > 0 and (fr["x"], fr["y"], fr["w"], fr["h"]) == (out["x"], out["y"], out["w"], out["h"])
        w, h = round(fr["w"] * s), round(fr["h"] * s)
        # KWin fitted it to its spare before the spare had its size: not a size to keep, nor to size the
        # spare to (Fitter.check puts the window back at the size it was put on at, into the spare as asked).
        # Fitted to all of the spare that early isn't going full screen either.
        early = not ev.get("fullScreen") and not f.resizing and self.fit.early(f, (w, h))
        full = bool(ev.get("fullScreen")) or (fills and not early and time.monotonic() > f.unfull_until)
        f.full = full
        if not full and not early and not (f.normal and abs(f.normal[0] - w) <= math.ceil(s) and abs(f.normal[1] - h) <= math.ceil(s)):
            # (Within a logical pixel it's the same size: a size asked for in pixels comes out
            # rounded to whole logical pixels. Keeping it stops scale changes from creeping.)
            if f.normal:
                self.keep_soon(f)
            f.normal = (w, h)
        m = 0 if full else self.margin
        if f.resizing:
            # KWin ends a resize by the window's edge whenever an output changes: the output
            # follows when it's done (the margin is room to grow until then).
            x, y = round((fr["x"] - out["x"]) * s), round((fr["y"] - out["y"]) * s)
            self.set_panel(f, (x, y, w, h), title=round((cl["y"] - fr["y"]) * s))
            return
        if early:
            x, y = round((fr["x"] - out["x"]) * s), round((fr["y"] - out["y"]) * s)
            self.set_panel(f, (x, y, w, h), title=round((cl["y"] - fr["y"]) * s))
            self.fit.soon(f)
            return
        self.set_size(slot, f.normal if full and f.normal else (w + 2 * m, h + 2 * m))
        if not full:
            x0, y0 = slot.pos[0] + m / s, slot.pos[1] + m / s
            if abs(fr["x"] - x0) > 0.5 or abs(fr["y"] - y0) > 0.5:
                self.command(cmd="geometry", id=f.id, x=x0, y=y0, w=fr["w"], h=fr["h"])
                return  # the next geometry event crops the panel
        x, y = round((fr["x"] - out["x"]) * s), round((fr["y"] - out["y"]) * s)
        self.set_panel(f, (x, y, w, h), title=0 if full else round((cl["y"] - fr["y"]) * s))
        self.fit.soon(f)

    def scale_soon(self, f, steps):
        """Meta+scroll: notches that come in while a scale change is under way (kscreen-doctor takes a
        while) add up, and go in one change once the socket is read dry, so the scale keeps up with the
        wheel instead of stepping through each notch behind it."""
        f.steps += steps
        if not self.scaling:
            self.scaling = True
            GLib.idle_add(self.scale_now)

    def scale_now(self):
        self.scaling = False
        for f in list(self.floats.values()):
            steps, f.steps = f.steps, 0
            if steps:
                self.rescale(f, steps)
        return False

    def hold(self, slot):
        """The panel keeps its picture while KWin changes the window, and shows the window again once it
        has its new crop (ft-screens' "hold"): no frames of it half done, at the old size or scale."""
        self.screens.ask(f"hold {slot.index} {HOLD_MS}")

    def rescale(self, f, steps):
        """Meta+scroll: the window's content bigger or smaller, at the same size in pixels, so its
        panel stays the same size (KWin's output scale, in steps of 10%)."""
        if not f.frame or f.full or steps == 0:
            return
        self.set_scale(f, round(f.scale * 1.1 ** steps * 20) / 20)

    def set_scale(self, f, s):
        """The window's scale (KWin's output scale), at the same size in pixels."""
        s = min(3.0, max(0.5, s))
        if not f.frame or f.full or s == f.scale or self.floats.get(f.id) is not f:
            return
        w, h = f.normal or (round(f.frame["w"] * f.scale), round(f.frame["h"] * f.scale))
        slot, m = f.slot, self.margin
        log(f"{f.id[:9]} scale {f.scale:g} -> {s:g}")
        f.scale, f.placed = s, None
        # The output's size in pixels must suit the new scale before KWin draws at it (see whole).
        k = whole(slot.kscale, s)
        if slot.size[0] % k or slot.size[1] % k:
            slot.want = None
            self.set_size(slot, slot.size, k)
            self.sized(slot, slot.size)
        self.hold(slot)  # (after the wait above, so the hold's time goes to KWin's change)
        kscreen(f"output.{slot.output}.scale.{s:g}")
        self.screens.ask(f"scale {slot.index} {s:g}")
        self.rescaled(slot, s)
        self.command(cmd="geometry", id=f.id, x=slot.pos[0] + m / s, y=slot.pos[1] + m / s, w=w / s, h=h / s)
        self.keep_soon(f)

    def rescaled(self, slot, s, always=False):
        """KWin has the spare at scale s now: ask for its size again in the new scale's terms,
        or the next configure (any size, or KWin's own) would make it the old size times s.
        always: even if s is its scale as last set (it may have had another before ft-floatd started)."""
        if s == slot.kscale and not always:
            return
        slot.kscale = s
        want, slot.want = slot.size, None
        self.set_size(slot, want)

    def dock(self, f, frame=None, output=None, maximized=False):
        """Back where it came from (or onto screen 1 if we don't know), or onto output at frame."""
        saved = f.saved or {"output": "WL-0", "frame": dict(f.frame or {"x": 100, "y": 100, "w": 800, "h": 600}),
                            "onAllDesktops": False}
        fr = frame or saved["frame"]
        if not output:
            output = saved["output"]
            m = re.match(r"WL-(\d+)$", output)
            hidden = self.concealed()
            if m and int(m.group(1)) + 1 in hidden:
                # It came from a screen that's hidden now: onto the first one that shows.
                shown = [i for i in range(self.screens_n) if i + 1 not in hidden]
                if shown:
                    x0, y0, ow, oh = output_rects().get(f"WL-{shown[0]}", (0, 0, 0, 0))
                    output = f"WL-{shown[0]}"
                    w, h = min(fr["w"], ow or fr["w"]), min(fr["h"], oh or fr["h"])
                    fr = {"x": x0 + max(0, (ow - w) / 2), "y": y0 + max(0, (oh - h) / 2), "w": w, "h": h}
        log(f"{f.id[:9]} back to {output}")
        self.fit.docked(f)
        self.command(cmd="place", id=f.id, output=output, x=fr["x"], y=fr["y"], w=fr["w"], h=fr["h"],
                     onAllDesktops=bool(saved.get("onAllDesktops")), maximized=maximized)

    def dock_at(self, f, screen, x, y, gx, gy):
        """Carried onto a screen and let go there (user, 2026-10-30; ft-screens' "dockat"): docked onto
        it with the point it was held by (gx, gy: pixels in the window) at x, y (pixels on that screen), at its
        size in pixels, smaller where the screen is, and all of it on that screen."""
        name = f"WL-{screen}"
        rect = output_rects().get(name)
        if not rect or not 0 <= screen < self.screens_n or not f.frame:
            log(f"{f.id[:9]} can't dock onto screen {screen + 1}: no such screen")
            return
        x0, y0, ow, oh = rect
        k = output_scales().get(name, 1.0) or 1.0
        pw, ph = f.normal or (round(f.frame["w"] * f.scale), round(f.frame["h"] * f.scale))
        w, h = min(pw / k, ow), min(ph / k, oh)
        fx = min(max(x0 + (x - gx) / k, x0), x0 + ow - w)
        fy = min(max(y0 + (y - gy) / k, y0), y0 + oh - h)
        f.move_from = None  # (a title-bar carry's end: not back onto the spare)
        log(f"{f.id[:9]} carried onto screen {screen + 1}")
        self.dock(f, frame={"x": round(fx), "y": round(fy), "w": round(w), "h": round(h)}, output=name)

    def keep_soon(self, f):
        """Its size, density or scale changed: kept once it stops changing, not only when its panel goes
        (a desktop that stops with it floating would bring the old size back)."""
        if f.keeping:
            GLib.source_remove(f.keeping)

        def keep():
            f.keeping = 0
            if self.floats.get(f.id) is f:
                self.remember(f)
            return False
        f.keeping = GLib.timeout_add(KEEP_MS, keep)

    def remember(self, f):
        """Keep where an app's window floats (and before its panel goes)."""
        if not f.app or not f.frame:
            return
        g, ref = self.panel_get(f.slot.index), self.reference()
        if not g or not ref:
            return
        pixels = list(f.normal or (round(f.frame["w"] * f.scale), round(f.frame["h"] * f.scale)))
        self.places[f.app] = {"rel": to_local(ref, g), "pixels": pixels, "scale": f.scale,
                              "mpp": round(f.mpp, 8)}
        try:
            save_places(self.places)
        except OSError as e:
            log(f"couldn't save {PLACES_PATH}: {e}")

    def release(self, f):
        """Its window left: hide the panel and turn the spare off."""
        self.remember(f)
        if f.checking:
            GLib.source_remove(f.checking)
            f.checking = 0
        slot = f.slot
        if slot.window is f:
            slot.window = None
            slot.want = None
        for sub_id in list(f.subs):
            self.drop_sub(sub_id)
        self.screens.ask(f"unfloat {slot.index}", quiet=True)
        kscreen(f"output.{slot.output}.disable")

    # ------------------------------------------------------------ launching floating

    def panel_get(self, index):
        reply = self.screens.ask(f"get {index}", quiet=True)
        return ft_layout.parse_get(reply) if reply.startswith("ok") else None

    def primary(self):
        """The primary screen (0-based): the one with the taskbar."""
        try:
            return min(ft_layout.primary_screen(ft_layout.load_layout()), self.screens_n - 1)
        except (OSError, ValueError, KeyError):
            return 0

    def reference(self):
        """The primary screen's panel: remembered places are relative to it, so they move with
        the screens' layout."""
        return self.panel_get(self.primary() + 1)

    def in_front(self):
        """A place in front of you, facing you, a little nearer than the primary screen (so text
        looks as big as on the screens, at their density)."""
        reply = self.screens.ask("head", quiet=True)
        ref = self.reference()
        if not reply.startswith("ok"):
            return None
        h = reply.split()
        eye, heading = [float(v) for v in h[1:4]], float(h[4])
        # (Within reach: you may have walked away from the screens since they were arranged.)
        d = min(IN_FRONT, max(0.8, math.dist(eye, ref["center"]) - PULL_OUT)) if ref else IN_FRONT
        fwd = ft_layout.turn_yaw((0.0, 0.0, -1.0), heading)
        c = [eye[k] + fwd[k] * d for k in range(3)]
        c[1] -= 0.1 * d  # a little below eye level, like a screen
        return c, ft_layout.turn_yaw((1.0, 0.0, 0.0), heading), (0.0, 1.0, 0.0), ft_layout.turn_yaw((0.0, 0.0, 1.0), heading)

    def launch(self, app=None, argv=None, action=None, dock=None):
        """Start an app (a desktop file name) or a command; its first window will float, or
        with dock (an output name) open docked there. action: one of the desktop file's
        actions instead (no pid: its window is known by the app's name). Returns (reply, pid or
        None)."""
        if app:
            app = app.removesuffix(".desktop")
            try:
                info = DesktopAppInfo.new(app + ".desktop")
            except TypeError:  # PyGObject raises for the NULL a missing desktop file returns
                info = None
            if info is None:
                return f"error no app {app}", None
            if action and action not in info.list_actions():
                return f"error {app} has no action {action}", None
            pids = []
            try:
                if action:
                    info.launch_action(action, Gio.AppLaunchContext())
                else:
                    info.launch_uris_as_manager([], Gio.AppLaunchContext(), GLib.SpawnFlags.SEARCH_PATH,
                                                None, None, lambda _info, pid, *_: pids.append(pid), None)
            except GLib.Error as e:
                return f"error {app}: {e.message}", None
            la = Launch(app, pids[0] if pids else None)
            la.dock = dock
            self.launches.append(la)
            log(f"launched {app}{' (' + action + ')' if action else ''}"
                f"{' docked on ' + dock if dock else ''} (pid {pids[0] if pids else 'by D-Bus'})")
            return "ok", (pids[0] if pids else None)
        else:
            try:
                proc = subprocess.Popen(argv, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                        stderr=subprocess.DEVNULL, start_new_session=True)
            except OSError as e:
                return f"error {argv[0]}: {e}", None
            GLib.child_watch_add(GLib.PRIORITY_DEFAULT, proc.pid, lambda *_: None)  # reap it
            self.launches.append(Launch("", proc.pid))
            log(f"started {argv[0]} (pid {proc.pid})")
            return "ok", proc.pid

    def launched(self, ev):
        """Is this new window the one an app we started was to open? Takes it off the list."""
        now = time.monotonic()
        self.launches = [la for la in self.launches if la.until > now]
        if not ev.get("normal") or ev.get("popup") or ev.get("transient"):
            return None
        chain = pid_chain(int(ev.get("pid") or 0))
        # A window in a sandbox (Flatpak, Snap) gives its pid in there, and a single-instance app
        # opens it from a process that was already running: then only its desktop file can match.
        name = desktop_name(ev.get("app", ""), ev.get("cls", "")) if any(la.app for la in self.launches) else ""
        for la in self.launches:
            if any(p in chain for p in la.pids) or (la.app and name == la.app):
                return self.took(la)
        # Last: a window no desktop file claims, while exactly one app launch waits and none of
        # its processes made it (an app whose window names itself after nothing we can find).
        waiting = [la for la in self.launches if la.app]
        if not name and len(waiting) == 1 and not any(p in chain for la in self.launches for p in la.pids):
            log(f"{ev.get('id', '')[:9]} ({ev.get('cls', '') or '?'}): no desktop file claims it; "
                f"taken as {waiting[0].app}'s, the one launch waiting")
            return self.took(waiting[0])
        return None

    def dash_launch(self, text):
        """An app picked in the SteamVR dashboard's Launch a program list (ft-dashroute):
        launch it with its first window floating -> "ok". Or "steamvr REASON": SteamVR
        opens it as its own window after all."""
        if ft_layout.read_conf().get("DASHBOARD_APPS", "steamvr") != "frametop":
            return "steamvr the setting is off"
        try:
            argv = shlex.split(text)
        except ValueError:
            argv = []
        if not argv:
            return "steamvr no command"
        if os.path.basename(argv[0]) in STEAMVR_ONLY:
            return f"steamvr {os.path.basename(argv[0])} is SteamVR's"
        if paused():
            return "steamvr Frametop is paused"
        now = time.monotonic()
        waiting = sum(1 for la in self.launches if la.dock is None and la.until > now)
        if sum(1 for s in self.slots if s.window is None) - waiting <= 0:
            return f"steamvr all {len(self.slots)} floating windows are in use"
        app = app_of(argv)
        reply = self.launch(app=app)[0] if app else self.launch(argv=argv)[0]
        return "ok" if reply == "ok" else f"steamvr {reply}"

    def took(self, la):
        if not la.entries or len(la.entries) <= 1:
            self.launches.remove(la)
        return la

    def concealed(self):
        """The screens (1-based) hidden on their own (ft-layout hide N)."""
        reply = self.screens.ask("concealed", quiet=True)
        return {int(w) for w in reply.split()[1:] if w.isdigit()} if reply.startswith("ok") else set()

    def on_hidden_screen(self, ev):
        """A new top-level window on a screen that's hidden on its own."""
        m = re.match(r"WL-(\d+)$", ev.get("output", ""))
        if not m or int(m.group(1)) >= self.screens_n:
            return False
        if not ev.get("normal") or ev.get("popup") or ev.get("transient") or ev.get("cls") == "ksplashqml":
            return False
        return int(m.group(1)) + 1 in self.concealed()

    def float_launched(self, ev, launch):
        """Float a launched app's window (or one that opened on a hidden screen) where that app
        last floated (its size and scale too), or in front of you, at the primary screen's density
        NEW_APP_SCALE (or its screen's own scale when that is larger)."""
        app = (launch.app if launch and launch.app else "") or desktop_name(ev.get("app", ""), ev.get("cls", "")) or ev.get("app", "")
        known = self.places.get(app) if app else None
        ref = self.reference()
        place = to_world(ref, known["rel"]) if known and ref and len(known.get("rel", [])) == 12 else self.in_front()
        mpp = (known or {}).get("mpp") or self.screen_mpp(f"WL-{self.primary()}")
        # Never smaller than its screen: a user who set the screens to 200% to read them gets 200%.
        scale = max(NEW_APP_SCALE, output_scales().get(ev["output"], 1.0))
        if known and known.get("pixels"):
            scale = known.get("scale") or scale
            ev = dict(ev, frame=dict(ev["frame"], w=known["pixels"][0] / scale, h=known["pixels"][1] / scale))
        return self.float_window(dict(ev, app=app), place=place, mpp=mpp, scale=scale)

    def float_all(self):
        """Desktopless mode (docs/desktopless.md): every app window on the screens floats, where its
        app last floated, or in front of you. "ok" and the panels (screen numbers) that had no place
        of their own, for ft-layout to fan out with the PCs' windows."""
        new = []
        for wid, ev in list(self.windows.items()):
            m = re.match(r"WL-(\d+)$", ev.get("output", ""))
            if wid in self.floats or not m or int(m.group(1)) >= self.screens_n or not listable(ev):
                continue
            app = desktop_name(ev.get("app", ""), ev.get("cls", "")) or ev.get("app", "")
            known = len((self.places.get(app) or {}).get("rel", [])) == 12
            f = self.float_launched(ev, None)
            if f is None:
                break  # every spare is in use (float_window said so)
            if not known:
                new.append(f.slot.index)
        return "ok " + " ".join(map(str, new))

    # ------------------------------------------------------------ profiles (docs/profiles.md)

    def capture(self, sender, what="windows"):
        """"windows" and "spotlist": have the script report every window as it is now, and
        answer when the report is in (or after 3 seconds with what we know)."""
        if not sender:
            return f"error {what} needs a reply address"
        token = self.next_token
        self.next_token += 1
        self.captures[token] = (sender, what)
        self.command(cmd="report-all", token=token)
        GLib.timeout_add(3000, lambda: self.captured(token) and False)
        return None  # answered by captured

    def captured(self, token):
        sender, what = self.captures.pop(token, (None, None))
        if sender and self.sock:
            entries = self.spot_entries() if what == "spotlist" else self.window_entries()
            try:
                self.sock.sendto(("ok " + json.dumps(entries)).encode(), sender)
            except OSError as e:
                log(f"{what}: {e}")

    def spot_entries(self):
        """Every app window for frunner's search: its desktop file name, title, the panel
        it's on (a screen or a floating window's; None elsewhere), and when it was last active."""
        out = []
        for wid, ev in self.windows.items():
            if not listable(ev):
                continue
            f = self.floats.get(wid)
            m = re.match(r"WL-(\d+)$", ev.get("output", ""))
            panel = f.slot.index if f else (int(m.group(1)) + 1 if m and int(m.group(1)) < self.screens_n else None)
            out.append({"id": wid, "app": desktop_name(ev.get("app", ""), ev.get("cls", "")),
                        "class": ev.get("cls", ""), "pid": ev.get("pid") or 0, "title": ev.get("caption", ""),
                        "panel": panel, "floating": bool(f), "minimized": bool(ev.get("minimized")),
                        "activeAt": ev.get("activeAt") or 0})
        return out

    def window_entries(self):
        """Every app window and where it is, as a profile keeps it."""
        ref = self.reference()
        rects = None
        out = []
        for wid, ev in self.windows.items():
            if not recordable(ev):
                continue
            app = desktop_name(ev.get("app", ""), ev.get("cls", ""))
            entry = {"app": app} if app else {"cmd": cmdline(ev.get("pid")), "class": ev.get("cls", "")}
            if not entry.get("app") and not entry.get("cmd"):
                continue
            f = self.floats.get(wid)
            if f:
                g = self.panel_get(f.slot.index)
                if not g or not ref or not f.frame:
                    continue
                pixels = list(f.normal or (round(f.frame["w"] * f.scale), round(f.frame["h"] * f.scale)))
                entry["float"] = {"rel": to_local(ref, g), "pixels": pixels, "scale": f.scale, "mpp": round(f.mpp, 8)}
            else:
                m = re.match(r"WL-(\d+)$", ev.get("output", ""))
                if not m or int(m.group(1)) >= self.screens_n:
                    continue
                fr, o = ev["frame"], ev.get("outputRect")
                if not o:
                    rects = rects if rects is not None else output_rects()
                    x0, y0, _, _ = rects.get(ev["output"], (0, 0, 0, 0))
                    o = {"x": x0, "y": y0}
                entry["screen"] = int(m.group(1)) + 1
                entry["rect"] = [round(fr["x"] - o["x"]), round(fr["y"] - o["y"]), round(fr["w"]), round(fr["h"])]
                if ev.get("maximized"):
                    entry["maximized"] = True
            out.append(entry)
        return out

    def window_key(self, ev):
        return desktop_name(ev.get("app", ""), ev.get("cls", "")) or json.dumps(cmdline(ev.get("pid")))

    def open_profile(self, name):
        """Open a profile's apps (additive: nothing closes)."""
        try:
            profile = ft_layout.load_layout().get("profiles", {}).get(name)
        except (OSError, ValueError):
            profile = None
        if profile is None:
            return f"error no profile {name!r}"
        groups = {}
        for e in profile.get("windows", []):
            key = e.get("app") or json.dumps(e.get("cmd") or [])
            if key != "[]" and not ft_layout.retired_entry(e):
                groups.setdefault(key, []).append(e)
        claimed = set()
        keys = {wid: self.window_key(ev) for wid, ev in self.windows.items() if recordable(ev)}
        for key, entries in groups.items():
            have = [ev for wid, ev in self.windows.items() if wid not in claimed and keys.get(wid) == key]
            for e, ev in zip(entries, have):
                claimed.add(ev["id"])
                self.place_entry(ev, e)
            rest = entries[len(have):]
            if rest:
                self.launch_entries(rest)
        log(f"profile {name!r}: {sum(len(v) for v in groups.values())} windows, {len(claimed)} already open")
        return "ok"

    def launch_entries(self, entries):
        """Launch an app for a profile's entries that have no window yet."""
        e = entries[0]
        if e.get("app"):
            reply, pid = self.launch(app=e["app"])
            app = e["app"]
        else:
            reply, pid = self.launch(argv=e["cmd"])
            app = ""
        if not reply.startswith("ok"):
            log(f"profile: {reply}")
            return
        la = self.launches[-1]  # the one launch() just added
        la.entries, la.argv = list(entries), (None if app else e["cmd"])

    def relaunch(self, la):
        """3 seconds after a profile's app showed its first window: start it again for each
        entry still waiting (an app that restores its own windows has shown them by now)."""
        if la.relaunched or not la.entries or la not in self.launches:
            return
        la.relaunched = True
        la.until = time.monotonic() + LAUNCH_SECONDS
        for _ in la.entries:
            if la.app:
                reply, pid = self.launch(app=la.app)
            else:
                reply, pid = self.launch(argv=la.argv)
            if reply.startswith("ok"):
                self.launches.pop()  # launch() added one of its own; this one waits for them all
                if pid:
                    la.pids.append(pid)

    def place_entry(self, ev, e):
        """Move a window to a profile entry's place: on a screen, or floating."""
        f = self.floats.get(ev["id"])
        if "float" in e:
            fl, ref = e["float"], self.reference()
            if not ref or len(fl.get("rel", [])) != 12:
                return
            place = to_world(ref, fl["rel"])
            pixels, scale = fl.get("pixels"), fl.get("scale")
            if f:
                self.pose(f, *place)
                if scale:
                    self.set_scale(f, scale)
                if pixels and f.frame:
                    m = self.margin
                    self.command(cmd="geometry", id=f.id, x=f.slot.pos[0] + m / f.scale,
                                 y=f.slot.pos[1] + m / f.scale, w=pixels[0] / f.scale, h=pixels[1] / f.scale)
                return
            if pixels:
                scale = scale or output_scales().get(ev["output"], 1.0)
                ev = dict(ev, frame=dict(ev["frame"], w=pixels[0] / scale, h=pixels[1] / scale))
            else:
                scale = None
            self.float_window(ev, place=place, mpp=fl.get("mpp"), scale=scale)
            return
        n = int(e.get("screen", 1)) - 1
        if not 0 <= n < self.screens_n:
            n = 0
        name = f"WL-{n}"
        x0, y0, ow, oh = output_rects().get(name, (0, 0, 0, 0))
        rx, ry, rw, rh = (e.get("rect") or [100, 100, ev["frame"]["w"], ev["frame"]["h"]])[:4]
        if ow and oh:  # keep it on the screen if the screen got smaller
            rw, rh = min(rw, ow), min(rh, oh)
            rx, ry = max(0, min(rx, ow - rw)), max(0, min(ry, oh - rh))
        frame = {"x": x0 + rx, "y": y0 + ry, "w": rw, "h": rh}
        if f:
            self.dock(f, frame=frame, output=name, maximized=bool(e.get("maximized")))
        else:
            self.command(cmd="place", id=ev["id"], output=name, x=frame["x"], y=frame["y"], w=rw, h=rh,
                         maximized=bool(e.get("maximized")))

    # ------------------------------------------------------------ popups and dialogs

    def sub(self, ev):
        parent = self.floats.get(ev.get("parent", "") or self.prompt.owner_of(ev.get("id", "")))
        if parent is None:
            # A popup of a popup: its top-level parent is the floating window.
            known = self.sub_numbers.get(ev.get("parent", ""))
            parent = self.floats.get(known[0]) if known else None
        if parent is None:
            return
        wid = ev["id"]
        if wid not in self.sub_numbers:
            self.sub_numbers[wid] = (parent.id, self.next_sub)
            parent.subs[wid] = self.next_sub
            self.next_sub += 1
        n = self.sub_numbers[wid][1]
        fr, out, s = ev["frame"], ev["outputRect"], parent.scale
        x, y = round((fr["x"] - out["x"]) * s), round((fr["y"] - out["y"]) * s)
        self.screens.ask(f"sub {parent.slot.index} {n} {x} {y} {round(fr['w'] * s)} {round(fr['h'] * s)}", quiet=True)

    def drop_sub(self, wid):
        known = self.sub_numbers.pop(wid, None)
        if not known:
            return
        parent = self.floats.get(known[0])
        if parent:
            parent.subs.pop(wid, None)
            self.screens.ask(f"sub {parent.slot.index} {known[1]} off", quiet=True)

    # ------------------------------------------------------------ requests on @frametop_float

    def by_panel(self, index):
        for s in self.slots:
            if s.index == index:
                return s.window
        return None

    def app_panel(self):
        """The floating panel of the app window that has the keyboard and the shortcuts (its dialogs too), or 0."""
        wid = self.app_keys.window
        f = self.floats.get(self.sub_numbers.get(wid, (wid,))[0])
        return f.slot.index if f else 0

    def window_on(self, panel):
        """The window a panel's bar menu speaks for: the one floating there, or on a screen (N: output
        WL-<N - 1>) the one with the keyboard, if it's there. None without one."""
        f = self.by_panel(panel)
        if f:
            return self.windows.get(f.id)
        active = self.app_keys.active
        ev = self.windows.get(active.get("id", "")) if active else None
        return ev if ev and (ev.get("normal") or ev.get("dialog")) and ev.get("output") == f"WL-{panel - 1}" else None

    def shortcuts(self, panel, verb, named=""):
        """ft-screens' "shortcuts N ask|on|off": the switch in a panel's bar menu. It switches the app the menu
        asked about as it opened, whatever has the keyboard by now. named: the app its row was for; another one
        (an answer from before the menu opened again) only gets the answer."""
        if verb == "ask":
            self.menu_windows[panel] = self.window_on(panel)
        ev = self.menu_windows.get(panel)
        app, name, gets = self.app_keys.state(ev) if ev else ("", "", False)
        if app and verb != "ask" and named in ("", " ".join(name.split())):
            try:
                ft_shortcut_focus.save(INPUT_RULES, ft_shortcut_focus.APPS, app, verb == "on")
            except (OSError, ft_store.StoreError) as e:
                log(f"shortcuts {verb} for {app}: the rules file couldn't be written: {e}")
            else:
                log(f"shortcuts {verb} for {app}")
                gets = verb == "on"
                self.app_keys.changed()
                self.app_keys.saved()
        self.screens.ask(f"shortcuts {panel} {'on' if gets else 'off'} {name}" if app else f"shortcuts {panel} none", quiet=True)

    def request(self, text, sender=None):
        words = text.split()
        if not words:
            return "error empty"
        cmd, rest = words[0], words[1:]
        if cmd == "launch" and rest:
            app, rest = launch_words(text.split(None, 1)[1])
            opts = dict(w.split("=", 1) for w in rest if "=" in w)
            if len(opts) != len(rest) or set(opts) - {"action", "screen"}:
                return "error launch APP.desktop [action=ACTION] [screen=N]"
            screen = opts.get("screen")
            if screen is not None and not (screen.isdigit() and 1 <= int(screen) <= self.screens_n):
                return f"error no screen {screen}"
            return self.launch(app=app, action=opts.get("action"),
                               dock=f"WL-{int(screen) - 1}" if screen else None)[0]
        if cmd == "run" and rest:
            try:
                argv = json.loads(text.split(None, 1)[1])
            except ValueError:
                return "error run takes a JSON list"
            if not isinstance(argv, list) or not argv or not all(isinstance(a, str) for a in argv):
                return "error run takes a JSON list"
            return self.launch(argv=argv)[0]
        if cmd == "dashlaunch" and rest:
            return self.dash_launch(text.split(None, 1)[1])
        if cmd in ("windows", "spotlist"):
            return self.capture(sender, cmd)
        if cmd == "activate" and len(rest) == 1:
            if rest[0] not in self.windows:
                return f"error no window {rest[0]}"
            self.command(cmd="activate", id=rest[0])
            return "ok"
        if cmd == "profile" and rest:
            return self.open_profile(text.split(None, 1)[1])
        if cmd == "list":
            return "ok " + " ".join(f"{s.output}:{s.window.id if s.window else '-'}" for s in self.slots)
        if cmd == "quit":
            GLib.idle_add(self.loop.quit)
            return "ok"
        if cmd in ("float", "dock") and (not rest or rest[0] == "active"):
            self.command(cmd="request-active")
            return "ok"
        if cmd == "close" and rest == ["active"]:
            self.command(cmd="close-active")  # the relay's close_app: the window that's typed in
            return "ok"
        if cmd == "cursorwatch" and rest and rest[0] in ("0", "1") and all(w.isdigit() for w in rest):
            # ft-screens' mouse lock (vrmouselock.cpp): the KWin script reports the cursor's moves on
            # panel N, and where the window under it is, till it's told 0.
            output = f"WL-{int(rest[1]) - 1}" if rest[0] == "1" and len(rest) == 2 else None
            self.command(cmd="cursor-watch", output=output)
            return "ok"
        if cmd == "appkeys" and rest in (["1"], ["0"]):
            self.app_mouse.said(rest == ["1"])
            return "ok"
        if cmd == "shortcuts" and rest == ["reload"]:
            self.app_keys.changed()
            return "ok"
        if cmd == "shortcuts" and len(rest) > 1 and rest[0].isdigit() and rest[1] in ("ask", "on", "off"):
            self.shortcuts(int(rest[0]), rest[1], " ".join(rest[2:]))
            return "ok"
        if cmd == "float" and rest == ["all"]:
            return self.float_all()
        if cmd == "float" and rest == ["pointer"]:
            self.command(cmd="request-pointer")
            return "ok"
        if cmd == "dock" and rest == ["all"]:
            for f in list(self.floats.values()):
                self.dock(f)
            return "ok"
        if cmd == "float" and rest == ["keep"]:
            self.kept = set(self.floats)  # desktopless mode coming on: these floated already
            return "ok"
        if cmd == "dock" and rest == ["desktopless"]:
            for wid, f in list(self.floats.items()):
                if wid not in self.kept:
                    self.dock(f)
            self.kept = set()
            return "ok"
        if cmd == "front" and len(rest) == 1 and rest[0].isdigit():
            f = self.by_panel(int(rest[0]))
            if f:
                self.command(cmd="activate", id=f.id)
            else:  # a screen: its output is WL-<N - 1>
                self.command(cmd="activate-output", output=f"WL-{int(rest[0]) - 1}")
            return "ok"
        if cmd == "tear" and len(rest) == 3:
            # ft-screens: a pull on the wheel while this window on a screen is moved by its title bar, held at
            # x, y (pixels on its screen); KWin's move is over. It floats, and ft-screens carries it on.
            try:
                x, y = float(rest[1]), float(rest[2])
            except ValueError:
                return "error tear ID X Y"
            if rest[0] in self.floats or rest[0] not in self.windows:
                return f"error no window {rest[0]} on the screens"
            self.tear = (rest[0], x, y)
            self.command(cmd="request-float", id=rest[0])
            return "ok"
        if cmd == "dockat" and len(rest) == 6 and all(w.lstrip("-").isdigit() for w in rest):
            f = self.by_panel(int(rest[0]))
            if not f:
                return f"error no floating window on screen {rest[0]}"
            self.dock_at(f, int(rest[1]) - 1, *(int(w) for w in rest[2:]))  # (screen N: output WL-<N - 1>)
            return "ok"
        if cmd in ("dock", "close", "resize", "scale", "density", "density-nm") and rest and rest[0].isdigit():
            f = self.by_panel(int(rest[0]))
            if not f:
                return f"error no floating window on screen {rest[0]}"
            if cmd == "dock":
                self.dock(f)
            elif cmd == "close":
                self.command(cmd="close", id=f.id)
            elif cmd == "scale" and len(rest) == 2:
                self.scale_soon(f, int(rest[1]))
            elif cmd == "density" and len(rest) == 2 and rest[1].lstrip("+-").isdigit():
                self.redensity(f, int(rest[1]))
            elif cmd == "density-nm":
                # ft-screens has already scaled the panel. Keep its next crop at that density,
                # without configuring the output or changing the window's geometry or scale.
                if len(rest) != 2 or not re.fullmatch(r"[0-9]{5,7}", rest[1]) or not 10100 <= int(rest[1]) <= 9999900:
                    return "error bad density"
                f.mpp = int(rest[1]) / 1e9
                self.keep_soon(f)
            elif cmd == "resize" and len(rest) == 3 and f.frame:
                w, h = max(320, int(rest[1])), max(200, int(rest[2]))
                f.placed = None   # (a size of the user's now, not the one it was put on its spare at)
                if (w, h) != (round(f.frame["w"] * f.scale), round(f.frame["h"] * f.scale)):
                    self.hold(f.slot)  # (no change, no new crop: nothing to hold for)
                self.command(cmd="geometry", id=f.id, x=f.frame["x"], y=f.frame["y"], w=w / f.scale, h=h / f.scale)
            return "ok"
        if cmd in ("float", "dock", "close") and rest:
            ev = self.windows.get(rest[0])
            if not ev:
                return f"error no window {rest[0]}"
            if cmd == "float":
                # The script's word for where it is now: a window on a screen isn't followed here.
                self.command(cmd="request-float", id=rest[0])
            elif cmd == "dock" and rest[0] in self.floats:
                self.dock(self.floats[rest[0]])
            elif cmd == "close":
                self.command(cmd="close", id=rest[0])
            return "ok"
        return "error unknown command"

    def notify(self, text):
        log(text)
        try:
            n = dbus.Interface(dbus.SessionBus().get_object("org.freedesktop.Notifications",
                                                            "/org/freedesktop/Notifications"),
                               "org.freedesktop.Notifications")
            n.Notify("Frametop", 0, "window-new", "Floating windows", text, [], {}, 5000)
        except dbus.DBusException as e:
            log(f"notification: {e.get_dbus_message()}")


class Service(dbus.service.Object):
    def __init__(self, bus, daemon):
        super().__init__(dbus.service.BusName(SERVICE, bus), PATH)
        self.daemon = daemon

    @dbus.service.method(IFACE, in_signature="s", out_signature="")
    def Event(self, text):
        try:
            self.daemon.on_event(json.loads(text))
        except (ValueError, KeyError, TypeError) as e:
            log(f"bad event {text[:200]}: {e!r}")

    @dbus.service.method(IFACE, in_signature="", out_signature="s", async_callbacks=("reply", "error"))
    def NextCommand(self, reply, error):
        self.daemon.wait(reply)


def watch_apps(daemon):
    """Keep Launch as Standalone's desktop file copies up to date (float/ft_apps.py), in a
    session that reads them (the session script puts them in XDG_DATA_DIRS)."""
    ours = os.path.realpath(ft_apps.OUT_ROOT)
    if ours not in (os.path.realpath(d) for d in os.environ.get("XDG_DATA_DIRS", "").split(":") if d):
        return
    later = []

    def write():
        later.clear()
        try:
            log(f"Launch as Standalone: {ft_apps.write_all()} apps")
        except OSError as e:
            log(f"Launch as Standalone: {e}")
        return False

    def changed(*_):
        if not later:  # wait for an install or update to settle
            later.append(GLib.timeout_add_seconds(3, write))
    write()
    daemon.app_monitors = []
    for d in ft_apps.app_dirs():
        if os.path.isdir(d):
            m = Gio.File.new_for_path(d).monitor_directory(Gio.FileMonitorFlags.NONE, None)
            m.connect("changed", changed)
            daemon.app_monitors.append(m)


def parse_args(argv=None):
    conf = ft_layout.read_conf()
    p = argparse.ArgumentParser(description="Floating windows for the Frametop desktop")
    p.add_argument("--screens", type=int, default=int(os.environ.get("FT_SCREEN_COUNT") or 0))
    # The defaults are worked out before --slots and --margin are looked at, so a bad value in the
    # conf warns and gives the default rather than stopping ft-floatd (FLOAT_SLOTS="8" did: the
    # quotes stayed on).
    p.add_argument("--slots", type=int, default=ft_conf.number(conf, "FLOAT_SLOTS", 16, int))
    p.add_argument("--margin", type=int, default=ft_conf.number(conf, "FLOAT_MARGIN", 300, int))
    p.add_argument("--control", default="ft_screens")
    p.add_argument("--socket", default="frametop_float")
    args = p.parse_args(argv)
    if args.screens <= 0:
        args.screens = ft_layout.screen_count()
    args.slots = max(0, min(16, args.slots))
    args.margin = max(0, min(1000, args.margin))
    return args


def main():
    args = parse_args()

    dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
    bus = dbus.SessionBus()
    daemon = Daemon(args)
    service = Service(bus, daemon)  # noqa: F841 (keeps the name)
    daemon.loop = GLib.MainLoop()

    sock = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
    sock.bind("\0" + args.socket)
    sock.setblocking(False)
    daemon.sock = sock

    def readable(*_):
        while True:
            try:
                data, sender = sock.recvfrom(4096)
            except BlockingIOError:
                return True
            reply = daemon.request(data.decode(errors="replace").strip(), sender)
            if sender and reply is not None:
                try:
                    sock.sendto(reply.encode(), sender)
                except OSError:
                    pass
    GLib.io_add_watch(sock.fileno(), GLib.IO_IN, readable)

    log(f"{args.screens} screens, {args.slots} floating slots (WL-{args.screens} and up), margin {args.margin} px")
    daemon.load_script(bus)
    daemon.app_mouse.kwin.go()
    daemon.app_mouse.shortcuts.go()
    watch_apps(daemon)
    daemon.loop.run()


if __name__ == "__main__":
    main()
