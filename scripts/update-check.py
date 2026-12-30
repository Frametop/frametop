#!/usr/bin/env python3
"""Check what Frametop needs from SteamOS, for after a SteamOS update.

On the Frame, a SteamOS update replaces SteamVR, KWin, gamescope, and the kernel along with
the rest of the OS image. Frametop lives in the home folder and survives it, but it uses
SteamVR and KWin interfaces that an update can change or drop, some of them undocumented.
This checks each one, and compares the versions with the last ones recorded as working.

  scripts/update-check.py              # check (scripts/doctor.sh runs this)
  scripts/update-check.py --mark-good  # check, then record these versions as working

From a PC: ssh frame python3 - [--mark-good] < scripts/update-check.py

It only reads. It connects to SteamVR as a background app (which never starts SteamVR),
runs `vrcmd --overlays` as the pointer helper does, maps the eye tracker's shared memory
read-only, and follows a controller on vrserver's web socket for a moment. It never starts,
stops, or restarts anything.
"""
import base64
import glob
import hashlib
import importlib.util
import json
import mmap
import os
import platform
import re
import socket
import struct
import subprocess
import sys
import time

HOME = os.path.expanduser("~")
UID = os.getuid()
KNOWN_GOOD = os.path.join(HOME, ".local/state/frametop/known-good.json")
STEAMVR_BIN = "/opt/steamvr/bin/linuxarm64"
DASHBOARD_JS = "/opt/steamvr/resources/webinterface/dashboard"
LAUNCHER = os.path.join(HOME, ".local/share/applications/deckard-nested-desktop.desktop")
STOCK_LAUNCHER = "/usr/share/applications/deckard-nested-desktop.desktop"
NATIVE_LAUNCHER = os.path.join(HOME, ".local/share/applications/native-deckard-nested-desktop.desktop")
VRPATHS = os.path.join(HOME, ".config/openvr/openvrpaths.vrpath")
# The Frametop desktop has its own XDG_CONFIG_HOME (session/frametop-session.sh). An install from a
# terminal there, before pointer/driver/install.sh set SteamVR's, left vrpathreg's registry here.
STRAY_VRPATHS = os.path.join(HOME, ".config/frametop/openvr/openvrpaths.vrpath")
TESTBENCH_DROPIN = os.path.join(HOME, ".config/systemd/user/steamvr.service.d/90-frame-testbench.conf")
BACKLIGHT = "/sys/class/backlight/ae94000.dsi.0/brightness"  # as in power/ft-powerd.cpp
EYE_MMAP = "/dev/shm/eye-server.mmap"
# SteamVR's settings, where SteamOS 0.4's Track Dominant Eye Only lives (as gaze/gazecal.py reads it).
STEAMVR_SETTINGS = (os.path.join(HOME, ".config/openvr/config/steamvr.vrsettings"),
                    os.path.join(HOME, ".steam/steam/config/steamvr.vrsettings"))
VRSERVER = "http://127.0.0.1:27062"  # its web socket: input/vrws.py
PAUSE_STATE = f"/run/user/{os.getuid()}/frametop-pause.json"  # input/game_pause.py
HANDS_RUN = f"/run/user/{os.getuid()}/frametop-hands"  # input/game_pause.py: controllers, in-game
HOST_GLIBC = (2, 39)  # the newest the pointer driver may need (pointer/driver/build.sh)

# Packages in the OS image that Frametop depends on, and what to try by hand when one changes.
PACKAGES = {
    "deckard-steamvr-rel": "the 3D mouse on the dashboard, on SteamVR Settings, and on a SteamVR "
                           "window's grab bar; Steam PIN lock/unlock with STEAM_PIN_LOCK=1, including boot, "
                           "suspend/resume and observer/UI restart (securitystore internal API, not logind); "
                           "the desktop starts by itself after a boot (Room View's app key system.generated.xrservice "
                           "isn't taken for a game, conf/vrscene.h); "
                           "locked panels and Full Keyboard stay hidden and ignore input without ending apps; "
                           "picking up a controller; mapped controller buttons, a real controller's and a finger chord's (worn); gaze, "
                           "and a gaze calibration with Track Dominant Eye Only on; the reset countdown stays "
                           "visible while turning, accepts no pointer input, and disappears before reset; "
                           "drag-bar GRAB_BAR_PADDING_X and GRAB_BAR_PADDING_Y add centimetres to laser hit dimensions "
                           "without enlarging the pill; the preview matches the target and stays outside content "
                           "and neighboring buttons (SetOverlayMouseScale, padded texture); "
                           "move-bar hover haptics buzz only the physical controller whose laser enters, never the other hand or virtual pointer; "
                           "resize corners use shaped controller masks and pointer regions, never a bounding-box hit: "
                           "both arms and bend drag, window content and RESIZE_CORNER_EXCLUSION do not; "
                           "preview matches the region before/during hover growth on flat, curved and pinned panels "
                           "(SetOverlayIntersectionMask, mouse/UV coordinates); "
                           "resize hover haptics buzz only the controller whose laser enters, never the other hand or 3D mouse; "
                           "original soft-glow mode retains its old glow/proximity and square target; "
                           "controller-laser clicks between a Frametop window and a native gamescope window "
                           "switch physical-keyboard typing without a mouse click, as does a controller's click in the "
                           "Steam store's search box, but not opening the Steam menu (dashboard focus stack: "
                           "m_entryAtTopOfStack, m_bPanelVisible, m_bCanTakeKeyboardFocus); "
                           "Full Keyboard (keyboard/) opens for a desktop text field over the screens with "
                           "the dashboard closed, in the dashboard, and in place of Steam's own keyboard in a "
                           "Steam field (keyboard/host/steamhook.js: VirtualKeyboardManager."
                           "SetVirtualKeyboardShownInternal, execCommand), and its lasers and fingertips press keys; "
                           "both Frame controller render models ({frame_controller}frame_controller_left and "
                           "{frame_controller}frame_controller_right) can swipe and grip-move a curved Full Keyboard "
                           "with the dashboard closed, without also clicking behind it; "
                           "displays off with tracking paused (DISPLAY_OFF_STANDBY=1): with SteamVR taking the headset "
                           "as worn, the Power tab's Turn displays off now logs \"0 - entering standby\" in "
                           "vrserver.txt within 10 s, and a key wakes it (the ft_pointer driver's write to the "
                           "headset's /proximity, pointer/driver/worn.h); NPU hand tracking: ft-npud's "
                           "self-test passes (journalctl -u ft-npud says self-test ok; it talks to this "
                           "package's dsp_service and runs on its DSP firmware, npu/README.md); the Enter Gamepad "
                           "Mode pill on a Steam game's panel (no Steam menu needed) and, with the Steam menu "
                           "open, on a desktop panel (the menu closes: CLOSE in pointer/dashpatch/gamepadmode.py): "
                           "no laser on any panel, sticks and buttons drive the panel's app (in a Steam Input "
                           "game such as Slay the Spire 2 the left stick moves the highlight as the d-pad does: "
                           "input/steamactions.py finds such a game by Steam's libraryfolders.vdf, its "
                           "appmanifest and the game's controller_config/game_actions file), and both grips "
                           "squeezed bring the lasers back within a second (SteamVR's "
                           "inputFocusStore.ForceActivateLaserMouse, LASER there; screens/padmode.h); "
                           "a Remote Play stream from a PC, and a PC's SteamVR over Steam Link: screens.log says "
                           "\"PC stream: ...\" as each starts and ends, and meanwhile dashboard apps and Steam's "
                           "windows are gamescope's and Steam's own panels (screens/pcstream.h); "
                           "your hands show over a shared space app's table, though they reach past the plane of "
                           "ft-space's overlay (the compositor shows the nearer overlay, pixel by pixel: "
                           "screens/handfront.h). With colour Room View, move an open hand across a panel at "
                           "30 and 55 cm. Check size and alignment in both eyes (screens/handroom.h assumes "
                           "SteamVR projects the colour pair onto a surface about 2 m away)",
    "kwin": "clicks near the far edge of a screen whose scale isn't 1, and that screen still has "
            "its scale a minute after the desktop starts (KWin's support information shows it; "
            "kscreen-doctor shows 1 from 6.6); every screen comes back "
            "after a desktop restart; floating a window; no blur behind the taskbar's menus; "
            "logging out with a Deskflow client connected (6.2.5 crashes there, and the session's "
            "logout watcher ends it: if it no longer crashes, the watcher can go); a layout "
            "picked on Frametop Settings' Keyboard page applies at once (KWin's "
            "org.kde.keyboard.reloadConfig on /Layouts); the wheel scrolls Zed (the input relay's "
            "libei sender into KWin's EIS, input/kwin_ei.py: its log says \"KWin's EIS has the scroll "
            "device\"), and if KWin's Wayland backend now sends a wheel's steps itself, kwin_ei can go; "
            "with remote access on, a VNC viewer's keys and clicks arrive, on a primary screen that "
            "isn't the leftmost too (krdp's input goes through KWin's EIS on the desktop's D-Bus); "
            "with the mouse locked (Meta+Shift+L) to a game that captures it, looking round "
            "works and the relay hears \"mouselook 1\" (KWin's cursor stands still for a locked pointer, "
            "and EIS motion still reaches it: screens/mouselock.h)",
    "kglobalacceld": "Alt+Tab and Meta+E go to an app switched on in Frametop Settings' App shortcuts while it's "
                     "focused, and are Plasma's again after a click outside it",
    "plasma-workspace": "the taskbar and panels after a desktop restart; no DiscoverNotifier or "
                        "ibus-daemon inside the desktop; a notification in the desktop shows in the "
                        "Steam session and its buttons work (ft-notifyfwd)",
    "at-spi2-core": "an AT-SPI-aware app appears on the nested desktop's accessibility bus; "
                    "the registry stops and comes back after a desktop restart",
    "gamescope": "the headset's volume buttons with nothing focused; typing goes where you last clicked; "
                 "Full Keyboard types into a Steam field and a game (libei); a Steam game with "
                 "steam/ft-ondesktop in its launch options opens on a Frametop screen, with no theater; in "
                 "Native Desktop with a French layout, Full Keyboard types \u00e9 and \u00ea, and a Steam "
                 "field over it still types \"a\" (the relay's GamescopeFocus); a Bluetooth gamepad plays a "
                 "Steam game on a Frametop panel (steam://forceinputappid, input/steampad.py)",
    "libei": "Full Keyboard types into a game and a gamescope app (its own libei client, in its "
             "release, talks to gamescope's EIS server from this package); the wheel scrolls Zed "
             "(input/kwin_ei.py loads libei.so.1 through ctypes into KWin's EIS)",
    "deckard-steamvr-session": "Full Keyboard starts with SteamVR and its panel draws (frametop-keyboard.service "
                               "reads its /usr/share/deckard/mesavars.sh)",
    "bluez": "a Bluetooth mouse reconnecting after it sleeps; a Steam Controller's right pad moves the 3D "
             "mouse while Steam's own menu doesn't react to it (input/steamctl_link.py takes its input "
             "report with AcquireNotify), and a game still gets it; its buttons do what Steam's Desktop "
             "Layout for it says (input/steam_layout.py reads Steam's own file, Steam Controller Configs/"
             "<account>/config/413080/controller_triton.vdf: a Steam client update can change it too)",
    "pipewire": "voice dictation hears you (ft-voiced records with the container's pw-record) and "
                "its mic isn't silent after a reboot (SteamOS's echo-cancel chain)",
    "deckard-audio-config": "voice dictation hears you after a reboot (this package sets up the mic's "
                            "echo-cancel chain), and its start tone plays at once, before your first word "
                            "(voice/ft-voiced names the tone's stream like a filter chain, which the "
                            "package's spatial-node-config.lua leaves out of the spatializer)",
    "steamdeck-kde-presets": "Launch a program -> Native Desktop opens SteamOS's own desktop; starting "
                             "the desktop sends Steam no command line (no ExecCommandLine in "
                             "~/.local/share/Steam/logs/console_log.txt)",
    "holo-cursors": "the desktop keeps its Breeze cursor (over remote access, and with the gamescope backend)",
    "xdg-desktop-portal": "Firefox or Chromium in the desktop shows minimize, maximize, and close, and dark "
                          "mode still follows the desktop (ft-gtksettings, the desktop's own portal folder)",
}
KERNEL_HINT = ("display power (ft-powerd), hand tracking, and the video driver: a remote display's picture "
               "and size (the decoder), and a Together panel shared and seen (the encoder's picture format)")

