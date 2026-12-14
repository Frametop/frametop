"""The parts the Frametop Installer offers as checkboxes, and the get.sh options they turn into.

Every part is ticked by default but the Hand Recorder and FrameSpace's demo apps, opt-ins (ticked
when they're installed already: ui.py). The install runs get.sh --release --yes, so a part that
--yes installs by itself is left out with its --no- option, and a part --yes leaves out (Frametop
Together, the Bluetooth fixes, the Hand Recorder, FrameSpace's demo apps) is put in with its own
option. A release takes only the options its install-release.sh knows: frametop-release.json lists
them (install_options, from pack/release-info.py); older releases don't, and supported_options()
works them out instead.
installer/tests/test_options.py checks this table against install.sh, get.sh and
install-release.sh, so it can't drift from them.
"""
import re
from dataclasses import dataclass


@dataclass(frozen=True)
class Part:
    key: str
    title: str
    detail: str
    off: str = ""          # the option that leaves it out
    on: str = ""           # the option that puts it in (a part --yes leaves out)
    sudo: bool = False     # needs your password
    needs: str = ""        # the part it needs (unticked, this one goes too)
    added: bool = False    # releases before it don't have it: absent where off isn't taken
    default: bool = True   # ticked until you change it
    # Releases that don't take `on` yet: --yes installs it, and leaves it out with this part (unticked,
    # this one goes too). Its own --no- option still leaves it out there.
    needs_before_on: str = ""


PARTS = (
    Part("voice", "Voice dictation",
         "Local speech-to-text (Parakeet and whisper) via Right Ctrl or left d-pad down. Nothing leaves "
         "the headset. Downloads ~870 MB of speech models.", off="--no-voice"),
    Part("hands", "Hand tracking (experimental)",
         "Poke, pinch, and grab screens with bare hands using the headset's tracking cameras.",
         off="--no-hands", sudo=True),
    Part("npu", "NPU hand tracking (recommended)",
         "Offloads the hand-tracking model to the headset's NPU to save CPU for VR, falling back to CPU "
         "automatically if unavailable. Installs a small system service.",
         off="--no-npu", sudo=True, needs="hands", added=True),
    Part("hand_recorder", "Hand Recorder",
         "Record hand rounds for Frametop's open hand-tracking dataset. Nothing leaves the headset until "
         "you click Upload. It doesn't need hand tracking.", on="--hand-recorder", off="--no-hand-recorder",
         sudo=True, default=False, needs_before_on="hands"),
    Part("gaze", "Eye tracking / Gaze mode (experimental)",
         "Moves the pointer where you look. Enable and calibrate it on the Eye tracking page of Frametop "
         "Settings.", off="--no-gaze"),
    Part("eye_tracker", "Frametop eye tracker",
         "Higher-accuracy custom eye tracker for gaze mode. Installs a small system frame-grabber service.",
         off="--no-eye-tracker", sudo=True, needs="gaze"),
    Part("eye_recorder", "Eye Recorder",
         "Record eye rounds for Frametop's eye-tracking dataset. Uploads are encrypted and only sent when "
         "you click Upload.", off="--no-eye-recorder", needs="eye_tracker"),
    Part("keyboard", "Frametop keyboard (Full Keyboard)",
         "On-screen keyboard for desktop screens, remote displays, and Steam menus. Uncheck only if you "
         "maintain your own Full Keyboard install.", off="--no-keyboard"),
    Part("together", "Frametop Together (experimental)",
         "Shared rooms with avatars, voice, and screen sharing for up to 4 Steam Frames over Tailscale. "
         "Stays off until enabled in Frametop Settings.",
         on="--together", off="--no-together"),
    Part("bluetooth", "Bluetooth fixes",
         "Lets Bluetooth LE mice and keyboards (such as the Swiftpoint Z3) reconnect automatically after "
         "sleep. Installs system files and a system service.", on="--bluetooth", off="--no-bluetooth", sudo=True),
    Part("camera", "Camera recording (Arcturus camera module)",
         "Adds Start/Stop Camera Recording to the Frametop menu to capture both Arcturus colour cameras "
         "at full 2464x2464 / 60 fps without opening the camera app.",
         off="--no-camera", sudo=True, added=True),
    Part("framespace_demo", "FrameSpace demo apps (experimental)",
         "Blocks, Dicer and FishSlop AR: apps in a 3D space shared with your screens, from FrameSpace's newest "
         "release (about 60 MB). Open them from the menu or FRunner; FrameSpace's own uninstall.sh removes them.",
         on="--framespace-demo", off="--no-framespace-demo", added=True, default=False),
)
BY_KEY = {p.key: p for p in PARTS}

