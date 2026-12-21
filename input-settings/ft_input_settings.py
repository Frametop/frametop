#!/usr/bin/env python3
"""Frametop Settings: choose and map input devices for the universal 3D mouse.

A Kirigami (QML) app with a Python backend. It runs in the dev container and talks
to the input relay over its control socket (@frametop_relay):
  - Devices: every USB/Bluetooth mouse and keyboard, a live activity light to
    identify them, and a role for each (3D pointer, pass through, keyboard + 3D pointer for a
    keyboard with a touchpad, ignore).
  - Buttons: press a button or key on a pointer device, then pick an action.
  - Controllers: the same for the Frame controllers' buttons, minus the gaze actions (gaze
    mode is a mouse feature). They're read by the pointer helper through SteamVR input
    (@ft_pointer_helper: vrstatus, vrglobal), and a mapped button is taken from games.
  - Keyboard: when Frametop's keyboard opens, and key combinations for any action, a command
    of your own too ("command:CMD"), or a modifier tapped alone (a Meta tap opens Steam's menu
    and Meta+Shift+F floats a window, unless the rules have their own list).
  - Commands: shell commands of your own under a name (commands/ft_commands.py,
    ~/.config/frametop-commands.json), run in the background from a button, a controller
    button or a key combination ("run:NAME"), frunner, Frametop Voice ("run NAME"), or a
    terminal, where each name is an alias too (~/.config/frametop/aliases.sh, from ~/.bashrc).
  - Pointer: speed, dot size, distance and the rest, applied live, each pointer device's own speed
    and a Steam Controller's pad tuning (device_tuning.py), and SteamVR's travel mode
    (travel_mode.py: vrcmd on the host, while SteamVR runs).
  - Ignored panels: SteamVR overlays the pointer passes through (POINTER_IGNORE), by app or
    one by one. The helper lists them (@ft_pointer_helper "overlays").
  - Game optimization: pausing Frametop while a VR game runs, so it leaves the CPU and GPU to the game
    (input/game_pause.py, in the relay: "pause on|off|?"): pause now, pause by itself during VR
    games, the controller gesture that pauses and resumes, what happens to the desktop, a sound.
  - Voice: Frametop Voice's dictation (voice/ft-voiced): on or off, its keys (key combinations
    with the dictation actions), controller buttons, typing, sounds, and the wake word. Settings
    go to ~/.config/frametop-voice.json (voice/voice_settings.py); ft-voiced reads them again
    within 2 s, and answers "status" on its control socket.
  - Gaze: the pointer's gaze mode (@ft_pointer_helper "gaze") and the gaze service
    (gaze/ft-gazed, @ft_gazed: status, forget, reload), with its eye tracker and eye bias
    (GAZE_TRACKER, GAZE_EYE in frametop.conf). The tracker is picked from a catalog (models/catalog.py,
    gaze/tracker/models.json): SteamVR's, our classic one, or one of our eye nets (EYES_MODEL: latest,
    which follows new versions, or a version), each with notes and benchmarks, downloaded on use.
  - Hands: when hand tracking runs (HANDS_MODE: with the Frametop desktop, always with SteamVR,
    or off; hands/handsmode.py on the host starts and stops its services), the hand cutouts'
    finger width (HANDS_MATTE_MARGIN, sent live to ft-screens: "cutouts margin DEG"), and three hand
    inputs, each on its own (handsmode.METHODS): clicks at the gaze (POINTER_HANDS,
    POINTER_GAZE_PINCH), the hand ray with gaze off (POINTER_HAND_RAY), and direct touch on
    Frametop's panels (HANDS_NEAR, sent live to ft-screens: "handinput on|off"), and the hand
    models (HANDS_MODEL, from hands/models.json: latest, a version, or stock MediaPipe), the same way.
    Its engine (quest_engine.py, HANDS_ENGINE) is Frametop's models or the wearer's own Quest 3 model.
    Its Smoother hands mode (hands/handsrate.py on the host, on by default) runs the side tracking cameras at 60 bright
    frames a second, controller frames kept, and has ft-hands track every frame. Its Runs on choice
    (hands/handsnpu.py on the host, HANDS_NPU) is the NPU, with the CPU where its service isn't,
    or the CPU only.
  - Bluetooth: paired devices, and re-applying the Bluetooth LE fixes after pairing.
  - A warning on every page when SteamVR won't load the ft_pointer driver (blocked after a
    crash, disabled, or SteamVR in safe mode) or hasn't loaded it (@ft_pointer doesn't answer
    while SteamVR runs): the cursor still moves, but no click lands. Checked at startup and
    every 30 minutes.
Rules go to ~/.config/frametop-input.json and pointer settings to
~/.config/frametop.conf; then the relay (and through it the helper) reloads.
Frametop Settings (settings/ft_settings.py) makes it, the first time one of its pages opens.
"""
import fnmatch
import functools
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import threading
import time

from PySide6.QtCore import Property, QObject, QSocketNotifier, Qt, QTimer, Signal, Slot

RULES_PATH = os.path.expanduser("~/.config/frametop-input.json")
CONF_PATH = os.path.expanduser("~/.config/frametop.conf")
RELAY = "\0frametop_relay"
HELPER = "\0ft_pointer_helper"
GAZED = "\0ft_gazed"
DRIVER = "\0ft_pointer"  # the ft_pointer driver's control socket, bound while SteamVR has it loaded
# SteamVR's settings; older installs keep them under Steam's config.
VRSETTINGS_PATHS = [os.path.expanduser("~/.config/openvr/config/steamvr.vrsettings"),
                    os.path.expanduser("~/.steam/steam/config/steamvr.vrsettings")]
REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GAZE_PROBE = os.path.join(REPO, "gaze", "probe", "ft-gazeprobe")
# Hand tracking's mode and the cutouts' margin (standard library only, so it imports here too).
sys.path.insert(0, os.path.join(REPO, "conf"))
import ft_conf  # noqa: E402  (frametop.conf's grammar, docs/config.md)
import ft_store  # noqa: E402  (Frametop's JSON files, read and written safely)
# GAZE_ACTIONS: gaze mode is a mouse and keyboard feature (docs/gaze-controllers.md).
# DEFAULT_KEY_BINDINGS: what a rules file without "key_bindings" gets, as the relay reads it.
from ft_input_actions import (  # noqa: E402  (the rules file's vocabulary)
    ACTION_LABELS,
    DEFAULT_KEY_BINDINGS,
    GAZE_ACTIONS,
    KEYS,
    MODIFIERS,
    keys_codes,
)
# This folder's own modules (pack/pyside-runtime.py loads this file by its path).
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import input_rules  # noqa: E402  (the rules file and frametop.conf)
from input_rules import read_json  # noqa: E402  (renames old actions as it reads)
NOT_SAVED = object()   # what Backend._edit_rules returns when the rules weren't saved
sys.path.insert(0, os.path.join(REPO, "hands"))
import handsmode  # noqa: E402
HANDSMODE = os.path.join(REPO, "hands", "handsmode.py")
import handsrate  # noqa: E402  (the 60 fps switch: the cameras' mode and ft-hands' rate)
HANDSRATE = os.path.join(REPO, "hands", "handsrate.py")
import handsnpu  # noqa: E402  (the NPU or CPU choice for the landmark model)
HANDSNPU = os.path.join(REPO, "hands", "handsnpu.py")
# The 60 fps switch stays busy this long after a switch: each one stops XRService, and SteamVR
# gives up on an XRService that stops more than five times in a minute.
RATE_COOLDOWN = 15.0
# The hand and eye model catalogs: versions, notes, benchmarks, downloads (standard library only).
sys.path.insert(0, os.path.join(REPO, "models"))
sys.path.insert(0, os.path.join(REPO, "commands"))
import ft_commands  # noqa: E402  (your commands: standard library only)
import input_commands  # noqa: E402  (the Commands page's logic)
import travel_mode  # noqa: E402  (SteamVR's travel mode, through vrcmd)
import remote_keys  # noqa: E402  (the Remote display keys page)
import hand_buttons  # noqa: E402  (the Hands page's Hand buttons: the hand controllers in games)
import tap_distances  # noqa: E402  (the Hands page's Finger taps: each finger's press and release distances)
import laser_floor  # noqa: E402  (the Hands page's Laser height limit)
import game_poses  # noqa: E402  (the Hands page's Hand pose per game and its game keys)
import device_tuning  # noqa: E402  (the Pointer page's speed and pad tuning per device)
import pinch_scroll  # noqa: E402  (the Hands page's pinch scroll: its direction and speed)
import camera_hands  # noqa: E402  (the Hands page's real-hand passthrough: the camera hands)
import camera_sync  # noqa: E402  (the Hands page's camera row: upper cameras in step, and the resync)
import quest_engine  # noqa: E402  (the Hands page's engine: Frametop's model or the wearer's Quest 3 model)
import desktop_layout  # noqa: E402  (the desktop's keyboard layout, in its kxkbrc)
import catalog as model_catalog  # noqa: E402
# How the pickers tag each entry: by status, and builtins by what they are.
MODEL_TAGS = {"recommended": "Recommended", "testing": "Testing", "older": "Older"}
MODEL_KIND_TAGS = {"stock": "Off the shelf", "valve": "Valve", "classic": "Built in", "custom": "Frametop"}
SCREENS = "\0ft_screens"
HANDVIEW = "\0ft_handview"
# Window drag (DEE-345): a modifier held with a mouse button moves or resizes a window from anywhere in
# it, on KWin's screens (session/window-drag.sh), floating windows and PC window panels (ft-screens,
# "windowdrag"). frametop.conf's keys, their defaults, and the words each takes.
WINDOW_DRAG_MODS = {"meta": "Super (Meta)", "alt": "Alt", "off": "Off"}
WINDOW_DRAG_ACTIONS = {"move": "Move", "resize": "Resize", "none": "Nothing"}
WINDOW_DRAG = {"mod": ("WINDOW_DRAG_MOD", "meta", WINDOW_DRAG_MODS),
               "left": ("WINDOW_DRAG_LEFT", "move", WINDOW_DRAG_ACTIONS),
               "right": ("WINDOW_DRAG_RIGHT", "resize", WINDOW_DRAG_ACTIONS),
               "middle": ("WINDOW_DRAG_MIDDLE", "none", WINDOW_DRAG_ACTIONS)}
WINDOW_DRAG_SCRIPT = os.path.join(REPO, "session", "window-drag.sh")
HANDS_MODES = {"frametop": "While the Frametop desktop is running",
               "always": "Always in SteamVR (including games and the dashboard)",
               "off": "Off"}
# The Hands page's input switches, each on its own (handsmode.METHODS): POINTER_HANDS with
# POINTER_GAZE_PINCH or POINTER_HAND_RAY for the pointer, HANDS_NEAR for ft-screens.
HAND_METHODS = {"gaze_clicks": "Hand clicks in gaze mode", "ray": "Hand ray with gaze off",
                "touch": "Direct touch"}
# Every hand interaction on Frametop's panels, each switched on and off on its own (Hands page): the
# frametop.conf key ft-screens reads at start, sent live too ("handsetting KEY 0|1"), its default, the
# value written for on, and the page's group, label and tooltip.
HAND_INTERACTIONS = [
    # (key, default on, value written for on, group, label, tooltip)
    ("HANDS_TOUCH_DOT", True, "1", "Tapping & scrolling", "Show fingertip target dot",
     "Displays a soft white dot on the screen where your finger is about to tap."),
    ("HANDS_TAP_LOCK", True, "1", "Tapping & scrolling", "Steady aim before tap",
     "Locks your tap position 1.5 cm before touching the screen so fingertip wobble doesn't miss small buttons."),
    ("HANDS_MOTION_PRESS", True, "1", "Tapping & scrolling", "Forgive short taps",
     "Counts a quick poke that stops just short of the screen surface as a click."),
    ("HANDS_LOCK_PUSH", True, "0.01", "Tapping & scrolling", "Push through to click",
     "Pushing your fingertip 1 cm past the screen surface clicks cleanly, even when moving slowly."),
    ("HANDS_PINCH_CLICK", True, "1", "Tapping & scrolling", "Pinch up close to click & drag",
     "Pinch directly on a nearby screen to click, or hold the pinch to drag."),
    ("HANDS_TWO_FINGER_SCROLL", True, "1", "Tapping & scrolling", "Two-finger scroll",
     "Touch a screen with your index and middle fingers together to swipe and scroll."),
    ("HANDS_GRAB_ROTATE", True, "1", "Moving & resizing screens", "Rotate screens with your wrist",
     "Tilts and rotates a grabbed screen naturally as you twist your wrist."),
    ("HANDS_CARD_PINCH", True, "1", "Moving & resizing screens", "Pinch screen edge like a card",
     "Pinch a screen's edge with your index and middle fingers together (or all your fingertips) to pick it up and move it."),
    ("HANDS_FIST_GRAB", True, "1", "Moving & resizing screens", "Fist grab & resize",
     "Make a fist on a screen to hold it, or use two fists to resize it."),
    ("HANDS_FIST_PAIR", True, "1", "Moving & resizing screens", "Two-fist quick resize",
     "Close both hands anywhere near a screen to start resizing immediately."),
    ("HANDS_FIST_RESIZE_ONLY", True, "1", "Moving & resizing screens", "Use fists for resizing only",
     "Prevents single fists from moving or rotating screens, keeping fists strictly for two-handed resizing."),
    ("HANDS_STRETCH_TURN", True, "1", "Moving & resizing screens", "Two-handed rotation",
     "Hold a screen with both hands to rotate it freely in any direction."),
    ("HANDS_RELEASE_FREEZE", True, "1", "Moving & resizing screens", "Prevent shift when releasing",
     "Freezes the screen as your fingers begin opening so it stays put when you let go."),
    ("HANDS_TRACK_GATE", True, "1", "Moving & resizing screens", "Smooth over tracking glitches",
     "Keeps a held screen steady if hand tracking briefly jumps or your hand leaves the cameras' view."),
    ("HANDS_GRAB_THAT", True, "1", "Screen gestures", "Pull distant screens closer (Grab that)",
     "Reach toward a far screen with an open hand, then close your fist and pull back to bring it within arm's reach."),
    ("HANDS_PUSH", True, "1", "Screen gestures", "Push screens away",
     "Push an open palm against a nearby screen to send it back to 3 m away."),
    ("HANDS_FLICK", True, "1", "Screen gestures", "Flick screens away",
     "Flick an open hand outward at a nearby screen to send it back to 3 m away."),
    ("HANDS_THROW", True, "1", "Screen gestures", "Throw screens",
     "Release a grabbed screen while moving your hand quickly to toss it outward."),
    ("HANDS_SWEEP", False, "1", "Screen gestures", "Side-sweep screen switcher (lazy susan)",
     "Sweep an open hand sideways (palm leading) to cycle to the next screen (same as Meta+Alt+Tab)."),
    ("SCREEN_FRONT_AWAY", False, "1", "Screen gestures", "Send brought screen back when looking away",
     "Automatically returns a screen brought forward once you look away. Off: keeps it in front until you move or switch it."),
    ("HANDS_SWEEP_BACK", False, "1", "Screen gestures", "Allow backhand sweep",
     "Lets you cycle screens back and forth with one hand using both palm-first and backhand sweeps."),
    ("SCREEN_SPIN_BRING", True, "1", "Screen gestures", "Bring switched screen right in front of you",
     "Pulls the next screen directly in front of you at reading size and focuses it for typing. Off: rotates all screens around you instead."),
    ("HANDS_PALM_MENU", True, "1", "Screen gestures", "Palm Quick Settings menu",
     "Hold your palm toward your face (away from screens) to open Quick Settings tiles you can tap with your other hand. "
     "A plain pinch with that hand opens the Steam menu."),
    ("HANDS_TARGET_GLOW", True, "1", "Visual feedback", "Highlight distant grab target",
     "Shows a soft white glow around the screen you're about to pull closer."),
    ("HANDS_EDGE_GLOW", True, "1", "Visual feedback", "Highlight grab edges & corners",
     "Lights up the edge or corner your hand can pinch to move or resize."),
    ("HANDS_PUSH_GLOW", False, "1", "Visual feedback", "Highlight pushable screen",
     "Shows a subtle glow on a nearby screen when your open palm is ready to push or flick it away."),
    ("POINTER_GAZE_TWO_HAND", True, "1", "Eye tracking + hands", "Two-hand precision drag",
     "With eye tracking on: pinch with one hand to fine-tune position, then pinch with your other hand to hold and drag."),
    ("POINTER_GAZE_RIGHT_DRAG", False, "1", "Eye tracking + hands", "Two-hand right-click drag",
     "With eye tracking on: tap with one hand, then pinch with the other within 1 second to right-click and drag."),
    ("POINTER_TYPING_HIDE", True, "1.5", "Eye tracking + hands", "Hide eye pointer while typing",
     "Temporarily hides the eye-tracking dot and laser for 1.5 s after each keypress."),
    ("POINTER_PINCH_MAX_SPEED", True, "1.0", "Eye tracking + hands", "Ignore pinches while hand is moving fast",
     "Prevents accidental clicks when waving or doing screen-sweep gestures."),
    ("POINTER_GAZE_SCROLL", True, "1", "Eye tracking + hands", "Three-finger pinch to scroll",
     "With eye tracking on: pinch thumb, index, and middle fingers together, then move your hand to scroll where you're looking."),
    ("POINTER_GAZE_CHORD", False, "1", "Eye tracking + hands", "Hold both mouse buttons with two hands",
     "With eye tracking on: pinching with both hands holds left and right mouse buttons together."),
    ("POINTER_RAY_BEAM", True, "1", "Hand pointer ray", "Show full laser beam",
     "Shows the full beam extending from your hand instead of just the cursor dot."),
    ("POINTER_RAY_READY", True, "6", "Hand pointer ray", "Show ray only when ready to pinch",
     "Only shows the hand ray once your thumb and index finger come within 6 cm of each other."),
    ("POINTER_RAY_FORWARD", False, "25", "Hand pointer ray", "Hide ray when hand is close to body",
     "Only shows the ray when your hand is held at least 25 cm in front of your face."),
    ("POINTER_RAY_FIST_CURL", True, "1.1", "Hand pointer ray", "Hide ray & block clicks in a fist",
     "Hides the ray and ignores clicks when your hand closes into a fist."),
    ("POINTER_PINCH_NO_RAY", False, "1", "Hand pointer ray", "Air-mouse pinch when ray is hidden",
     "Allows pinching without a visible ray to click and drag at the current pointer location."),
]
# Where the lazy susan brings a screen (SCREEN_SPIN_DISTANCE, m): the Hands page's slider under
# "Lazy susan brings screens to you", sent live to ft-screens ("spindistance M"). At least 0.9 m,
# behind frunner's search; a screen pushed or pulled in the slot keeps its own until the reset button.
SPIN_DISTANCE_DEFAULT, SPIN_DISTANCE_MIN, SPIN_DISTANCE_MAX, SPIN_DISTANCE_STEP = 1.0, 0.9, 3.0, 0.05
# How still the head must be for a side-sweep to count (HANDS_SWEEP_HEAD_TURN, deg/s; handinput.h
# Params::sweepHeadTurn): the Hands page's slider under the side-sweep switch, sent live to ft-screens
# ("handsetting HANDS_SWEEP_HEAD_TURN N"). Lower is stricter: a glance at another screen turns the head
# 100 deg/s or more.
SWEEP_HEAD_DEFAULT, SWEEP_HEAD_MIN, SWEEP_HEAD_MAX, SWEEP_HEAD_STEP = 40, 10, 120, 5
# How squarely the palm faces you for the palm menu to open, and how far it turns away before it closes
# (degrees; palmmenu.h Params::facing and facingLeave, with the same ranges): the Hands page's sliders
# under its switch, sent live to ft-screens ("handsetting KEY N"). Key, default, least, most.
PALM_ANGLES = {"show": ("HANDS_PALM_MENU_SHOW_DEG", 10, 5, 60),
               "hide": ("HANDS_PALM_MENU_HIDE_DEG", 32, 5, 75)}
