"""A display's curve radius set by hand, kept for that display (user, 2026-11-29: "it should
display the curve radius as a slider on the menu ... as well as memorize per display, it should
do this per profile save as well").

ft-layout curve-radius N RADIUS (from ft-screens): panel N's bar menu set its curve radius
(screens/vrbarmenu.cpp: the Curve Radius slider, Automatic Radius). RADIUS is in metres, 0 for
automatic: its distance from the head each time it's moved. N is ft-screens' number, a desktop
screen (1 up) or a remote display (101 up). ft-screens has the radius already; the layout keeps it
("curve_radius" in the screen's or the display's entry), so the next desktop start has it, and so
do the profiles saved from then on (ft_layout's save_named).

told(n, d): a remote display's, as ft-screens takes it ("curveset"), and tell() asks it: when its
panel is made or comes back, and when it's placed. A desktop screen's goes with
ft_layout.send_curve_radii.
"""
import math

import ft_layout as L

MIN, MAX = 0.25, 20.0   # metres (vr.cpp's kCurveSetMin and kCurveSetMax)


def parse(args):
    """(number, radius) from N RADIUS, or RuntimeError saying what's wrong."""
    if len(args) != 2:
        raise RuntimeError("usage: ft-layout curve-radius N RADIUS")
    if not args[0].isdigit():
        raise RuntimeError(f"curve-radius: no panel {args[0]!r}")
    try:
        radius = float(args[1])
    except ValueError:
        radius = math.nan
    if not (math.isfinite(radius) and (radius == 0 or MIN <= radius <= MAX)):
        raise RuntimeError(f"curve-radius: {MIN} to {MAX:g} metres, or 0 for automatic, not {args[1]!r}")
    return int(args[0]), round(radius, 3)


def of(entry):
    """An entry's radius set by hand, in metres; 0: automatic (or nothing it can be read from)."""
    try:
        radius = float(entry.get("curve_radius", 0) or 0)
    except (TypeError, ValueError):
        return 0.0
    return radius if math.isfinite(radius) and MIN <= radius <= MAX else 0.0


def keep(layout, n, radius):
    """Panel n's radius into its entry in `layout`; the entry's name for the log. A radius set
    by hand is the curve a curved one has, as ft-screens has it now."""
    if 1 <= n <= L.screen_count(layout):
        screens = layout.setdefault("screens", [])
        while len(screens) < n:
            screens.append({})
        entry, name = screens[n - 1], f"screen {n}"
    else:
        entry = next((d for m, _, d in L.remote_displays(layout) if m == n), None)
        if entry is None:
            raise RuntimeError(f"curve-radius: no desktop screen or remote display {n}")
        name = f"remote display {entry.get('id')}"
    entry["curve_radius"] = radius
    try:
        curved = float(entry.get("curve", 0) or 0) > 0
    except (TypeError, ValueError):
        curved = False
    if radius > 0 and curved:
        entry["curve"] = radius
    return name


def command(args):
    n, radius = parse(args)
    layout = L.load_layout()
    name = keep(layout, n, radius)
    L.save_layout(layout)
    L.log(f"{name}: curve radius {f'{radius:g} m' if radius else 'automatic'}")


def told(n, d):
    """A remote display's radius for ft-screens, before its "curve" (which curves it at it)."""
    return f"curveset {n} {of(d):.3f}"


def tell(sock, n, d):
    """told(), asked of ft-screens; one from before curveset says no, which is only logged."""
    try:
        sock.ask(told(n, d))
    except RuntimeError as e:
        L.log(f"remote display {d.get('id')}: {e}")
