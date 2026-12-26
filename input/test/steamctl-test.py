#!/usr/bin/env python3
"""Offline test of a Steam Controller on the desktop: its report (input/steamctl_report.py), its pads
as a mouse and a wheel (steamctl_pads.py), taking and giving back its input (steamctl_link.py,
steamctl.py) with a fake BlueZ, and what the relay's buttons do and when it may have the controller.
The pad readings are from a real controller over Bluetooth. No Bluetooth, hidraw or uinput.

  input/test/steamctl-test.py
"""
import importlib.util
import os
import socket
import struct
import sys
import time
import types
os.environ["FT_KWIN_EI"] = "0"  # the relay's wheel sender stays off the live desktop's KWin

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, ".."))
import steam_layout  # noqa: E402
import steamctl  # noqa: E402
import steamctl_link  # noqa: E402
import steamctl_pads as pads  # noqa: E402
import steamctl_report as report  # noqa: E402

failures = []


def check(label, got, want):
    ok = got == want
    print(("ok    " if ok else "FAIL  ") + label + ("" if ok else f": got {got!r}, want {want!r}"), flush=True)
    if not ok:
        failures.append(label)


# (x, y, pressure, pressed): a thumb pressing the right pad and letting go, the left to right to left
# swipe across the right pad, and one up the left pad.
PRESS = (
    (-18232, -604, 0, False), (-17926, -898, 0, False), (-18020, -970, 0, False), (-17694, -1248, 285,
    False), (-17492, -1502, 857, False), (-17192, -1834, 1449, False), (-17082, -2122, 2211, False),
    (-16984, -2268, 2952, False), (-17024, -2446, 3820, False), (-17044, -2498, 4138, False), (-17140,
    -2568, 4984, False), (-17204, -2672, 5895, False), (-17194, -2682, 6826, False), (-17406, -2652, 7842,
    False), (-17514, -2470, 8943, True), (-17628, -2320, 10086, True), (-17670, -2268, 10700, True),
    (-17648, -2092, 11991, True), (-17634, -2006, 13409, True), (-17484, -1892, 14785, True), (-17308,
    -1922, 16203, True), (-17120, -1998, 17748, True), (-16846, -2162, 19209, True), (-16564, -2250, 19950,
    True), (-16328, -2540, 21431, True), (-15950, -2854, 22807, True), (-15648, -3116, 23929, True),
    (-15334, -3352, 25051, True), (-15160, -3572, 26194, True), (-14962, -3742, 27252, True), (-14862,
    -3836, 27845, True), (-14696, -4060, 29052, True), (-14514, -4284, 30428, True), (-14268, -4508, 31867,
    True), (-14014, -4768, 32767, True), (-13762, -5058, 32767, True), (-13516, -5242, 32767, True),
    (-13406, -5402, 32767, True), (-13212, -5586, 32767, True), (-13062, -5646, 32767, True), (-12966,
    -5712, 32767, True), (-12896, -5756, 32767, True), (-12876, -5788, 32767, True), (-12806, -5836, 32767,
    True), (-12792, -5880, 32767, True), (-12750, -5924, 32767, True), (-12730, -6006, 32767, True),
    (-12678, -6018, 32767, True), (-12570, -6034, 32767, True), (-12586, -6086, 32767, True), (-12550,
    -6184, 32767, True), (-12478, -6206, 32767, True), (-12450, -6206, 32767, True), (-12392, -6210, 32767,
    True), (-12354, -6258, 32767, True), (-12312, -6252, 32767, True), (-12314, -6258, 32767, True),
    (-12268, -6302, 32767, True), (-12316, -6274, 32767, True), (-12356, -6308, 32767, True), (-12368,
    -6254, 32767, True), (-12436, -6220, 32767, True), (-12492, -6158, 32767, True), (-12550, -6064, 32767,
    True), (-12690, -6018, 32767, True), (-12802, -5920, 32767, True), (-12880, -5886, 32767, True),
    (-13062, -5806, 32767, True), (-13206, -5668, 32767, True), (-13366, -5558, 32767, True), (-13494,
    -5430, 32767, True), (-13618, -5396, 32481, True), (-13702, -5368, 30787, True), (-13768, -5292, 27295,
    True), (-13816, -5284, 23950, True), (-13784, -5200, 20542, True), (-13696, -5224, 17346, True),
    (-13566, -5176, 14425, True), (-13442, -5050, 11673, True), (-13356, -4860, 9303, True), (-13340, -4718,
    8202, True), (-13366, -4392, 6318, False), (-13408, -4004, 4646, False), (-13512, -3522, 3270, False),
    (-13566, -2988, 2063, False), (-13520, -2540, 1174, False), (-13452, -2374, 814, False), (-13014, -2370,
    201, False), (-12146, -2370, 0, False))