# "Grab that"'s times (ms; grabthat.h Params::armMs and closeMs, within its ranges) and whether the palm
# has to turn over as it's pulled: the Hands page's rows under its switch, sent live to ft-screens
# ("handsetting KEY N"). Key, default, least, most.
GRAB_TIMES = {"hold": ("HANDS_GRAB_THAT_HOLD_MS", 200, 50, 2000),
              "pull": ("HANDS_GRAB_THAT_PULL_MS", 800, 200, 2000)}
GRAB_TIME_STEP = 50
GRAB_TURN = "HANDS_GRAB_THAT_TURN"
sys.path.insert(0, os.path.join(REPO, "voice"))
import voice_commands  # noqa: E402  Frametop Voice's commands and settings (standard library)
import voice_settings  # noqa: E402

VOICE_UNIT = "frametop-voice.service"
VOICE_SOCKET = f"/run/user/{os.getuid()}/frametop-voice/control.sock"  # ft-voiced's, owner-only
BTN_MISC = 0x100
# Header names that mark the start of a range, not a real key (BTN_MOUSE == BTN_LEFT).
RANGE_ALIASES = {"BTN_MISC", "BTN_MOUSE", "BTN_JOYSTICK", "BTN_GAMEPAD", "BTN_DIGI", "BTN_WHEEL",
                 "BTN_TRIGGER_HAPPY", "KEY_MIN_INTERESTING", "KEY_MAX", "KEY_CNT", "BTN_A", "BTN_B", "BTN_X", "BTN_Y"}
DEFAULT_BUTTONS = {0x110: "left", 0x111: "right", 0x112: "middle", 0x113: "back", 0x114: "back"}
# When Frametop's keyboard opens ("vr_keyboard" in the rules; the relay's
# VR_KEYBOARD_MODES). "no_keyboard" is the default.
VR_KEYBOARD_MODES = {
    "always": "Automatically whenever a text box is selected",
    "no_keyboard": "Automatically, unless you're using a real mouse and keyboard",
    "button": "Only when opened with a shortcut or button",
    "never": "Never",
}
# "combo" splits a device by node (the relay's node_role): a keyboard's touchpad is the pointer, its
# keys a keyboard's. The Devices page offers it only for devices with a mouse and a keyboard node, and
# 3D pointer only for devices with a mouse node. "passthrough" is the relay's (and the saved file's)
# name for the Keyboard role: it once was "Pass through" here, which said nothing about shortcuts.
# "passthrough_swap" is the Settings' alone: Keyboard, with "swap_alt_meta" in the device's rule, so
# the relay swaps its Alt and Meta keys in the keyboard's keymap (input-relay.py, ALT_META_SWAP).
ROLE_LABELS = {"pointer": "3D pointer", "passthrough": "Keyboard", "passthrough_swap": "Keyboard alt/meta swap",
               "combo": "Keyboard + 3D pointer", "ignore": "Ignore"}
ROLE_HINTS = {
    "pointer": "A mouse that steers Frametop's VR pointer. Its buttons click, and the Buttons page can map them.",
    "passthrough": "A keyboard: it types wherever the typing goes (the Frametop desktop, Steam or a game), and "
                   "Frametop's shortcuts work on it (Meta+Space opens frunner; the Keyboard page lists them).",
    "passthrough_swap": "Keyboard, with its Alt and Meta keys swapped back. Some Bluetooth keyboards swap them "
                        "when connected: select this if Super/Meta shortcuts (Meta+Space for frunner) don't work on "
                        "the Meta key.",
    "combo": "A keyboard with a built-in touchpad: its keys work as Keyboard does, and the touchpad steers the "
             "VR pointer.",
    "ignore": "Frametop leaves it alone: no shortcuts, no VR pointer. Steam and games still read it directly, "
              "but it doesn't type on the Frametop desktop.",
}
# Frame controller buttons the pointer helper can read (pointer/helper/mappedbuttons.h). The
# system button stays SteamVR's.
CONTROLLER_BUTTONS = {
    "left/view": "Left View", "left/dpad_up": "Left D-pad up", "left/dpad_down": "Left D-pad down",
    "left/dpad_left": "Left D-pad left", "left/dpad_right": "Left D-pad right", "left/bumper": "Left bumper",
    "left/trigger": "Left trigger", "left/grip": "Left grip", "left/thumbstick": "Left stick click",
    "right/menu": "Right Menu", "right/a": "Right A", "right/b": "Right B", "right/x": "Right X", "right/y": "Right Y",
    "right/bumper": "Right bumper", "right/trigger": "Right trigger", "right/grip": "Right grip",
    "right/thumbstick": "Right stick click",
}
# Pausing for VR games (input/game_pause.py): the gesture a rules file without "pause_gesture" gets,
# both thumbsticks clicked together twice, and what can happen to the desktop.
DEFAULT_PAUSE_GESTURE = {"buttons": ["left/thumbstick", "right/thumbstick"], "presses": 2}
PAUSE_DESKTOP_MODES = {"hide": "Hide and throttle desktop (keeps open windows)",
                       "close": "Close desktop completely (restarts when you resume)"}
PC_GAMES_MODES = {"hide": "Pause and hide Frametop (same as standalone VR games)",
                  "visible": "Keep Frametop visible over PC games"}
PAUSE_REASONS = {"game": "a VR game started", "gesture": "controller gesture", "command": "ft-pause",
                 "settings": "from here"}
# Dictation's controller buttons are on the Voice page: read from SteamVR's web socket, they stay
# the games' too (a Controllers mapping would take them).
VOICE_ACTIONS = voice_settings.DICTATION_ACTIONS
CONTROLLER_ACTIONS = [a for a in ACTION_LABELS if a not in ("key", "none") + GAZE_ACTIONS + VOICE_ACTIONS]
# Key combinations take any action but key and none; the keyboard clicks only work there.
SHORTCUT_ACTIONS = [a for a in ACTION_LABELS if a not in ("key", "none")]
KEYBOARD_ONLY = ("gaze_left", "gaze_right")
# Profiles (docs/profiles.md): "profile:NAME" opens one (the relay runs ft-layout use NAME).
LAYOUT_PATH = os.path.expanduser("~/.config/frametop-layout.json")
PROFILE = "profile:"
# "command:CMD": the relay runs CMD with sh -c (key combinations only, here).
COMMAND = "command:"
# "run:NAME": the relay runs your command NAME (the Commands page; buttons, controllers and key
# combinations alike).
RUN = input_commands.RUN
# "keys:125+32" (ft_input_actions' KEYS): the relay taps that key combination where typing goes
# (Meta+D here; evdev codes as in key_bindings). Set in the rules file by hand for now; the
# Remote display keys page writes its own. ft_input_actions' keys_codes has the limits.
# ft-cmd on the host: the relay links it there at its start (ft_commands.refresh), and this app
# runs in a container, where the checkout's path may not be the host's.
HOST_FT_CMD = ft_commands.CLI_LINK


def run_actions():
    """One action per saved command."""
    return [RUN + c["name"] for c in ft_commands.load()]


def profile_actions():
    """One action per profile (named layout), for buttons, controllers, and key combinations."""
    names = sorted(read_json(LAYOUT_PATH).get("layouts", {}), key=str.casefold)
    return [PROFILE + n for n in names]


def action_label(a):
    if a.startswith(PROFILE):
        return f"Open profile {a[len(PROFILE):]}"
    if a.startswith(COMMAND):
        return f"Run: {a[len(COMMAND):]}"
    if a.startswith(RUN):
        return f"Run command {a[len(RUN):]}"
    if is_keys(a):
        return "Press " + keys_name(int(c) for c in a[len(KEYS):].split("+"))
    return ACTION_LABELS.get(a, a)


def is_profile(a):
    return a.startswith(PROFILE) and len(a) > len(PROFILE)


def is_command(a):
    return a.startswith(COMMAND) and bool(a[len(COMMAND):].strip())


def is_run(a):
    return a.startswith(RUN) and len(a) > len(RUN)


def is_keys(a):
    """A "keys:" action the relay takes."""
    return keys_codes(a) is not None


def mapped_keys(rules):
    """The "keys:" actions the rules have, for the pages' action lists (they're set by hand)."""
    tables = [rules.get("controller_buttons"), rules.get("key_bindings")] + list((rules.get("buttons") or {}).values())
    return sorted({a for t in tables if isinstance(t, dict) for a in t.values() if isinstance(a, str) and is_keys(a)})


def mappable(a):
    """An action a controller button can have."""
    return a in CONTROLLER_ACTIONS or is_profile(a) or is_run(a) or is_keys(a)


def shortcut_mappable(a):
    """An action a key combination can have: the gaze ones and commands too."""
    return a in SHORTCUT_ACTIONS or is_profile(a) or is_command(a) or is_run(a) or is_keys(a)
# Gaze mode settings (pointer helper), like POINTER_SETTINGS.
GAZE_SETTINGS = [
    ("POINTER_GAZE_RETAKE", "Look-away hand-back angle", 5, 1, 45, 0.5, "°"),
    ("POINTER_GAZE_NUDGE_MAX", "Max auto-calibration angle", 55, 1, 110, 1, "°"),
    ("POINTER_GAZE_HOLD", "Hold time to start drag", 0.5, 0.1, 2.0, 0.05, "s"),
    ("POINTER_GAZE_SHOW", "Show dot after moving", 1.0, 0.0, 5.0, 0.1, "s"),
    # with hand tracking (POINTER_HANDS): how far a held pinch moves before it nudges, and how fast
    ("POINTER_GAZE_PINCH_DEADZONE", "Pinch fine-tune deadzone", 4.0, 1.0, 10.0, 0.5, "°"),
    ("POINTER_GAZE_PINCH_GAIN", "Pinch fine-tune speed", 0.3, 0.1, 1.0, 0.05, "×"),
]
# In gaze mode, what the mouse's left button does (POINTER_GAZE_MOUSE).
GAZE_MOUSE = {"precision": "Precision mode: hold to fine-tune with mouse, release to click",
              "direct": "Instant click: click immediately where the pointer is"}
# Key combinations ("key_bindings" in the rules): modifiers, either side folded into the left code
# (ft_input_actions' MODIFIERS).
MODIFIER_NAMES = {29: "Ctrl", 42: "Shift", 56: "Alt", 125: "Meta"}
# A tap of a right-hand modifier is bound by its own code: that key alone (the relay's modifier_tap).
RIGHT_MODIFIER_NAMES = {97: "Right Ctrl", 54: "Right Shift", 100: "Right Alt", 126: "Right Meta"}


def voice_installed():
    return os.path.exists(os.path.expanduser(f"~/.config/systemd/user/{VOICE_UNIT}"))


def key_bindings(rules):
    """The rules' key combinations, or the defaults if it has none of its own (an empty list
    counts as its own): with Frametop Voice installed, a Right Ctrl tap dictates too."""
    bound = rules.get("key_bindings")
    if isinstance(bound, dict):
        return dict(bound)
    return {**DEFAULT_KEY_BINDINGS, **(voice_settings.VOICE_KEY_BINDINGS if voice_installed() else {})}
# The gaze service's settings (gaze/ft-gazed): whose eye tracking, and the eye bias. GAZE_TRACKER
# can also be auto (the default): ours when it's installed, else SteamVR's.
GAZE_TRACKERS = {"steam": "SteamVR's eye tracker", "own": "our own eye tracker"}
# Our tracker's frame grabber (gaze/tracker/install.sh), on the host: this runs in the dev
# container, which has the host's /etc under /run/host.
EYEGRAB = ("/etc/frametop/ft-eyegrab", "/run/host/etc/frametop/ft-eyegrab")
GAZE_EYES = {"auto": "auto", "left": "left eye", "right": "right eye"}
# One-eyed mode (GAZE_ONE_EYE, gaze/oneeye.py): the gaze is one eye's alone.
GAZE_ONE_EYES = {"off": "off (both eyes)", "left": "your left eye only", "right": "your right eye only"}
# Pointer settings: key, label, default, min, max, step, unit, group, help. The Pointer page
# shows the "basic" group, the "follow" group while head follow is on, and "fine" on request.
POINTER_SETTINGS = [
    ("POINTER_SENSITIVITY", "Pointer speed", 0.03, 0.005, 0.12, 0.001, "°/step", "basic",
     "How quickly the 3D pointer moves when you move your mouse. Speed per device, below, makes one device faster or slower."),
    ("POINTER_CURSOR_DEG", "Dot size", 0.4, 0.1, 2.0, 0.05, "°", "basic",
     "Size of the floating cursor dot when pointing into empty space."),
    ("POINTER_DISTANCE", "Default dot distance", 1.5, 0.5, 4.0, 0.1, "m", "basic",
     "How far away the cursor dot floats when not aiming at a screen."),
    ("POINTER_LEASH_DEG", "Free look angle", 10, 0, 60, 1, "°", "follow",
     "How far you can turn your head before the pointer starts following. Set to 0° to lock it to your view."),
    ("POINTER_LEASH_DELAY", "Follow delay", 0.2, 0.0, 1.0, 0.05, "s", "follow",
     "How long you must look past the free look angle before the pointer follows, so quick glances don't move it."),
    ("POINTER_LEASH_RETURN", "Catch-up speed", 0.2, 0.05, 2.0, 0.05, "s", "follow",
     "How smoothly and quickly the pointer catches up once it starts following."),
    ("POINTER_FOLLOW_REACH", "Mouse reach", 70, 20, 85, 1, "°", "follow",
     "Maximum distance from the center of your view that the mouse can move the pointer."),
    ("POINTER_WAKE_COUNTS", "Mouse wake sensitivity", 40, 5, 200, 5, "steps", "fine",
     "How much mouse movement is needed to take the 3D pointer when it's off, or a controller, a hand or your gaze has it. Increase if desk bumps wake it accidentally."),
    ("POINTER_IDLE", "Hand back to controllers after", 30, 5, 120, 5, "s", "fine",
     "Seconds of mouse inactivity before VR controllers automatically regain the laser."),
    ("POINTER_CONTROLLER_PICKUP", "Controller pickup threshold", 1.0, 0.5, 5.0, 0.1, "×", "fine",
     "How much a controller must move to take the laser back from the mouse. Increase if resting controllers steal focus."),
    ("POINTER_ORIGIN_FRACTION", "SteamVR cursor size", 0.95, 0.5, 0.98, 0.01, "", "fine",
     "Higher values shrink SteamVR's blue overlay dot for cleaner aiming."),
    ("POINTER_ORIGIN_MARGIN", "Small-control clearance", 0.15, 0.03, 0.5, 0.01, "m", "fine",
     "Keeps the virtual laser origin far enough back so small floating buttons remain easy to click."),
    ("POINTER_SCENE_RADIUS", "Dashboard control reach", 0.5, 0.1, 1.5, 0.05, "m", "fine",
     "How close the pointer needs to be to interact with SteamVR's dock and window buttons."),
    ("POINTER_EDGE_REACH", "Screen edge reach", 0.3, 0.0, 1.0, 0.05, "m", "fine",
     "How far past a screen's edge the pointer stays at screen depth so grab bars and resize corners stay easy to hit."),
]
# Overlay keys (shell patterns) the pointer passes through, comma-separated.
IGNORE_KEY = "POINTER_IGNORE"


