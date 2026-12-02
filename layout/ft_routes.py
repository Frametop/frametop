"""A remote display's own stream settings per route, the way ft-stream / ft-appless reaches its host
(stream/route_settings.h): "direct" through a direct address, "network" through the host's own.
The display's own size, frame rate and bitrate are the dongle's (a direct link's), and the network
uses the dongle's unless it has its own (user, 2026-11-29). A direct route can still have its own
from before the display's were the dongle's (`direct.KEY=` still sets one): they're that route's
alone, as ft-stream has always read them, and Remote Displays makes them the display's own when
its rows are applied (remote-displays/ft_routestream.py). Pure: no layout file and no socket.
"""
import re

LIMITS = {"fps": (1, 240), "bitrate": (0, 500000)}  # kRouteFpsMax, kRouteBitrateMax there
SIZE = (64, 8192)  # a route's own stream size, pixels a side (kRouteSizeMin/Max there)
NAMES = ("direct", "network")
KEYS = ("size", "fps", "bitrate")
USAGE = "direct.size=WxH direct.fps=F direct.bitrate=KBPS network.size=WxH network.fps=F network.bitrate=KBPS"


def of(d, name):
    """A display's own settings for a route, {} without any (or with an entry that isn't one)."""
    routes = d.get("routes") if isinstance(d.get("routes"), dict) else {}
    return routes[name] if isinstance(routes.get(name), dict) else {}


def size(route):
    """A route's own stream size (w, h), made even as ft-stream takes it (ft_layout.stream_size), or
    None: without one, or with one ft-stream won't take."""
    s = route.get("size")
    if isinstance(s, list) and len(s) == 2 and all(type(x) is int and SIZE[0] <= x <= SIZE[1] for x in s):
        return s[0] // 2 * 2, s[1] // 2 * 2
    return None


def number(route, key):
    """A route's own fps or bitrate, or None: without one, or with one ft-stream won't take."""
    v = route.get(key)
    return v if type(v) is int and LIMITS[key][0] <= v <= LIMITS[key][1] else None


def value(route, key):
    """A route's own setting for one of KEYS, as ft-stream takes it, or None."""
    return size(route) if key == "size" else number(route, key)


def stream(d, name):
    """What a display streams with through a route, as ft-stream works it out: (own, size, fps,
    kbit/s). own: the route has a setting of its own (one ft-stream won't take counts: it's there
    to clear). size is None when the route says none: the display's own size then."""
    r = of(d, name)
    fps, bitrate = (int(d.get(key, default)) if number(r, key) is None else number(r, key)
                    for key, default in (("fps", 60), ("bitrate", 0)))
    return any(key in r for key in KEYS), size(r), fps, bitrate


def settings(d):
    """For remote list: {route: (size or None, fps, kbit/s)} for each route with settings of its own."""
    return {name: s[1:] for name in NAMES for s in [stream(d, name)] if s[0]}


def parsed(key, text):
    """A route's KEY=VALUE as remote set takes it: (True, value), the value None for an empty one
    (back to the display's own); (False, None) for a key or value that isn't one."""
    if key == "size":
        if not text:
            return True, None
        if re.fullmatch(r"[0-9]+x[0-9]+", text.lower()):
            w, h = (int(x) for x in text.lower().split("x"))
            if SIZE[0] <= w <= SIZE[1] and SIZE[0] <= h <= SIZE[1]:
                return True, [w // 2 * 2, h // 2 * 2]
    elif key in LIMITS:
        if not text:
            return True, None
        if text.isascii() and text.isdigit() and LIMITS[key][0] <= int(text) <= LIMITS[key][1]:
            return True, int(text)
    return False, None


def keep(d, name, key, value):
    """One of a display's settings for a route (NAMES); None goes back to the display's own. An
    entry that isn't one (a layout written by hand) is replaced."""
    if not isinstance(d.get("routes"), dict):
        d["routes"] = {}
    routes = d["routes"]
    if not isinstance(routes.get(name), dict):
        routes[name] = {}
    if value is None:
        routes[name].pop(key, None)
    else:
        routes[name][key] = value
    for r in [r for r, s in routes.items() if not s]:
        del routes[r]
    if not routes:
        del d["routes"]
