"""ft-layout screen-size N WxH METRES (from ft-screens): desktop screen N was resized by an edge of
its panel (screens/vrdeskedge.cpp), which changes its resolution at the density it had. KWin's
output gets the new pixels (ft-screens' `size`), and the layout keeps them and the width, so the
next desktop start has them too. ft-screens lays KWin's outputs out again once the new picture
comes (`ft-layout scale`)."""
import math
import re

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
    layout = L.load_layout()
    i, w, h, metres = parse(args, L.screen_count(layout))
    (sock or L.screens_socket()).ask(f"size {i + 1} {w} {h}")
    screens = layout.setdefault("screens", [])
    while len(screens) <= i:
        screens.append({"size": [1920, 1080], "metres": 1920 / L.PIXELS_PER_METRE})
    screens[i]["size"], screens[i]["metres"] = [w, h], round(metres, 4)
    L.save_layout(layout)
    L.log(f"screen {i + 1}: {w}x{h}, {screens[i]['metres']} m wide")