# What every release since 0.3.0 takes (0.3.0's install-release.sh): the fallback when neither
# frametop-release.json nor the release's own install-release.sh says.
BASELINE = ("--no-voice", "--no-hands", "--no-hand-recorder", "--no-eye-tracker", "--no-eye-recorder",
            "--no-bluetooth", "--bluetooth")
# install-release.sh's line that passes options on, before it kept them in INSTALL_OPTIONS
_OLD_CASE = re.compile(r"^\s*((?:--[a-z-]+\|)*--[a-z-]+)\)\s*pass\+=", re.M)
_NEW_LIST = re.compile(r"^INSTALL_OPTIONS=\(([^)]*)\)", re.M)


def options_from_script(text):
    """The options an install-release.sh passes to install.sh, read from its source, or None."""
    m = _NEW_LIST.search(text)
    if m:
        return tuple(m[1].split())
    for m in _OLD_CASE.finditer(text):
        opts = tuple(m[1].split("|"))
        if "--no-voice" in opts:
            return opts
    return None


def supported_options(release_json, script_text=None):
    """The install options a release takes: its frametop-release.json's list, else what its
    install-release.sh's source shows, else BASELINE."""
    listed = release_json.get("install_options") if isinstance(release_json, dict) else None
    if isinstance(listed, list) and all(isinstance(o, str) for o in listed):
        return tuple(listed)
    if script_text:
        found = options_from_script(script_text)
        if found:
            return found
    return BASELINE


def old_style(part, supported):
    """Does this release install the part as it did before it took `on` (--yes puts it in)?"""
    return bool(part.on and part.needs_before_on and part.on not in supported)


def needs(part, supported):
    """The key of the part this one needs in this release, or ''."""
    return part.needs_before_on if old_style(part, supported) else part.needs


def availability(part, supported):
    """'choice' (a checkbox), 'always' (the release installs it, and can't leave it out), or
    'absent' (the release doesn't have it)."""
    if part.on and not old_style(part, supported):
        return "choice" if part.on in supported and (not part.off or part.off in supported) else "absent"
    if part.off in supported:
        return "choice"
    return "absent" if part.added else "always"


def effective(picked, supported):
    """Picked parts with the ones whose part they need left out, and 'always' parts in."""
    out = {}
    for part in PARTS:
        kind = availability(part, supported)
        if kind == "absent":
            on = False
        elif kind == "always":
            on = True
        else:
            on = bool(picked.get(part.key, part.default))
        need = needs(part, supported)
        if need and not out[need]:
            on = False   # install.sh leaves it out with the part it needs
        out[part.key] = on
    return out


def boxes(wanted, supported):
    """What the box of each part that needs another listed part shows, {key: (ticked, can_change)}:
    unticked and locked while the part it needs is off, and what was picked for it once that's on."""
    on = effective(wanted, supported)
    out = {}
    for part in PARTS:
        need = needs(part, supported)
        if (need and availability(part, supported) != "absent"
                and availability(BY_KEY[need], supported) != "absent"):
            parent_on = on[need]
            out[part.key] = (bool(wanted.get(part.key, part.default)) and parent_on, parent_on)
    return out


def install_flags(picked, supported):
    """get.sh's options for these picks: --yes, then a --no- for each part left out and an
    option for each part --yes would leave out."""
    flags = ["--yes"]
    on = effective(picked, supported)
    for part in PARTS:
        kind = availability(part, supported)
        if kind != "choice":
            continue
        if on[part.key]:
            if part.on and not old_style(part, supported):
                flags.append(part.on)
        else:
            flags.append(part.off)
    return flags


def needs_password(picked, supported):
    return any(on and BY_KEY[key].sudo for key, on in effective(picked, supported).items())
