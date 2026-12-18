"""The 2026 Steam Controller on the Frametop desktop (the input relay runs it).

Steam takes a connected Steam Controller for itself and turns off the mouse its trackpad is
otherwise, so on the desktop it did nothing (issue 5). While nothing of Steam's needs it, Frametop
takes its input instead (steamctl_link.py) and plays Steam's own Desktop Layout for it, the one
Steam keeps in Steam Cloud (steam_layout.py, steamctl_desk.py): the pads, sticks and buttons do what
they'd do on a PC's desktop, macros included. Buttons "steam_controller_buttons" in the rules binds
(ft_input_actions.STEAM_CONTROLLER_BUTTONS: the Steam button opens Steam's menu) do Frametop's
action instead.

It's Steam's again, at once, whenever the relay says so (a game has the gamepads, a pause, the
desktop gone), and when View and Menu are held together for CHORD_S and let go, for a game Steam
doesn't know of. The same again takes it back: the controller's own hidraw is read for that, only
then. Buttons that are down as Frametop gets it, or as it goes, never do half a press: the first
wait for their release, the rest are let go here.

Bluetooth only: over USB and with the puck there's no such way to take it from Steam.
"""
import errno
import os

import steamctl_report as report
from steam_layout import Watch
from steamctl_desk import Desk
from steamctl_link import HID_REPORT, Link, find_hidraw

CHORD, CHORD_S = frozenset({"view", "menu"}), 0.6


class Chord:
    """View and Menu held together long enough, then both let go: True, once. Let go, since the
    other side would see them held otherwise."""

    def __init__(self):
        self.since, self.ready = None, False

    def feed(self, down, now):
        if CHORD <= down:
            self.since = now if self.since is None else self.since
            self.ready = self.ready or now - self.since >= CHORD_S
        else:
            self.since = None
            if self.ready and not CHORD & down:
                self.ready = False
                return True
        return False


class SteamController:
    """out(Command, value) (steam_layout.Command: keys, clicks, wheel notches, Frametop actions),
    move(right, down) and flush(): what the controls do. said(on): View and Menu gave the
    controller to Steam (False) or took it back (True)."""

    def __init__(self, log, out, move, flush, said, link=None, watch=None):
        self.log, self.out, self.move, self.flush, self.said = log, out, move, flush, said
        self.link = link or Link(log)
        self.watch = watch or Watch(log)
        self.tuning, self.speed, self.overrides = (lambda uniq: {}), 1.0, {}
        self.desk = Desk(self.watch.layout, out, move, log)
        self.chord = Chord()
        self.given = False  # View and Menu gave it to Steam
        self.down = frozenset()  # buttons down here
        self.waiting = frozenset()  # ...and those held from before, until they come up
        self.controls = None  # the last report's, so one that only has new sensor readings is skipped
        self.hidraw = -1  # read while given

    def configure(self, tuning, overrides):
        """tuning(address): a controller's own {"speed" (on top of the layout's sensitivity), "land",
        "guard", "smooth" (steamctl_pads.PadPointer's)}, from the Pointer page
        (conf/ft_device_tuning.py); overrides: {button: Frametop action}."""
        self.tuning, self.overrides = tuning, dict(overrides)
        self.desk.overrides = self.overrides

    def holds(self, uniq):
        """This controller's input is Frametop's (its own mouse and keyboard then say nothing)."""
        return self.link.held and self.link.uniq == uniq.lower()

    def fds(self):
        return self.link.fds() + ([self.hidraw] if self.hidraw >= 0 else [])

    def tick(self, uniq, free, now):
        """Each turn of the relay's loop: the connected controller's address (None: none), and
        whether Frametop may have it now."""
        if uniq is None:
            self.given = False
        else:
            own = self.tuning(uniq)
            self.speed = self.desk.speed = own.get("speed", 1.0)
            self.desk.pad = {k: v for k, v in own.items() if k != "speed"}
        layout, changed = self.watch.get(now)
        if changed:
            self.desk.release(now)
            pad = self.desk.pad
            self.desk = Desk(layout, self.out, self.move, self.log, self.speed, self.overrides)
            self.desk.pad = pad
        if self.link.held and (not free or self.given or uniq != self.link.uniq):
            self.let_go("Steam's")
        if self.link.silent(now):
            self.let_go("its input stopped coming")
        self.link.want(uniq if free and not self.given else None, now)
        watch = bool(uniq) and free and self.given
        if watch and self.hidraw < 0:
            path = find_hidraw(uniq)
            try:
                self.hidraw = os.open(path, os.O_RDONLY | os.O_NONBLOCK) if path else -1
            except OSError:
                pass
        elif not watch and self.hidraw >= 0:
            self.close_hidraw()

    def let_go(self, whose):
        self.release()
        self.link.close()
        self.log(f"Steam Controller: {whose}")

    def release(self):
        """Everything held here comes up."""
        self.desk.release(0.0)
        self.down = self.waiting = frozenset()
        self.controls = None
        self.chord = Chord()

    def close_hidraw(self):
        os.close(self.hidraw)
        self.hidraw = -1
        self.chord = Chord()

    def read(self, fd, now):
        """A descriptor of fds() has something."""
        if fd == self.link.wake_r:
            if self.link.answered(now):
                self.waiting = None  # until the first report says what's down
                self.log("Steam Controller: Frametop's (View + Menu held gives it to Steam)")
        elif fd == self.hidraw:
            self.read_hidraw(now)
        elif fd == self.link.fd:
            reports = self.link.read(now)
            if reports is None:
                self.release()
                self.log("Steam Controller: disconnected")
                return
            for payload in reports:
                if not self.feed(payload, now):
                    break

    def read_hidraw(self, now):
        """Steam has it: only View and Menu are looked at."""
        try:
            data = os.read(self.hidraw, 256)
        except OSError as e:
            if e.errno != errno.EAGAIN:
                self.close_hidraw()
            return
        state = report.parse(data[1:]) if data and data[0] == HID_REPORT else None
        if state and self.chord.feed(state.pressed(), now):
            self.given = False
            self.said(True)

    def feed(self, payload, now):
        """One report. False once the controller went to Steam."""
        controls = payload[report.CONTROLS]
        if controls == self.controls and self.chord.since is None:
            self.desk.tick(now)
            self.flush()
            return True
        state = report.parse(payload)
        if state is None:
            return True
        self.controls = controls
        down = state.pressed(self.down)
        if self.chord.feed(down, now):
            self.given = True
            self.let_go("Steam's, until View + Menu again")
            self.said(False)
            return False
        self.waiting = down if self.waiting is None else self.waiting & down
        self.down = down
        self.desk.feed(state, down - self.waiting, now)
        self.flush()
        return True