SWIPE = (
    (23150, 8248, 0), (23142, 8252, 0), (22696, 8232, 0), (22772, 8210, 52), (22342, 8148, 158), (22020,
    8098, 285), (21404, 8088, 349), (20534, 8146, 455), (19566, 8188, 476), (18220, 8266, 518), (17316,
    8222, 476), (15630, 8284, 518), (13694, 8310, 560), (11372, 8350, 518), (8950, 8386, 539), (6382, 8458,
    518), (4982, 8550, 518), (2416, 8796, 539), (-180, 9078, 603), (-3006, 9532, 645), (-5770, 10032, 645),
    (-8572, 10504, 687), (-11584, 10760, 709), (-13080, 10760, 709), (-16490, 10954, 624), (-19548, 10812,
    645), (-22426, 10552, 624), (-24802, 10296, 666), (-26798, 10230, 730), (-28114, 10064, 645), (-29288,
    9882, 645), (-29564, 9710, 624), (-30652, 9758, 624), (-31018, 9534, 603), (-31850, 9338, 582), (-32206,
    8890, 560), (-32628, 8538, 539), (-32764, 7922, 518), (-32766, 7710, 518), (-32746, 7210, 412), (-32766,
    6612, 433), (-32766, 6152, 349), (-32766, 5412, 285), (-32766, 5040, 222), (-32766, 4698, 179), (-32766,
    4320, 158), (-32766, 3932, 116), (-32766, 3682, 243), (-32766, 3330, 179), (-32766, 2960, 0), (-32766,
    2592, 0), (-32766, 2390, 0), (-32766, 1764, 0), (-32766, 886, 0), (-32414, -74, 0))
SCROLL = (
    (1734, -32766, 0), (1858, -32766, 0), (2068, -32766, 0), (1988, -32766, 0), (1932, -32766, 0), (1832,
    -32766, 43), (1790, -32766, 172), (1870, -32766, 320), (2098, -32766, 504), (2130, -32766, 689), (2288,
    -32766, 800), (2460, -32766, 1003), (2626, -32766, 1132), (2706, -32766, 1298), (2806, -32766, 1372),
    (2736, -32766, 1372), (2588, -32076, 1372), (2350, -30142, 1317), (2120, -29042, 1298), (1748, -26980,
    1317), (1358, -25084, 1335), (1056, -23060, 1409), (1010, -20742, 1464), (1206, -18096, 1446), (1516,
    -15410, 1520), (1636, -14136, 1612), (2026, -11776, 1741), (2328, -9538, 1871), (2560, -7208, 1963),
    (2646, -4844, 2018), (2518, -2278, 2092), (2394, -1006, 2000), (2154, 1626, 1981), (1714, 4332, 2018),
    (1380, 6626, 1963), (1094, 8648, 2018), (954, 10282, 2148), (830, 11690, 2221), (800, 12848, 2185),
    (742, 13386, 2295), (736, 14440, 2388), (738, 15346, 2314), (718, 16274, 2425), (570, 17356, 2535),
    (404, 18272, 2517), (56, 19284, 2517), (-138, 19818, 2461), (-702, 20902, 2461), (-1388, 21848, 2425),
    (-1918, 22656, 2406), (-2340, 23318, 2461), (-2610, 23738, 2572), (-2844, 23988, 2646), (-2938, 24212,
    2720), (-3146, 24452, 2775), (-3314, 24682, 2812), (-3520, 24816, 2794), (-3798, 25166, 2812), (-4060,
    25472, 2738), (-4232, 25756, 2720), (-4396, 25876, 2665), (-4562, 26138, 2498), (-4772, 26374, 2388),
    (-4978, 26562, 2277), (-5224, 26916, 2203), (-5388, 27168, 2037), (-5550, 27344, 1834), (-5726, 27568,
    1834), (-6074, 27706, 1760), (-6432, 27992, 1631), (-6808, 28202, 1483), (-7022, 28274, 1391), (-7356,
    28622, 1261), (-7600, 28742, 1188), (-7620, 28622, 1077), (-7588, 28596, 966), (-7774, 28618, 874),
    (-7856, 28684, 652), (-8250, 28804, 468), (-8578, 28934, 246), (-8948, 29220, 117), (-9386, 29426, 0),
    (-9588, 29526, 0), (-9952, 30456, 0), (-9982, 30818, 0), (-9778, 29710, 0))


