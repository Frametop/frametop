"""Frametop Settings' App shortcuts page (AppShortcutsPage.qml): which apps and computers get the
keyboard shortcuts while you type in them, the input rules' "shortcut_focus"
(conf/ft_shortcut_focus.py says what the list means; the input relay and ft-floatd act on it, and a
panel's bar menu switches the same entries).

The lists are plain functions; ShortcutFocus is the page's object ("backend.shortcutFocus"). It reads
and saves the rules, reads the layout and says things in the window only through what
ft_input_settings' Backend hands it, so it runs without a relay in
input-settings/test/test_shortcut_focus.py.
"""
import os
import sys

from PySide6.QtCore import Property, QObject, Signal, Slot

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "conf"))
import ft_shortcut_focus as focus  # noqa: E402

HOST = "/run/host"  # the Frame's own files, from the container Settings runs in


def app_dirs():
    """Where the desktop's apps have their desktop files, the first to have a name first (XDG's order)."""
    home = os.path.expanduser("~/.local/share")
    host = HOST if os.path.isdir(HOST + "/usr/share") else ""
    return [os.path.join(d, "applications") for d in (
        home, home + "/flatpak/exports/share", host + "/var/lib/flatpak/exports/share",
        host + "/usr/local/share", host + "/usr/share")]


def read_entry(path):
    """A desktop file's own keys ("Name", "NoDisplay"...), or {} when it isn't one that reads."""
    entry, inside = {}, False
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            for line in f:
                line = line.strip()
                if line.startswith("["):
                    inside = line == "[Desktop Entry]"
                elif inside and "=" in line and not line.startswith("#"):
                    key, value = line.split("=", 1)
                    entry[key.strip()] = value.strip()
    except OSError:
        pass
    return entry


def installed(dirs):
    """The installed apps: {desktop file's name without .desktop: {"name", "asks", "shown"}}. shown: it's
    one a menu lists."""
    apps = {}
    for d in dirs:
        try:
            names = sorted(os.listdir(d))
        except OSError:
            continue
        for file in names:
            app = file.removesuffix(".desktop")
            if app == file or app in apps:
                continue
            e = read_entry(os.path.join(d, file))
            if e.get("Type", "Application") == "Application" and e.get("Name"):
                apps[app] = {"name": e["Name"], "asks": focus.asks(e.get(focus.ENTRY_KEY)),
                             "shown": "true" not in (e.get("NoDisplay", "").lower(), e.get("Hidden", "").lower())}
    return apps


def app_rows(rules, apps):
    """The page's apps, by name: those that ask for the shortcuts, and those with a switch of the user's."""
    table = rules.get(focus.RULES_KEY)
    table = table.get(focus.APPS) if isinstance(table, dict) else None
    mine = [a for a in table if focus.choice(rules, focus.APPS, a) is not None] if isinstance(table, dict) else []
    keys = {a for a, info in apps.items() if info["asks"]} | set(mine)
    rows = [{"key": a, "name": apps[a]["name"] if a in apps else a, "asks": a in apps and apps[a]["asks"],
             "on": focus.app_gets(rules, a, a in apps and apps[a]["asks"]), "mine": a in mine} for a in keys]
    return sorted(rows, key=lambda r: (r["name"].casefold(), r["key"]))


def computer_rows(rules, layout):
    return [{"key": name, "name": name, "on": focus.computer_gets(rules, name)} for name in focus.computers(layout)]


def other_apps(rules, apps):
    """The apps that could be added: a menu lists them, and they aren't on the page."""
    listed = {r["key"] for r in app_rows(rules, apps)}
    rows = [{"key": a, "name": info["name"]} for a, info in apps.items() if info["shown"] and a not in listed]
    return sorted(rows, key=lambda r: (r["name"].casefold(), r["key"]))


class ShortcutFocus(QObject):
    """rules() and layout(): the two files as they read now. edit(change): change the rules under the
    file's lock and tell the relay (Backend._edit_rules); it returns not_saved when that failed, having
    said why. say(text, is_error) shows a line in the window. dirs(): app_dirs."""
    changed = Signal()

    def __init__(self, rules, layout, edit, not_saved, say, dirs=app_dirs, parent=None):
        super().__init__(parent)
        self._rules, self._layout, self._edit, self._not_saved, self._say = rules, layout, edit, not_saved, say
        self._dirs = dirs
        self._installed = None
        self._apps, self._computers, self._others = [], [], []

    @Slot()
    def opened(self):
        """The page opened: the installed apps are read again."""
        self._installed = None
        self.refresh()

    @Slot()
    def refresh(self):
        """The files as they are now (a bar menu's switch changes them too)."""
        if self._installed is None:
            self._installed = installed(self._dirs())
        rules = self._rules()
        now = app_rows(rules, self._installed), computer_rows(rules, self._layout()), other_apps(rules, self._installed)
        if now != (self._apps, self._computers, self._others):
            self._apps, self._computers, self._others = now
            self.changed.emit()

    @Property("QVariantList", notify=changed)
    def apps(self):
        return self._apps

    @Property("QVariantList", notify=changed)
    def computers(self):
        return self._computers

    @Property("QVariantList", notify=changed)
    def others(self):
        return self._others

    def _set(self, table, key, on, text):
        saved = self._edit(lambda rules: focus.put(rules, table, key, on)) is not self._not_saved
        self.refresh()
        self.changed.emit()  # (a switch that wasn't saved goes back)
        if saved:
            self._say(text, False)

    @Slot(str, str, bool)
    def setApp(self, app, name, on):
        self._set(focus.APPS, app, on, f"{name} gets the keyboard shortcuts while you type in it" if on
                  else f"Frametop keeps the keyboard shortcuts in {name}")

    @Slot(str, bool)
    def setComputer(self, name, on):
        self._set(focus.COMPUTERS, name, on, f"{name} gets the keyboard shortcuts while you type on it" if on
                  else f"Frametop keeps the keyboard shortcuts on {name}")

    @Slot(str, str)
    def removeApp(self, app, name):
        self._set(focus.APPS, app, None, f"{name} is off the list")