def overlay_app(key):
    """The app an overlay key belongs to, by the vendor.app.overlay convention."""
    return ".".join(key.split(".")[:2])


@functools.cache
def key_names():
    """code_names(), read once."""
    return code_names()


def keys_name(codes):
    """Key codes as a combination's name: Meta+Shift+F."""
    names = key_names()
    return "+".join(MODIFIER_NAMES.get(c) or names.get(c, f"code {c}").removeprefix("KEY_").title() for c in codes)


def code_names():
    """evdev key/button code -> name, from the kernel header (first name wins, BTN_ for buttons)."""
    names = {}
    try:
        with open("/usr/include/linux/input-event-codes.h") as f:
            for m in re.finditer(r"#define\s+((?:KEY|BTN)_\w+)\s+(0x[0-9a-fA-F]+|\d+)", f.read()):
                code = int(m.group(2), 0)
                name = m.group(1)
                if name in RANGE_ALIASES:
                    continue
                if code not in names or (code >= BTN_MISC and name.startswith("BTN_") and not names[code].startswith("BTN_")):
                    names[code] = name
    except OSError:
        pass
    return names


def read_conf():
    return ft_conf.read(CONF_PATH)


def write_conf_value(key, value):
    """Set KEY=value in frametop.conf, keeping comments and the rest (ft_conf.set_value)."""
    ft_conf.set_value(key, value, CONF_PATH)


def host(*cmd, timeout=20):
    """Run a command on the SteamOS host (we live in the dev container), on the host's user
    bus. The app itself has the bus of the session it was opened from (settings/ft-settings),
    in the Frametop desktop a private one from dbus-run-session; distrobox-host-exec run on
    that one leaves `systemctl --user` on the host without its user manager ("Failed to
    connect to user scope bus via local transport")."""
    runner = ["distrobox-host-exec"] if shutil.which("distrobox-host-exec") else []
    env = dict(os.environ, DBUS_SESSION_BUS_ADDRESS=f"unix:path=/run/user/{os.getuid()}/bus")
    try:
        return subprocess.run(runner + list(cmd), capture_output=True, text=True, timeout=timeout, env=env)
    except (OSError, subprocess.TimeoutExpired) as e:
        return subprocess.CompletedProcess(cmd, 1, "", str(e))


def driver_block():
    """Why SteamVR won't load the ft_pointer driver: "blocked" (safe mode blocked it after a
    crash), "disabled" (turned off in Manage Add-Ons), "safemode" (SteamVR in safe mode, every
    add-on off) or "" (nothing stops it). SteamVR reads these at startup."""
    for path in VRSETTINGS_PATHS:
        if os.path.exists(path):
            settings = read_json(path)
            break
    else:
        return ""
    section = lambda name: settings.get(name) if isinstance(settings.get(name), dict) else {}
    if not isinstance(settings, dict):
        return ""
    driver = section("driver_ft_pointer")
    if driver.get("blocked_by_safe_mode") is True:
        return "blocked"
    if driver.get("enable") is False:
        return "disabled"
    if section("steamvr").get("enableSafeMode") is True:
        return "safemode"
    return ""