def payload(bits=0, lt=0, rt=0, left=(0, 0, 0), right=(0, 0, 0), seq=0):
    return struct.pack("<BI2h4h2hH2hH", seq, bits, lt, rt, 0, 0, 0, 0, *left, *right) + bytes(16)


def names(*which):
    return sum(report.BITS[n] for n in which)


# A whole report as it came off the controller, the right pad pressed down.
real = report.parse(bytes.fromhex("3f00006030000000004b0292020cfff4020000000000004cbf36f7ee4d") + bytes(16))
check("a real report: the pad", (real.right.touched, real.right.x, real.right.y, real.right.pressure),
      (True, -16564, -2250, 19950))
check("...its button, and no other", real.pressed(), {"right_pad"})
check("...and the left pad untouched", real.left.touched, False)
check("too short for a report", report.parse(b"\x01\x02"), None)
check("View and Menu go by the controller's own buttons", (report.BITS["view"], report.BITS["menu"]), (0x4000, 0x40))
pull = report.parse(payload(rt=10000))
check("a trigger half way: not yet", pull.pressed(), frozenset())
check("...but still down on its way back", pull.pressed({"r2"}), {"r2"})


def run(readings, speed=1.0):
    p, total, moved = pads.PadPointer(speed), [0, 0], []
    for x, y, pressure, *clicked in readings:
        d = p.feed(report.Pad(True, x, y, pressure), bool(clicked and clicked[0]))
        total[0] += d[0]
        total[1] += d[1]
        moved.append(d)
    return total, moved


total, _ = run([r[:3] for r in SWIPE])
check("a quick swipe left: far left", -2600 < total[0] < -1400, True)
check("...and hardly up or down", abs(total[1]) < 260, True)
slow = [(x, 0, 500) for x in range(0, pads.LAND + 4021, 20)]
check("a slow move: half as far for the same way", run(slow)[0], [50, 0])
check("...twice the speed, twice as far", run(slow, 2.0)[0], [100, 0])
up = run([(0, y, 500) for y in range(0, 4000, 20)])[0]
check("a thumb going up moves the mouse up", up[1] < 0, True)



def jitter(**tuning):
    """Each reading's up-down counts while a thumb glides right with a shake up and down."""
    p, out = pads.PadPointer(**tuning), []
    for i, x in enumerate(range(0, 20001, 200)):
        out.append(p.feed(report.Pad(True, x, 400 if i % 2 else -400, 500), False)[1])
    return out[20:]


def glide(readings, **tuning):
    """A thumb on the pad for readings, then off: the counts that went out."""
    p, total = pads.PadPointer(**tuning), [0, 0]
    for x, y in readings:
        d = p.feed(report.Pad(True, x, y, 500), False)
        total[0], total[1] = total[0] + d[0], total[1] + d[1]
    p.feed(report.Pad(False, 0, 0, 0), False)
    return total


