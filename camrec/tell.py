"""Tell the wearer what the camera recorder did: a sound in the headset, and a notification on
the Frametop desktop. A recording is started from a button with the desktop out of view, so the
sound is what says it worked.
"""
import os
import subprocess

SOUNDS = "/usr/share/sounds/freedesktop/stereo/"
SOUND = {"start": "device-added.oga", "stop": "device-removed.oga", "saved": "complete.oga",
         "error": "dialog-error.oga"}


def frametop_bus():
    """The Frametop desktop's D-Bus (from its plasmashell, as hands/ft-camwatch finds it), or None."""
    for pid in filter(str.isdigit, os.listdir("/proc")):
        try:
            with open(f"/proc/{pid}/comm") as f:
                if f.read().strip() != "plasmashell":
                    continue
            with open(f"/proc/{pid}/environ", "rb") as f:
                env = dict(kv.split(b"=", 1) for kv in f.read().split(b"\0") if b"=" in kv)
        except OSError:
            continue
        if env.get(b"XDG_RUNTIME_DIR", b"").endswith(b"/frametop") and b"DBUS_SESSION_BUS_ADDRESS" in env:
            return env[b"DBUS_SESSION_BUS_ADDRESS"].decode()
    return None


def say(text, sound=None, problem=False):
    """Print it, notify and play SOUND's cue. Nothing here fails the caller."""
    print(text, flush=True)
    quiet = dict(stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    runtime = f"/run/user/{os.getuid()}"
    try:
        bus = frametop_bus()
        if bus:
            subprocess.run(["notify-send", "-a", "Frametop", "-i", "camera-video", *(["-u", "critical"] if problem else []),
                            "Camera recording", text], env=dict(os.environ, DBUS_SESSION_BUS_ADDRESS=bus), timeout=10, **quiet)
        # Waited for: a unit that ends right after saying something takes its sound with it.
        if sound in SOUND and os.path.exists(SOUNDS + SOUND[sound]):
            subprocess.run(["pw-play", SOUNDS + SOUND[sound]], env=dict(os.environ, XDG_RUNTIME_DIR=runtime), timeout=5, **quiet)
    except (OSError, subprocess.TimeoutExpired):
        pass