KGLOBALACCEL = "/usr/lib/libKGlobalAccelD.so.0"  # KWin's global shortcuts
# KWin's nested backend exits when one of these is missing. The warning text is not always
# the Wayland interface ft-screens has to offer (xdg_shell is xdg_wm_base, wp_presentation_time
# is wp_presentation). Names absent from both maps are reported, so the next KWin bump shows up.
KWIN_HOST_PROTOCOLS = {
    "wl_compositor": "wl_compositor",
    "wl_subcompositor": "wl_subcompositor",
    "xdg_shell": "xdg_wm_base",
    "wp_single_pixel_buffer_manager_v1": "wp_single_pixel_buffer_manager_v1",
    "wp_viewporter": "wp_viewporter",
    "wl_seat": "wl_seat",
    "zwp_pointer_constraints_v1": "zwp_pointer_constraints_v1",
    "wp_presentation_time": "wp_presentation",
}
KWIN_HOST_OPTIONAL = {
    "xdg_toplevel_icon_manager_v1",
    "zwp_keyboard_shortcuts_inhibit_manager_v1",
}

# Frametop's user services, and the control socket each binds once it's up.
UNITS = {
    "frametop-input-relay": "@frametop_relay",
    "frametop-pointer": "@ft_pointer_helper",
    "frametop-gaze": "@ft_gazed",
    "frametop-power": "@ft_powerd",
    "frametop-camd": None,
    "frametop-hands": None,
    "frametop-voice": "@frametop_voice",
}

# eye-server.mmap offsets, the same as gaze/ft-gaze.cpp's (packed, little-endian), and the
# layouts its EyeFile::Detect knows: everything from the timestamp on moved by a shift.
EYE_COUNTER, EYE_TIME, EYE_NEED = 0x38, 0x157, 0x1F3 + 5
EYE_SET1 = (0x15F, 0x16B)  # set 1 left, right
EYE_LAYOUTS = {0: "SteamOS 0.3's", 5: "SteamOS 0.4's (+5)"}

# Runs in a child process, so a SteamVR that hangs can't hang the check.
OPENVR_PROBE = r"""
import ctypes, sys
lib = ctypes.CDLL(sys.argv[1])
lib.VR_InitInternal2.restype = ctypes.c_uint32
lib.VR_InitInternal2.argtypes = [ctypes.POINTER(ctypes.c_int), ctypes.c_int, ctypes.c_char_p]
lib.VR_GetVRInitErrorAsSymbol.restype = ctypes.c_char_p
lib.VR_IsInterfaceVersionValid.restype = ctypes.c_bool
lib.VR_IsInterfaceVersionValid.argtypes = [ctypes.c_char_p]
err = ctypes.c_int(0)
lib.VR_InitInternal2(ctypes.byref(err), 3, None)  # VRApplication_Background
if err.value:
    print("init", lib.VR_GetVRInitErrorAsSymbol(err.value).decode())
    sys.exit(1)
for name in sys.argv[2:]:
    print(name, int(lib.VR_IsInterfaceVersionValid(name.encode())))
lib.VR_ShutdownInternal()
"""

failed = False


def report(state, label, detail=""):
    global failed
    failed = failed or state == "FAIL"
    print(f"{state:<6}{label}{': ' + detail if detail else ''}", flush=True)


def run(*cmd, timeout=15, env=None):
    try:
        p = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout, env=env)
        return p.returncode, p.stdout
    except (OSError, subprocess.TimeoutExpired) as e:
        return -1, str(e)


def systemctl(*args):
    return run("systemctl", "--user", *args)[1].strip()


def unix_sockets():
    with open("/proc/net/unix") as f:
        return {parts[7] for parts in map(str.split, f) if len(parts) > 7}


def is_elf(path):
    try:
        with open(path, "rb") as f:
            return f.read(4) == b"\x7fELF"
    except OSError:
        return False


# --- versions

def current_versions():
    versions = {}
    with open("/etc/os-release") as f:
        for line in f:
            if line.startswith("BUILD_ID="):
                versions["SteamOS build"] = line.split("=", 1)[1].strip().strip('"')
    for line in run("pacman", "-Q", *PACKAGES)[1].splitlines():
        name, _, version = line.partition(" ")
        if name in PACKAGES:
            versions[name] = version
    versions["kernel"] = platform.release()
    return versions


def check_versions(versions):
    try:
        with open(KNOWN_GOOD) as f:
            good = json.load(f)
        date, old = good["date"], good["versions"]
    except (OSError, ValueError, KeyError, TypeError):
        report("warn", "known-good versions", "none recorded yet; run scripts/doctor.sh --mark-good "
               "once Frametop works")
        return
    changed = [k for k in sorted(set(versions) | set(old)) if old.get(k) != versions.get(k)]
    if not changed:
        report("ok", "versions", f"the same as when marked good ({date})")
    for k in changed:
        hint = PACKAGES.get(k) or (KERNEL_HINT if k == "kernel" else "")
        report("warn", f"{k} changed since {date}",
               f"{old.get(k, 'none')} -> {versions.get(k, 'none')}" + (f"; try {hint}" if hint else ""))


# --- the host, without SteamVR

def check_readouts(supplies="/sys/class/power_supply", zones="/sys/class/thermal"):
    """What the palm menu's temperature and battery lines read (screens/vrstats.cpp)."""
    def text(path):
        try:
            with open(path) as f:
                return f.read().strip()
        except OSError:
            return ""

    own = [d for d in glob.glob(supplies + "/*") if text(d + "/scope") != "Device"]
    batteries = [d for d in own if text(d + "/type") == "Battery"]
    missing = [what for what, there in (
        ("CPU core thermal zone", any(re.match(r"cpu\d", text(z)) for z in glob.glob(zones + "/thermal_zone*/type"))),
        ("battery capacity", any(text(d + "/capacity") for d in batteries)),
        ("battery voltage_now", any(text(d + "/voltage_now") for d in batteries)),
        ("battery current_avg", any(text(d + "/current_avg") for d in batteries)),
        ("charger online", any(text(d + "/online").isdigit() for d in own if d not in batteries)),
    ) if not there]
    if missing:
        report("warn", "palm menu readouts", f"no {', no '.join(missing)}: it shows a dash or a wrong state")
    else:
        report("ok", "palm menu readouts", "the core temperatures, battery and charger can be read")


