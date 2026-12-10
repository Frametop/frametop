"""Whether a Steam game reads its controller through Steam Input's own actions (vrpad.py asks, for a
game on a Frametop panel).

Such a game ships its action list, controller_config/game_actions_<app id>.vdf in its install
folder, and asks Steam for "the Joystick action" instead of reading a pad's stick, so gamepad mode
gives it a pad that Steam itself takes (vrpad.ACTIONS).

The folders are Steam's own layout (steamapps/libraryfolders.vdf, appmanifest_<app id>.acf), read
and never written; scripts/update-check.py has the retest hint.
"""

import os
import re

STEAM = "~/.local/share/Steam"


def _values(path, key):
    """Every "key" "value" in a Steam text file ("" when it can't be read)."""
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            return re.findall(r'"%s"\s+"([^"]*)"' % re.escape(key), f.read())
    except OSError:
        return []


def install_dir(app, steam=STEAM):
    """The folder Steam installed `app` in, or None."""
    steam = os.path.expanduser(steam)
    for library in [steam, *_values(os.path.join(steam, "steamapps", "libraryfolders.vdf"), "path")]:
        for name in _values(os.path.join(library, "steamapps", f"appmanifest_{int(app)}.acf"), "installdir"):
            path = os.path.join(library, "steamapps", "common", name)
            if os.path.isdir(path):
                return path
    return None


def native(app, steam=STEAM):
    """`app` (a Steam app id) ships a Steam Input action list: it reads its controller through
    Steam Input's actions."""
    folder = install_dir(app, steam) if app else None
    return bool(folder) and os.path.isfile(os.path.join(folder, "controller_config", f"game_actions_{int(app)}.vdf"))
