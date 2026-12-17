"""The 2026 Steam Controller on the Frametop desktop (the input relay runs it).

Steam takes a connected Steam Controller for itself and turns off the mouse its trackpad is
otherwise, so on the desktop it did nothing (issue 5). While nothing of Steam's needs it, Frametop
takes its input instead (steamctl_link.py): the right pad moves the 3D mouse, the left pad is its
wheel, and the buttons do what "steam_controller_buttons" in the rules says, or
ft_input_actions.STEAM_CONTROLLER_BUTTONS.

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
from steamctl_link import HID_REPORT, Link, find_hidraw
from steamctl_pads import PadPointer, PadScroll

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
    """button(name, value), move(right, down), wheel(up, right) and flush(): what the controls do.
    said(on): View and Menu gave the controller to Steam (False) or took it back (True)."""

    def __init__(self, log, button, move, wheel, flush, said, link=None):
        self.log, self.button, self.move, self.wheel, self.flush, self.said = log, button, move, wheel, flush, said
        self.link = link or Link(log)
        self.pointer, self.scroll, self.chord = PadPointer(), PadScroll(), Chord()
        self.given = False  # View and Menu gave it to Steam
        self.down = frozenset()  # buttons down here
        self.waiting = frozenset()  # ...and those held from before, until they come up
        self.controls = None  # the last report's, so one that only has new sensor readings is skipped
        self.hidraw = -1  # read while given

    def configure(self, speed):
        self.pointer.speed = speed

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
        for name in sorted(self.down):
            self.button(name, 0)
        self.down = self.waiting = frozenset()
        self.controls = None
        self.chord = Chord()
        self.pointer.lift()
        self.scroll = PadScroll()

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
        down -= self.waiting
        right, under = self.pointer.feed(state.right, "right_pad" in down)
        if right or under:
            self.move(right, under)
        up, across = self.scroll.feed(state.left, "left_pad" in down)
        if up or across:
            self.wheel(up, across)
        before, self.down = self.down, down
        for name in sorted(before - down):
            self.button(name, 0)
        for name in sorted(down - before):
            self.button(name, 1)
        self.flush()
        return True