def check_host():
    needed = [
        ("/usr/bin/kwin_wayland_wrapper", "FAIL", "the desktop can't start KWin"),
        ("/usr/bin/startplasma-wayland", "FAIL", "the desktop can't start Plasma"),
        ("/usr/bin/dbus-run-session", "FAIL", "the desktop can't start its session bus"),
        ("/usr/bin/python3", "warn", "nested accessibility can't run its startup helper"),
        ("/usr/bin/gdbus", "warn", "nested accessibility can't discover or check its bus"),
        # session/ft-userbus hands these the user's own runtime folder and bus inside the desktop.
        ("/usr/bin/systemctl", "warn", "systemctl --user in the desktop's terminals has nothing to run"),
        ("/usr/bin/systemd-run", "warn", "systemd-run in the desktop's terminals has nothing to run"),
        ("/usr/bin/podman", "warn", "podman and distrobox in the desktop's terminals have nothing to run"),
        ("/usr/share/X11/xkb/rules/evdev.xml", "warn",
         "Frametop Settings' Keyboard page lists no desktop layouts (xkeyboard-config's list moved)"),
        ("/usr/lib/qt6/plugins/plasma/kcms/systemsettings/kcm_keyboard.so", "warn",
         "the desktop's System Settings has no Keyboard page (Frametop Settings' More layouts)"),
        ("/usr/lib/at-spi-bus-launcher", "warn", "nested accessibility can't start its bus"),
        ("/usr/lib/at-spi2-registryd", "warn", "nested accessibility has no fallback registry"),
        ("/usr/share/dbus-1/services/org.a11y.Bus.service", "warn",
         "nested accessibility can't activate its bus"),
        ("/usr/share/dbus-1/accessibility-services/org.a11y.atspi.Registry.service", "warn",
         "nested accessibility can't activate its registry natively"),
        (f"{STEAMVR_BIN}/vrcmd", "FAIL", "the 3D mouse can't find panels"),
        (f"{STEAMVR_BIN}/vrpathreg", "warn", "the pointer driver can't be installed or removed"),
        ("/usr/share/deckard/mesavars.sh", "warn", "the desktop starts without SteamOS's Mesa settings"),
        ("/etc/profile.d/flatpak.sh", "warn", "Flatpak apps may open Discover instead of starting"),
        (STOCK_LAUNCHER, "warn", "SteamOS's Desktop launcher entry is gone or renamed, so Frametop's "
         "copy may not replace it, and there's no Native Desktop"),
        ("/usr/share/steamos/steamos-cursor.png", "warn",
         "the gamescope backend has no cursor image (SteamOS 0.4's own session moved to /usr/share/holo)"),
    ]
    missing = [n for n in needed if not os.path.exists(n[0])]
    for path, state, effect in missing:
        report(state, f"{path} missing", effect)
    if not missing:
        report("ok", "host files", f"all {len(needed)} the desktop and pointer use are there")

    try:
        with open("/usr/bin/kwin_wayland", "rb") as f:
            kwin = f.read()
    except OSError:
        kwin = b""
    # Qt keeps the option name as a UTF-16 string literal.
    if "output-count".encode("utf-16-le") in kwin:
        report("ok", "KWin", "has --output-count (one output per screen)")
    else:
        report("FAIL", "KWin", "no --output-count option: the desktop gets one screen at most")
    report(*kwin_effects(kwin))
    report(*global_shortcuts(read_bytes(KGLOBALACCEL)))
    check_kwin_host_protocols()
    report(*kwin_eis())
    report(*kwin_data_control(kwin_library()))

    # Frunner (frunner/ft_frunner.py) runs on the host's Python: GdkPixbuf's SVG loader
    # draws the apps' icons, and libxkbcommon turns keys into text on the desktop's layout.
    code, out = run("python3", "-c", "import gi; gi.require_version('GdkPixbuf', '2.0'); "
                    "from gi.repository import GdkPixbuf; "
                    "print(' '.join(f.get_name() for f in GdkPixbuf.Pixbuf.get_formats()))")
    if code != 0:
        report("warn", "frunner", "the host's Python has no GdkPixbuf: frunner can't start")
    elif "svg" not in out.split():
        report("warn", "frunner", "GdkPixbuf has no SVG loader: most apps show no icon in frunner")
    elif not any(os.path.exists(p) for p in ("/usr/lib/libxkbcommon.so.0", "/usr/lib64/libxkbcommon.so.0")):
        report("warn", "frunner", "no libxkbcommon: frunner types on a US layout")
    else:
        report("ok", "frunner", "GdkPixbuf with SVG, and libxkbcommon")

    # ft-notifyfwd uses Plasma's notification watcher API, which no spec covers, and PyGObject.
    plasma = b""
    for lib in ("/usr/lib/libnotificationmanager.so.1", "/usr/lib/libnotificationmanager.so"):
        try:
            with open(lib, "rb") as f:
                plasma = f.read()
            break
        except OSError:
            pass
    missing = [m for m in (b"RegisterWatcher", b"InvokeAction") if m not in plasma]
    if run("/usr/bin/python3", "-c", "from gi.repository import Gio")[0] != 0:
        report("warn", "notifications", "no PyGObject (Gio) for /usr/bin/python3: the desktop's "
               "notifications stay in the desktop (session/ft-notifyfwd)")
    elif missing:
        report("warn", "notifications", f"Plasma's notification manager has no {', '.join(m.decode() for m in missing)}: "
               "the desktop's notifications stay in the desktop (session/ft-notifyfwd)")
    else:
        report("ok", "notifications", "Plasma has its notification watcher API (ft-notifyfwd)")

    # ft-gtksettings: the session gives xdg-desktop-portal its own backend folder, with KDE's
    # portals.conf copied into it (1.18 reads portals.conf only from XDG_DESKTOP_PORTAL_DIR when set).
    try:
        with open("/usr/lib/xdg-desktop-portal", "rb") as f:
            portal = f.read()
    except OSError:
        portal = b""
    if not os.path.exists("/usr/share/xdg-desktop-portal/kde-portals.conf"):
        report("warn", "title bar buttons", "no kde-portals.conf: the desktop's portal gets a minimal one "
               "(session/ft-gtksettings)")
    elif b"XDG_DESKTOP_PORTAL_DIR" not in portal:
        report("warn", "title bar buttons", "xdg-desktop-portal no longer reads XDG_DESKTOP_PORTAL_DIR: "
               "Firefox and Chromium show Close alone in the desktop (session/ft-gtksettings)")
    else:
        report("ok", "title bar buttons", "the desktop's portal can load ft-gtksettings")

    if systemctl("cat", "steamvr.service"):
        report("ok", "steamvr.service", "Frametop's services start and stop with it")
    else:
        report("FAIL", "steamvr.service", "gone or renamed; Frametop's services are ordered on it")
    if os.path.exists(TESTBENCH_DROPIN):
        report("warn", "testbench", "its preload runs inside SteamVR: after a SteamVR update, retest it before "
               "relying on it (testbench/docs/validation.md), or remove it (testbench/install.sh uninstall)")

    glibc = os.confstr("CS_GNU_LIBC_VERSION") or ""
    have = tuple(int(x) for x in re.findall(r"\d+", glibc)[:2])
    want = ".".join(map(str, HOST_GLIBC))
    if have >= HOST_GLIBC:
        report("ok", "glibc", f"{glibc}, the pointer driver needs {want}")
    else:
        report("FAIL", "glibc", f"{glibc}, older than the {want} the pointer driver needs")

    try:
        with open(VRPATHS) as f:
            drivers = json.load(f).get("external_drivers") or []
    except (OSError, ValueError):
        drivers = []
    driver = next((d for d in drivers if os.path.basename(d.rstrip("/")) == "ft_pointer"), None)
    if driver and os.path.isfile(os.path.join(driver, "bin/linuxarm64/driver_ft_pointer.so")):
        report("ok", "pointer driver", f"registered with SteamVR ({driver})")
    else:
        report("FAIL", "pointer driver", "not registered with SteamVR; run pointer/driver/install.sh install, "
               "then restart SteamVR")
    try:
        with open(STRAY_VRPATHS) as f:
            stray = json.load(f).get("runtime") is None
    except (OSError, ValueError, AttributeError):
        stray = False
    if stray:
        report("warn", "OpenVR path registry", f"{STRAY_VRPATHS} has no SteamVR in it, and hides SteamVR from "
               "OpenVR programs started in the Frametop desktop; pointer/driver/install.sh install removes it")

    session = launcher_session()
    if session is None:
        report("warn", "launcher", "Launch a program -> Desktop starts the stock desktop "
               "(./desktops.sh install brings Frametop back)")
    elif os.path.isfile(session):
        report("ok", "launcher", f"Desktop starts {session}")
    else:
        report("FAIL", "launcher", f"Desktop starts {session}, which doesn't exist")
    if os.path.exists(NATIVE_LAUNCHER):
        try:
            same = launcher_keys(NATIVE_LAUNCHER) == launcher_keys(STOCK_LAUNCHER)
        except OSError:
            same = False
        if same:
            report("ok", "Native Desktop", "the launcher's copy matches SteamOS's Desktop entry")
        else:
            report("warn", "Native Desktop", "the launcher's copy no longer matches SteamOS's Desktop entry; "
                   "./desktops.sh install refreshes it")

    if systemctl("is-enabled", "frametop-power") == "enabled":
        if os.access(BACKLIGHT, os.W_OK):
            report("ok", "backlight", "ft-powerd can turn the displays off")
        else:
            report("FAIL", "backlight", f"{BACKLIGHT} isn't writable, so ft-powerd can't turn the displays off")


def read_bytes(path):
    try:
        with open(path, "rb") as f:
            return f.read()
    except OSError:
        return b""


def global_shortcuts(library):
    """Whether KGlobalAccel, in KWin, still takes blockGlobalShortcuts over D-Bus, from its library's bytes:
    ft-floatd turns Plasma's shortcuts off with it while a focused app gets them (float/ft_appmouse.py)."""
    if b"blockGlobalShortcuts" in library:
        return ("ok", "Plasma shortcuts", "KGlobalAccel can block them for an app that gets the shortcuts")
    return ("warn", "Plasma shortcuts", "KGlobalAccel has no blockGlobalShortcuts: Alt+Tab and Meta+E stay Plasma's in an "
            "app that gets the keyboard shortcuts, unless it holds them back itself")


def kwin_effects(kwin):
    """(state, label, detail) for the built-in effects the session turns off by id (blurEnabled,
    contrastEnabled in kwinrc), from kwin_wayland's bytes. KWin 6.6.2 has no contrast effect of
    its own (it keeps blur and the background contrast protocol, and has no ContrastEffect
    class), so only a missing blur means an effect the kwinrc keys no longer reach."""
    blur, contrast = (b"KWin::%s_factory" % e in kwin for e in (b"blur", b"contrast"))
    if not blur:
        gone = "blur" if contrast else "blur, contrast"
        return ("warn", "KWin effects", f"no built-in {gone} effect: renamed? The desktop's "
                "kwinrc may no longer turn it off (session/frametop-session.sh)")
    if contrast:
        return ("ok", "KWin effects", "blur and contrast, which the desktop turns off, keep their ids")
    return ("ok", "KWin effects", "blur, which the desktop turns off, keeps its id; this KWin has no "
            "contrast effect of its own (as in KWin 6.6)")


def host_protocol_names(blob):
    needle = b" isn't supported by the host compositor"
    names, start = [], 0
    while True:
        i = blob.find(needle, start)
        if i < 0:
            break
        j = i
        while j > 0 and 32 <= blob[j - 1] < 127:
            j -= 1
        name = blob[j:i].decode("ascii", "replace")
        if name and name not in names:
            names.append(name)
        start = i + len(needle)
    return names


def binary_has_token(blob, name):
    return re.search(rb"(?<![A-Za-z0-9_])" + re.escape(name.encode()) + rb"(?![A-Za-z0-9_])", blob) is not None


def ft_screens_binary():
    session = launcher_session()
    if session:
        screens = os.path.normpath(os.path.join(os.path.dirname(os.path.realpath(session)),
                                                "../screens/build/ft-screens"))
        if os.path.isfile(screens):
            return screens
    try:
        return os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                             "../screens/build/ft-screens"))
    except NameError:
        return os.path.join(HOME, "frametop/screens/build/ft-screens")


