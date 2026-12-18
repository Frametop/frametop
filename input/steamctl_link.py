"""Takes a Bluetooth Steam Controller's input from Steam, and gives it back.

BlueZ hands a GATT characteristic's notifications to whoever asks with AcquireNotify, as a socket,
and while that's open its own HID input gets none. So with the controller's input report acquired,
its hidraw is silent: Steam sees a controller nobody touches, stays connected to it and goes on
keeping its settings. Closing the socket puts everything back, which a relay that crashes does too.
A controller sends all the time, so a socket quiet for SILENT_S is taken for lost.

THE SOCKET CLOSES BEFORE THE D-BUS CONNECTION THAT ASKED FOR IT, ALWAYS (part). The other way round
bluetoothd 5.79 (SteamOS 0.5.12) crashes, and every Bluetooth device drops: it frees what it knows of
us as the connection goes and uses that again as the socket closes (src/gatt-client.c,
notify_client_disconnect then notify_io_destroy; BlueZ has fixed it since). It did on 2026-12-17. A
process that dies closes both at once, which is safe: BlueZ handles a closed socket first (the bus's
messages wait for an idle moment, gdbus/mainloop.c).

Measured on SteamOS 0.5.12 (2026-12-17): taken in 14 ms, nothing on hidraw in 42 s, back at once.
Controller Utils (github.com/kallupx/controller-utils, MIT) found the way.

It's taken only with every button up (Steam would hold one down until it got the controller back),
or when Steam's hidraw has gone quiet: then nobody gets its input unless it's taken.
BlueZ is asked on a thread, so a slow answer can't hold up the relay. Users: steamctl.py.
"""
import atexit
import glob
import os
import queue
import select
import threading
import time

import steamctl_report as report

INPUT_REPORT = "100f6c7a-1735-4313-b402-38567131e5f3"  # the characteristic of report 0x45
HID_REPORT = 0x45
RETRY_S = 5.0
SILENT_S = 2.0
ANSWER_S = 5.0  # BlueZ answers within this, or its connection is left open
NEUTRAL_S = 5.0  # wait this long for the buttons to come up before trying again later
QUIET_S = 1.0  # nothing on hidraw for this long: Steam gets nothing, so it can be taken


def find_hidraw(uniq, sysfs="/sys/class/hidraw"):
    """The controller's hidraw node, by its Bluetooth address, or None."""
    for uevent in sorted(glob.glob(f"{sysfs}/*/device/uevent")):
        try:
            with open(uevent) as f:
                fields = dict(line.split("=", 1) for line in f.read().splitlines() if "=" in line)
            _bus, vendor, product = (int(v, 16) for v in fields.get("HID_ID", "").split(":"))
        except (OSError, ValueError):
            continue
        if (vendor, product) == (report.VENDOR, report.PRODUCT_BLUETOOTH) and fields.get("HID_UNIQ", "").lower() == uniq:
            return "/dev/" + uevent.split("/")[-3]
    return None


def wait_neutral(uniq, stopped, limit=NEUTRAL_S):
    """True once Steam's hidraw shows every button up, or shows nothing at all for QUIET_S. False if
    a button stays held for limit."""
    path = find_hidraw(uniq)
    if path is None:
        return False
    fd = os.open(path, os.O_RDONLY | os.O_NONBLOCK)

    def next_report(timeout):
        if not select.select([fd], [], [], timeout)[0]:
            return None
        data = os.read(fd, 256)
        return data[1:] if data and data[0] == HID_REPORT else b""

    try:
        return settled(next_report, stopped, limit)
    finally:
        os.close(fd)


def settled(next_report, stopped, limit, quiet=QUIET_S, clock=time.monotonic):
    """Whether the controller can be taken, from its reports on hidraw (next_report(timeout): a 0x45
    report's body, b"" for another report, None for none in time). A report with every button up
    says yes. So does none at all for quiet: a controller that has gone quiet on Steam's side (it
    does after reconnecting, 2026-12-17, and Steam then gets no input) gives Steam nothing to hold
    down. A held button says wait."""
    start = clock()
    end, pressed = start + limit, False
    while clock() < end and not stopped():
        body = next_report(0.25)
        if body:
            state = report.parse(body)
            if state:
                if not state.pressed():
                    return True
                pressed = True
        elif not pressed and clock() - start >= quiet:
            return True
    return False


