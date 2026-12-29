"""ft_shortcut_focus: which windows get the keyboard shortcuts while they're focused.

A window on this list gets every key while you type in it, Meta (Super) combinations and a tap of
Meta too, and Frametop's shortcuts and Plasma's wait. Any other window leaves them to Frametop, and
what Frametop doesn't bind to Plasma. RESERVED's actions stay Frametop's everywhere.

Two kinds are on the list, each with a switch in Frametop Settings (App shortcuts) and in its panel's
bar menu, kept in the input rules (~/.config/frametop-input.json):

    "shortcut_focus": {"apps": {"<app>": bool}, "computers": {"<computer>": bool}}

An app is a desktop file's name without .desktop (or, with none, the window's app id or class), or an
app panel's program (docs/app-panels.md). With no entry it's on if the app asks for it: its desktop
file says X-Frametop-Shortcuts=app, or its panel says "shortcuts desktop". A computer is a remote
display's, by its name in the layout, all of its displays together; with no entry it's on. A single
window of a computer's is never on the list: it sits among Frametop's own.

The input relay (input/input-relay.py) goes by it for remote displays and app panels, ft-floatd
(float/ft_appkeys.py) for windows on the desktop, and Frametop Settings (input-settings/) edits it.
Standard library only, and only Watched and save touch a file.
"""
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ft_store  # noqa: E402  (the rules file, read and written safely)
from ft_input_actions import VOICE_ACTIONS  # noqa: E402

RULES_KEY = "shortcut_focus"
APPS, COMPUTERS = "apps", "computers"
ENTRY_KEY = "X-Frametop-Shortcuts"  # in an app's desktop file: "app" asks for the shortcuts

# Frametop's whatever is focused: the way out of stuck keys, and dictation, whose text goes to the
# focused window anyway. (The volume keys never get this far.)
RESERVED = frozenset({"release_keys", *VOICE_ACTIONS})


def choice(rules, table, key):
    """The user's own switch for an app or a computer: True, False, or None when they never set it."""
    focus = rules.get(RULES_KEY) if isinstance(rules, dict) else None
    entries = focus.get(table) if isinstance(focus, dict) else None
    on = entries.get(key) if isinstance(entries, dict) else None
    return on if isinstance(on, bool) else None


def app_gets(rules, app, asks):
    """Whether an app gets the shortcuts while it's focused. asks: the app says it wants them."""
    own = choice(rules, APPS, app)
    return bool(asks) if own is None else own


def computer_gets(rules, computer):
    """Whether a computer gets them while one of its displays is focused."""
    return choice(rules, COMPUTERS, computer) is not False


def put(rules, table, key, on):
    """Set a switch in the rules, in place; on None takes the entry away (the default again)."""
    focus = rules.get(RULES_KEY)
    if not isinstance(focus, dict):
        focus = rules[RULES_KEY] = {}
    if not isinstance(focus.get(table), dict):
        focus[table] = {}
    if on is None:
        focus[table].pop(key, None)
    else:
        focus[table][key] = bool(on)


def save(path, table, key, on, wait=0.2):
    """put, in the rules file, under its lock. Raises OSError or ft_store.StoreError: nothing saved. wait:
    seconds for another program to let go of the lock; short, because the input relay's loop, which every
    key goes through, stands still for it."""
    with ft_store.locked(path, wait):
        rules = ft_store.load_json_strict(path, {}, ft_store.is_object)
        put(rules, table, key, on)
        ft_store.write_json(path, rules, indent=2, newline=False)


def asks(value):
    """Whether a desktop file's ENTRY_KEY line (its value, or None) asks for the shortcuts."""
    return (value or "").strip().lower() == "app"


def _hosts(layout):
    hosts = layout.get("hosts") if isinstance(layout, dict) else None
    return [h for h in hosts if isinstance(h, dict)] if isinstance(hosts, list) else []


def _name(host):
    return str(host.get("name") or host.get("address") or "")


def computers(layout):
    """The names of the computers in the layout (~/.config/frametop-layout.json), in its order."""
    return list(dict.fromkeys(filter(None, map(_name, _hosts(layout)))))


def computer_of(layout, client, target=""):
    """The computer a remote display is of, by the client name its stream has; the client name itself
    for one the layout doesn't know. target: its ADDRESS or ADDRESS:PORT, for two computers whose
    displays have the same client name. Not by a display's id: one computer's can be another's client name."""
    found = []
    for host in _hosts(layout):
        displays = host.get("displays")
        if any(isinstance(d, dict) and client == d.get("client") for d in (displays if isinstance(displays, list) else ())):
            found.append(host)
    at = [h for h in found if target and h.get("address") in (target, target.rsplit(":", 1)[0])]
    return next((_name(h) for h in at or found if _name(h)), client)


class Watched:
    """A JSON file as it is now, read again only when it changed; {} without one. One that
    doesn't read (a mistake made in it by hand) leaves what was read before."""

    def __init__(self, path):
        self.path = path
        self.stamp, self.data = None, {}

    def __call__(self):
        try:
            st = os.stat(self.path)
            stamp = (st.st_ino, st.st_size, st.st_mtime_ns)
        except OSError:
            stamp = None
        if stamp != self.stamp:
            self.stamp = stamp
            if not stamp:
                self.data = {}
            else:
                try:
                    with open(self.path, encoding="utf-8") as f:
                        data = json.load(f)
                    self.data = data if isinstance(data, dict) else self.data
                except (OSError, ValueError):
                    pass
        return self.data