def kwin_eis(plugin="/usr/lib/qt6/plugins/kwin/plugins/eis.so"):
    """Whether KWin's EIS plugin still offers connectToEIS on org.kde.KWin.EIS.RemoteDesktop: the
    input relay sends the desktop's wheel through it, with its steps (input/kwin_ei.py, issue 108)."""
    try:
        with open(plugin, "rb") as f:
            data = f.read()
    except OSError:
        data = b""
    if b"org.kde.KWin.EIS.RemoteDesktop" in data and b"connectToEIS" in data:
        return "ok", "KWin EIS", "has connectToEIS (the desktop's wheel keeps its steps)"
    return ("warn", "KWin EIS", "no org.kde.KWin.EIS.RemoteDesktop connectToEIS: the wheel goes through "
            "KWin's nested backend without its steps, and Zed doesn't scroll (input/kwin_ei.py)")


def kwin_library_paths():
    """Each libkwin the image has, links resolved, once each."""
    return sorted({os.path.realpath(p) for p in glob.glob("/usr/lib/libkwin.so*")})


def kwin_library():
    """The newest libkwin's bytes, where KWin keeps its Wayland globals' interface names."""
    try:
        with open(max(kwin_library_paths(), key=os.path.basename), "rb") as f:
            return f.read()
    except (OSError, ValueError):
        return b""


def kwin_data_control(lib):
    """Whether KWin still offers a data-control protocol: the shared clipboard's desktop side,
    stream/ft-clip.c, reads and sets the clipboard with ext-data-control (KWin 6.6) or
    wlr-data-control (KWin 6.2), and shares nothing without either."""
    have = [n for n in ("ext_data_control_manager_v1", "zwlr_data_control_manager_v1")
            if binary_has_token(lib, n)]
    if have:
        return "ok", "KWin data control", "has " + " and ".join(have) + " (the shared clipboard works)"
    return ("warn", "KWin data control", "no ext_data_control_manager_v1 or zwlr_data_control_manager_v1: "
            "ft-clip can't reach the desktop's clipboard, so remote displays share none "
            "(docs/shared-clipboard.md)")


def check_kwin_host_protocols():
    """KWin 6.6 exits when ft-screens lacks a host protocol. The built binary names the ones it offers."""
    blob, src, newest = b"", "", ""
    for path in kwin_library_paths():
        newest = max(newest, os.path.basename(path))
        try:
            with open(path, "rb") as f:
                data = f.read()
        except OSError:
            continue
        if b"isn't supported by the host compositor" in data and len(data) >= len(blob):
            blob, src = data, path
    if not blob:
        version = tuple(int(n) for n in re.findall(r"\d+", newest.removeprefix("libkwin.so"))[:2])
        if version and version < (6, 6):
            report("ok", "KWin host protocols", f"{newest} doesn't check its host compositor's protocols "
                   "(KWin 6.6 does)")
        else:
            report("warn", "KWin host protocols", f"{newest or 'libkwin'} has no host-compositor requirement "
                   "strings: reworded? ft-screens may lack a protocol this KWin needs")
        return
    names = host_protocol_names(blob)
    required = [KWIN_HOST_PROTOCOLS[n] for n in names if n in KWIN_HOST_PROTOCOLS]
    # KWin binds this for nested scaling without a missing-protocol warning.
    if b"wp_fractional_scale_manager_v1" in blob and "wp_fractional_scale_manager_v1" not in required:
        required.append("wp_fractional_scale_manager_v1")
    unknown = [n for n in names if n not in KWIN_HOST_PROTOCOLS and n not in KWIN_HOST_OPTIONAL]
    if unknown:
        report("warn", "KWin host protocols",
               "new requirement(s) this check doesn't know: " + ", ".join(unknown)
               + f" (in {os.path.basename(src)}). ft-screens may need them before KWin will start")
    screens = ft_screens_binary()
    try:
        with open(screens, "rb") as f:
            built = f.read()
    except OSError:
        report("FAIL", "KWin host protocols",
               f"{screens} is not built, so it can't be checked against {os.path.basename(src)}; "
               "run screens/build.sh")
        return
    missing = [iface for iface in required if not binary_has_token(built, iface)]
    if missing:
        report("FAIL", "KWin host protocols",
               "this KWin needs the host compositor to offer " + ", ".join(missing)
               + "; rebuild ft-screens (screens/build.sh)")
    elif required:
        report("ok", "KWin host protocols",
               f"ft-screens offers the {len(required)} {os.path.basename(src)} requires for nested outputs")
    elif not unknown:
        report("warn", "KWin host protocols",
               f"{os.path.basename(src)} has the warning text but no known interface names")


def launcher_keys(path):
    """A launcher entry's keys, less the ones desktops.sh changes in its Native Desktop copy."""
    with open(path) as f:
        pairs = [line.rstrip("\n").split("=", 1) for line in f if "=" in line and not line.startswith("#")]
    return {k: v for k, v in pairs if k != "X-Steam-Special" and k.split("[")[0] != "Name"}


def launcher_session():
    try:
        with open(LAUNCHER) as f:
            m = re.search(r"^Exec=(\S+)", f.read(), re.M)
    except OSError:
        return None
    return m.group(1) if m else None


# --- with SteamVR running

def installed_binaries():
    """The programs the services and the launcher run: {path: what runs it}."""
    found = {}
    for unit in UNITS:
        argv = re.search(r"argv\[\]=([^;]*)", systemctl("show", "-p", "ExecStart", "--value", unit + ".service"))
        for arg in (argv.group(1).split() if argv else []):
            if not arg.startswith(HOME) or not os.path.isfile(arg):
                continue
            if is_elf(arg):
                found[arg] = unit
            else:
                # A script runs the programs built next to it (ft-gazed runs build/ft-gaze).
                build = os.path.join(os.path.dirname(arg), "build")
                for name in sorted(os.listdir(build)) if os.path.isdir(build) else []:
                    if is_elf(os.path.join(build, name)):
                        found[os.path.join(build, name)] = unit
    session = launcher_session()
    if session:
        screens = os.path.normpath(os.path.join(os.path.dirname(os.path.realpath(session)),
                                                "../screens/build/ft-screens"))
        if os.path.isfile(screens):
            found[screens] = "the desktop"
    return found


# Frametop's root files in /etc, by what installs them. A SteamOS update deletes every /etc file
# its keep list (/usr/lib/rauc/atomic-update-keep.conf) doesn't name: it keeps the units, but not
# what they run, unless a drop-in in /etc/atomic-update.conf.d names that too.
ROOT_PARTS = [
    ("Bluetooth fixes", "/etc/systemd/system/steamframe-bt-fixups.service", "/etc/steamframe/bt-fixups.sh",
     "/etc/atomic-update.conf.d/frametop-bluetooth.conf", "setup/bluetooth/install.sh install"),
    ("eye tracker's frame grabber", "/etc/systemd/system/frametop-eyegrab.service", "/etc/frametop/ft-eyegrab",
     "/etc/atomic-update.conf.d/frametop-eyegrab.conf", "gaze/tracker/install.sh"),
]


# NPU hand tracking (npu/README.md): ft-npud talks to SteamVR's dsp_service (an undocumented socket) and
# runs its programs on the DSP firmware SteamVR brings, the build it was tested with. A SteamVR update
# can change either; the daemon's self-test at start says whether it still works.
NPU_UNIT = "/etc/systemd/system/ft-npud.service"
NPU_FIRMWARE = "/opt/steamvr/drivers/cv/bin/linuxarm64/cdsp_sm8650.mbn"
NPU_FIRMWARE_SHA = "4f9fd567eb582c24f1f960a6525fafb0bd75733223ffa7ce8d6541cfd2a62b1c"


def npu_verdict(installed, active, firmware_sha):
    """(state, detail) for ft-npud, or None when it isn't installed."""
    if not installed:
        return None
    if firmware_sha is None:
        return ("FAIL", f"{NPU_FIRMWARE} is gone (a SteamVR update moved it): hand tracking uses the CPU")
    changed = firmware_sha != NPU_FIRMWARE_SHA
    if active != "active":
        return ("warn", f"ft-npud isn't running ({active or 'unknown'}), so hand tracking uses the CPU"
                + ("; the DSP firmware changed since it was tested" if changed else "")
                + ": journalctl -u ft-npud says why")
    if changed:
        return ("warn", "running, but the DSP firmware changed since it was tested (a SteamVR update): "
                "check journalctl -u ft-npud says self-test ok")
    return ("ok", "running, on the DSP firmware it was tested with")


def file_sha256(path):
    try:
        h = hashlib.sha256()
        with open(path, "rb") as f:
            for block in iter(lambda: f.read(1 << 20), b""):
                h.update(block)
        return h.hexdigest()
    except OSError:
        return None


# ft-npud's real-time priority (npu/app/npud/realtime.py's RT_PRIORITY), which must stay under SteamVR's own
# real-time threads (round robin 20 to 30 when it was chosen): an image whose SteamVR runs them lower would have
# ft-npud outrank its tracking
NPU_RT_PRIORITY = 10


def rt_priorities(pid):
    """the real-time priorities of PID's threads (SCHED_FIFO or SCHED_RR), from /proc"""
    out = []
    for stat in glob.glob(f"/proc/{pid}/task/*/stat"):
        try:
            with open(stat) as f:
                fields = f.read().rsplit(")", 1)[1].split()
        except (OSError, IndexError):
            continue
        prio, policy = int(fields[37]), int(fields[38])    # proc(5): rt_priority (40), policy (41)
        if policy in (1, 2) and prio:
            out.append(prio)
    return out


def npu_priority_verdict(steamvr):
    """(state, detail) for ft-npud's priority against SteamVR's real-time threads' (STEAMVR: their priorities)"""
    if not steamvr:
        return ("warn", f"vrserver has no real-time threads now: check ft-npud's FIFO {NPU_RT_PRIORITY} "
                "(npu/app/npud/realtime.py) still suits it")
    if min(steamvr) <= NPU_RT_PRIORITY:
        return ("warn", f"vrserver has real-time threads at {min(steamvr)}, at or under ft-npud's FIFO "
                f"{NPU_RT_PRIORITY}: set NPUD_RT_PRIORITY under {min(steamvr)} (npu/app/npud/realtime.py)")
    return ("ok", f"FIFO {NPU_RT_PRIORITY}, under vrserver's real-time threads ({min(steamvr)} to {max(steamvr)})")


def check_npu():
    installed = os.path.exists(NPU_UNIT)
    active = run("systemctl", "is-active", "ft-npud.service")[1].strip() if installed else ""
    v = npu_verdict(installed, active, file_sha256(NPU_FIRMWARE) if installed else None)
    if v:
        report(v[0], "NPU hand tracking (ft-npud)", v[1])
    code, pid = run("pgrep", "-x", "vrserver")
    if installed and code == 0 and pid.split():
        state, detail = npu_priority_verdict(rt_priorities(pid.split()[0]))
        report(state, "ft-npud's real-time priority", detail)


