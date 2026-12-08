#!/usr/bin/env python3
"""handsvrgames: state and CLI for experimental skeletal hands in VR games (HANDS_VR_GAMES).

When HANDS_MODEL=leeroy-exp and HANDS_VR_GAMES=1 in ~/.config/frametop.conf, ft-hands-ume
watches SteamVR's active scene app (conf/vrscene.h):
  - Frametop desktop / outside VR games: sends nothing; driver_fht stays disconnected so it never
    fights ft_pointer for lasers or clicks.
  - Standalone Frame VR games: streams UmeFrame wire::Packet frames on 127.0.0.1:27870 to the
    installed fht SteamVR driver (full 31-bone XR_EXT_hand_tracking + controller handover).
  - Steam Link PCVR: keeps the Frame's local driver_fht dormant (avoiding Steam Link's controller
    role conflict) and streams straight to an auto-discovered or configured PC driver_fht.

ft-hands-ume reloads HANDS_VR_GAMES live (~1 s), so toggling takes effect without restarting
hand tracking or SteamVR once driver_fht is registered and loaded.
"""
import json
import os
import sys

HERE = os.path.dirname(os.path.realpath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "conf"))
sys.path.insert(0, HERE)
import ft_conf  # noqa: E402
import handsmode  # noqa: E402

KEY = "HANDS_VR_GAMES"
CONF_PATH = handsmode.CONF_PATH
DRIVER_REL = os.path.join(".local", "share", "frametop", "fht")
DRIVER_SO_REL = os.path.join(DRIVER_REL, "bin", "linuxarm64", "driver_fht.so")
VRPATH_REL = os.path.join(".config", "openvr", "openvrpaths.vrpath")


def is_on(value):
    """Whether HANDS_VR_GAMES's string value counts as enabled (matches ft-hands-ume)."""
    return value.strip().lower() in ("1", "true", "on", "yes")


def driver_installed(home=None):
    """Whether the ARM64 driver_fht.so binary is installed in ~/.local/share/frametop/fht."""
    base = os.path.expanduser("~") if home is None else home
    return os.path.isfile(os.path.join(base, DRIVER_SO_REL))


def driver_registered(home=None):
    """Whether ~/.local/share/frametop/fht is registered in SteamVR's openvrpaths.vrpath."""
    base = os.path.expanduser("~") if home is None else home
    vrpath = os.path.join(base, VRPATH_REL)
    want = os.path.realpath(os.path.join(base, DRIVER_REL))
    try:
        with open(vrpath, encoding="utf-8") as f:
            data = json.load(f)
    except (OSError, ValueError):
        return False
    drivers = data.get("external_drivers") or []
    if not isinstance(drivers, list):
        return False
    for entry in drivers:
        if not isinstance(entry, str):
            continue
        if os.path.realpath(entry) == want or entry.rstrip("/").endswith("/frametop/fht"):
            return True
    return False


def state(conf=None, conf_path=CONF_PATH, home=None):
    """{"on", "model_ok", "installed", "registered", "ready", "note"} for Settings and CLI."""
    conf = ft_conf.read(conf_path) if conf is None else conf
    on = is_on(conf.get(KEY, ""))
    model_ok = conf.get("HANDS_MODEL", "").strip() == "leeroy-exp"
    installed = driver_installed(home)
    registered = driver_registered(home)
    ready = installed and registered
    if not model_ok:
        note = "Select Leeroy's experimental under Model above to use skeletal hands in VR games."
    elif not ready:
        note = ("Install and register the fht SteamVR driver first "
                "(hands/umeframe/driver/install.sh install), then restart SteamVR once.")
    elif on:
        note = ("Dormant on the Frametop desktop (no laser conflict). Uses 31-bone skeletal hands "
                "automatically in standalone VR games, and streams directly to a PC running "
                "UmeFrame's driver over Steam Link. Yields automatically when you hold a controller.")
    else:
        note = ("Dormant on the Frametop desktop. Turn on to activate 31-bone skeletal hands "
                "automatically in standalone VR games and Steam Link PCVR (applies live).")
    return {
        "on": on,
        "model_ok": model_ok,
        "installed": installed,
        "registered": registered,
        "ready": ready,
        "note": note,
    }


def main(argv, conf_path=CONF_PATH, home=None):
    cmd = argv[0] if argv else "status"
    if cmd == "status" and argv[1:] in ([], ["--json"]):
        st = state(None, conf_path, home)
        if "--json" in argv:
            print(json.dumps(st))
        else:
            print(f"vr-games hands: {'on' if st['on'] else 'off'} "
                  f"(model={'ok' if st['model_ok'] else 'other'}, "
                  f"driver={'ready' if st['ready'] else 'not installed'})")
            print(st["note"])
        return 0
    if cmd in ("on", "off") and argv[1:] == []:
        ft_conf.set_value(KEY, "1" if cmd == "on" else "0", conf_path)
        print(f"VR game skeletal hands: {cmd} (applies live).")
        return 0
    print("usage: handsvrgames.py status [--json] | on | off", file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