def acquire(uniq):
    """The socket the controller's input reports come on, and the D-Bus connection it lasts as long
    as (part). Raises if BlueZ doesn't give it."""
    import dbus  # the host's system Python has it (kwin_ei.py uses it too)
    bus = dbus.SystemBus(private=True)
    bus.set_exit_on_disconnect(False)
    asked = False
    try:
        device = f"/dev_{uniq.upper().replace(':', '_')}/"
        objects = bus.call_blocking("org.bluez", "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects",
                                    "", (), timeout=ANSWER_S)
        path = next((p for p, faces in objects.items() if device in p and
                     str(faces.get("org.bluez.GattCharacteristic1", {}).get("UUID", "")) == INPUT_REPORT), None)
        if path is None:
            raise LookupError("BlueZ doesn't list its input report")
        asked = True
        fd, _mtu = bus.call_blocking("org.bluez", path, "org.bluez.GattCharacteristic1", "AcquireNotify",
                                     "a{sv}", (dbus.Dictionary({}, signature="sv"),), timeout=ANSWER_S)
        fd = fd.take()
        os.set_blocking(fd, False)
        return fd, bus
    except Exception as e:
        if asked and getattr(e, "get_dbus_name", str)() == "org.freedesktop.DBus.Error.NoReply":
            unanswered.append(bus)  # BlueZ may still be at it
        else:
            bus.close()
        raise


unanswered = []  # connections BlueZ owes an answer on: closing one could crash it


def part(bus):
    """Closes the connection a socket came by, once BlueZ has dealt with the socket's end: its answer
    to anything asked after that says so. Without an answer the connection stays."""
    try:
        bus.call_blocking("org.bluez", "/", "org.freedesktop.DBus.Peer", "Ping", "", (), timeout=ANSWER_S)
    except Exception as e:
        if getattr(e, "get_dbus_name", str)() == "org.freedesktop.DBus.Error.NoReply":
            unanswered.append(bus)
            return
    bus.close()


class Link:
    """The relay's hold on one controller's input. want() says which is wanted (an address, or None);
    fds() are for the relay's select; read() gives its reports. take, neutral and part are for tests."""

    def __init__(self, log, take=acquire, neutral=wait_neutral, part=part):
        self.log, self.take, self.neutral, self.part = log, take, neutral, part
        self.parting = None  # the thread closing the last connection
        self.wanted = None  # the address asked for
        self.uniq, self.fd, self.bus = None, -1, None  # the one held, its socket and D-Bus connection
        self.heard = 0.0  # its last report came then
        self.asking = False  # the thread is at it
        self.retry_at = 0.0
        self.said = None  # the last failure logged, so one that stays isn't logged every 5 s
        self.answers = queue.SimpleQueue()
        self.wake_r, self.wake_w = os.pipe2(os.O_NONBLOCK | os.O_CLOEXEC)
        atexit.register(self.leave)

    @property
    def held(self):
        return self.fd >= 0

    def fds(self):
        return [self.wake_r] + ([self.fd] if self.held else [])

    def want(self, uniq, now):
        """Asks for this controller, or lets go (None)."""
        self.wanted = uniq
        if self.held and self.uniq != uniq:
            self.close()
        if uniq and not self.held and not self.asking and now >= self.retry_at:
            self.asking = True
            threading.Thread(target=self.ask, args=(uniq,), name="steamctl", daemon=True).start()

    def ask(self, uniq):
        """(the thread)"""
        fd, bus, why = -1, None, None
        try:
            if not self.neutral(uniq, lambda: self.wanted != uniq):
                why = "a button is held"
            elif self.wanted == uniq:
                fd, bus = self.take(uniq)
        except Exception as e:
            why = f"{e.__class__.__name__}: {e}"
        self.answers.put((uniq, fd, bus, why))
        os.write(self.wake_w, b"x")

    def answered(self, now):
        """The thread is done: True if the controller is held now."""
        try:
            os.read(self.wake_r, 64)
        except BlockingIOError:
            pass
        got = False
        while not self.answers.empty():
            uniq, fd, bus, why = self.answers.get()
            self.asking = False
            if fd < 0:
                self.retry_at = now + RETRY_S
                if why and why != self.said:
                    self.log(f"Steam Controller: still Steam's ({why})")
                    self.said = why
            elif uniq != self.wanted or self.held:
                self.end(fd, bus)  # not wanted any more
            else:
                self.uniq, self.fd, self.bus, self.heard, self.said, got = uniq, fd, bus, now, None, True
        return got

    def read(self, now):
        """The reports there are, without their ids, or None once the controller is gone."""
        out = []
        while True:
            try:
                data = os.read(self.fd, 256)
            except BlockingIOError:
                return out
            except OSError:
                data = b""
            if not data:
                self.close()
                self.retry_at = now + RETRY_S
                return None
            self.heard = now
            out.append(data)

    def silent(self, now):
        """Held, but nothing has come for too long: the caller lets go, and it's asked for again."""
        if not self.held or now - self.heard < SILENT_S:
            return False
        self.retry_at = now + RETRY_S
        return True

    def close(self):
        if self.held:
            self.end(self.fd, self.bus)
        self.uniq, self.fd, self.bus = None, -1, None

    def end(self, fd, bus):
        """The socket, at once: the controller is Steam's. Then its connection, on a thread."""
        os.close(fd)
        self.parting = threading.Thread(target=self.part, args=(bus,), name="steamctl-part", daemon=True)
        self.parting.start()

    def leave(self):
        """The relay stops."""
        self.close()
        if self.parting:
            self.parting.join(ANSWER_S)