def check_root_files():
    for label, unit, program, keep, install in ROOT_PARTS:
        if not os.path.exists(unit):
            continue
        try:
            with open(keep) as f:
                kept = program in (line.strip() for line in f)
        except OSError:
            kept = False
        if not os.path.exists(program):
            report("FAIL", label, f"{program} is gone (a SteamOS update deletes it unless it's kept); "
                   f"reinstall with {install}")
        elif not kept:
            report("warn", label, f"the next SteamOS update will delete {program}; "
                   f"reinstall with {install}, which keeps it")
        else:
            report("ok", label, "installed, and kept through SteamOS updates")


def remote_play_verdict(steam):
    """ft-screens knows a Remote Play stream by the name SteamVR gives Steam's client for it,
    system.generated.streaming_client, which is its program's (screens/pcstream.h). A Steam client
    update that renames the program leaves gamescope's and Steam's windows Frametop's panels during
    a stream. Steam updates itself, so this isn't only a SteamOS update's."""
    if not os.path.isdir(steam):
        return "skip", f"no Steam folder at {steam}"
    if os.path.exists(os.path.join(steam, "steamrtarm64/streaming_client")):
        return "ok", "Steam's Remote Play client is still steamrtarm64/streaming_client"
    return "warn", ("Steam has no steamrtarm64/streaming_client: its Remote Play client has another name now, so "
                    "during a Remote Play stream dashboard apps and Steam's windows stay Frametop's panels; find "
                    "its new app key in vrserver.txt and update kRemotePlayKey in screens/pcstream.h")


CHAPERONE = os.path.join(HOME, ".config/openvr/config/chaperone_info.vrchap")


def check_chaperone():
    """ft-screens tells a temporary universe from a room by SteamVR's saved universes
    (screens/universefix.h): each has a universeID and a standing translation and yaw,
    and the one SteamVR makes after losing the room has standing (0, 1.6, 0), yaw 0."""
    try:
        with open(CHAPERONE) as f:
            data = json.load(f)
    except FileNotFoundError:
        return report("skip", "SteamVR's saved universes", "none yet (no room set up)")
    except (OSError, ValueError) as e:
        return report("warn", "SteamVR's saved universes", f"{CHAPERONE} unreadable ({e}): screens placed while "
                      "SteamVR has lost the room jump when it finds it again")
    universes = data.get("universes") if isinstance(data, dict) else None
    # SteamVR leaves the list out once it has dropped the last universe (seen with 2.19.5: this file
    # exactly). Anything else without the list is a changed format.
    if universes == [] or data == {"jsonid": "chaperone_info", "version": 5}:
        return report("skip", "SteamVR's saved universes", "none saved")

    def number(v):
        return isinstance(v, (int, float)) and not isinstance(v, bool)

    def readable(u):
        if not isinstance(u, dict):
            return False
        standing = u.get("standing")
        translation = standing.get("translation") if isinstance(standing, dict) else None
        return (str(u.get("universeID", "")).isdigit() and isinstance(translation, list) and len(translation) == 3
                and all(number(v) for v in translation) and number(standing.get("yaw")))

    ok = isinstance(universes, list) and all(readable(u) for u in universes)
    if not ok:
        return report("warn", "SteamVR's saved universes", f"{CHAPERONE} no longer lists each universe's ID and "
                      "standing as screens/universefix.h reads them")
    guessed = sum(1 for u in universes if [round(v, 3) for v in u["standing"]["translation"]] == [0, 1.6, 0]
                  and abs(u["standing"]["yaw"]) < 1e-4)
    report("ok", "SteamVR's saved universes", f"{len(universes)}, {guessed} with the guessed floor of a lost room")


def check_openvr():
    needs = {}  # interface version: programs built against it
    for path in installed_binaries():
        with open(path, "rb") as f:
            for name in set(re.findall(rb"IVR[A-Za-z]+_\d{3}", f.read())):
                needs.setdefault(name.decode(), []).append(os.path.basename(path))
    if not needs:
        report("skip", "OpenVR interfaces", "no installed Frametop programs found")
        return
    code, out = run(sys.executable, "-c", OPENVR_PROBE, f"{STEAMVR_BIN}/libopenvr_api.so", *sorted(needs),
                    timeout=30)
    served = dict(line.split() for line in out.splitlines() if len(line.split()) == 2)
    if code != 0 or "init" in served:
        why = served.get("init") or out.strip() or f"exit {code}"
        report("FAIL", "OpenVR", f"can't connect to SteamVR as a background app ({why})")
        return
    gone = [n for n in sorted(needs) if served.get(n) != "1"]
    for name in gone:
        report("FAIL", f"OpenVR {name}", f"this SteamVR doesn't serve it; rebuild {', '.join(sorted(needs[name]))} "
               "against a newer OpenVR header")
    if not gone:
        programs = sorted({p for ps in needs.values() for p in ps})
        report("ok", "OpenVR interfaces", f"all {len(needs)} that {', '.join(programs)} use are served")


def check_overlays(desktop_up):
    code, out = run(f"{STEAMVR_BIN}/vrcmd", "--overlays",
                    env=dict(os.environ, LD_LIBRARY_PATH=STEAMVR_BIN))
    # The format ft-pointer.cpp and ft_layout.py parse: 'key' -- 'name', WxH visible VROverlayType_...
    keys = re.findall(r"^'([^']+)' -- '.*VROverlayType_", out, re.M)
    if not keys:
        report("FAIL", "vrcmd --overlays", "lists no overlays in the expected format, so the 3D mouse can't "
               "find panels (pointer/helper/ft-pointer.cpp and layout/ft_layout.py parse it)")
    elif desktop_up and not any(re.fullmatch(r"frametop\.screen\.\d+", k) for k in keys):
        report("FAIL", "vrcmd --overlays", f"lists {len(keys)} overlays, but none of the desktop's screens")
    else:
        report("ok", "vrcmd --overlays", f"{len(keys)} overlays in the format the pointer parses")
    # Dashboard pins follow Steam's bar under the dashboard (screens/vr.cpp kDashKey, dashanchor.h): a
    # Steam-internal overlay key. Only checked with Steam's VR UI up (it lists other gamepadui overlays).
    if any(k.startswith("valve.steam.gamepadui.") for k in keys):
        if "valve.steam.gamepadui.bar" in keys:
            report("ok", "dashboard pins", "Steam's valve.steam.gamepadui.bar overlay is there to follow")
        else:
            report("warn", "dashboard pins", "vrcmd --overlays lists Steam's UI but no valve.steam.gamepadui.bar: "
                   "screens pinned to the dashboard won't follow it (screens/vr.cpp kDashKey; probe its new "
                   "name with an Absolute transform that moves with the dashboard)")


def check_services(sockets, desktop_up):
    try:
        with open(PAUSE_STATE) as f:
            pause = json.load(f)
        paused = pause["stopped"]["units"] if pause.get("paused") else []
    except (OSError, ValueError, KeyError, TypeError):
        paused = []
    for unit, sock in UNITS.items():
        if systemctl("is-enabled", unit) != "enabled":
            continue
        state = systemctl("is-active", unit)
        if state != "active" and unit + ".service" in paused:
            report("skip", unit, "stopped while Frametop is paused for a VR game (input/ft-pause off resumes it)")
        elif state != "active":
            report("FAIL", unit, f"{state}; see journalctl --user -u {unit}")
        elif sock and sock not in sockets:
            report("FAIL", unit, f"runs, but hasn't opened {sock}")
        else:
            report("ok", unit, "running")
    if "@ft_pointer" in sockets:
        report("ok", "ft_pointer driver", "SteamVR loaded it")
    else:
        report("FAIL", "ft_pointer driver", "SteamVR didn't load it; see pointer/driver/install.sh log")
    if not desktop_up:
        report("skip", "desktop", "not running; start it and check again to cover the screens")
    elif "@ft_screens" in sockets:
        report("ok", "desktop", "ft-screens is running")
    else:
        report("FAIL", "desktop", "ft-screens runs, but hasn't opened @ft_screens")
    # By its command line: XRService renames its main thread (comm "XRServiceLoopTh"), so -x misses it.
    if systemctl("is-enabled", "frametop-camd") == "enabled" and run("pgrep", "-f", "^(/[^ ]*/)?XRService( |$)")[0] != 0:
        report("FAIL", "XRService", "not running, so hand tracking has no cameras")


def frametop_repos():
    """The Frametop trees to look in: this script's, then the usual checkouts and the installed
    release (run from stdin over SSH there's no __file__)."""
    repos = [os.path.dirname(os.path.dirname(os.path.abspath(__file__)))] if "__file__" in globals() else []
    return repos + [os.path.join(HOME, "frametop"), os.path.join(HOME, "dev/frametop"),
                    os.path.join(HOME, ".local/share/frametop/releases/current")]


def frametop_conf():
    """~/.config/frametop.conf as Frametop reads it (conf/ft_conf.py, from the first tree that
    has one that loads): {name: value}; None when there's none here to read it with."""
    for repo in frametop_repos():
        path = os.path.join(repo, "conf", "ft_conf.py")
        if os.path.isfile(path):
            try:
                spec = importlib.util.spec_from_file_location("ft_conf", path)
                ft_conf = importlib.util.module_from_spec(spec)
                spec.loader.exec_module(ft_conf)
                return ft_conf.read(os.path.join(HOME, ".config/frametop.conf"))
            except Exception:  # an old or broken copy: try the next tree
                continue
    return None


def check_steam_ui():
    """Steam's UI calls the Steam menu shortcut uses (steam/ft-steam). They're Steam client
    internals, so a Steam update can change them too, not just a SteamOS one."""
    repos = frametop_repos()
    tool = next((t for t in (os.path.join(r, "steam/ft-steam") for r in repos) if os.path.exists(t)), None)
    if not tool:
        report("skip", "Steam menu shortcut", "steam/ft-steam isn't in a checkout here")
        return
    try:
        p = subprocess.run([tool, "check"], capture_output=True, text=True, timeout=15)
    except (OSError, subprocess.TimeoutExpired) as e:
        report("warn", "Steam menu shortcut", f"ft-steam check didn't run ({e})")
        return
    detail = (p.stdout + p.stderr).strip()
    if p.returncode == 0:
        report("ok", "Steam menu shortcut", "Steam's UI still has the calls steam/ft-steam makes")
    elif detail.startswith("ft-steam:"):
        report("skip", "Steam menu shortcut", detail[len("ft-steam:"):].strip())
    else:
        report("warn", "Steam menu shortcut", f"{detail}; a Meta tap won't open the Steam menu (steam/ft-steam)")