class Backend(QObject):
    devicesChanged = Signal()
    mappingsChanged = Signal()
    pointerChanged = Signal()
    bluetoothChanged = Signal()
    controllersChanged = Signal()
    gazeChanged = Signal()
    driverChanged = Signal()
    panelsChanged = Signal()
    pauseChanged = Signal()
    handsChanged = Signal()
    spinChanged = Signal()  # (its own: handsChanged rebuilds the switches every 5 s, mid-drag too)
    pinchScrollSpeedChanged = Signal()
    windowDragChanged = Signal()
    voiceChanged = Signal()
    activity = Signal(str)  # device id
    captured = Signal(int, str)  # code, name
    capturedController = Signal(str, str)  # button, label
    shortcutCaptureChanged = Signal()
    modelsChanged = Signal()
    commandsChanged = Signal()
    commandAdded = Signal(bool, str)  # startAddCommand's: saved, why not ("" when saved)
    _bluetoothRead = Signal(object)  # refreshBluetooth's devices, from its thread
    travelChanged = Signal()
    desktopLayoutChanged = Signal()
    _travelRead = Signal(object, str)  # travel mode: on, off or None (unknown), and why it's unknown
    message = Signal(str, bool)  # text, is error

    def __init__(self):
        super().__init__()
        self._names = key_names()
        self._nodes = []
        self._pointer_mode = False
        self._capture_id = ""
        self._bluetooth = []
        self._bluetooth_busy = False   # a read or the fixes running (bluetoothctl, pkexec: not on the UI thread)
        self._bluetoothRead.connect(self._bluetooth_read, Qt.QueuedConnection)
        self._travel = None  # SteamVR's travel mode: None until read, or when it can't be
        self._travel_note = ""
        self._travel_busy = False  # vrcmd running (on the host: not on the UI thread)
        self._travel_want = None  # the switch's new state while it's being set, so it doesn't snap back
        self._travelRead.connect(self._travel_read, Qt.QueuedConnection)
        self._adding = False
        self._xkb = None  # xkeyboard-config's layouts (desktop_layout.read_rules), read once
        self._kxkbrc_stamp = desktop_layout.stamp()  # the desktop's kxkbrc as the Keyboard page shows it
        self._relay_ok = False
        self._capture_vr = False
        self._capture_combo = ""  # the action a key combination is being captured for
        self._capture_then = None  # what gets the key combination being captured (capture_combo)
        self._capture_dropped = None  # told when another capture takes its place
        self._remote_keys = remote_keys.RemoteKeys(
            rules=lambda: read_json(RULES_PATH), edit=self._edit_rules, not_saved=NOT_SAVED,
            capture=self.capture_combo, cancel=self.cancel_combo_capture, bindings=key_bindings,
            name=self.comboName, label=action_label, sendable=lambda combo: is_keys(KEYS + combo),
            say=self.message.emit, parent=self)
        self._quest_engine = quest_engine.QuestEngine(
            read_conf=read_conf, write_conf=write_conf_value, restart=self._restart_hands,
            say=self.message.emit, move_npu=lambda engine, path: quest_engine.move_npu(engine, path, host),
            parent=self)
        self.mappingsChanged.connect(self._remote_keys.refresh)
        self._game_poses = game_poses.GamePoses(
            read_conf=read_conf, rules=lambda: read_json(RULES_PATH), edit=self._edit_rules, not_saved=NOT_SAVED,
            bindings=key_bindings, capture=self.capture_combo, cancel=self.cancel_combo_capture,
            name=self.comboName, say=self.message.emit, parent=self)
        self.mappingsChanged.connect(self._game_poses.keysChanged)
        self._combo_mods = set()
        self._combo_tap = None  # a modifier pressed alone, nothing since: released, it's a tap
        self._combo_tap_code = None  # that modifier's key as it is (Right Ctrl: 97)
        self._voice = {}  # ft-voiced's status, {} when it isn't running
        self._voice_enabled = False  # its service starts at login (systemctl, refreshVoice)
        self._model_fetching = ""  # the whisper model voice/models.sh is downloading
        self._vr = {}  # the helper's vrstatus, {} when it doesn't answer
        self._vr_at = 0.0
        self._gaze = {}  # ft-gazed's status, {} when it isn't running
        self._gaze_prev = None  # the status before, for rates
        self._gaze_at = 0.0
        self._gaze_mode = None  # the helper's gaze mode: True, False, None (no answer)
        self._check_asked = 0.0  # when quickcal or calibrate went to the gaze service (its errors)
        self._driver_block = ""  # set by _check_driver
        self._panels = None  # SteamVR's overlays, from the helper; None until it answers
        self._pause = {}  # the relay's pause state ("pause ?"), {} when it doesn't answer
        self._pause_at = 0.0
        self._hands = {}  # handsmode.py's status, {} until it answers
        self._hands_lock = threading.Lock()  # one handsmode.py at a time
        self._rate_want = None  # the 60 fps switch's new state while handsrate.py sets it
        self._rate_busy = False  # from a switch until RATE_COOLDOWN after it
        self._npu_want = None  # the NPU or CPU choice while handsnpu.py sets it
        self._hands_refreshing = False
        self._model_busy = {"hands": "", "eyes": ""}  # what a model download is doing, per kind
        self._model_views = {}
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
        self.sock.bind("")  # autobind an abstract address the relay can reply to
        self.sock.setblocking(False)
        self.notifier = QSocketNotifier(self.sock.fileno(), QSocketNotifier.Read)
        self.notifier.activated.connect(self._read)
        self.poll = QTimer(interval=2000, timeout=self._refresh)
        self.poll.start()
        self.rewatch = QTimer(interval=50000, timeout=lambda: self._send("watch 60"))
        self.rewatch.start()
        self.reload_timer = QTimer(singleShot=True, interval=400, timeout=lambda: self._send("reload"))
        self._hand_buttons = hand_buttons.HandButtons(
            read_conf=read_conf, write_conf=write_conf_value, reload=self.reload_timer.start,
            say=self.message.emit, parent=self)
        self._finger_taps = tap_distances.TapDistances(
            read_conf=read_conf, write_conf=write_conf_value, say=self.message.emit, parent=self)
        self.floor_timer = QTimer(singleShot=True, interval=200, timeout=lambda: self._send("reload", HELPER))
        self._laser_floor = laser_floor.LaserFloor(
            read_conf=read_conf, write_conf=write_conf_value, reload=self.floor_timer.start, parent=self)
        self._camera_hands = camera_hands.CameraHands(
            read_conf=read_conf, write_conf=write_conf_value, send_view=lambda text: self._send(text, HANDVIEW),
            send_screens=lambda text: self._send(text, SCREENS), parent=self)
        self._device_tuning = device_tuning.DeviceTuning(
            devices=lambda: self.devices, read_rules=lambda: read_json(RULES_PATH), edit_rules=self._edit_rules,
            parent=self)
        self.devicesChanged.connect(self._device_tuning.changed)
        self._camera_sync = camera_sync.CameraSync(
            host=lambda *cmd, timeout=20: host(*cmd, timeout=timeout), say=self.message.emit, parent=self)
        # The driver only changes with a SteamVR restart, so a rare check is enough. The first one
        # waits a moment for the helper's vrstatus answer, which tells us SteamVR is up.
        self.driver_timer = QTimer(interval=30 * 60 * 1000, timeout=self._check_driver)
        self.driver_timer.start()
        QTimer.singleShot(3000, self._check_driver)
        self._refresh()
        self._send("watch 60")
        self.refreshBluetooth()

    # --- relay socket ---
    def _send(self, text, to=RELAY):
        try:
            self.sock.sendto(text.encode(), to)
            return True
        except OSError:
            if to == RELAY and self._relay_ok:
                self._relay_ok = False
                self.devicesChanged.emit()
            return False

    def _refresh(self):
        self._send("devices")
        self._check_desktop_layout()
        self._send("pause ?")
        self._send("vrstatus", HELPER)
        self._send("gaze ?", HELPER)
        self._laser_floor.refresh()  # (the laser_floor_toggle action writes it too)
        if not self._send("status", GAZED) and self._gaze:
            self._gaze, self._gaze_prev = {}, None
            self.gazeChanged.emit()
        now = time.monotonic()
        # No answer for a while: that side isn't running (any more).
        if self._vr and now - self._vr_at > 5:
            self._vr = {}
            self.controllersChanged.emit()
        if self._gaze_mode is not None and now - self._gaze_at > 5:
            self._gaze_mode = None
            self.gazeChanged.emit()
        if self._pause and now - self._pause_at > 5:
            self._pause = {}
            self.pauseChanged.emit()
        voice = self._voice_status() if voice_installed() else {}
        if voice != self._voice:
            self._voice = voice
            self.voiceChanged.emit()

    def _check_driver(self):
        block = driver_block()
        if not block and self._vr and not self._send("ping", DRIVER):
            block = "unloaded"  # SteamVR runs (the helper answers) without the driver
        if block != self._driver_block:
            self._driver_block = block
            self.driverChanged.emit()

    def _read(self):
        while True:
            try:
                data = self.sock.recv(65536)
            except BlockingIOError:
                return
            text = data.decode(errors="replace")
            if text.startswith("error ") and self._check_asked and time.monotonic() - self._check_asked < 3:
                self._check_asked = 0.0  # the gaze service's answer to quickcal or calibrate
                self.message.emit("Gaze check: " + text[6:], True)
                continue
            if text in ("ok on", "ok off"):  # the helper's answer to "gaze ?" (from an unbound socket)
                self._gaze_mode = text == "ok on"
                self._gaze_at = time.monotonic()
                self.gazeChanged.emit()
                continue
            try:
                msg = json.loads(data)
            except ValueError:
                continue
            if isinstance(msg, dict) and "samples" in msg and "t" not in msg:  # ft-gazed's status
                self._gaze_status(msg)
                continue
            if not isinstance(msg, dict):
                continue
            t = msg.get("t")
            if t == "devices":
                self._nodes = msg.get("nodes", [])
                self._pointer_mode = bool(msg.get("pointer_mode"))
                was_ok, self._relay_ok = self._relay_ok, True
                if not was_ok:
                    self.pauseChanged.emit()  # (pauseStatus' "old")
                self.devicesChanged.emit()
            elif t == "overlays":
                panels = [o for o in msg.get("list", []) if isinstance(o, dict) and isinstance(o.get("key"), str)]
                if panels != self._panels:
                    self._panels = panels
                    self.panelsChanged.emit()
            elif t == "pause":
                self._pause_at = time.monotonic()
                if msg != self._pause:
                    self._pause = msg
                    self.pauseChanged.emit()
            elif t == "vrstatus":
                self._vr = msg
                self._vr_at = time.monotonic()
                self.controllersChanged.emit()
            elif t == "event" and msg.get("type") == "vr":
                self.activity.emit(msg["id"])
                if self._capture_vr and msg["value"] == 1 and msg["code"] in CONTROLLER_BUTTONS:
                    self._capture_vr = False
                    self._send("vrcapture 0")
                    self.capturedController.emit(msg["code"], CONTROLLER_BUTTONS[msg["code"]])
            elif t == "event" and self._capture_then and msg.get("type") == "key":
                self.activity.emit(msg["id"])
                code, value = int(msg["code"]), msg["value"]
                if code in MODIFIERS:
                    mod = MODIFIERS[code]
                    if value == 1:
                        self._combo_tap = None if self._combo_mods else mod
                        self._combo_tap_code = code
                    (self._combo_mods.add if value else self._combo_mods.discard)(mod)
                    if value == 0 and self._combo_tap == mod:
                        # The relay's modifier tap: a right-hand key by its own code, that key alone.
                        tapped = self._combo_tap_code
                        self._end_shortcut_capture(str(tapped if tapped in RIGHT_MODIFIER_NAMES else mod))
                elif value == 1 and code < BTN_MISC:
                    self._end_shortcut_capture("+".join(str(c) for c in sorted(self._combo_mods) + [code]))
                elif value == 1:
                    self._combo_tap = None  # a mouse button: no tap
            elif t == "event":
                self.activity.emit(msg["id"])
                # Not a Keyboard + 3D pointer device's keys: its keyboard node passes through, so
                # its button map never sees them.
                if (self._capture_id and msg["id"] == self._capture_id and msg["type"] == "key"
                        and msg["value"] == 1 and msg.get("role") != "passthrough"):
                    code = int(msg["code"])
                    self._capture_id = ""
                    self.captured.emit(code, self.codeName(code))

    # --- SteamVR driver ---
    @Property(str, notify=driverChanged)
    def driverBlock(self):
        """driver_block(), or "unloaded": SteamVR runs without the driver (unblocked since it
        started, or not installed)."""
        return self._driver_block

    # --- devices ---
    @Property(bool, notify=devicesChanged)
    def relayRunning(self):
        return self._relay_ok

    @Property(bool, notify=devicesChanged)
    def pointerMode(self):
        return self._pointer_mode

    @Property("QVariantList", notify=devicesChanged)
    def devices(self):
        """Connected devices, plus devices with saved rules or bindings that aren't connected
        (a sleeping Bluetooth mouse), so their bindings can still be edited and removed."""
        all_rules = read_json(RULES_PATH)
        rules = all_rules.get("devices", {})
        bindings = all_rules.get("buttons", {})
        grouped, node_roles = {}, {}
        for n in self._nodes:
            node_roles.setdefault(n["id"], set()).add(n["role"])
            d = grouped.setdefault(n["id"], {"id": n["id"], "name": n["name"], "bus": n["bus"], "kinds": [],
                                             "nodes": [], "role": n["role"], "grabbed": False,
                                             "uinput": n.get("uinput", False)})
            d["nodes"].append(n["path"])
            d["kinds"] = sorted(set(d["kinds"]) | set(n["kinds"]))
            d["grabbed"] = d["grabbed"] or n["grabbed"]
            d["pads"] = d.get("pads", False) or bool(n.get("pads"))  # a Steam Controller (the relay's says)
            if "mouse" in n["kinds"]:
                d["name"] = n["name"].replace(" Mouse", "")  # the Z3's nodes are "Z3 Mouse"/"Z3 Keyboard"
        for d in grouped.values():
            d["connected"] = True
            if rules.get(d["id"], {}).get("role") == "combo" or {"pointer", "passthrough"} <= node_roles[d["id"]]:
                d["role"] = "combo"  # saved, or the relay's default for a keyboard with a mouse node
        for device_id in set(rules) | {i for i, b in bindings.items() if b}:
            if device_id in grouped:
                continue
            rule = rules.get(device_id, {})
            # Not connected: the relay's default for a device we have bindings for is "pointer".
            grouped[device_id] = {"id": device_id, "name": rule.get("name", device_id), "bus": "",
                                  "kinds": [], "nodes": [], "role": rule.get("role", "pointer"),
                                  "grabbed": False, "connected": False}
        for d in grouped.values():
            d["explicit"] = d["id"] in rules and "role" in rules[d["id"]]
            d["roleLabel"] = ROLE_LABELS.get(d["role"], d["role"])
            rule = rules.get(d["id"])
            if d["role"] == "passthrough" and isinstance(rule, dict) and rule.get("swap_alt_meta") is True:
                d["role"] = "passthrough_swap"
        return sorted(grouped.values(), key=lambda d: (not d["connected"], d["role"] != "pointer", d["name"].lower()))

    @Property("QVariantList", constant=True)
    def roles(self):
        return [{"value": k, "text": v, "hint": ROLE_HINTS[k]} for k, v in ROLE_LABELS.items()]

    @Slot(str, str, str)
    def setRole(self, device_id, role, name):
        def change(rules):
            rule = rules.setdefault("devices", {}).get(device_id)
            rule = {**(rule if isinstance(rule, dict) else {}), "role": role, "name": name}
            rule.pop("swap_alt_meta", None)
            if role == "passthrough_swap":
                rule.update(role="passthrough", swap_alt_meta=True)
            rules["devices"][device_id] = rule
        if self._edit_rules(change) is NOT_SAVED:
            return
        self.message.emit(f"{name}: {ROLE_LABELS.get(role, role)}", False)

    @Slot(str)
    def resetRole(self, device_id):
        def change(rules):
            rule = rules.get("devices", {}).get(device_id, {})
            if isinstance(rule, dict):
                rule.pop("role", None)
                rule.pop("swap_alt_meta", None)  # (Keyboard alt/meta swap is a role here)
        self._edit_rules(change)

    @Slot(str)
    def forgetDevice(self, device_id):
        """Drop everything saved for a device: role, name, and bindings."""
        def change(rules):
            rules.get("buttons", {}).pop(device_id, None)
            return rules.get("devices", {}).pop(device_id, {}).get("name", device_id)
        name = self._edit_rules(change)
        if name is NOT_SAVED:
            return
        self.message.emit(f"Forgot {name}", False)

    def _remember_name(self, rules, device_id):
        """Keep the device's name with its rules, so it can be listed while disconnected."""
        entry = rules.setdefault("devices", {}).setdefault(device_id, {})
        if "name" not in entry:
            for d in self.devices:
                if d["id"] == device_id:
                    entry["name"] = d["name"]

    def _edit_rules(self, change):
        """Change the rules file: input_rules.edit_rules, which reads, calls change(rules) and
        writes under the file's lock. Returns what change returned (input_rules.UNCHANGED: not
        written), or NOT_SAVED, said in the window, when the file there doesn't read (it's kept,
        with a copy) or another program keeps it locked."""
        try:
            result = input_rules.edit_rules(RULES_PATH, change)
        except (OSError, ft_store.StoreError) as e:
            self.message.emit(f"Not saved: {e}", True)
            return NOT_SAVED
        if result is not input_rules.UNCHANGED:
            self._send("reload")
            QTimer.singleShot(300, self._refresh)
            self.mappingsChanged.emit()
            self.devicesChanged.emit()
        return result

    # --- buttons ---
    @Slot(int, result=str)
    def codeName(self, code):
        return self._names.get(code, f"code {code}")

    @Property("QVariantList", notify=commandsChanged)
    def actions(self):
        return [{"value": k, "text": v} for k, v in ACTION_LABELS.items() if k not in KEYBOARD_ONLY] + \
            [{"value": a, "text": action_label(a)} for a in profile_actions() + run_actions()
             + mapped_keys(read_json(RULES_PATH))]

    @Slot(str, result="QVariantList")
    def mappings(self, device_id):
        custom = read_json(RULES_PATH).get("buttons", {}).get(device_id, {})
        rows = {}
        for code, action in DEFAULT_BUTTONS.items():
            rows[code] = {"code": code, "action": action, "custom": False}
        for code, action in custom.items():
            rows[int(code)] = {"code": int(code), "action": action, "custom": True}
        out = []
        for code in sorted(rows):
            r = rows[code]
            r["isDefault"] = code in DEFAULT_BUTTONS  # a built-in binding (left/right/middle/side/extra)
            r["name"] = self.codeName(code)
            r["actionLabel"] = action_label(r["action"])
            out.append(r)
        return out

    @Slot(str)
    def startCapture(self, device_id):
        self._capture_id = device_id
        self._send("watch 60")

    @Slot()
    def cancelCapture(self):
        self._capture_id = ""

    @Slot(str, int, str)
    def setMapping(self, device_id, code, action):
        def change(rules):
            rules.setdefault("buttons", {}).setdefault(device_id, {})[str(code)] = action
            self._remember_name(rules, device_id)
        if self._edit_rules(change) is NOT_SAVED:
            return
        self.message.emit(f"{self.codeName(code)} → {action_label(action)}", False)

    @Slot(str, int)
    def removeMapping(self, device_id, code):
        """Drop a custom binding: built-in buttons go back to their default, others pass through."""
        if self._edit_rules(lambda rules: rules.get("buttons", {}).get(device_id, {}).pop(str(code), None)) \
                is NOT_SAVED:
            return
        default = DEFAULT_BUTTONS.get(code)
        self.message.emit(f"{self.codeName(code)}: " + (f"back to {ACTION_LABELS[default]}" if default
                                                         else "binding removed"), False)

    @Slot(str, int)
    def unbind(self, device_id, code):
        """Make a button do nothing (also works for the built-in bindings)."""
        self.setMapping(device_id, code, "none")

    @Slot(str)
    def clearMappings(self, device_id):
        removed = self._edit_rules(lambda rules: len(rules.get("buttons", {}).pop(device_id, {}) or {}))
        if removed is NOT_SAVED:
            return
        self.message.emit(f"Removed {removed} binding{'s' if removed != 1 else ''}; defaults restored", False)

    # --- pointer settings ---
    @Property("QVariantList", notify=pointerChanged)
    def pointerSettings(self):
        conf = read_conf()
        out = []
        for key, label, default, lo, hi, step, unit, group, tip in POINTER_SETTINGS:
            try:
                value = float(conf.get(key, default))
            except ValueError:
                value = default
            out.append({"key": key, "label": label, "value": value, "min": lo, "max": hi, "step": step,
                        "unit": unit, "default": default, "group": group, "help": tip})
        return out

    @Slot(str, float)
    def setPointerSetting(self, key, value):
        integer = key in ("POINTER_WAKE_COUNTS", "POINTER_IDLE", "POINTER_LEASH_DEG", "POINTER_FOLLOW_REACH")
        write_conf_value(key, str(int(round(value))) if integer else f"{value:.3f}".rstrip("0").rstrip("."))
        self.reload_timer.start()  # debounce slider drags
        self.pointerChanged.emit()

    @Property(bool, notify=pointerChanged)
    def pointerFollow(self):
        return read_conf().get("POINTER_FOLLOW", "0") not in ("", "0")

    @Slot(bool)
    def setPointerFollow(self, on):
        write_conf_value("POINTER_FOLLOW", "1" if on else "0")
        self.reload_timer.start()
        self.pointerChanged.emit()

    # --- SteamVR travel mode (travel_mode.py) ---
    @Property(bool, notify=travelChanged)
    def travelMode(self):
        if self._travel_busy and self._travel_want is not None:
            return self._travel_want
        return self._travel is True

    @Property(bool, notify=travelChanged)
    def travelKnown(self):
        return self._travel is not None

    @Property(bool, notify=travelChanged)
    def travelBusy(self):
        return self._travel_busy

    @Property(str, notify=travelChanged)
    def travelNote(self):
        return self._travel_note

    def _travel_job(self, on=None):
        """Read SteamVR's travel mode, or set it to ON first (a bool), off the UI thread."""
        if self._travel_busy:
            return
        self._travel_busy, self._travel_want = True, on
        self.travelChanged.emit()

        def job():
            try:
                if on is None:
                    self._travelRead.emit(*travel_mode.get(host))
                    return
                ok, text, got = travel_mode.put(host, on)
                self.message.emit(text, not ok)
                self._travelRead.emit(got, "" if got is not None else text)
            except Exception as e:   # (the switch mustn't stay off)
                self._travelRead.emit(None, f"Couldn't reach SteamVR's vrcmd: {e}")
        threading.Thread(target=job, daemon=True).start()

    def _travel_read(self, got, note):
        self._travel, self._travel_note, self._travel_busy, self._travel_want = got, note, False, None
        self.travelChanged.emit()

    @Slot()
    def refreshTravel(self):
        self._travel_job()

    @Slot(bool)
    def setTravelMode(self, on):
        self._travel_job(bool(on))

    @Slot(result=bool)
    def recenter(self):
        return self._send("recenter", HELPER)

    # --- ignored panels ---
    @staticmethod
    def _ignore_list():
        return ft_conf.items(read_conf().get(IGNORE_KEY, ""))

    def _save_ignore(self, entries, text):
        # Comma-separated with no space (a ", " list made bash run the second key as a command
        # when the session sourced the file); a key with a comma or a line break in it
        # can't be one item, so it isn't kept.
        write_conf_value(IGNORE_KEY, ft_conf.LIST_SEP.join(
            e for e in entries if not any(c in e for c in ",\n\r\0")))
        # Only the helper reads it; the relay passes "reload" on only in pointer mode.
        self._send("reload", HELPER)
        self.panelsChanged.emit()
        self.message.emit(text, False)

    def _open_panels(self):
        """The helper's overlays, minus Frametop's own: ignoring a screen would leave nothing
        to click this app on with the mouse."""
        return [o for o in self._panels or [] if not o["key"].startswith("frametop.")]

    @Slot()
    def refreshPanels(self):
        """Ask the helper for the overlay list; it answers once it has listed them again."""
        self._send("overlays", HELPER)

    @Property(bool, notify=panelsChanged)
    def panelsLoaded(self):
        return self._panels is not None

    @Property("QVariantList", notify=panelsChanged)
    def panelGroups(self):
        """Open overlays by app: {app, title, appIgnored, anyVisible, anyIgnored, panels: [{key,
        name, visible, ignoredBy}]}. ignoredBy is the entry that ignores it ("" if none)."""
        entries = self._ignore_list()
        groups = {}
        for o in self._open_panels():
            key = o["key"]
            app = overlay_app(key)
            g = groups.setdefault(app, {"app": app, "title": app, "panels": []})
            name = o.get("name") or key
            if key == app:
                g["title"] = name
            g["panels"].append({"key": key, "name": name, "visible": bool(o.get("visible")),
                                "ignoredBy": next((p for p in entries if fnmatch.fnmatchcase(key, p)), "")})
        for g in groups.values():
            g["appIgnored"] = g["app"] + "*" in entries
            g["anyVisible"] = any(p["visible"] for p in g["panels"])
            g["anyIgnored"] = any(p["ignoredBy"] for p in g["panels"])
            g["panels"].sort(key=lambda p: (not p["visible"], p["key"]))
        return sorted(groups.values(), key=lambda g: (not g["anyVisible"], g["title"].lower()))

    @Property("QVariantList", notify=panelsChanged)
    def ignoreOrphans(self):
        """Entries that match no open overlay (the app isn't running), so they can be removed."""
        keys = [o["key"] for o in self._open_panels()]
        return [p for p in self._ignore_list() if not any(fnmatch.fnmatchcase(k, p) for k in keys)]

    @Slot(str, bool)
    def setPanelIgnored(self, key, on):
        entries = [p for p in self._ignore_list() if p != key]
        if on:
            entries.append(key)
        self._save_ignore(entries, f"{key}: " + ("the pointer passes through it" if on else "the pointer lands on it again"))

    @Slot(str, bool)
    def setAppIgnored(self, app, on):
        pattern = app + "*"
        entries = [p for p in self._ignore_list() if p != pattern]
        if on:
            entries.append(pattern)
        self._save_ignore(entries, f"{app}: " + ("the pointer passes through all its panels" if on
                                                 else "no longer ignored as a whole"))

    @Slot(str)
    def removeIgnore(self, pattern):
        self._save_ignore([p for p in self._ignore_list() if p != pattern], f"{pattern}: no longer ignored")

    # --- Frametop's keyboard ---
    @Property("QVariantList", constant=True)
    def vrKeyboardModes(self):
        return [{"value": k, "text": v} for k, v in VR_KEYBOARD_MODES.items()]

    @Property(str, notify=mappingsChanged)
    def vrKeyboard(self):
        mode = read_json(RULES_PATH).get("vr_keyboard")
        return mode if mode in VR_KEYBOARD_MODES else "no_keyboard"

    @Property(bool, notify=mappingsChanged)
    def vrKeyboardPersist(self):
        return bool(read_json(RULES_PATH).get("vr_keyboard_persist", True))

    @Slot(bool)
    def setVrKeyboardPersist(self, on):
        if self._edit_rules(lambda rules: rules.update(vr_keyboard_persist=bool(on))) is NOT_SAVED:
            return
        self.message.emit("Keyboard: " + ("stays open until you hide it" if on else "closes with the text field"), False)

    @Slot()
    def toggleVrKeyboard(self):
        """The Keyboard page's button: the relay's Open/close keyboard action, which also starts a
        keyboard that was quit from its own panel (input/kb_revive.py)."""
        if not self._send("action keyboard_toggle"):
            self.message.emit("Keyboard: the input relay isn't running", True)

    # --- the desktop's keyboard layout (desktop_layout.py) ---
    def _xkb_rules(self):
        if self._xkb is None:
            self._xkb = desktop_layout.read_rules()
        return self._xkb

    def _check_desktop_layout(self):
        """kxkbrc changed outside this app (the desktop's System Settings): show what it says now."""
        now = desktop_layout.stamp()
        if now != self._kxkbrc_stamp:
            self._kxkbrc_stamp = now
            self.desktopLayoutChanged.emit()

    @Property("QVariantList", notify=desktopLayoutChanged)
    def desktopLayouts(self):
        """Every keyboard layout xkeyboard-config has, plus the desktop's own if it isn't listed."""
        items = desktop_layout.layout_choices(self._xkb_rules())
        layout = desktop_layout.current()[0]
        if layout not in {i["value"] for i in items}:
            items.insert(0, {"value": layout, "text": layout})
        return items

    @Property(str, notify=desktopLayoutChanged)
    def desktopLayout(self):
        return desktop_layout.current()[0]

    @Property(str, notify=desktopLayoutChanged)
    def desktopVariant(self):
        return desktop_layout.current()[1]

    @Property("QVariantList", notify=desktopLayoutChanged)
    def desktopVariants(self):
        layout, variant = desktop_layout.current()
        items = desktop_layout.variant_choices(self._xkb_rules(), layout)
        if variant not in {i["value"] for i in items}:
            items.append({"value": variant, "text": variant})
        return items

    def _put_desktop_layout(self, layout, variant):
        rules = self._xkb_rules()
        if rules and (layout not in rules or variant and variant not in {n for n, _ in rules[layout][1]}):
            self.message.emit(f"Keyboard layout {layout}{'(' + variant + ')' if variant else ''} "
                              "isn't one xkeyboard-config has", True)
            self.desktopLayoutChanged.emit()
            return
        try:
            desktop_layout.put_first(layout, variant)
        except OSError as e:
            self.message.emit(f"Couldn't save the keyboard layout: {e}", True)
            self.desktopLayoutChanged.emit()
            return
        self._kxkbrc_stamp = desktop_layout.stamp()
        self.desktopLayoutChanged.emit()
        name = next((v["text"] for v in desktop_layout.variant_choices(rules, layout) if v["value"] == variant), layout)
        if desktop_layout.reload():
            self.message.emit(f"Desktop keyboard layout: {name}", False)
        else:
            self.message.emit(f"Desktop keyboard layout: {name}, from the next time the Frametop desktop starts", False)

    @Slot(str)
    def setDesktopLayout(self, layout):
        if layout and layout != self.desktopLayout:
            self._put_desktop_layout(layout, "")

    @Slot(str)
    def setDesktopVariant(self, variant):
        layout, now = desktop_layout.current()
        if variant != now:
            self._put_desktop_layout(layout, variant)

    @Slot()
    def openKeyboardLayouts(self):
        """System Settings' Keyboard page in the Frametop desktop: more layouts to switch between,
        the switching shortcut, and the keyboard model."""
        env = desktop_layout.desktop_env()
        if not env:
            self.message.emit("The Frametop desktop isn't running: its System Settings opens in it", True)
            return
        runner = ["distrobox-host-exec"] if shutil.which("distrobox-host-exec") else []
        try:
            subprocess.Popen(runner + desktop_layout.settings_command(env), stdin=subprocess.DEVNULL,
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
            self.message.emit("Opening System Settings' Keyboard page on the desktop", False)
        except OSError as e:
            self.message.emit(f"Couldn't open System Settings: {e}", True)

    # --- key combinations ---
    @Property(bool, notify=mappingsChanged)
    def metaTap(self):
        return bool(read_json(RULES_PATH).get("meta_tap", True))

    @Slot(bool)
    def setMetaTap(self, on):
        self._set_rule("meta_tap", bool(on),
                       "Meta tap: " + ("does its key combination" if on else "off (Meta alone goes to the desktop as it is)"))

    @Slot(str)
    def setVrKeyboard(self, mode):
        if mode not in VR_KEYBOARD_MODES:
            return
        if self._edit_rules(lambda rules: rules.update(vr_keyboard=mode)) is NOT_SAVED:
            return
        self.message.emit(f"Keyboard: {VR_KEYBOARD_MODES[mode].lower()}", False)

    # --- controllers ---
    @Property("QVariantList", constant=True)
    def controllerActions(self):
        return [{"value": a, "text": action_label(a)} for a in CONTROLLER_ACTIONS + profile_actions() + run_actions()
                + mapped_keys(read_json(RULES_PATH))]

    @Property("QVariantList", constant=True)
    def controllerButtons(self):
        return [{"value": b, "text": label} for b, label in CONTROLLER_BUTTONS.items()]

    @Property("QVariantList", notify=mappingsChanged)
    def controllerMappings(self):
        mapped = read_json(RULES_PATH).get("controller_buttons", {})
        return [{"button": b, "label": label, "action": mapped[b],
                 "actionLabel": action_label(mapped[b])}
                for b, label in CONTROLLER_BUTTONS.items() if b in mapped]

    @Property("QVariantMap", notify=controllersChanged)
    def controllerStatus(self):
        """helper: answering; manifest: its SteamVR input is set up; global: SteamVR's
        "Enable global input from overlays"; active: mapped buttons SteamVR delivers now."""
        vr = self._vr
        return {"helper": bool(vr), "manifest": bool(vr.get("manifest")), "global": bool(vr.get("global")),
                "inGame": bool(vr.get("in_game")), "bound": vr.get("bound", []), "active": vr.get("active", [])}

    @Property(bool, notify=mappingsChanged)
    def controllerInGames(self):
        return bool(read_json(RULES_PATH).get("controller_in_games"))

    @Slot(bool)
    def setControllerInGames(self, on):
        if self._edit_rules(lambda rules: rules.update(controller_in_games=bool(on))) is NOT_SAVED:
            return
        self.message.emit("Mapped controller buttons: " + ("taken in games too" if on else "left to games"), False)

    @Slot(str, str)
    def setControllerMapping(self, button, action):
        if button not in CONTROLLER_BUTTONS or not mappable(action):
            return
        if self._edit_rules(lambda rules: rules.setdefault("controller_buttons", {}).update({button: action})) \
                is NOT_SAVED:
            return
        self.message.emit(f"{CONTROLLER_BUTTONS[button]} → {action_label(action)}", False)

    @Slot(str)
    def removeControllerMapping(self, button):
        if self._edit_rules(lambda rules: rules.get("controller_buttons", {}).pop(button, None)) is NOT_SAVED:
            return
        self.message.emit(f"{CONTROLLER_BUTTONS.get(button, button)}: back to games", False)

    @Slot()
    def clearControllerMappings(self):
        removed = self._edit_rules(lambda rules: len(rules.pop("controller_buttons", {}) or {}))
        if removed is NOT_SAVED:
            return
        self.message.emit(f"Removed {removed} controller binding{'s' if removed != 1 else ''}", False)

    @Slot()
    def startControllerCapture(self):
        self._capture_vr = True
        self._send("watch 60")
        self._send("vrcapture 30")

    @Slot()
    def cancelControllerCapture(self):
        if self._capture_vr:
            self._capture_vr = False
            self._send("vrcapture 0")

    @Slot(bool)
    def setGlobalInput(self, on):
        """SteamVR's "Enable global input from overlays (Experimental)", which the helper needs
        to get controller buttons while a game or the dashboard has focus."""
        if self._send(f"vrglobal {'on' if on else 'off'}", HELPER):
            self.message.emit(f"SteamVR global input from overlays {'on' if on else 'off'}", False)
        else:
            self.message.emit("The pointer helper isn't running (frametop-pointer.service)", True)

    # --- pausing for VR games ---
    @Property("QVariantMap", notify=pauseChanged)
    def pauseStatus(self):
        """The relay's pause state, and a line saying it ("relay": False when it doesn't answer)."""
        st = self._pause
        if not st:
            # "old": the relay answers, but not about pausing (it predates it).
            return {"relay": False, "old": self._relay_ok, "paused": False,
                    "summary": "Unknown: the input relay " + ("can't pause" if self._relay_ok else "isn't answering")}
        if st.get("paused"):
            reason = PAUSE_REASONS.get(st.get("reason"), st.get("reason") or "")
            summary = f"Paused since {time.strftime('%H:%M', time.localtime(st.get('since') or time.time()))}"
            summary += f" ({reason})" if reason else ""
            if st.get("ends_with_game"):
                summary += ", until the game ends"
        else:
            summary = "Running" + (", with a VR game" if st.get("game") else "")
        if st.get("busy"):
            summary += "; working on it…"
        return {"relay": True, "paused": bool(st.get("paused")), "game": bool(st.get("game")), "summary": summary,
                "gestureReader": bool(st.get("gesture_reader"))}

    @Slot(bool)
    def setPaused(self, on):
        if self._send(f"pause {'on' if on else 'off'} settings"):
            QTimer.singleShot(300, self._refresh)
        else:
            self.message.emit("The input relay isn't running (frametop-input-relay.service)", True)

    def _set_rule(self, key, value, text):
        if self._edit_rules(lambda rules: rules.update({key: value})) is NOT_SAVED:
            return
        self.message.emit(text, False)

    @Property(bool, notify=mappingsChanged)
    def carryOnFloat(self):
        return read_json(RULES_PATH).get("carry_on_float") is True

    @Slot(bool)
    def setCarryOnFloat(self, on):
        # ft-floatd reads it at each float, so it needs no reload
        self._set_rule("carry_on_float", bool(on), "Floated windows: " + (
            "start carried by the 3D mouse" if on else "stay where they float"))

    @Property("QVariantMap", notify=windowDragChanged)
    def windowDrag(self):
        """{"mod", "left", "right", "middle"}: frametop.conf's WINDOW_DRAG_* (a word outside its list: the default)."""
        conf = read_conf()
        out = {}
        for which, (key, default, words) in WINDOW_DRAG.items():
            v = conf.get(key, default).strip().lower()
            v = "meta" if v == "super" else v
            out[which] = v if v in words else default
        return out

    @Property("QVariantList", constant=True)
    def windowDragMods(self):
        return [{"value": k, "text": v} for k, v in WINDOW_DRAG_MODS.items()]

    @Property("QVariantList", constant=True)
    def windowDragActions(self):
        return [{"value": k, "text": v} for k, v in WINDOW_DRAG_ACTIONS.items()]

    @Slot(str, str)
    def setWindowDrag(self, which, value):
        """One of window drag's settings ("mod", "left", "right", "middle"): written to frametop.conf, and
        now to ft-screens and KWin's mouse bindings (without the desktop running, they read it when it starts)."""
        if which not in WINDOW_DRAG or value not in WINDOW_DRAG[which][2]:
            return
        write_conf_value(WINDOW_DRAG[which][0], value)
        d = self.windowDrag
        words = [d["mod"], d["left"], d["right"], d["middle"]]
        self._send("windowdrag " + " ".join(words), SCREENS)
        done = host(WINDOW_DRAG_SCRIPT, "--live", *words, timeout=10)
        self.windowDragChanged.emit()
        if done.returncode:
            self.message.emit("Saved, but the desktop's own windows didn't take it: "
                              + ((done.stderr or done.stdout).strip() or "window-drag.sh failed"), True)
        elif d["mod"] == "off":
            self.message.emit("Window drag off", False)
        else:
            mod = "Super" if d["mod"] == "meta" else "Alt"
            said = [f"{b} {WINDOW_DRAG_ACTIONS[d[b]].lower()}s" for b in ("left", "right", "middle") if d[b] != "none"]
            self.message.emit(f"{mod} + a button in a window: " + (", ".join(said) or "nothing"), False)

    @Property(bool, notify=mappingsChanged)
    def pauseAuto(self):
        return read_json(RULES_PATH).get("pause_auto", True) is not False

    @Slot(bool)
    def setPauseAuto(self, on):
        self._set_rule("pause_auto", bool(on), "VR games pause Frametop" if on else "VR games no longer pause Frametop")

    @Property("QVariantList", constant=True)
    def pauseDesktopModes(self):
        return [{"value": k, "text": v} for k, v in PAUSE_DESKTOP_MODES.items()]

    @Property(str, notify=mappingsChanged)
    def pauseDesktop(self):
        mode = read_json(RULES_PATH).get("pause_desktop")
        return mode if mode in PAUSE_DESKTOP_MODES else "hide"

    @Slot(str)
    def setPauseDesktop(self, mode):
        if mode in PAUSE_DESKTOP_MODES:
            self._set_rule("pause_desktop", mode, "Paused, the desktop: " + PAUSE_DESKTOP_MODES[mode].split(" (")[0].lower())

    @Property("QVariantList", constant=True)
    def pcGamesModes(self):
        return [{"value": k, "text": v} for k, v in PC_GAMES_MODES.items()]

    @Property(str, notify=mappingsChanged)
    def pcGames(self):
        """PC games streamed over Steam Link (input/pc_game.py): "hide" (the default) or "visible"."""
        mode = read_json(RULES_PATH).get("pc_games")
        return mode if mode in PC_GAMES_MODES else "hide"

    @Slot(str)
    def setPcGames(self, mode):
        if mode in PC_GAMES_MODES:
            self._set_rule("pc_games", mode, "PC games over Steam Link: " + PC_GAMES_MODES[mode].split(",")[0].lower())

    @Property(bool, notify=mappingsChanged)
    def pauseSound(self):
        return read_json(RULES_PATH).get("pause_sound", True) is not False

    @Slot(bool)
    def setPauseSound(self, on):
        self._set_rule("pause_sound", bool(on), "A sound on pause and resume" if on else "No sound on pause and resume")

    @Property("QVariantList", constant=True)
    def gestureButtons(self):
        return [{"value": "", "text": "None"}] + [{"value": b, "text": label} for b, label in CONTROLLER_BUTTONS.items()]

    @Property("QVariantMap", notify=mappingsChanged)
    def pauseGesture(self):
        """{"first", "second" ("" for none), "presses"} (the relay's game_pause.gesture_of)."""
        spec = read_json(RULES_PATH).get("pause_gesture", DEFAULT_PAUSE_GESTURE)
        buttons = [b for b in (spec or {}).get("buttons", []) if b in CONTROLLER_BUTTONS][:2] \
            if isinstance(spec, dict) and isinstance(spec.get("buttons"), list) else []
        presses = 1 if len(buttons) == 2 and spec.get("presses") == 1 else 2
        return {"first": buttons[0] if buttons else "", "second": buttons[1] if len(buttons) > 1 else "",
                "presses": presses}

    @Slot(str, str, int)
    def setPauseGesture(self, first, second, presses):
        """No first button: no gesture. One button always takes two presses."""
        buttons = list(dict.fromkeys(b for b in (first, second) if b in CONTROLLER_BUTTONS))
        if not buttons:
            self._set_rule("pause_gesture", None, "No controller gesture pauses Frametop")
            return
        presses = 1 if len(buttons) == 2 and presses == 1 else 2
        self._set_rule("pause_gesture", {"buttons": buttons, "presses": presses},
                       "Pause gesture: " + self.gestureText(buttons, presses))

    @staticmethod
    def gestureText(buttons, presses):
        names = " and ".join(CONTROLLER_BUTTONS[b] for b in buttons)
        together = " together" if len(buttons) == 2 else ""
        return f"{names}{together}, {'twice' if presses == 2 else 'once'}"

    # --- gaze ---
    def _gaze_status(self, status):
        now = time.monotonic()
        prev = self._gaze_prev
        # Rates over the last poll: samples per second, and the share with only one eye.
        if prev and now - prev[0] > 0.5 and status["samples"] >= prev[1]["samples"]:
            n = status["samples"] - prev[1]["samples"]
            status["rate"] = n / (now - prev[0])
            status["one_eye_share"] = (status["one_eye"] - prev[1]["one_eye"]) / n if n else 0.0
            for key in ("lost_left", "lost_right"):
                if key in status and key in prev[1]:
                    status[key + "_share"] = (status[key] - prev[1][key]) / n if n else 0.0
        elif self._gaze:
            for key in ("rate", "one_eye_share", "lost_left_share", "lost_right_share"):
                status.setdefault(key, self._gaze.get(key))
        if not prev or now - prev[0] > 0.5:
            self._gaze_prev = (now, status)
        self._gaze = status
        self.gazeChanged.emit()

    @Property("QVariantMap", notify=gazeChanged)
    def gazeStatus(self):
        return self._gaze

    @Property(bool, notify=gazeChanged)
    def gazeServiceRunning(self):
        return bool(self._gaze)

    @Property(bool, notify=gazeChanged)
    def gazeServiceInstalled(self):
        return os.path.exists(os.path.expanduser("~/.config/systemd/user/frametop-gaze.service"))

    @Property(int, notify=gazeChanged)
    def gazeMode(self):
        """The helper's gaze mode now: 1 on, 0 off, -1 no answer (helper not running)."""
        return -1 if self._gaze_mode is None else int(self._gaze_mode)

    @Property(bool, notify=gazeChanged)
    def gazeDefault(self):
        return read_conf().get("POINTER_GAZE", "0") not in ("", "0")

    @Slot(bool)
    def setGazeMode(self, on):
        """On or off now and from now on (POINTER_GAZE); a mapped button toggles it until restart."""
        write_conf_value("POINTER_GAZE", "1" if on else "0")
        self._send(f"gaze {'on' if on else 'off'}", HELPER)
        self.reload_timer.start()
        self.gazeChanged.emit()

    @Property(str, notify=pointerChanged)
    def gazeMouse(self):
        v = read_conf().get("POINTER_GAZE_MOUSE", "precision")
        return v if v in GAZE_MOUSE else "precision"

    @Property("QVariantList", constant=True)
    def gazeMouseChoices(self):
        return [{"value": k, "text": v} for k, v in GAZE_MOUSE.items()]

    @Slot(str)
    def setGazeMouse(self, mode):
        if mode in GAZE_MOUSE:
            write_conf_value("POINTER_GAZE_MOUSE", mode)
            self.reload_timer.start()
            self.pointerChanged.emit()
            self.message.emit(f"Mouse in gaze mode: {GAZE_MOUSE[mode].lower()}", False)

    @Property(bool, notify=pointerChanged)
    def gazeMouseHeld(self):
        return read_conf().get("POINTER_GAZE_MOUSE_MOVE", "held") != "free"

    @Slot(bool)
    def setGazeMouseHeld(self, on):
        write_conf_value("POINTER_GAZE_MOUSE_MOVE", "held" if on else "free")
        self.reload_timer.start()
        self.pointerChanged.emit()
        self.message.emit("Mouse in gaze mode: " + ("moves the pointer only while a button is held" if on
                                                    else "moves the pointer any time"), False)

    @Property(bool, notify=pointerChanged)
    def gazeDotAlways(self):
        return read_conf().get("POINTER_GAZE_DOT", "always") != "moving"

    @Slot(bool)
    def setGazeDotAlways(self, on):
        write_conf_value("POINTER_GAZE_DOT", "always" if on else "moving")
        self.reload_timer.start()
        self.pointerChanged.emit()
        self.message.emit("Gaze dot: " + ("always shown" if on else "shown only while the mouse moves it"), False)

    # --- key combinations ("key_bindings") ---
    def comboName(self, combo, action=None):
        """A combination's name. A lone modifier is a tap, or held with dictate_hold (the relay
        starts dictation on its press and stops it on the release)."""
        parts = [int(c) for c in combo.split("+") if c.isdigit()]
        tap = "" if action == "dictate_hold" else " tap"
        if len(parts) == 1 and parts[0] in MODIFIER_NAMES:
            return MODIFIER_NAMES[parts[0]] + tap
        if len(parts) == 1 and parts[0] in RIGHT_MODIFIER_NAMES:
            return RIGHT_MODIFIER_NAMES[parts[0]] + tap
        return keys_name(parts)

    @Property("QVariantList", notify=mappingsChanged)
    def keyShortcuts(self):
        bound = key_bindings(read_json(RULES_PATH))
        return [{"combo": c, "label": self.comboName(c, a), "action": a, "actionLabel": action_label(a)}
                for c, a in sorted(bound.items())]

    @Property("QVariantList", notify=commandsChanged)
    def shortcutActions(self):
        return [{"value": a, "text": action_label(a)} for a in SHORTCUT_ACTIONS + profile_actions() + run_actions()] + \
            [{"value": COMMAND, "text": "Run a command…"}]

    # --- commands (ft_commands) ---
    @Property("QVariantList", notify=commandsChanged)
    def commands(self):
        return input_commands.listed()

    @Slot(str, result=str)
    def commandNameProblem(self, name):
        """Why `name` can't be a new command's name ("" if it can; input_commands.name_problem)."""
        return input_commands.name_problem(name, host)

    @Slot(str, str, result=bool)
    def addCommand(self, name, run):
        saved, text = input_commands.add(name, run, self.commandNameProblem)
        if not saved:
            self.message.emit(text, True)
            return False
        self.commandsChanged.emit()
        self.message.emit(text, False)
        return True

    @Slot(str, str)
    def startAddCommand(self, name, run):
        """The Add button's: the name check (on the host too) and the save, once, off the UI
        thread; commandAdded tells the page."""
        if self._adding:
            return
        self._adding = True

        def job():
            # As addCommand's page did: a name problem goes under the field, a save error to
            # the message bar.
            saved, problem = False, ""
            try:
                problem = self.commandNameProblem(name)
                if not problem:
                    saved, text = input_commands.add(name, run, lambda _name: "")
                    self.message.emit(text, not saved)
                    if saved:
                        self.commandsChanged.emit()
            except Exception as e:   # (the button mustn't stay off)
                self.message.emit(f"Couldn't save {name}: {e}", True)
            finally:
                self._adding = False
                self.commandAdded.emit(saved, problem)
        threading.Thread(target=job, daemon=True).start()

    @Slot(str)
    def removeCommand(self, name):
        try:
            ft_commands.remove(name)
        except (OSError, ft_commands.CommandsFileError) as e:
            self.message.emit(f"Couldn't remove {name}: {e}", True)
            return
        # Buttons, controller buttons and key combinations that ran it would do nothing now.
        # Nothing ran it (the file as it reads now, leniently): the file isn't touched.
        dropped = input_commands.drop_bindings(read_json(RULES_PATH), name)
        if dropped:
            def change(rules):
                return input_commands.drop_bindings(rules, name) or input_rules.UNCHANGED
            dropped = self._edit_rules(change)
        saved = dropped is not NOT_SAVED   # (the command is gone either way)
        dropped = dropped if isinstance(dropped, int) else 0
        self.commandsChanged.emit()
        tiles, problem = input_commands.drop_tiles(name)
        if problem:
            self.message.emit(problem, True)
        elif saved:
            self.message.emit(input_commands.removed_text(name, dropped, tiles), False)

    @Slot(str)
    def runCommand(self, name):
        """Run it now, on the host (input_commands.run_now)."""
        self.message.emit(*input_commands.run_now(name, host, HOST_FT_CMD))

    @Property(bool, notify=shortcutCaptureChanged)
    def capturingShortcut(self):
        return bool(self._capture_combo)

    @Slot(str)
    def startShortcutCapture(self, action):
        if shortcut_mappable(action):
            self.capture_combo(lambda combo: self._save_shortcut(combo, action))
            self._capture_combo = action
            self.shortcutCaptureChanged.emit()

    @Slot()
    def cancelShortcutCapture(self):
        self.cancel_combo_capture()

    @Property(QObject, constant=True)
    def remoteKeys(self):
        """The Remote display keys page's object (remote_keys.py)."""
        return self._remote_keys

    @Property(QObject, constant=True)
    def deviceTuning(self):
        """The Pointer page's Speed per device (device_tuning.py)."""
        return self._device_tuning

    @Property(QObject, constant=True)
    def cameraHands(self):
        """The Hands page's real-hand passthrough (camera_hands.py)."""
        return self._camera_hands

    @Property(QObject, constant=True)
    def cameraSync(self):
        """The Hands page's camera row (camera_sync.py)."""
        return self._camera_sync

    @Property(QObject, constant=True)
    def handButtons(self):
        """The Hands page's Hand buttons (hand_buttons.py)."""
        return self._hand_buttons

    @Property(QObject, constant=True)
    def fingerTaps(self):
        """The Hands page's Finger taps (tap_distances.py)."""
        return self._finger_taps

    @Property(QObject, constant=True)
    def laserFloor(self):
        """The Hands page's Laser height limit (laser_floor.py)."""
        return self._laser_floor

    @Property(QObject, constant=True)
    def gamePoses(self):
        """The Hands page's Hand pose per game and its game keys (game_poses.py)."""
        return self._game_poses

    @Property(QObject, constant=True)
    def questEngine(self):
        """The Hands page's Hand tracking engine (quest_engine.py)."""
        return self._quest_engine

    def _restart_hands(self):
        """Restart hand tracking if it runs, so it reads its settings again; whether it runs now."""
        r = host("systemctl", "--user", "try-restart", "frametop-hands.service")
        running = r.returncode == 0 and host("systemctl", "--user", "is-active", "--quiet",
                                             "frametop-hands.service").returncode == 0
        self.handsChanged.emit()
        return running

    def capture_combo(self, then, dropped=None):
        """Take the next key combination pressed on any keyboard, as the relay would read it
        (a lone modifier's tap too), and call then(combo). One capture at a time: an earlier
        one that hasn't had its keys is given up, and its dropped() says so."""
        earlier, self._capture_dropped = self._capture_dropped, dropped
        if self._capture_then and earlier:
            earlier()
        self._capture_then = then
        self._capture_combo = ""
        self._combo_mods = set()
        self._combo_tap = None
        self._send("watch 60")
        self.shortcutCaptureChanged.emit()

    def cancel_combo_capture(self):
        self._capture_then, self._capture_dropped = None, None
        self._capture_combo = ""
        self.shortcutCaptureChanged.emit()

    def _end_shortcut_capture(self, combo):
        then = self._capture_then
        self._capture_then, self._capture_dropped = None, None
        self._capture_combo = ""
        self._combo_mods = set()
        self._combo_tap = None
        self.shortcutCaptureChanged.emit()
        if then:
            then(combo)

    def _save_shortcut(self, combo, action):
        if self._edit_rules(lambda rules: rules.update(key_bindings=dict(key_bindings(rules), **{combo: action}))) \
                is NOT_SAVED:
            return
        self.message.emit(f"{self.comboName(combo)} → {action_label(action)}", False)

    @Slot(str)
    def removeShortcut(self, combo):
        def change(rules):
            rules["key_bindings"] = key_bindings(rules)
            rules["key_bindings"].pop(combo, None)
        if self._edit_rules(change) is NOT_SAVED:
            return
        self.message.emit(f"{self.comboName(combo)} removed", False)

    # --- voice dictation (Frametop Voice) ---
    def _voice_status(self):
        """ft-voiced's "status" ({} when it isn't running)."""
        try:
            with socket.socket(socket.AF_UNIX) as s:
                s.settimeout(0.3)
                s.connect(VOICE_SOCKET)
                s.sendall(b"status\n")
                return json.loads(s.makefile().readline())
        except (OSError, ValueError):
            return {}

    @Slot()
    def refreshVoice(self):
        """Whether the service starts at login: asked of the host's systemd, so only when the
        Voice page opens and after a change, not every 2 s."""
        self._voice_enabled = host("systemctl", "--user", "is-enabled", VOICE_UNIT).stdout.strip() == "enabled"
        self.voiceChanged.emit()

    @Property(bool, notify=voiceChanged)
    def voiceInstalled(self):
        return voice_installed()

    @Property(bool, notify=voiceChanged)
    def voiceEnabled(self):
        return self._voice_enabled

    @Property("QVariantMap", notify=voiceChanged)
    def voiceStatus(self):
        v = self._voice
        return {"running": bool(v), "dictating": bool(v.get("dictating")), "wake": bool(v.get("wake_enabled")),
                "mic": bool(v.get("mic_open"))}

    @Slot(bool)
    def setVoiceOn(self, on):
        result = host("systemctl", "--user", "enable" if on else "disable", "--now", VOICE_UNIT)
        if result.returncode == 0:
            self.message.emit("Voice dictation " + ("on" if on else "off, and it won't start at login"), False)
        else:
            self.message.emit("Couldn't turn voice dictation " + ("on: " if on else "off: ")
                              + (result.stderr.strip() or "systemctl failed")[:160], True)
        self.refreshVoice()

    @Property("QVariantMap", notify=voiceChanged)
    def voiceSettings(self):
        s = voice_settings.load()
        return {k: s[k] for k in voice_settings.DEFAULT}

    def _set_voice(self, key, value, text):
        s = voice_settings.load()
        s[key] = value
        try:
            voice_settings.save(s)
        except (OSError, ft_store.StoreError) as e:
            self.message.emit(f"Not saved: {e}", True)
        else:
            self.message.emit(text, False)
        self.voiceChanged.emit()

    @Slot(str, bool)
    def setVoiceOption(self, key, on):
        texts = {"sounds": ("A tone when dictation starts and stops", "No dictation sounds"),
                 "wake_word": ("Listening for the wake word", "Wake word off")}
        if key in texts:
            self._set_voice(key, bool(on), texts[key][0 if on else 1])

    @Property("QVariantList", constant=True)
    def voiceModes(self):
        return [{"value": "hold", "text": "Hold to talk"},
                {"value": "toggle", "text": "Press to start, press again to stop"}]

    @Slot(str)
    def setVoiceControllerMode(self, mode):
        if mode in voice_settings.MODES:
            self._set_voice("controller_mode", mode, "Controller: " + ("hold to talk" if mode == "hold"
                                                                     else "press to start and stop"))

    @Property("QVariantList", notify=voiceChanged)
    def voiceButtons(self):
        return [{"button": b, "label": CONTROLLER_BUTTONS.get(b, b)} for b in voice_settings.load()["controller"]]

    @Slot(str)
    def addVoiceButton(self, button):
        buttons = voice_settings.load()["controller"]
        if button in CONTROLLER_BUTTONS and button not in buttons:
            self._set_voice("controller", buttons + [button], f"Dictation: {CONTROLLER_BUTTONS[button]}")

    @Slot(str)
    def removeVoiceButton(self, button):
        buttons = voice_settings.load()["controller"]
        if button in buttons:
            self._set_voice("controller", [b for b in buttons if b != button],
                            f"{CONTROLLER_BUTTONS.get(button, button)}: no longer dictation")

    @Slot(str)
    def setWakePhrases(self, text):
        phrases = list(dict.fromkeys(p for p in (voice_settings.clean_phrase(t) for t in re.split(r"[,\n]", text)) if p))
        if phrases and phrases != voice_settings.load()["wake_phrases"]:
            self._set_voice("wake_phrases", phrases, "Wake word: " + ", ".join(p.title() for p in phrases))

    @Property("QVariantList", notify=mappingsChanged)
    def dictationKeys(self):
        return [{"combo": c, "label": self.comboName(c, a), "actionLabel": action_label(a)}
                for c, a in sorted(key_bindings(read_json(RULES_PATH)).items()) if a in VOICE_ACTIONS]

    @Property("QVariantList", constant=True)
    def dictationKeyModes(self):
        return [{"value": "dictate", "text": "Tap to start, tap again to stop"},
                {"value": "dictate_hold", "text": "Hold to talk"}]

    @Property(str, notify=mappingsChanged)
    def dictationKeyMode(self):
        """dictate or dictate_hold when all of dictation's keys do the same, else ""."""
        modes = {a for a in key_bindings(read_json(RULES_PATH)).values() if a in VOICE_ACTIONS}
        return modes.pop() if len(modes) == 1 else ""

    @Slot(str)
    def setDictationKeyMode(self, action):
        """Every dictation key toggles (dictate) or is held to talk (dictate_hold)."""
        if action not in VOICE_ACTIONS:
            return
        def change(rules):
            bound = key_bindings(rules)
            if not any(a in VOICE_ACTIONS for a in bound.values()):
                return input_rules.UNCHANGED
            rules["key_bindings"] = {c: action if a in VOICE_ACTIONS else a for c, a in bound.items()}
        result = self._edit_rules(change)
        if result is input_rules.UNCHANGED:
            self.message.emit("Dictation has no keys: add one on the Keyboard & shortcuts page", True)
            return
        if result is NOT_SAVED:
            return
        self.message.emit("Dictation keys: " + ("hold to talk" if action == "dictate_hold"
                                                 else "tap to start, tap again to stop"), False)

    @Property("QVariantList", constant=True)
    def voiceLanguages(self):
        return [{"value": k, "text": v} for k, v in voice_settings.LANGUAGES.items()]

    @Slot(str)
    def setVoiceLanguage(self, language):
        if language in voice_settings.LANGUAGES:
            s = voice_settings.load()
            s["language"] = language
            whisper = self._voice_engine(s) == "whisper"  # else Parakeet: no whisper model to have
            want = voice_settings.model_for(s)
            self._set_voice("language", language, "Dictation language: " + voice_settings.LANGUAGES[language]
                            + (f" (with whisper {want})" if whisper and want != s["model"] else ""))
            if whisper and not voice_settings.model_installed(want):
                self._fetch_model(want)

    @staticmethod
    def _voice_engine(s):
        return voice_settings.engine_for(s["language"], s["advanced"].get("dictation", {}).get("engine"))

    @Property(str, notify=voiceChanged)
    def voiceEngine(self):
        """What recognizes the language (voice_settings.engine_for): "parakeet" or "whisper".
        The page offers whisper's models only for whisper."""
        return self._voice_engine(voice_settings.load())

    @Property("QVariantList", notify=voiceChanged)
    def voiceModels(self):
        """Whisper models for the Voice page: English-only ones only while the language is English."""
        english = voice_settings.load()["language"] == "en"
        return [{"value": name, "installed": voice_settings.model_installed(name),
                 "text": f"{name} ({mb} MB{', English only' if langs == 'en' else ''}"
                         f"{'' if voice_settings.model_installed(name) else ', downloads when chosen'})"}
                for name, (_, mb, langs) in voice_settings.WHISPER_MODELS.items() if english or langs != "en"]

    @Property(str, notify=voiceChanged)
    def voiceModel(self):
        """The model whisper-server loads (voice_settings.model_for)."""
        return voice_settings.model_for(voice_settings.load())

    @Property(str, notify=voiceChanged)
    def voiceModelFetching(self):
        return self._model_fetching

    @Slot(str)
    def setVoiceModel(self, name):
        if name not in voice_settings.WHISPER_MODELS or self._model_fetching:
            return
        if voice_settings.model_installed(name):
            self._set_voice("model", name, f"Whisper model: {name}")
        else:
            self._fetch_model(name, then_choose=True)

    def _fetch_model(self, name, then_choose=False):
        """voice/models.sh model NAME, on the host in the background (up to 574 MB); then the
        model is chosen. ft-voiced restarts the whisper service when its model changes."""
        if self._model_fetching:
            return
        self._model_fetching = name
        self.voiceChanged.emit()
        self.message.emit(f"Downloading whisper {name} ({voice_settings.WHISPER_MODELS[name][1]} MB)…", False)

        def job():
            result = host(os.path.join(REPO, "voice", "models.sh"), "model", name, timeout=3600)
            if result.returncode != 0 or not voice_settings.model_installed(name):
                err = (result.stderr.strip() or result.stdout.strip() or "no answer").splitlines()
                self.message.emit(f"Couldn't download whisper {name}: " + (err[-1] if err else "")[:160], True)
            elif then_choose:
                s = voice_settings.load()
                s["model"] = name
                try:
                    voice_settings.save(s)
                    self.message.emit(f"Whisper model: {name}, downloaded", False)
                except (OSError, ft_store.StoreError) as e:
                    self.message.emit(f"Whisper {name} downloaded, not chosen: {e}", True)
            else:
                self.message.emit(f"Whisper {name} downloaded", False)
            self._model_fetching = ""  # last: the page waits for this
            self.voiceChanged.emit()
        threading.Thread(target=job, daemon=True).start()

    @Property("QVariantList", notify=voiceChanged)
    def voiceCommands(self):
        commands, _ = voice_commands.parse(voice_settings.load()["commands"])
        return [{"say": " / ".join(p for p, _ in c.phrases), "run": " ".join(c.run)} for c in commands]

    @Property(str, notify=gazeChanged)
    def gazeTracker(self):
        """Whose eye tracking the gaze service uses: "steam" or "own" (GAZE_TRACKER; auto is
        ours when it's installed)."""
        v = read_conf().get("GAZE_TRACKER", "auto")
        if v in GAZE_TRACKERS:
            return v
        return "own" if self.gazeOwnInstalled else "steam"

    @Property(bool, notify=gazeChanged)
    def gazeTrackerAuto(self):
        """GAZE_TRACKER is auto (or missing): ours once it's installed, without a choice here."""
        return read_conf().get("GAZE_TRACKER", "auto") not in GAZE_TRACKERS

    @Property(bool, notify=gazeChanged)
    def gazeOwnInstalled(self):
        """Is our own tracker installed? The gaze service says (it also checks ft-eyes' Python in
        its checkout); without it, whether the frame grabber is."""
        if "own_installed" in self._gaze:
            return bool(self._gaze["own_installed"])
        return any(os.path.exists(p) for p in EYEGRAB)

    @Property(str, notify=gazeChanged)
    def gazeEye(self):
        """The eye bias: "auto", "left" or "right" (GAZE_EYE)."""
        v = read_conf().get("GAZE_EYE", "auto")
        return v if v in GAZE_EYES else "auto"

    @Slot(str)
    def setGazeEye(self, eye):
        if eye in GAZE_EYES:
            self._set_gaze("GAZE_EYE", eye, f"Eye bias: {GAZE_EYES[eye]}")

    @Property(str, notify=gazeChanged)
    def gazeOneEye(self):
        """One-eyed mode: "off", or the one eye the gaze goes by, "left" or "right" (GAZE_ONE_EYE)."""
        v = read_conf().get("GAZE_ONE_EYE", "off")
        return v if v in GAZE_ONE_EYES else "off"

    @Slot(str)
    def setGazeOneEye(self, eye):
        """"off", "left" or "right"; "on" turns it on with the eye the bias favours, else the one
        SteamVR tracks alone (its Track Dominant Eye Only), else the left: the page's Left and
        Right buttons are next to the switch."""
        if eye == "on":
            steamvr = (self._gaze.get("one_eyed") or {}).get("steamvr")
            eye = next((e for e in (self.gazeEye, steamvr) if e in ("left", "right")), "left")
        if eye in GAZE_ONE_EYES and eye != self.gazeOneEye:
            self._set_gaze("GAZE_ONE_EYE", eye, f"One-eyed mode: {GAZE_ONE_EYES[eye]}")

    def _set_gaze(self, key, value, done):
        """ft-gazed reads these from frametop.conf; "reload" makes it do so now."""
        write_conf_value(key, value)
        running = self._send("reload", GAZED)
        self.message.emit(done if running else f"{done} (the gaze service isn't running: it takes it when it starts)",
                          False)
        self.gazeChanged.emit()

    @Property("QVariantList", notify=pointerChanged)
    def gazeSettings(self):
        conf = read_conf()
        out = []
        for key, label, default, lo, hi, step, unit in GAZE_SETTINGS:
            try:
                value = float(conf.get(key, default))
            except ValueError:
                value = default
            out.append({"key": key, "label": label, "value": value, "min": lo, "max": hi, "step": step,
                        "unit": unit, "default": default})
        return out

    @Slot()
    def forgetGazeLessons(self):
        if self._send("forget", GAZED):
            self.message.emit("Forgot what the pointer's nudges taught; the calibration stays", False)
        else:
            self.message.emit("The gaze service isn't running (frametop-gaze.service)", True)

    @Slot()
    def reloadGazeCalibration(self):
        if self._send("reload", GAZED):
            self.message.emit("The gaze service read the calibration again", False)
        else:
            self.message.emit("The gaze service isn't running (frametop-gaze.service)", True)

    @Slot()
    def keepGazeAwake(self):
        """The Gaze page is open: the gaze service doesn't idle meanwhile (its status stays live,
        and a check opens without waiting for the tracker). The page renews this every 10 s."""
        self._send("wake 30", GAZED)

    @Slot()
    def gazeQuickCheck(self):
        """The gaze service's one-dot check, in the panel fixed to the headset."""
        self._gaze_check("quickcal", "Quick check: look at the dot in front of you")

    @Slot()
    def gazeCalibrate(self):
        """The full calibration in the panel fixed to the headset (gaze/gazecheck.py)."""
        self._gaze_check("calibrate", "Calibration: look at each dot in the headset; right click or Meta+K stops")

    def _gaze_check(self, command, done):
        if self._send(command, GAZED):
            self._check_asked = time.monotonic()
            self.message.emit(done, False)
        else:
            self.message.emit("The gaze service isn't running (frametop-gaze.service)", True)

    @Slot()
    def gazeFitCheck(self):
        """The headset fit check, in the panel fixed to the headset (gaze/gazecheck.py)."""
        self._gaze_check("fitcheck", "Headset fit: in the headset, adjust it while you watch; right click or Meta+K closes it")

    @Slot()
    def openGazeProbe(self):
        """ft-gazeprobe, the gaze tracking's development tool (a GTK app on the host, fullscreen on
        a Frametop screen). Day to day, the checks and the calibration run in the headset panel."""
        self._open_probe([], "Opening the gaze probe (a development tool)")

    def _open_probe(self, args, done):
        runner = ["distrobox-host-exec"] if shutil.which("distrobox-host-exec") else []
        env = [f"{k}={os.environ[k]}" for k in ("WAYLAND_DISPLAY", "DISPLAY", "XAUTHORITY", "DBUS_SESSION_BUS_ADDRESS")
               if os.environ.get(k)]
        try:
            subprocess.Popen(runner + ["env"] + env + [GAZE_PROBE] + args, stdin=subprocess.DEVNULL,
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
            self.message.emit(done, False)
        except OSError as e:
            self.message.emit(f"Couldn't open the gaze probe: {e}", True)

    # --- hands ---
    @Property("QVariantList", constant=True)
    def handsModes(self):
        return [{"value": k, "text": v} for k, v in HANDS_MODES.items()]

    @Property(str, notify=handsChanged)
    def handsMode(self):
        return handsmode.mode_of(read_conf())

    @Property("QVariantMap", notify=handsChanged)
    def handsStatus(self):
        """handsmode.py's status: "summary", "problem" (why it can't run, or ""), and the rest."""
        return self._hands

    def _hands_run(self, *args):
        """handsmode.py on the host (systemctl, getcap and the cameras are there), off the UI
        thread: distrobox-host-exec takes a moment. Then its status."""
        with self._hands_lock:
            result = host("python3", HANDSMODE, *args) if args else None
            st = host("python3", HANDSMODE, "status", "--json")
            try:
                self._hands = json.loads(st.stdout)
            except ValueError:
                self._hands = {"summary": "", "problem": "Couldn't ask the host about hand tracking: "
                               + (st.stderr.strip() or st.stdout.strip() or "no answer")[:160]}
            self._hands_refreshing = False
        self.handsChanged.emit()
        return result

    @Slot()
    def refreshHands(self):
        if not self._hands_refreshing:
            self._hands_refreshing = True
            threading.Thread(target=self._hands_run, daemon=True).start()

    @Slot(str)
    def setHandsMode(self, mode):
        """Written here so the page follows at once; handsmode.py set writes the same and applies it
        (starts and stops the services), and the input relay rereads it (games keep the hands with
        HANDS_MODE=always)."""
        if mode not in HANDS_MODES:
            return
        write_conf_value("HANDS_MODE", mode)
        self.handsChanged.emit()
        self.reload_timer.start()

        def job():
            result = self._hands_run("set", mode)
            if result.returncode != 0:
                self.message.emit("Couldn't apply it: " + (result.stderr.strip() or "no answer")[:160], True)
            else:
                self.message.emit("Hand tracking: " + HANDS_MODES[mode].split(":")[0], False)
        threading.Thread(target=job, daemon=True).start()

    @Property("QVariantMap", notify=handsChanged)
    def handMethods(self):
        """{method: on} for the Hands page's input switches (handsmode.methods_of)."""
        return handsmode.methods_of(read_conf())

    @Slot(str, bool)
    def setHandMethod(self, method, on):
        """One hand input on or off, the other two left as they are (handsmode.method_writes). The
        helper and the relay reread frametop.conf; ft-screens hears direct touch now."""
        if method not in HAND_METHODS:
            return
        writes = handsmode.method_writes(read_conf(), method, on)
        for key, value in writes.items():
            write_conf_value(key, value)
        if "HANDS_NEAR" in writes:
            self._send("handinput " + ("off" if writes["HANDS_NEAR"] == "0" else "on"), SCREENS)
        self.reload_timer.start()
        self.handsChanged.emit()
        self.message.emit(f"{HAND_METHODS[method]}: {'on' if on else 'off'}", False)

    @Property(bool, notify=handsChanged)
    def pinchScrollInverted(self):
        return pinch_scroll.inverted(read_conf())

    @Slot(bool)
    def setPinchScrollInverted(self, on):
        """A pinch's scroll the other way round (pinch_scroll.py): the pointer helper rereads frametop.conf."""
        for key, value in pinch_scroll.writes(read_conf(), on).items():
            write_conf_value(key, value)
        self._send("reload", HELPER)
        self.handsChanged.emit()
        self.message.emit(f"Pinch scroll: {'inverted' if on else 'natural'}", False)

    @Property("QVariantMap", constant=True)
    def pinchScrollSpeedRange(self):
        return {"min": pinch_scroll.SPEED_MIN, "max": pinch_scroll.SPEED_MAX, "step": pinch_scroll.SPEED_STEP,
                "default": pinch_scroll.SPEED_DEFAULT}

    @Property(int, notify=pinchScrollSpeedChanged)
    def pinchScrollSpeed(self):
        """In percent; 0 with pinch scroll off (frametop.conf)."""
        return pinch_scroll.speed(read_conf())

    @Slot(int)
    def setPinchScrollSpeed(self, percent):
        """How fast a pinch scrolls: the pointer helper rereads frametop.conf, the SteamVR driver within a second."""
        for key, value in pinch_scroll.speed_writes(read_conf(), percent).items():
            write_conf_value(key, value)
        self._send("reload", HELPER)
        self.pinchScrollSpeedChanged.emit()

    @Property("QVariantList", notify=handsChanged)
    def handInteractions(self):
        """The Hands page's interaction switches, in order: key, label, tip, group, on. A group's
        switches follow one another (HandInteractions.qml shows one group at a time)."""
        conf, out = read_conf(), []
        for key, default, _, group, label, tip in HAND_INTERACTIONS:
            raw = conf.get(key, "").strip()
            on = default if raw == "" else raw not in ("0", "0.0", "off", "no")
            out.append({"key": key, "label": label, "tip": tip, "group": group, "on": on})
        return out

    @Slot(str, bool)
    def setHandInteraction(self, key, on):
        """One interaction on or off: frametop.conf (ft-screens reads it at start) and ft-screens now
        (the pointer helper's POINTER_ ones: it reloads its settings)."""
        entry = next((e for e in HAND_INTERACTIONS if e[0] == key), None)
        if entry is None:
            return
        write_conf_value(key, entry[2] if on else "0")
        if key.startswith("POINTER_"):   # the pointer helper's: it re-reads frametop.conf
            self._send("reload", HELPER)
        else:
            self._send(f"handsetting {key} {1 if on else 0}", SCREENS)
        self.handsChanged.emit()
        self.message.emit(f"{entry[4]}: {'on' if on else 'off'}", False)

    @Property("QVariantMap", constant=True)
    def spinDistanceRange(self):
        return {"min": SPIN_DISTANCE_MIN, "max": SPIN_DISTANCE_MAX, "step": SPIN_DISTANCE_STEP,
                "default": SPIN_DISTANCE_DEFAULT}

    @Property(float, notify=spinChanged)
    def spinDistance(self):
        """SCREEN_SPIN_DISTANCE as ft-screens takes it: never nearer than 0.9 m (frunner's spot), at most 3."""
        try:
            v = float(read_conf().get("SCREEN_SPIN_DISTANCE", ""))
        except ValueError:
            return SPIN_DISTANCE_DEFAULT
        return min(max(v, SPIN_DISTANCE_MIN), SPIN_DISTANCE_MAX)

    @Slot(float)
    def setSpinDistance(self, value):
        """SCREEN_SPIN_DISTANCE, and to ft-screens now: the next screen the lazy susan brings comes that far."""
        value = format(round(min(max(value, SPIN_DISTANCE_MIN), SPIN_DISTANCE_MAX), 2), "g")
        write_conf_value("SCREEN_SPIN_DISTANCE", value)
        self._send(f"spindistance {value}", SCREENS)
        self.spinChanged.emit()

    @Property("QVariantMap", constant=True)
    def sweepHeadRange(self):
        return {"min": SWEEP_HEAD_MIN, "max": SWEEP_HEAD_MAX, "step": SWEEP_HEAD_STEP, "default": SWEEP_HEAD_DEFAULT}

    @Property(float, notify=spinChanged)
    def sweepHeadTurn(self):
        """HANDS_SWEEP_HEAD_TURN, kept within the slider's range."""
        try:
            v = float(read_conf().get("HANDS_SWEEP_HEAD_TURN", ""))
        except ValueError:
            return SWEEP_HEAD_DEFAULT
        return min(max(v, SWEEP_HEAD_MIN), SWEEP_HEAD_MAX)

    @Slot(float)
    def setSweepHeadTurn(self, value):
        """HANDS_SWEEP_HEAD_TURN, and to ft-screens now: no side-sweep while the head turns faster."""
        value = format(round(min(max(value, SWEEP_HEAD_MIN), SWEEP_HEAD_MAX)), "g")
        write_conf_value("HANDS_SWEEP_HEAD_TURN", value)
        self._send(f"handsetting HANDS_SWEEP_HEAD_TURN {value}", SCREENS)
        self.spinChanged.emit()

    @Property("QVariantMap", constant=True)
    def palmAngleRanges(self):
        return {which: {"min": least, "max": most, "default": default}
                for which, (_key, default, least, most) in PALM_ANGLES.items()}

    @Property("QVariantMap", notify=spinChanged)
    def palmAngles(self):
        """The palm menu's show and hide angles, as ft-screens takes them: it never hides at an angle
        that would show it."""
        conf, out = read_conf(), {}
        for which, (key, default, least, most) in PALM_ANGLES.items():
            try:
                out[which] = min(max(float(conf.get(key, "")), least), most)
            except ValueError:
                out[which] = default
        out["hide"] = max(out["hide"], out["show"])
        return out

    @Slot(str, float)
    def setPalmAngle(self, which, value):
        """One of the palm menu's angles, to frametop.conf and to ft-screens now. The other one moves
        along when this one would pass it."""
        if which not in PALM_ANGLES:
            return
        _key, _default, least, most = PALM_ANGLES[which]
        value = round(min(max(value, least), most))
        other = "hide" if which == "show" else "show"
        new = {which: value}
        if (self.palmAngles[other] < value) if which == "show" else (self.palmAngles[other] > value):
            new[other] = value
        for name, degrees in new.items():
            key = PALM_ANGLES[name][0]
            write_conf_value(key, str(degrees))
            self._send(f"handsetting {key} {degrees}", SCREENS)
        self.spinChanged.emit()

    @Property("QVariantMap", constant=True)
    def grabTimeRanges(self):
        return {which: {"min": least, "max": most, "default": default, "step": GRAB_TIME_STEP}
                for which, (_key, default, least, most) in GRAB_TIMES.items()}

    @Property("QVariantMap", notify=spinChanged)
    def grabThat(self):
        """"Grab that"'s hold and pull times (ms) and its palm turn, as ft-screens reads them: a time that
        isn't a number in its range is the default."""
        conf = read_conf()
        out = {"turn": conf.get(GRAB_TURN, "1") != "0"}
        for which, (key, default, least, most) in GRAB_TIMES.items():
            value = ft_conf.number(conf, key, default, warn=None)
            out[which] = value if least <= value <= most else default
        return out

    @Slot(str, float)
    def setGrabTime(self, which, value):
        """One of "grab that"'s times, to frametop.conf and to ft-screens now."""
        if which not in GRAB_TIMES:
            return
        key, _default, least, most = GRAB_TIMES[which]
        value = round(min(max(value, least), most))
        write_conf_value(key, str(value))
        self._send(f"handsetting {key} {value}", SCREENS)
        self.spinChanged.emit()

    @Slot(bool)
    def setGrabTurn(self, on):
        """HANDS_GRAB_THAT_TURN, and to ft-screens now."""
        write_conf_value(GRAB_TURN, "1" if on else "0")
        self._send(f"handsetting {GRAB_TURN} {1 if on else 0}", SCREENS)
        self.spinChanged.emit()

    # --- Smoother hands mode, 60 fps hand tracking (hands/handsrate.py) ---
    @Property("QVariantMap", notify=handsChanged)
    def handsRate(self):
        """The 60 fps switch: "on" (the cameras are in the 60 Hz mode; while it's being set, what
        was asked), "switching" (being set: head tracking is restarting), "busy" (being set, or
        just set: RATE_COOLDOWN), "note" (what doesn't match) and "warning" (what it costs)."""
        st = handsrate.state(read_conf())
        if self._rate_want is not None:
            st["on"] = self._rate_want
        return dict(st, switching=self._rate_want is not None, busy=self._rate_busy, warning=handsrate.WARNING)

    @Slot(bool)
    def setHandsRate(self, on):
        """handsrate.py on|off --now on the host (it stops XRService there and restarts ft-hands),
        off the UI thread: SteamVR takes some seconds to start head tracking again. One at a time,
        and not again until RATE_COOLDOWN after it."""
        if self._rate_busy:
            return
        self._rate_busy, self._rate_want = True, bool(on)
        self.handsChanged.emit()

        def job():
            try:
                # (twice its wait for SteamVR: each look for XRService takes a while under load)
                r = host("python3", HANDSRATE, "on" if on else "off", "--now", timeout=2 * handsrate.RESTART_WAIT)
                self._rate_want = None  # from here the switch shows what the files say
                self.handsChanged.emit()
                said = (r.stdout.strip() or r.stderr.strip() or "no answer")[:400]
                self.message.emit(said if r.returncode == 0 else handsrate.NAME + ": " + said, r.returncode != 0)
                time.sleep(RATE_COOLDOWN)
            finally:   # whatever went wrong, the switch isn't left held
                self._rate_want, self._rate_busy = None, False
                self.handsChanged.emit()
        threading.Thread(target=job, daemon=True).start()

    # --- the NPU or the CPU (hands/handsnpu.py) ---
    @Property("QVariantMap", notify=handsChanged)
    def handsNpu(self):
        """Where the landmark model runs: "npu" (the choice; while it's being set, what was asked),
        "available" (the NPU service is there), "busy" (being set) and "note" (why the NPU isn't
        what runs)."""
        st = handsnpu.state(read_conf())
        if self._npu_want is not None:
            st["npu"] = self._npu_want
        return dict(st, busy=self._npu_want is not None)

    @Slot(bool)
    def setHandsNpu(self, npu):
        """handsnpu.py npu|cpu --now on the host (it restarts ft-hands there), off the UI thread.
        One at a time, and nothing for the choice it already shows (picking the same row again
        would restart hand tracking for nothing)."""
        if self._npu_want is not None or handsnpu.state(read_conf())["npu"] == bool(npu):
            return
        self._npu_want = bool(npu)
        self.handsChanged.emit()

        def job():
            try:
                r = host("python3", HANDSNPU, "npu" if npu else "cpu", "--now")
                said = (r.stdout.strip() or r.stderr.strip() or "no answer")[:400]
                self.message.emit(said, r.returncode != 0)
            finally:   # whatever went wrong, the choice shows what the file says again
                self._npu_want = None
                self.handsChanged.emit()
        threading.Thread(target=job, daemon=True).start()

    # --- models (hands and eyes: models/catalog.py) ---
    def _model_view(self, kind):
        """The picker's view of a kind: the catalog's entries as options, a "latest" one first (it
        follows new versions), which one the settings pick ("choice") and which version runs ("running")."""
        try:
            v = model_catalog.view(kind)
        except (OSError, ValueError, model_catalog.CatalogError) as e:
            return {"error": f"The {kind} model list didn't load: {e}", "options": [], "metrics": []}
        conf = read_conf()
        by = {m["name"]: m for m in v["models"]}
        choice = v["setting"]
        note = ""
        if kind == "eyes" and self.gazeTracker == "steam":
            choice = "steamvr"
        elif "/" in choice:
            note = f"EYES_MODEL is a folder of your own ({choice}); pick one here to replace it."
            choice = ""
        if kind == "hands" and (os.environ.get("FT_HANDS_MODELS") or conf.get("HANDS_MODELS")):
            note = ("HANDS_MODELS in frametop.conf names a folder of its own, and ft-hands uses that instead "
                    "of what's picked here. Remove it to use this choice.")
        running = v["latest"] if choice == "latest" else choice
        if kind == "hands" and choice == "latest":
            # hands/models.sh keeps latest in hands/models/student, on its own pin.
            here = ""
            try:
                with open(os.path.join(REPO, "hands", "models", "student", "PIN")) as f:
                    here = next((ln.split()[1] for ln in f if ln.startswith("model ")), "")
            except (OSError, IndexError):
                pass
            running = here or "stock"
            if not here:
                note = note or (f"This install has no fine-tuned models yet, so stock runs: {v['latest']} comes "
                                "when hand tracking next starts online (hands/models.sh).")
            elif here != v["latest"]:
                note = note or f"This install still has {here}: {v['latest']} comes when hand tracking next starts."
        elif kind == "eyes" and choice == "latest":
            running = v["resolved"]["name"] or "classic"
            if not v["resolved"]["folder"]:
                note = note or f"{v['latest']} isn't downloaded yet: the classic tracker runs until it is."
        # One row a version. The latest version's row is "latest": picking it follows updates. Set by
        # name in frametop.conf, it shows on that row as pinned (not following) until picked here.
        pinned = choice == v["latest"]
        if pinned:
            choice = "latest"
            setting = "HANDS_MODEL" if kind == "hands" else "EYES_MODEL"
            note = note or (f"{setting} in frametop.conf names {v['latest']}, so it stays on {v['latest']} when a "
                            "newer version comes. Use this to follow updates.")
        opts = []
        for m in v["models"]:
            tag = MODEL_TAGS.get(m["status"]) or MODEL_KIND_TAGS.get(m["kind"], "")
            if m["name"] == v["latest"]:
                opts.append(dict(m, name="latest", target=m["name"], follows=True,
                                 tag=(tag + "  ·  " if tag else "") + "Latest",
                                 installed=True if kind == "hands" else m["installed"]))
            else:
                opts.append(dict(m, target=m["name"], follows=False, tag=tag))
        for o in opts:
            o["bench"] = {k: (None if val is None else float(val)) for k, val in o["bench"].items()}
        checked = time.strftime("%H:%M", time.localtime(v["checked"])) if v["checked"] else ""
        return {"options": opts, "metrics": v["metrics"], "byName": by, "latest": v["latest"],
                "baseline": v["baseline"], "choice": choice, "pinned": pinned, "running": running, "note": note,
                "source": v["source"], "checked": checked, "error": ""}

    def _models_update(self):
        self._model_views = {k: self._model_view(k) for k in ("hands", "eyes")}
        self.modelsChanged.emit()

    @Property("QVariantMap", notify=modelsChanged)
    def handModels(self):
        if "hands" not in self._model_views:   # (no signal from inside a getter: a binding loop)
            self._model_views["hands"] = self._model_view("hands")
        return self._model_views["hands"]

    @Property("QVariantMap", notify=modelsChanged)
    def eyeModels(self):
        if "eyes" not in self._model_views:   # (no signal from inside a getter: a binding loop)
            self._model_views["eyes"] = self._model_view("eyes")
        return self._model_views["eyes"]

    @Property("QVariantMap", notify=modelsChanged)
    def modelBusy(self):
        return self._model_busy

    def _model_job(self, kind, work):
        """Run a download (or a catalog check) off the UI thread, one per kind at a time."""
        if self._model_busy[kind]:
            return

        def job():
            try:
                work()
            except (OSError, ValueError, model_catalog.CatalogError) as e:
                self.message.emit(str(e), True)
            finally:
                self._model_busy[kind] = ""
                self._models_update()
        self._model_busy[kind] = "working…"
        self.modelsChanged.emit()
        threading.Thread(target=job, daemon=True).start()

    def _busy(self, kind, text):
        self._model_busy[kind] = text
        self.modelsChanged.emit()

    @Slot()
    def reloadModels(self):
        """Read the catalogs and the downloads again (the pages call it when they open)."""
        self._models_update()

    @Slot(str)
    def refreshModels(self, kind):
        """The kind's catalog from GitHub (this install's branch): new versions and notes."""
        if kind not in model_catalog.SPECS:
            return

        def work():
            self._busy(kind, "checking for new versions…")
            ok, msg = model_catalog.refresh(kind)
            self.message.emit(("Hand" if kind == "hands" else "Eye") + " models: " + msg, not ok)
        self._model_job(kind, work)

    @Slot(str, str)
    def useModel(self, kind, name):
        """Pick a model: download it first if it needs that, then write the setting and apply it.
        hands: HANDS_MODEL (latest, stock or a version), and hand tracking restarts to load it.
        eyes: steamvr is GAZE_TRACKER=steam; anything else is our tracker (GAZE_TRACKER=own) with
        EYES_MODEL (classic, latest or a version), which the gaze service applies (it restarts ft-eyes)."""
        if kind not in model_catalog.SPECS or not (name == "latest" or model_catalog.NAME.fullmatch(name)):
            return
        view = self._model_views.get(kind) or self._model_view(kind)
        target = view["latest"] if name == "latest" else name
        e = view["byName"].get(target)
        if e is None:
            return

        def work():
            if not e["builtin"] and not (kind == "hands" and name == "latest"):
                if not e["usable"]:
                    raise model_catalog.CatalogError(f"{target} needs a newer Frametop")
                if not e["installed"]:
                    model_catalog.fetch(kind, target, progress=lambda t: self._busy(kind, t + "…"))
            if kind == "hands":
                write_conf_value("HANDS_MODEL", name)
                running = self._restart_hands()
                self.message.emit(f"Hand model: {e['title']}" + (", hand tracking restarted" if running
                                                                  else " (used when hand tracking starts)"), False)
            elif name == "steamvr":
                self._set_gaze("GAZE_TRACKER", "steam", "Eye tracker: SteamVR's")
            else:
                write_conf_value("EYES_MODEL", name)
                self._set_gaze("GAZE_TRACKER", "own", f"Eye tracker: {e['title']}"
                               + ("" if e["builtin"] else " (calibrate it once: each net keeps its own calibration)"))
        self._model_job(kind, work)

    @Slot(str, str)
    def removeModel(self, kind, name):
        """Delete a downloaded version (not the one in use)."""
        view = self._model_views.get(kind) or self._model_view(kind)
        if kind not in model_catalog.SPECS or name in (view["running"], view["choice"]):
            return
        if model_catalog.remove(kind, name):
            self.message.emit(f"Removed the download of {name}", False)
        self._models_update()

    # --- bluetooth ---
    @Property("QVariantList", notify=bluetoothChanged)
    def bluetooth(self):
        return self._bluetooth

    @Slot()
    def refreshBluetooth(self):
        """Reads the paired devices (bluetoothctl on the host, up to 20 s each) off the UI thread."""
        if self._bluetooth_busy:
            return
        self._bluetooth_busy = True
        threading.Thread(target=self._bluetooth_job, daemon=True).start()

    def _bluetooth_job(self, fixes=False):
        """Off the UI thread: the fixes (pkexec waits for its password prompt: up to host()'s
        20 s) if asked, then the devices; _bluetooth_read always follows, so busy ends."""
        devices = self._bluetooth
        try:
            if fixes:
                result = host("pkexec", "/etc/steamframe/bt-fixups.sh")
                if result.returncode == 0:
                    self.message.emit("Bluetooth fixes applied: " + " ".join(result.stdout.split())[:120], False)
                else:
                    self.message.emit("Couldn't apply the Bluetooth fixes: " + (result.stderr.strip() or "cancelled")[:160], True)
            devices = self._read_bluetooth()
        except Exception as e:
            self.message.emit(f"Couldn't read Bluetooth: {e}", True)
        finally:
            self._bluetoothRead.emit(devices)

    def _bluetooth_read(self, devices):
        self._bluetooth_busy = False
        self._bluetooth = devices
        self.bluetoothChanged.emit()

    @staticmethod
    def _read_bluetooth():
        devices = []
        listing = host("bluetoothctl", "devices", "Paired")
        for line in listing.stdout.splitlines():
            parts = line.split(" ", 2)
            if len(parts) < 3 or parts[0] != "Device":
                continue
            info = host("bluetoothctl", "info", parts[1]).stdout
            battery = re.search(r"Battery Percentage: \S+ \((\d+)\)", info)
            devices.append({"address": parts[1], "name": parts[2],
                            "connected": "Connected: yes" in info,
                            "battery": int(battery.group(1)) if battery else -1})
        return devices

    @Slot()
    def applyBluetoothFixes(self):
        if not os.path.exists("/run/host/etc/steamframe/bt-fixups.sh") and not os.path.exists("/etc/steamframe/bt-fixups.sh"):
            # The unit outlives the script: SteamOS updates keep /etc's units, not what they run.
            if any(os.path.exists(r + "/etc/systemd/system/steamframe-bt-fixups.service") for r in ("/run/host", "")):
                self.message.emit("A SteamOS update deleted the Bluetooth fixes: reinstall them with "
                                  "setup/bluetooth/install.sh install", True)
            else:
                self.message.emit("Bluetooth fixes aren't installed (setup/bluetooth/install.sh)", True)
            return
        if self._bluetooth_busy:
            self.message.emit("Still reading the Bluetooth devices: try again in a moment", False)
            return
        self._bluetooth_busy = True
        threading.Thread(target=self._bluetooth_job, args=(True,), daemon=True).start()