# A thumb glides right, then rolls 3000 units up the pad in its last 6 readings as it lets go.
GLIDE = [(x, 0) for x in range(0, 12001, 300)] + [(12000, 500 * i) for i in range(1, 7)]
check("lift guard off: the roll off the pad moves the pointer up", glide(GLIDE)[1] < -20, True)
guarded = glide(GLIDE, guard=6)
check("lift guard of 6 readings: the roll is dropped, not sent", guarded[1], 0)
check("...and the glide before it still goes, all but its last moment", guarded[0] >= glide(GLIDE)[0] - 5, True)
check("a wide touch dead zone: a short glide moves nothing", glide(GLIDE[:12], land=4000), [0, 0])
check("...a narrow one: it does", glide(GLIDE[:12], land=500)[0] > 0, True)
steady = [(x, 0) for x in range(0, 20001, 200)] + [(20000, 0)] * 40
check("smoothing keeps the distance, once the thumb rests", abs(glide(steady, smooth=4)[0] - glide(steady)[0]) <= 2, True)
check("...and evens out a jittery glide", max(abs(d) for d in jitter(smooth=4)) < max(abs(d) for d in jitter()), True)

total, moved = run(PRESS)
down = next(i for i, r in enumerate(PRESS) if r[3])
let_go = max(i for i, r in enumerate(PRESS) if r[3])
check("a real press slid the thumb over 5000 units",
      max(abs(r[0] - PRESS[down][0]) for r in PRESS[down:let_go + 1]) > 5000, True)
check("...and the pointer stays put for the click", moved[down:let_go + 1], [(0, 0)] * (let_go + 1 - down))
check("...within half a degree from touch to lift", max(map(abs, total)) <= 17, True)
drag = [(0, 0, 100, False), (0, 0, 20000, True)] + [(x, 0, 20000, True) for x in range(0, 12001, 200)]
check("small again after a press: the pointer waits for a clear move",
      run([(0, 0, 100, False), (0, 0, 20000, True), (0, 0, 100, False), (2400, 0, 100, False)])[0], [0, 0])
check("pressed and moved on: a drag, without a jump", 60 < run(drag)[0][0] < 180, True)
heavy = [(x, 0, 6000) for x in range(0, 20001, 200)]
check("a heavy thumb still moves it", run(heavy)[0][0] > 150, True)
lifted = pads.PadPointer()
lifted.feed(report.Pad(True, 0, 0, 100), False)
lifted.feed(report.Pad(False, 0, 0, 0), False)
check("lifted and put down elsewhere: no jump", lifted.feed(report.Pad(True, 20000, 9000, 100), False), (0, 0))


def scrolled(readings, kind=2, step=5000):
    s = pads.PadWheel(kind, step)
    return sum(s.feed(x, y, True) for x, y, _ in readings)


check("a real swipe up the left pad, as Steam's vertical wheel: 11 or 12 notches back (up)",
      -12 <= scrolled(SCROLL) <= -11, True)
check("slow scrolling loses nothing", scrolled([(0, -y, 300) for y in range(0, 20001, 70)]), 3)
check("a horizontal one: right is forward", scrolled([(x, 0, 300) for x in range(0, 10001, 100)], kind=1), 2)

# --- who has it -----------------------------------------------------------------------------------
MAC = "aa:bb:cc:dd:ee:ff"
log, did = [], []
ends, buses = [], []


def take(uniq):
    ours, theirs = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
    ours.setblocking(False)
    ends.append(theirs)
    buses.append(types.SimpleNamespace(closed=0))
    buses[-1].close = lambda bus=buses[-1]: setattr(bus, "closed", bus.closed + 1)
    return ours.detach(), buses[-1]


def part(bus):
    """As steamctl_link.part, which BlueZ needs in this order."""
    bus.after_socket = all(gone(e) for e in ends if e.fileno() >= 0)
    bus.close()


def parted(c):
    c.link.parting.join(5)
    return [(b.closed, b.after_socket) for b in buses]


def controller(neutral=lambda uniq, stopped: True, take=take):
    log.clear(), did.clear(), ends.clear(), buses.clear()
    built_in = steam_layout.parse(steam_layout.BUILT_IN)
    return steamctl.SteamController(
        log.append, lambda cmd, v: did.append((cmd.kind, cmd.arg, v)), lambda r, d: did.append(("move", r, d)),
        lambda: None, lambda on: did.append(("said", on)), steamctl_link.Link(log.append, take, neutral, part),
        types.SimpleNamespace(layout=built_in, get=lambda now: (built_in, False)))