def check_dashboard_apps():
    """float/ft-dashroute (DASHBOARD_APPS=frametop): the dashboard's Launch a program list floats
    apps only while Steam's UI calls SteamClient.Apps.LaunchNonSteamApp when one is picked, which
    dash-route.js wraps. A Steam client update can change that, not just a SteamOS one."""
    conf = frametop_conf()
    if conf is None:
        report("skip", "dashboard apps", "no Frametop tree here to read frametop.conf with (conf/ft_conf.py)")
        return
    if conf.get("DASHBOARD_APPS") != "frametop":
        return
    label = "dashboard apps"
    found = False
    ui = os.path.join(HOME, ".steam/steam/steamui")
    for name in (os.listdir(ui) if os.path.isdir(ui) else []):
        if name.endswith(".js"):
            try:
                with open(os.path.join(ui, name), errors="replace") as f:
                    text = f.read()
            except OSError:
                continue
            if "Apps?.LaunchNonSteamApp(" in text or "Apps.LaunchNonSteamApp(" in text:
                found = True
                break
    if not found:
        report("FAIL", label, "Steam's UI no longer calls SteamClient.Apps.LaunchNonSteamApp, so apps from the "
               "dashboard's Launch a program list open as SteamVR windows; float/dash-route.js needs updating")
        return
    if run("pgrep", "-x", "ft-screens")[0] != 0:
        report("ok", label, "Steam's UI still launches through SteamClient.Apps.LaunchNonSteamApp (desktop not running)")
        return
    tool = next((t for t in (os.path.join(r, "float/ft-dashroute") for r in frametop_repos()) if os.path.exists(t)),
                None)
    try:
        out = subprocess.run(["python3", "-I", tool, "status"], capture_output=True, text=True, timeout=15).stdout if tool else ""
        state = json.loads(out.rsplit("wrapper: ", 1)[1]) if "wrapper: {" in out else None
    except (OSError, subprocess.TimeoutExpired, ValueError):
        state = None
    if state and state.get("on") and state.get("age", 1e9) < 10000:
        report("ok", label, "they float: the wrapper is in Steam's UI (float/ft-dashroute status)")
    else:
        report("warn", label, "DASHBOARD_APPS=frametop, but the wrapper isn't working in Steam's UI, so apps from "
               "the dashboard open as SteamVR windows: see /tmp/frametop-dashroute.log")


def check_launch_list():
    """The Frametop menu (menu/ft_menu.py): Frametop's entries leave SteamVR's Launch a program list
    because Steam's scan of the menu entries skips one whose NotShowIn names gamescope, the desktop
    it runs in. A Steam client update can change that, not just a SteamOS one."""
    label = "Launch a program list"
    apps = os.path.join(HOME, ".local/share/applications")
    if not os.path.exists(os.path.join(apps, "ft-menu.desktop")):
        return
    tree = next((r for r in frametop_repos() if os.path.exists(os.path.join(r, "menu/ft_menu.py"))), None)
    if not tree:
        report("skip", label, "menu/ft_menu.py isn't in a checkout here")
        return
    sys.path[:0] = [os.path.join(tree, "menu"), os.path.join(tree, "steam")]
    try:
        import ft_menu
        import steamui
        hidden = {(ft_menu.read_entry(p) or {}).get("Name") for p in (os.path.join(apps, f) for f in os.listdir(apps))
                  if p.endswith(".desktop") and (ft_menu.read_entry(p) or {}).get("X-Frametop-Menu")
                  and "gamescope" in (ft_menu.read_entry(p) or {}).get("NotShowIn", "").split(";")}
        listed = set(json.loads(steamui.evaluate(
            "SteamClient.Apps.ScanForInstalledNonSteamApps(true).then(a => JSON.stringify(a.map(x => x.strAppName)))")))
    except Exception as e:  # Steam not up, its UI changed, or the tree's modules
        report("skip", label, f"couldn't read Steam's list ({e})")
        return
    finally:
        del sys.path[:2]
    back = sorted(n for n in hidden & listed if n)
    if back:
        report("warn", label, f"Steam lists {', '.join(back)} again: it no longer skips NotShowIn=gamescope "
               "entries, so they're there next to the Frametop menu (menu/ft_menu.py)")
    elif "Frametop" not in listed:
        report("warn", label, "the Frametop menu isn't in it: open Launch a program once, or restart Steam")
    else:
        report("ok", label, f"{len(hidden)} of Frametop's entries are in the Frametop menu, not in the list")


def steam_game_envs(proc="/proc"):
    """The environment of each of this user's processes Steam started as a game: the ones with
    Steam's list of pads for SDL to ignore."""
    envs = []
    for pid in os.listdir(proc):
        if not pid.isdigit():
            continue
        try:
            if os.stat(os.path.join(proc, pid)).st_uid != UID:
                continue
            with open(os.path.join(proc, pid, "environ"), "rb") as f:
                env = dict(v.split("=", 1) for v in f.read().decode(errors="replace").split("\0") if "=" in v)
        except OSError:
            continue  # gone, or not ours to read
        if "SDL_GAMECONTROLLER_IGNORE_DEVICES" in env:
            envs.append(env)
    return envs


def game_pad_verdict(envs):
    """Gamepad mode's pad for a Steam game on a Frametop panel (input/vrpad.py, STEAM) goes by the
    ids of Steam's own virtual gamepad, 28de:11ff. A game Steam started reads it because Steam sets
    SDL_GAMECONTROLLER_ALLOW_STEAM_VIRTUAL_GAMEPAD=1 next to its ignore list, which names those
    ids too. A Steam client update can change that, not just a SteamOS one."""
    if not envs:
        return "skip", "no Steam game runs: run this again with one open to check the pad a game on a panel reads"
    if all(e.get("SDL_GAMECONTROLLER_ALLOW_STEAM_VIRTUAL_GAMEPAD") == "1" for e in envs):
        return "ok", "Steam starts games with its virtual gamepad (28de:11ff) allowed: exclusive gamepad mode's pad for a game goes by those ids"
    return "warn", ("Steam started a game without SDL_GAMECONTROLLER_ALLOW_STEAM_VIRTUAL_GAMEPAD=1: exclusive gamepad mode's pad for "
                    "a game on a Frametop panel (28de:11ff, STEAM in input/vrpad.py) may be on its ignore list now. Retest "
                    "the Enter Exclusive Gamepad Mode pill on a Steam game's panel")


def check_native_focus():
    """The relay's GamescopeFocus reads gamescope's GAMESCOPE_FOCUSED_WINDOW and
    GAMESCOPE_FOCUSABLE_WINDOWS (window, app id, pid) on its first Xwayland, an undocumented
    layout, to type in Native Desktop (a kwin_wayland window there) with its own layout."""
    label = "Native Desktop's focus"
    code, out = run("xprop", "-display", ":0", "-root", "GAMESCOPE_FOCUSED_WINDOW", "GAMESCOPE_FOCUSABLE_WINDOWS")
    if code != 0:
        report("skip", label, "gamescope's Xwayland (:0) didn't answer")
        return
    if "not found" in out or "GAMESCOPE_FOCUSABLE_WINDOWS" not in out:
        report("warn", label, "gamescope no longer sets GAMESCOPE_FOCUSED_WINDOW or GAMESCOPE_FOCUSABLE_WINDOWS: "
               "Frametop's keyboard types in Native Desktop with a US layout's keys again")
        return
    if run("pgrep", "-f", "steamos-nested-desktop")[0] != 0:
        report("skip", label, "Native Desktop isn't running")
        return
    kwin = [int(p) for p in run("pgrep", "-x", "kwin_wayland")[1].split()]
    focusable = [int(n) for n in re.findall(r"\d+", out.split("GAMESCOPE_FOCUSABLE_WINDOWS", 1)[1])]
    if not any(p in focusable[2::3] for p in kwin):
        report("warn", label, "Native Desktop's KWin isn't among gamescope's focusable windows' pids (every "
               "third number), so the relay won't see it focused: Frametop's keyboard types there with a US "
               "layout's keys again")
        return
    report("ok", label)


def pointer_role_finding(path, hand_controllers, in_game):
    """(state, label, detail) for where SteamVR put the 3D mouse's virtual controller. Outside a game it
    should be a treadmill. On a hand path while hand controllers are on (the hands hold both hand
    roles), the two fight for the role and the pointer loses it: it lets go a second after each wake,
    no click lands and the dashboard key does nothing (a 2026-12-07 report, POINTER_ROLE=right). In a
    game the helper hands it the right hand on purpose."""
    label = "pointer device role"
    if path == "/user/treadmill":
        return "ok", label, "the virtual controller is at /user/treadmill"
    if path.startswith("/user/hand/") and hand_controllers and not in_game:
        return ("FAIL", label, f"the virtual controller is at {path} while hand controllers are on: the tracked "
                "hand takes that role, the pointer lets go a second after each wake, and no click lands. "
                "Set POINTER_ROLE=treadmill in ~/.config/frametop.conf (or HANDS_CONTROLLERS=0); a hand role "
                "the driver was started with (driver_ft_pointer/role) needs a SteamVR restart")
    if path.startswith("/user/hand/") and in_game:
        return "ok", label, f"the virtual controller is at {path}: a game runs, which gets it as a hand"
    return ("warn", label, f"the virtual controller is at {path}, not /user/treadmill: an older driver (role 2), "
            "or SteamVR moved the treadmill path. Retest the laser with pointer/probe/build/lasertest "
            "(frame-hands/notes/hand-interaction.md, probe P1)")


