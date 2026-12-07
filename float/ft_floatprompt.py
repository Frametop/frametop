"""Password prompts opened from a floating window (docs/floating-windows.md).

pkexec's polkit dialog (or an SSH or GPG passphrase) opens as a top-level window with no parent, so one
opened from a floating window floated on its own, sized wrong and couldn't be typed in (user, 2026-12-07:
"those just sit in front of the display that requested it"). One shows as a dialog over the floating
window that was active when it opened instead, on that window's output. One opened while a window on the
screens was active stays on the screens: it's in front of you already.
"""

PROMPTS = ("polkit-kde-authentication-agent-1", "org.kde.polkit-kde-authentication-agent-1", "ksshaskpass",
           "org.kde.ksshaskpass", "pinentry-qt", "pinentry-qt5", "org.gnupg.pinentry-qt")


def is_prompt(ev):
    return bool(ev.get("normal")) and (ev.get("cls", "") in PROMPTS or ev.get("app", "") in PROMPTS)


def asks_for_focus(ev):
    """An app's own window: what was active when a prompt opens (not the prompt, a popup or a dialog)."""
    return bool(ev.get("normal")) and not ev.get("popup") and not ev.get("transient") and not is_prompt(ev)


class Prompts:
    """Which floating window each password prompt shows over. The daemon (d) gives the floating windows
    (floats), what KWin last said of each window (windows), sub() to show a dialog over a panel and
    command() for the KWin script."""

    def __init__(self, d, log):
        self.d, self.log = d, log
        self.owners = {}         # prompt id -> the floating window's id it shows over
        self.last_active = None  # the app window KWin made active last (floating or not); None not known

    def activated(self, ev):
        """KWin made a window active (the script's "activated")."""
        wid = ev.get("id", "")
        if wid in self.d.floats or asks_for_focus(ev):
            self.last_active = wid   # (one on the screens floated later is still the active one: KWin says nothing again)

    def owner_of(self, wid):
        return self.owners.get(wid, "")

    def forget(self, wid):
        self.owners.pop(wid, None)

    def owner(self):
        """The floating window a prompt opening now goes over, or None."""
        last = self.last_active
        if last is None:   # (nothing activated since ft-floatd started: the app window KWin last did)
            apps = [w for w, ev in self.d.windows.items() if w in self.d.floats or asks_for_focus(ev)]
            last = max(apps, key=lambda w: self.d.windows[w].get("activeAt", 0), default="")
            if not self.d.windows.get(last, {}).get("activeAt"):
                return None   # (none known active: the prompt stays on the screens)
        return self.d.floats.get(last)

    def place(self, ev, output_rects):
        """A prompt (is_prompt) that opened while a floating window was active: shown over that one's panel
        as its dialog, moved onto its output first (centred) when KWin put it elsewhere. True when it's
        taken care of; False for anything else, and for one with no floating window to go over."""
        wid = ev["id"]
        owner = self.d.floats.get(self.owners.get(wid, ""))
        if owner is None:
            if ev["ev"] != "added" or not is_prompt(ev):
                return False
            owner = self.owner()
            if owner is None:
                return False
            self.owners[wid] = owner.id
            self.log(f"{wid[:9]} ({ev.get('cls')}) asks for a password: over {owner.id[:9]}'s panel")
        if ev.get("output") == owner.slot.output:
            self.d.sub(dict(ev, parent=owner.id))
        elif ev["ev"] == "added":
            x0, y0, w0, h0 = self.rect(owner, output_rects)
            fr = ev["frame"]
            self.d.command(cmd="place", id=wid, output=owner.slot.output, x=x0 + max(0, (w0 - fr["w"]) // 2),
                           y=y0 + max(0, (h0 - fr["h"]) // 2), w=fr["w"], h=fr["h"])
        return True

    def rect(self, owner, output_rects):
        """The owner's output in KWin's logical layout: as KWin last reported it with the owner's window
        while the window was on it (kscreen-doctor shows a spare at scale 1 from KWin 6.6, so its rect would
        be the size in pixels)."""
        ev = self.d.windows.get(owner.id, {})
        r = ev.get("outputRect")
        if ev.get("output") == owner.slot.output and isinstance(r, dict) and all(k in r for k in "xywh"):
            return r["x"], r["y"], r["w"], r["h"]
        return output_rects().get(owner.slot.output, (0, 0, 0, 0))
