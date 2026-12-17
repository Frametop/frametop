"""Takes a Bluetooth Steam Controller's input from Steam, and gives it back.

BlueZ hands a GATT characteristic's notifications to whoever asks with AcquireNotify, as a socket,
and while that's open its own HID input gets none. So with the controller's input report acquired,
its hidraw is silent: Steam sees a controller nobody touches, stays connected to it and goes on
keeping its settings. Closing the socket puts everything back, which a relay that crashes does too.
So does closing the D-Bus connection that asked, and then the socket stays open and says nothing:
the connection is kept as long as the socket. A controller sends all the time, so a socket quiet for
SILENT_S is taken for lost.
Measured on SteamOS 0.5.12 (2026-12-17): taken in 14 ms, nothing on hidraw in 42 s, back at once.
Controller Utils (github.com/kallupx/controller-utils, MIT) found the way.

It's taken only with every button up: Steam would hold one down until it got the controller back.
BlueZ is asked on a thread, so a slow answer can't hold up the relay. Users: steamctl.py.
"""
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
NEUTRAL_S = 5.0  # wait this long for the buttons to come up before trying again later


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
    """True once a report on hidraw has every button up, False if none does in time."""
    path = find_hidraw(uniq)
    if path is None:
        return False
    fd = os.open(path, os.O_RDONLY | os.O_NONBLOCK)
    try:
        end = time.monotonic() + limit
        while time.monotonic() < end and not stopped():
            if select.select([fd], [], [], 0.25)[0]:
                data = os.read(fd, 256)
                state = report.parse(data[1:]) if data and data[0] == HID_REPORT else None
                if state and not state.pressed():
                    return True
    finally:
        os.close(fd)
    return False


def acquire(uniq):
    """The socket the controller's input reports come on, and the D-Bus connection it lasts as long
    as. Raises if BlueZ doesn't give it."""
    import dbus  # the host's system Python has it (kwin_ei.py uses it too)
    bus = dbus.SystemBus(private=True)
    try:
        device = f"/dev_{uniq.upper().replace(':', '_')}/"
        objects = bus.call_blocking("org.bluez", "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects",
                                    "", (), timeout=5.0)
        path = next((p for p, faces in objects.items() if device in p and
                     str(faces.get("org.bluez.GattCharacteristic1", {}).get("UUID", "")) == INPUT_REPORT), None)
        if path is None:
            raise LookupError("BlueZ doesn't list its input report")
        fd, _mtu = bus.call_blocking("org.bluez", path, "org.bluez.GattCharacteristic1", "AcquireNotify",
                                     "a{sv}", (dbus.Dictionary({}, signature="sv"),), timeout=5.0)
        fd = fd.take()
        os.set_blocking(fd, False)
        return fd, bus
    except Exception:
        bus.close()
        raise


class Link:
    """The relay's hold on one controller's input. want() says which is wanted (an address, or None);
    fds() are for the relay's select; read() gives its reports. take and neutral are for tests."""

    def __init__(self, log, take=acquire, neutral=wait_neutral):
        self.log, self.take, self.neutral = log, take, neutral
        self.wanted = None  # the address asked for
        self.uniq, self.fd, self.bus = None, -1, None  # the one held, its socket and D-Bus connection
        self.heard = 0.0  # its last report came then
        self.asking = False  # the thread is at it
        self.retry_at = 0.0
        self.said = None  # the last failure logged, so one that stays isn't logged every 5 s
        self.answers = queue.SimpleQueue()
        self.wake_r, self.wake_w = os.pipe2(os.O_NONBLOCK | os.O_CLOEXEC)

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
                why = "a button is held, or it's asleep"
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
                os.close(fd)  # not wanted any more
                bus.close()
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
            os.close(self.fd)
            self.bus.close()
        self.uniq, self.fd, self.bus = None, -1, None