def check_vr_socket():
    """vrserver's web socket, which the pause gesture reads the controllers from (input/vrws.py,
    input/game_pause.py). It's undocumented: SteamVR's controller binding page uses it."""
    label, headers = "vrserver web socket", {"Referer": f"{VRSERVER}/dashboard/controllerbinding.html"}
    try:
        import urllib.request
        with urllib.request.urlopen(urllib.request.Request(f"{VRSERVER}/input/getstate.json", headers=headers),
                                    timeout=3) as r:
            devices = json.load(r).get("devices", [])
    except (OSError, ValueError) as e:
        report("FAIL", label, f"/input/getstate.json didn't answer ({e}); the pause gesture can't read the controllers")
        return
    # The 3D mouse's virtual controller as a treadmill (the driver's default role 4): SteamVR gives it
    # /user/treadmill, where its compositor binding has its laser entries (docs/design-input.md, "Treadmill role").
    for d in devices:
        if d.get("controller_type") == "ft_pointer":
            report(*pointer_role_finding(d.get("root_path") or "?",
                                         os.path.exists(f"{HANDS_RUN}/controllers"),
                                         os.path.exists(f"{HANDS_RUN}/in-game")))
    found = [d for d in devices if d.get("controller_type") == "frame_controller" and d.get("root_path")
             and d.get("side") in ("left", "right")
             and not str(d.get("device_path", "")).startswith("/devices/frametop/")]   # (Frametop's hand controllers: input/vrws.py)
    if found and not all(any(str(c.get("path", "")).endswith("/touch") for c in d.get("components", [])) for d in found):
        report("warn", "controller touch sensors", "a Frame controller lists no touch component; hand interaction's "
               "handoff (pointer/helper/handoff.h) falls back to motion alone")
    if not found:
        report("skip", label, "no Frame controller is on, so it wasn't checked")
        return
    if not all(any(c.get("path") == "/input/thumbstick/click" for c in d.get("components", [])) for d in found):
        report("warn", label, "a controller lists no /input/thumbstick/click; the default pause gesture needs it")
    data = b""
    try:
        with socket.create_connection(("127.0.0.1", 27062), timeout=3) as s:
            key = base64.b64encode(os.urandom(16)).decode()
            s.sendall((f"GET / HTTP/1.1\r\nHost: 127.0.0.1:27062\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                       f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\nOrigin: {VRSERVER}\r\n"
                       f"Referer: {headers['Referer']}\r\n\r\n").encode())
            while b"\r\n\r\n" not in data:
                chunk = s.recv(4096)
                if not chunk:
                    break
                data += chunk
            if b" 101 " not in data.split(b"\r\n", 1)[0] + b" ":
                report("FAIL", label, "vrserver refused the web socket; the pause gesture can't read the controllers")
                return
            mailbox = f"frametop_check_{os.getpid()}"
            # Every controller: one lying still (or asleep) may send nothing at all.
            for text in [f"mailbox_open {mailbox}"] + ["mailbox_send input_server " + json.dumps(
                    {"type": "request_input_state_updates", "device_path": d["root_path"], "returnAddress": mailbox})
                    for d in found]:
                payload, mask = text.encode(), os.urandom(4)
                size = bytes([0x80 | len(payload)]) if len(payload) < 126 else bytes([0x80 | 126]) + struct.pack(">H", len(payload))
                s.sendall(b"\x81" + size + mask + bytes(b ^ mask[i % 4] for i, b in enumerate(payload)))
            deadline = time.monotonic() + 3
            try:
                while b"update_component_states" not in data and time.monotonic() < deadline:
                    chunk = s.recv(65536)
                    if not chunk:
                        break
                    data += chunk
            except socket.timeout:
                report("skip", label, "it took the subscription, but no controller sent anything in 3 s "
                       "(lying still or asleep?): pick one up and check again")
                return
    except OSError as e:
        report("FAIL", label, f"{e}; the pause gesture can't read the controllers")
        return
    if b"update_component_states" in data and b"/click" in data:
        report("ok", label, "it still streams the controllers' buttons, which the pause gesture reads")
    else:
        report("FAIL", label, "no button states came, so the pause gesture can't read the controllers "
               "(input/vrws.py: the message format changed?)")


def tracked_eye():
    """gaze/gazecal.py's tracked_eye: the one eye SteamVR's tracker follows with Track Dominant
    Eye Only on (0 left, 1 right), or None."""
    for path in STEAMVR_SETTINGS:
        try:
            with open(path) as f:
                steamvr = json.load(f).get("steamvr")
        except OSError:
            continue
        except (ValueError, AttributeError):
            return None
        if not isinstance(steamvr, dict) or steamvr.get("eyeTrackingDominantEyeOnly") is not True:
            return None
        return 0 if steamvr.get("dominantEye", 1) == 0 else 1
    return None


def check_eye_tracker():
    gaze = systemctl("is-enabled", "frametop-gaze") == "enabled"
    one = tracked_eye()
    if one is not None:
        report("ok", "eye tracking", f"SteamVR tracks your {('left', 'right')[one]} eye only (Track Dominant "
               "Eye Only), and Frametop's gaze goes by that eye")
    try:
        with open(EYE_MMAP, "rb") as f:
            m = mmap.mmap(f.fileno(), 0, prot=mmap.PROT_READ)
    except (OSError, ValueError):
        report("FAIL" if gaze else "skip", "eye tracker", f"{EYE_MMAP} isn't there")
        return
    if len(m) < EYE_NEED:
        report("FAIL", "eye tracker", f"{EYE_MMAP} is {len(m)} bytes, smaller than gaze/ft-gaze.cpp reads")
        return

    def fits(shift, before, now):
        """ft-gaze's test (EyeFile::Detect): the timestamp near the clock and moving on, and
        both set-1 directions unit vectors."""
        t = struct.unpack_from("<d", m, EYE_TIME + shift)[0]
        return now - 2 < t <= now + 2 and t > before[shift] and all(
            0.81 < sum(x * x for x in struct.unpack_from("<3f", m, o + shift)) < 1.21 for o in EYE_SET1)

    first = struct.unpack_from("<I", m, EYE_COUNTER)[0]
    for attempt in range(5):  # 1.5 s: a blink or a moment with an eye lost doesn't fail it
        before = {shift: struct.unpack_from("<d", m, EYE_TIME + shift)[0] for shift in EYE_LAYOUTS}
        time.sleep(0.3)
        if attempt == 0 and struct.unpack_from("<I", m, EYE_COUNTER)[0] == first:
            report("skip", "eye tracker", "idle, so its layout wasn't checked")
            return
        now = time.clock_gettime(time.CLOCK_MONOTONIC_RAW)
        for shift, name in EYE_LAYOUTS.items():
            if fits(shift, before, now):
                report("ok", "eye tracker", f"eye-server.mmap has a layout gaze/ft-gaze.cpp knows: {name}")
                return
    age = now - struct.unpack_from("<d", m, EYE_TIME)[0]
    report("FAIL" if gaze else "warn", "eye tracker", f"eye-server.mmap has none of the layouts gaze/ft-gaze.cpp "
           f"knows (sample age {age:.3g} s at the stable offset), so SteamVR's eye tracking can't be used: add the "
           "new one to EyeFile::Detect. Right after the headset goes on its tracker warms up for about 20 s: "
           "check again after that")


def eye_rate_verdict(setting, on, rate, started, marked_at, ours, failed=None):
    """What the eye check says: (state, detail). setting: the name the driver reads; on: it is;
    rate: the cameras' fps since the eye tracker's last start (None: unknown); started: when
    SteamVR (which reads the setting) last started; marked_at: when Frametop turned the setting
    on (None: it didn't); ours: our eye tracker is installed; failed: the log line that says
    the eye tracker's last start failed."""
    if failed:
        return ("FAIL" if ours else "warn", f"SteamVR's eye tracker didn't start ({failed}), so the eye cameras "
                "don't run: restart SteamVR, and if it says this again, restart the Frame")
    if rate is not None and rate < 90:
        why = (f"SteamVR runs the eye cameras at {rate:g} fps, so our eye tracker can't calibrate (a dot needs "
               "15 frames in 0.6 s) and the gaze moves only that often")
        if on and marked_at is not None and started is not None and started > marked_at:
            # SteamVR started since Frametop turned it on and still asked for 15: a SteamVR that
            # reads another setting (as SteamOS 0.5 renamed it). Restarting won't help.
            return ("FAIL" if ours else "warn", f"{why}: {setting} is on and SteamVR started after Frametop "
                    "turned it on, so this SteamVR doesn't go by it: send a report (scripts/report.sh)")
        if on:
            return "warn", f"{why}: {setting} is on, but SteamVR started before that; restart SteamVR"
        return "FAIL" if ours else "warn", f"{why}: run gaze/eye-rate.py on, then restart SteamVR"
    if not on:
        return "warn", (f"{setting} is off, so SteamVR may run the eye cameras at 15 fps from its next start: "
                        "run gaze/eye-rate.py on")
    return "ok", ((f"{rate:g} fps" if rate else "rate unknown (no eyetracking.txt)") +
                  f" ({setting} on" + (", set by Frametop)" if marked_at is not None else ")"))


def repo_module(name, *path):
    """One of this checkout's Python programs, loaded as a module (they aren't on sys.path, and
    some have a dash in their name)."""
    here = os.path.dirname(os.path.abspath(__file__))
    spec = importlib.util.spec_from_file_location(name, os.path.join(here, "..", *path))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def check_eye_rate():
    """gaze/eye-rate.py: SteamVR runs the eye cameras at 15 fps unless its eye-to-head setting is on
    (steamvr.gazeDepEyeToHeadEnable2 on SteamOS 0.5, gazeDepEyeToHeadEnable on 0.4: eye-rate.py
    reads which from the driver), and at 15 our tracker can't calibrate. The setting counts from
    SteamVR's start, and the rate is the last "Set framerate" since the eye tracker's (none: it
    starts at 90)."""
    if systemctl("is-enabled", "frametop-gaze") != "enabled":
        return
    try:
        er = repo_module("eye_rate", "gaze", "eye-rate.py")
        name = er.key()
        marked_at = os.path.getmtime(er.MARK) if name in er.marked() else None
        state, detail = eye_rate_verdict(f"{er.SECTION}.{name}", er.get(name) is True, er.camera_rate(),
                                         er.steamvr_start(), marked_at,
                                         os.path.exists("/etc/systemd/system/frametop-eyegrab.service"),
                                         er.start_failed())
    except Exception as e:  # a broken checkout: say so rather than stop the whole check
        state, detail = "warn", f"couldn't read gaze/eye-rate.py: {e}"
    report(state, "eye cameras", detail)