def settle(c, now=0.0):
    """The link's thread answers."""
    end = time.monotonic() + 5
    while c.link.answers.empty() and time.monotonic() < end:
        time.sleep(0.002)
    c.read(c.link.wake_r, now)


def held(c):
    c.tick(MAC, True, 0.0)
    settle(c)
    return c


def say(c, *payloads, now=1.0):
    for p in payloads:
        ends[-1].send(p)
    c.read(c.link.fd, now)


def gone(sock):
    sock.setblocking(False)
    try:
        return sock.recv(16) == b""
    except BlockingIOError:
        return False


c = controller()
c.tick(MAC, False, 0.0)
check("Steam needs it: not asked for", (c.link.asking, c.link.held), (False, False))
c = held(controller())
check("...with the D-Bus connection that asked kept open: BlueZ stops the reports without it", buses[-1].closed, 0)
check("free: Frametop's", (c.holds(MAC.upper()), c.holds("11:22:33:44:55:66")), (True, False))
say(c, payload(), payload(names("a")), payload(names("a")), payload())
check("a button: down and up once, as Frametop's default layout has it (Enter)", did, [("key", 28, 1), ("key", 28, 0)])
did.clear()
say(c, payload(names("a", "r1")), payload(names("r1"), rt=20000))
c.tick(MAC, False, 2.0)
check("a game starts with buttons down: each comes up here", did,
      [("key", 28, 1), ("key", 28, 0), ("mouse", "left", 1), ("mouse", "left", 0)])
check("...and Steam has it", (c.link.held, gone(ends[-1])), (False, True))
check("...the socket first: the other way round crashes bluetoothd 5.79", parted(c), [(1, True)])

c = held(controller())
say(c, payload(names("a")), payload(names("a", "b")), payload(names("b")), payload(), payload(names("a")))
check("a button down from before waits for its release", did, [("key", 1, 1), ("key", 1, 0), ("key", 28, 1)])



c = controller()
c.configure(lambda uniq: {"speed": 2.0, "land": 3000, "guard": 6, "smooth": 2.0} if uniq == MAC else {}, {})
c.tick(MAC, False, 0.0)
check("its own speed and pad tuning (the Pointer page's Speed per device) go to the layout's pads",
      (c.speed, c.desk.speed, c.desk.pad), (2.0, 2.0, {"land": 3000, "guard": 6, "smooth": 2.0}))
c.tick("11:22:33:44:55:66", False, 0.0)
check("...and another controller has the page's", (c.desk.speed, c.desk.pad), (1.0, {}))

def hidraw(reports):
    """settled's next_report and clock over (seconds from now, report body or None) pairs."""
    t = [0.0]
    queued = list(reports)

    def next_report(timeout):
        if queued and queued[0][0] <= t[0] + timeout:
            at, body = queued.pop(0)
            t[0] = max(t[0], at)
            return body
        t[0] += timeout
        return None
    return next_report, lambda: t[0]


def settled(reports, limit=5.0):
    next_report, clock = hidraw(reports)
    return steamctl_link.settled(next_report, lambda: False, limit, clock=clock), clock()


check("hidraw: every button up, taken at once", settled([(0.01, payload())]), (True, 0.01))
check("hidraw: quiet (Steam gets nothing after a reconnect), taken after QUIET_S",
      settled([]), (True, steamctl_link.QUIET_S))
check("hidraw: only other reports (0x43, its battery) count as quiet", settled([(0.1, b""), (0.6, b"")])[0], True)
check("hidraw: a button held, then quiet: left to Steam, which holds it down",
      settled([(0.01, payload(bits=1))])[0], False)
check("hidraw: a button held, then let go: taken", settled([(0.01, payload(bits=1)), (2.0, payload())]), (True, 2.0))

c = controller(neutral=lambda uniq, stopped: False)
held(c)
check("a button held while Steam has it: left there", (c.link.held, len(log)), (False, 1))
c.tick(MAC, True, 1.0)
check("...and not asked again at once", c.link.asking, False)
c.tick(MAC, True, steamctl_link.RETRY_S + 1)
settle(c, steamctl_link.RETRY_S + 1)
check("...then again, without a second log line", (c.link.held, len(log)), (False, 1))


