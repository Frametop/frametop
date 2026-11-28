#!/usr/bin/env python3
"""camsize: SteamVR's colour cameras at their full size, as one switch.

The Arcturus camera module's sensors are 2464x2464. Its installer has SteamVR bin them 2x2 for
Room View (enableV2H2Binning in captureSessionSettings.passthroughCameras of SteamVR's
XRServiceSettings.json), so XRService streams 1232x1232 pictures, and those are all a recorder
that reads SteamVR's stream can get. On, both binning keys are false: XRService streams whole
2464x2464 pictures at 60 a second (measured 2026-11-28, camrec/README.md), Room View shows them,
and ft-camrec records them. Off puts back what the keys were before `on` (kept in
~/.config/frametop/camsize.json), or the installer's binning when nothing was kept.

XRService reads the file as it starts. --now stops it so SteamVR starts a new one: head tracking
drops for about 15 seconds, as with hands/handsrate.py, whose restart this uses. Without --now
the size changes when SteamVR next starts.

The settings file is SteamVR's: its other keys are kept, it is written by a temp file and a
rename, and one that doesn't read is never written over.

  python3 camrec/camsize.py status [--json]   # on or off
  python3 camrec/camsize.py on|off [--now]    # exit 1: not written, or not applied; it says which

On the host, system Python, standard library only.
"""
import json
import os
import sys

HERE = os.path.dirname(os.path.realpath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "conf"))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "hands"))
import ft_store  # noqa: E402  (write_json: a temp file, fsync and a rename)
import handsrate  # noqa: E402  (XRService's settings path, and its restart)

XR_PATH = handsrate.XR_PATH
BEFORE_PATH = os.path.expanduser("~/.config/frametop/camsize.json")
SECTION, CAMERAS = "captureSessionSettings", "passthroughCameras"
FULL = {"automaticV2H2BinningControl": False, "enableV2H2Binning": False}
BINNED = {"automaticV2H2BinningControl": False, "enableV2H2Binning": True}   # the module's installer


class SizeError(RuntimeError):
    """The switch couldn't be read, written or applied; its text says which, for the user."""


def read_settings(path=XR_PATH):
    """XRService's settings ({} without a file). SizeError when it isn't JSON shaped as this edits it."""
    try:
        with open(path, encoding="utf-8") as f:
            text = f.read()
        data = json.loads(text) if text.strip() else {}
    except FileNotFoundError:
        return {}
    except (OSError, ValueError) as e:
        raise SizeError(f"{path} doesn't read ({e})") from None
    section = data.get(SECTION, {}) if isinstance(data, dict) else None
    if not isinstance(section, dict) or not isinstance(section.get(CAMERAS, {}), dict):
        raise SizeError(f"{path} isn't XRService's settings as Frametop knows them "
                        f"({SECTION}.{CAMERAS} isn't a JSON object)")
    return data


def binning_of(data):
    """The binning keys that are set ({}: SteamVR's own choice)."""
    cameras = data.get(SECTION, {}).get(CAMERAS, {})
    return {k: cameras[k] for k in FULL if k in cameras}


def is_on(path=XR_PATH):
    return binning_of(read_settings(path)) == FULL


def write_binning(mode, path=XR_PATH):
    data = read_settings(path)
    cameras = data.setdefault(SECTION, {}).setdefault(CAMERAS, {})
    for key in FULL:
        cameras.pop(key, None)
    cameras.update(mode)
    try:
        ft_store.write_json(path, data, indent=4)
    except OSError as e:
        raise SizeError(f"{path} couldn't be written ({e})") from None


def switch(on, host=None, xr_path=XR_PATH, before_path=BEFORE_PATH):
    """Write the binning keys for ON or off. With a host, apply them now. The text to show."""
    now = binning_of(read_settings(xr_path))
    if on and now != FULL:
        try:
            os.makedirs(os.path.dirname(before_path), exist_ok=True)
            ft_store.write_json(before_path, {"before": now})
        except OSError as e:
            raise SizeError(f"{before_path} couldn't be written ({e}), so nothing was changed") from None
        write_binning(FULL, xr_path)
    elif not on and now == FULL:
        kept = ft_store.load_json(before_path, {})
        before = kept.get("before") if isinstance(kept, dict) else None
        write_binning(before if isinstance(before, dict) and before != FULL else BINNED, xr_path)
    elif host is None:
        return "The colour cameras' full size was " + ("on" if on else "off") + " already."
    said = "The colour cameras' full size is " + ("on." if on else "off.")
    if host is None:
        return said + " It counts from SteamVR's next start."
    try:
        return said + " " + handsrate.restart_tracking(host)[1].replace("camera mode", "camera size")
    except handsrate.RateError as e:
        raise SizeError(f"The setting is written, but {e}") from None


def main(argv, xr_path=XR_PATH, before_path=BEFORE_PATH):
    cmd = argv[0] if argv else "status"
    try:
        if cmd == "status" and argv[1:] in ([], ["--json"]):
            on = is_on(xr_path)
            print(json.dumps({"on": on}) if "--json" in argv else "full-size colour cameras: " + ("on" if on else "off"))
            return 0
        if cmd in ("on", "off") and argv[1:] in ([], ["--now"]):
            print(switch(cmd == "on", handsrate.Host() if "--now" in argv else None, xr_path, before_path))
            return 0
    except (SizeError, ft_store.StoreError) as e:
        print(f"camsize: {e}", file=sys.stderr)
        return 1
    print("usage: camsize.py status [--json] | on [--now] | off [--now]", file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