def hands_rate_verdict(hands, pending, rates, legacy=False):
    """What the 60 fps hand tracking check says with the switch on: (state, detail). hands:
    "running", "stopped" or "missing" (ft-camd, which measures the cameras); pending: the camera
    mode was written after XRService started, so it doesn't count yet; rates:
    handsrate.camera_rates since XRService started; legacy: the cameras are in the switch's older
    mode, without controller frames (handsrate.LEGACY)."""
    off = "python3 hands/handsrate.py off --now"
    again = "find the mode again with hands/tools/slam-rate.py and fix HIGH in hands/handsrate.py"
    if legacy:
        return "warn", ("on in the older mode without controller frames, so the controllers don't track: "
                        "turn it off, then on again, in Frametop Settings' Hands page")
    if hands == "missing":
        return "warn", f"on, but hand tracking isn't installed, so nothing uses the faster frames: turn it off ({off})"
    if pending:
        return "warn", "on, but SteamVR started before that, so the cameras are in their old mode: restart SteamVR"
    if hands == "stopped":
        return "skip", ("on, but hand tracking isn't running, so the cameras aren't measured: check again while "
                        f"it runs, or turn it off ({off})")
    best, minutes, dark = rates["best"], rates["minutes"], rates["dark"]
    ran = best >= 50 or minutes >= 3
    # Worn 2026-12-09: the side pair 60 bright + 30 dark a second, the uppers 30 + 30, so 40% of
    # all four cameras' frames are dark; 0 to 1.3% without controller frames (2026-11-23).
    if ran and dark is not None and dark < 0.05:
        return "FAIL", (f"on, but only {dark:.1%} of the tracking cameras' frames are dark: this SteamVR runs "
                        "slamFrameFPSMode 3 without controller frames, so the controllers don't track. "
                        f"Turn it off ({off}), then {again}")
    if best > 75:
        return "warn", (f"on, and the tracking cameras give {best:g} frames a second, not 60: this SteamVR runs "
                        f"slamFrameFPSMode 3 faster, and ft-hands tracks at most 60 (HANDS_MAX_HZ): {again}")
    if best >= 50:
        return "ok", f"on: {best:g} bright frames a second, {dark or 0:.1%} dark (the controllers track)"
    if minutes >= 3:
        # SteamVR's own 30 + 30 is what XRService falls back to for a mode it can't run with
        # controller frames (it does for slamFrameFPSMode 4 and 5).
        return "FAIL" if best <= 35 else "warn", (
            f"on, but in {minutes} full minutes the tracking cameras gave at most {best:g} bright frames a second, "
            f"not 60: this SteamVR doesn't run slamFrameFPSMode 3 with controller frames, so the switch gains "
            f"nothing. Turn it off ({off}), then {again}")
    return "skip", ("on; the tracking cameras haven't run long enough since SteamVR started to be measured (with "
                    "the headset off they idle): wear it for a few minutes and check again")


def check_hands_rate(hr=None):
    """hands/handsrate.py, the 60 fps hand tracking switch: its camera mode is two numbers in
    SteamVR's XRServiceSettings.json that Valve doesn't document (measured on SteamOS 0.5.9), and
    XRService reads them as it starts. With the switch on, ft-camd's status lines since XRService
    started say whether the side cameras still give 60 bright frames a second, with the dark
    (controller) frames still there. hr: handsrate, for tests."""
    try:
        hr = hr or repo_module("handsrate", "hands", "handsrate.py")
        if not hr.state()["on"]:
            return
        pending, status = False, ""
        pids = run("pgrep", "-f", hr.XRSERVICE)[1].split()
        ages = [int(a) for a in run("ps", "-o", "etimes=", "-p", ",".join(pids))[1].split()] if pids else []
        if ages:   # the newest XRService: the one that has the cameras
            started = time.time() - min(ages)
            pending = os.path.getmtime(hr.XR_PATH) > started
            status = run("journalctl", "--user", "-u", "frametop-camd", "-o", "cat", "--no-pager",
                         "--since", f"@{int(started)}", "-g", r"fps \(dark ")[1]   # no -n: with -g that's newest first
        # Loaded, not enabled: hands/handsmode.py starts the units by HANDS_MODE.
        unit = systemctl("show", "-p", "LoadState,ActiveState", "--value", "frametop-camd.service").split()
        hands = "missing" if unit[:1] != ["loaded"] else "running" if unit[1:] == ["active"] else "stopped"
        said = hands_rate_verdict(hands, pending, hr.camera_rates(status), hr.read_cameras() == hr.LEGACY)
    except Exception as e:  # a broken checkout, or an answer that doesn't parse: say so rather than stop the whole check
        said = "warn", f"couldn't check it: {e}"
    report(said[0], "Smoother hands mode (60 fps)", said[1])


# What pointer/dashpatch needs of SteamVR's dashboard, by name. treadmill-move.js wraps the first;
# ft-dashpatch's SteamVR watch reads the rest (Gamepad mode, the theater game and Steam's page in the
# theater, for ft-screens; steampage.py hides the controls under Steam's page by their frame's id),
# and Frametop's gamepad mode (pointer/dashpatch/gamepadmode.py) uses GAMEPAD_MARKERS too. Not its
# ForceActivateLaserMouse: without it SteamVR's laser comes back a moment later by itself.
GAMEPAD_MARKERS = {"computedInputFocus", "m_eSystemPanelInteractionMode"}
DASHBOARD_MARKERS = GAMEPAD_MARKERS | {"startFloatingWindowMove", "window.inputFocusStore=", "m_entryAtTopOfStack",
                     "m_unPanelSGID", "window.OverlayStore=", "m_mapAllOverlays", "sOverlayKey",
                     "window.FrameStore=", "summonOverlayKey", "window.Dashboard=",
                     "window.DashboardStore=", "m_rgTheaterFrameStack", "m_unFrameID", "legacy-frame-controls-",
                     "SetInTheater", '".ResizeHandle"'}
# ...and the pill, clicked with the Steam menu open, closes the dashboard with either of these: the
# first up to SteamVR 2.18, the second from 2.19 (SteamOS 0.5).
DASHBOARD_CLOSERS = {"hideDashboard", "showOrHideDashboardOrFrameInternal"}


def dashboard_missing(folder):
    """The names pointer/dashpatch needs that no .js file under folder has. Of the two ways to
    close the dashboard one is enough: both are named only when neither is there."""
    missing = DASHBOARD_MARKERS | DASHBOARD_CLOSERS
    for root, _, files in os.walk(folder):
        for name in files:
            if name.endswith(".js") and missing:
                try:
                    with open(os.path.join(root, name), errors="replace") as f:
                        text = f.read()
                    missing = {m for m in missing if m not in text}
                except OSError:
                    pass
    if not DASHBOARD_CLOSERS <= missing:
        missing -= DASHBOARD_CLOSERS
    return missing


def check_dashpatch():
    """pointer/dashpatch: the treadmill moves SteamVR's windows only with the patch in SteamVR's
    dashboard. It wraps UndockedOverlay.startFloatingWindowMove, found by name, and needs the
    dashboard's debugger on 127.0.0.1:8089 (from SteamVR's start)."""
    if systemctl("is-enabled", "frametop-dashpatch") != "enabled":
        return
    label = "dashboard patch"
    missing = dashboard_missing(DASHBOARD_JS)
    if "startFloatingWindowMove" in missing:
        report("FAIL", label, "SteamVR's dashboard has no startFloatingWindowMove any more, so the 3D mouse "
               "(a treadmill) can't move SteamVR's windows; pointer/dashpatch/treadmill-move.js needs updating")
        return
    if missing:
        report("FAIL", label, f"SteamVR's dashboard lacks {', '.join(sorted(missing))}, so ft-dashpatch can't tell "
               "ft-screens about Gamepad mode or a theater game (pointing at a screen may take the pad from a game), "
               "close the Steam menu for a panel's exclusive gamepad mode (the gamepad pill), or hand Steam's page to SteamVR's "
               "theater; STEAMVR_STATE in pointer/dashpatch/ft-dashpatch.py, pointer/dashpatch/gamepadmode.py or "
               "pointer/dashpatch/steampage.py need updating")
        return
    import urllib.request
    try:
        with urllib.request.urlopen("http://127.0.0.1:8089/json", timeout=3) as r:
            titles = [t.get("title") for t in json.load(r)]
    except (OSError, ValueError):
        report("warn", label, "SteamVR's dashboard debugger isn't on 127.0.0.1:8089, so the 3D mouse can't move "
               "SteamVR's windows: run pointer/dashpatch/ft-dashpatch.py on, then restart SteamVR")
        return
    if "systemui" not in titles:
        report("warn", label, "the dashboard debugger answers but lists no systemui page")
        return
    state = systemctl("is-active", "frametop-dashpatch")
    report("ok" if state == "active" else "warn", label, f"debugger on 127.0.0.1:8089, frametop-dashpatch {state} "
           "(pointer/dashpatch/run.sh status shows the patch)")


def main():
    args = sys.argv[1:]
    if args not in ([], ["--mark-good"]):
        sys.exit("usage: update-check.py [--mark-good]")
    # A terminal in the desktop has its session's runtime dir and bus; systemctl needs the real ones.
    os.environ["XDG_RUNTIME_DIR"] = f"/run/user/{UID}"
    os.environ["DBUS_SESSION_BUS_ADDRESS"] = f"unix:path=/run/user/{UID}/bus"
    # And its own config folder, where SteamVR's path registry isn't: OpenVR and vrcmd need ours.
    os.environ["XDG_CONFIG_HOME"] = os.path.join(HOME, ".config")

    versions = current_versions()
    check_versions(versions)
    check_host()
    check_readouts()
    check_root_files()
    check_npu()
    check_chaperone()
    state, detail = remote_play_verdict(os.path.join(HOME, ".steam/steam"))
    report(state, "Remote Play streams", detail)
    steamvr_up = run("pgrep", "-x", "vrserver")[0] == 0
    if not steamvr_up:
        report("skip", "SteamVR checks", "SteamVR isn't running")
    else:
        sockets = unix_sockets()
        desktop_up = run("pgrep", "-x", "ft-screens")[0] == 0
        check_openvr()
        check_overlays(desktop_up)
        check_services(sockets, desktop_up)
        check_steam_ui()
        check_dashboard_apps()
        check_launch_list()
        check_vr_socket()
        check_native_focus()
        state, detail = game_pad_verdict(steam_game_envs())
        report(state, "exclusive gamepad mode's pad for a game", detail)
        check_eye_tracker()
        check_eye_rate()
        check_hands_rate()
        check_dashpatch()

    if args == ["--mark-good"]:
        if failed:
            print("Not recording these versions as working: fix the failures first.")
        elif not steamvr_up:
            print("Not recording these versions as working: start SteamVR, so its checks run too.")
            sys.exit(1)
        else:
            os.makedirs(os.path.dirname(KNOWN_GOOD), exist_ok=True)
            with open(KNOWN_GOOD, "w") as f:
                json.dump({"date": time.strftime("%Y-%m-%d"), "versions": versions}, f, indent=2)
            print(f"Recorded these versions as working in {KNOWN_GOOD}.")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