def refuse(uniq):
    raise RuntimeError("NotPermitted")


c = held(controller(take=refuse))
check("BlueZ refuses: Steam's, said once", (c.link.held, log), (False, ["Steam Controller: still Steam's (RuntimeError: NotPermitted)"]))

c = controller()
c.tick(MAC, True, 0.0)
c.tick(MAC, False, 0.0)
settle(c)
check("a game started while it was asked for: not kept",
      (c.link.held, all(gone(e) for e in ends), set(parted(c))), (False, True, {(1, True)}))

c = held(controller())
say(c, payload(), payload(names("a")), now=1.0)
c.tick(MAC, True, 2.9)
check("quiet for a moment: still held", c.link.held, True)
c.tick(MAC, True, 3.1)
check("quiet for 2 s: let go, with its button up, and said so",
      (c.link.held, did[-1], log[-1]), (False, ("key", 28, 0), "Steam Controller: its input stopped coming"))
c.tick(MAC, True, 3.1 + steamctl_link.RETRY_S)
settle(c, 3.1 + steamctl_link.RETRY_S)
check("...then asked for again", c.link.held, True)

c = held(controller())
say(c, payload(), payload(names("a")))
ends[-1].close()
c.read(c.link.fd, 3.0)
check("switched off with a button down: it comes up", (did, c.link.held), ([("key", 28, 1), ("key", 28, 0)], False))

c = held(controller())
both = payload(names("view", "menu"))
say(c, payload(), both, now=1.0)
say(c, both, now=1.3)
say(c, payload(), now=1.4)
check("View and Menu for a moment: nothing", (c.given, c.link.held), (False, True))
say(c, both, now=2.0)
say(c, both, now=2.7)
check("...held: still here until they're let go", c.link.held, True)
say(c, payload(names("menu"), seq=1), now=2.8)
check("...both of them", c.link.held, True)
say(c, payload(seq=2), now=2.9)
check("...then Steam's", (c.given, c.link.held, did[-1]), (True, False, ("said", False)))
hid_r, hid_w = os.pipe2(os.O_NONBLOCK)
real_find, steamctl.find_hidraw = steamctl.find_hidraw, lambda uniq: f"/proc/self/fd/{hid_r}"
c.tick(MAC, True, 3.0)
check("...and watched on hidraw for the same again", (c.hidraw >= 0, c.link.asking), (True, False))
for t, p in ((4.0, payload(names("a"))), (5.0, both), (5.7, both), (5.8, payload())):
    os.write(hid_w, bytes((0x45,)) + p)
    c.read(c.hidraw, t)
check("...which takes it back, and no other button does anything", (c.given, did[-1], ("a", 1) in did), (False, ("said", True), False))
c.tick(MAC, True, 6.0)
settle(c, 6.0)
check("...", (c.link.held, c.hidraw), (True, -1))
c.let_go("Steam's")
c.given = True
c.tick(None, True, 7.0)
check("a controller that reconnects starts as Frametop's again", c.given, False)
steamctl.find_hidraw = real_find



class Bus:
    """A D-Bus connection whose BlueZ answers Ping, or raises error."""

    def __init__(self, error=None):
        self.error, self.calls = error, []

    def call_blocking(self, *args, **kw):
        self.calls.append(args[3])
        if self.error:
            raise self.error

    def close(self):
        self.calls.append("close")


class NoReply(Exception):
    def get_dbus_name(self):
        return "org.freedesktop.DBus.Error.NoReply"


for label, error, calls, kept in (("BlueZ answers: then the connection closes", None, ["Ping", "close"], 0),
                                  ("BlueZ is gone: it closes", RuntimeError("ServiceUnknown"), ["Ping", "close"], 0),
                                  ("BlueZ doesn't answer: it stays open", NoReply(), ["Ping"], 1)):
    steamctl_link.unanswered.clear()
    b = Bus(error)
    steamctl_link.part(b)
    check(label, (b.calls, len(steamctl_link.unanswered)), (calls, kept))

