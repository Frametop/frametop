"""A desktop screen's resolution while the desktop runs (ft-screens: its `size` resizes KWin's
output live).

ft-layout screen-size N WxH METRES (from ft-screens): desktop screen N was resized by an edge of
its panel (screens/vrdeskedge.cpp), which changes its resolution at the density it had. KWin's
output gets the new pixels, and the layout keeps them and the width, so the next desktop start has
them too.

send_sizes (apply_screens): the layout's resolutions to the screens that have others now. That's
a profile opened after an edge resized a screen (`ft-layout use`: a profile keeps each screen's
resolution, docs/profiles.md), or a desktop started with other sizes than its profile's.

Either way ft-screens lays KWin's outputs out again once the new picture comes (`ft-layout scale`)."""
import math
import re
import time

import ft_layout as L

MIN_W, MIN_H, MAX_W, MAX_H = 640, 400, 7680, 4320   # (vrdeskedge.cpp's)


def parse(args, count):
    """(index, w, h, metres) from N WxH METRES, or RuntimeError saying what's wrong."""
    if len(args) != 3:
        raise RuntimeError("usage: ft-layout screen-size N WxH METRES")
    if not re.fullmatch(r"\d+", args[0]) or not 1 <= int(args[0]) <= count:
        raise RuntimeError(f"screen-size: no desktop screen {args[0]!r} (1 to {count})")
    m = re.fullmatch(r"(\d+)x(\d+)", args[1].lower())
    if not m:
        raise RuntimeError(f"screen-size: the size is WxH, not {args[1]!r}")
    w, h = int(m.group(1)), int(m.group(2))
    if not (MIN_W <= w <= MAX_W and MIN_H <= h <= MAX_H):
        raise RuntimeError(f"screen-size: {MIN_W}x{MIN_H} to {MAX_W}x{MAX_H} pixels, not {w}x{h}")
    try:
        metres = float(args[2])
    except ValueError:
        metres = math.nan
    if not (math.isfinite(metres) and 0.15 <= metres <= 12):
        raise RuntimeError(f"screen-size: the width is 0.15 to 12 metres, not {args[2]!r}")
    return int(args[0]) - 1, w + (w & 1), h + (h & 1), metres


def command(args, sock=None):
    i, w, h, metres = parse(args, L.screen_count(L.load_layout()))
    (sock or L.screens_socket()).ask(f"size {i + 1} {w} {h}")
    with L.editing_panels():   # (the other screen of a grab between two is saved at the same time)
        layout = L.load_layout()
        screens = layout.setdefault("screens", [])
        while len(screens) <= i:
            screens.append({"size": [1920, 1080], "metres": 1920 / L.PIXELS_PER_METRE})
        screens[i]["size"], screens[i]["metres"] = [w, h], round(metres, 4)
        L.save_layout(layout)
    L.log(f"screen {i + 1}: {w}x{h}, {screens[i]['metres']} m wide")


SAME = 2   # pixels: KWin's picture of a scaled output can be this far off the size asked for


def live_sizes(sock):
    """{screen number: (w, h)} of the screens ft-screens has a picture of (its "screens")."""
    out = {}
    for word in sock.ask("screens").split()[2:]:
        m = re.fullmatch(r"(\d+):(\d+)x(\d+):.*", word)
        if m and int(m.group(2)) > 0:
            out[int(m.group(1))] = (int(m.group(2)), int(m.group(3)))
    return out


def send_sizes(sock, sizes, wait=3.0):
    """sizes[i], (w, h), to desktop screen i + 1 where it has another resolution now, then up to
    `wait` seconds for the pictures at them, so what follows (the widths, KWin's output positions)
    goes by the new sizes. A screen not shown yet is left alone. The screens sent to."""
    def differ():
        live = live_sizes(sock)
        return [n for n, (w, h) in want.items()
                if n in live and (abs(live[n][0] - w) > SAME or abs(live[n][1] - h) > SAME)]

    want = {i + 1: (int(w) + (int(w) & 1), int(h) + (int(h) & 1)) for i, (w, h) in enumerate(sizes)}  # (even, as the compositor's)
    sent = []
    for n in differ():
        try:
            sock.ask("size %d %d %d" % (n, *want[n]))
        except RuntimeError as e:
            L.log(f"screen {n}: {e}")   # (a size ft-screens won't take: the screen stays as it is)
            del want[n]
            continue
        sent.append(n)
        L.log("screen %d: resolution %dx%d" % (n, *want[n]))
    deadline = time.monotonic() + wait
    while sent and time.monotonic() < deadline and differ():
        time.sleep(0.1)
    return sent