c = held(controller())
c.link.leave()
check("the relay stops: both are closed before it's gone", (c.link.held, [(b.closed, b.after_socket) for b in buses]), (False, [(1, True)]))

# --- the relay's side -----------------------------------------------------------------------------
relay_path = os.path.join(HERE, "..", "input-relay.py")
relay = importlib.util.module_from_spec(importlib.util.spec_from_loader("relay", loader=None))
relay.__file__ = os.path.abspath(relay_path)
with open(relay_path) as f:
    exec(compile(f.read(), relay_path, "exec"), relay.__dict__)

check("every default is a button there is", set(relay.STEAM_CONTROLLER_BUTTONS) - set(report.BUTTONS), set())
check("...with an action there is", [a for a in relay.STEAM_CONTROLLER_BUTTONS.values() if not relay.known_action(a)], [])

r = relay.Relay.__new__(relay.Relay)
r.steamctl_on, r.screens_until = True, 10.0
r.lease = types.SimpleNamespace(current=object())
r.steampad = types.SimpleNamespace(want=0)
r.gamepad = types.SimpleNamespace(on=False)
r.pause = types.SimpleNamespace(game=False)
check("the desktop, and no game: free", r.steamctl_free(5.0), True)
check("ft-screens gone quiet: Steam's", r.steamctl_free(11.0), False)
for label, where, name, value in (("a Steam game has the gamepads", r.steampad, "want", 400),
                                  ("gamepad mode", r.gamepad, "on", True), ("a VR game", r.pause, "game", True),
                                  ("paused, or POINTER=0", r.lease, "current", None),
                                  ("STEAM_CONTROLLER=0", r, "steamctl_on", False)):
    was = getattr(where, name)
    setattr(where, name, value)
    check(f"{label}: Steam's", r.steamctl_free(5.0), False)
    setattr(where, name, was)

acted, typed, Command = [], [], steam_layout.Command
r.steamctl_pressed, r.steamctl_keys = relay.collections.Counter(), set()
r.last_press = types.SimpleNamespace(hand=lambda: None)
r.apps = types.SimpleNamespace(interrupted=lambda: None)
r.do_action = lambda action, value, now, source: acted.append((action, value))
for value in (1, 0):
    for cmd in (Command("mouse", "left"), Command("action", "dictate"), Command("action", "none"),
                Command("action", "gaze_left")):
        r.steamctl_out(cmd, value)
r.steamctl_out(Command("action", "right"), 0)
check("clicks and actions, none, gaze ones refused, and a release with no press",
      acted, [("left", 1), ("dictate", 1), ("left", 0), ("dictate", 0)])

r.held = types.SimpleNamespace(tap=1)
r.cancel_talk = lambda: None
r.cal_enter = lambda code, value, now: False
r.key_binding = lambda code, value, now: code == 57  # Space: a combination Frametop takes
r.last_typing, r.screens_sock = 0.0, types.SimpleNamespace(sendto=lambda *a: None)
r.to_screens = lambda code, value: typed.append(("desktop", code, value))
r.keyboard = types.SimpleNamespace(emit=lambda t, code, value: typed.append(("steam", code, value)), sync=lambda: None)
r.desktop_until = 100.0
r.steamctl_key(115, 1, 1.0)  # a volume key: the headset's
r.steamctl_key(57, 1, 1.0)
r.steamctl_key(30, 1, 1.0)
r.steamctl_key(30, 0, 1.0)
check("keys: refused ones, a combination's, and typing on the desktop", typed, [("desktop", 30, 1), ("desktop", 30, 0)])
check("...a key ends a modifier's tap", r.held.tap, None)
typed.clear()
r.desktop_until = 0.0
r.steamctl_key(30, 1, 1.0)
r.desktop_until = 100.0
r.steamctl_key(30, 0, 2.0)
check("typing goes to Steam: Steam gets it, and its release though the desktop has typing now",
      typed, [("desktop", 30, 1), ("steam", 30, 1), ("desktop", 30, 0), ("steam", 30, 0)])

print(f"{len(failures)} failed" if failures else "all passed")
sys.exit(1 if failures else 0)
