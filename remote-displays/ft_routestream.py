"""A remote display's stream settings per route, as Remote Displays shows and saves them (user,
2026-11-29): the display's own size, frame rate and bitrate are the dongle's (a direct link's),
and the network uses the same unless it has its own ("routes": {"network": {...}} in the layout,
stream/route_settings.h). Pure: what the page's model says, and what ft-layout remote set is asked.
"""
import ft_layout


def _route(d, name):
    routes = d.get("routes") if isinstance(d.get("routes"), dict) else {}
    return routes[name] if isinstance(routes.get(name), dict) else {}


def _number(route, key, default):
    v = route.get(key)
    return int(v) if type(v) is int else int(default)


def model(d):
    """The model's entries for a display: the dongle row's values (the display's own, or what a
    direct route saved before still has instead) and the network row's (its own, else the dongle's)."""
    w, h = d.get("size", [2560, 1440])
    fps, bitrate = int(d.get("fps", 60)), int(d.get("bitrate", 0))
    direct, network = _route(d, "direct"), _route(d, "network")
    dw, dh = ft_layout.route_size(direct) or (int(w), int(h))
    dfps, dbitrate = _number(direct, "fps", fps), _number(direct, "bitrate", bitrate)
    nw, nh = ft_layout.route_size(network) or (dw, dh)
    return {"width": int(w), "height": int(h), "fps": fps, "bitrate": bitrate,
            "directWidth": dw, "directHeight": dh, "directFps": dfps, "directBitrate": dbitrate,
            "networkOwn": bool(network), "networkWidth": nw, "networkHeight": nh,
            "networkFps": _number(network, "fps", dfps), "networkBitrate": _number(network, "bitrate", dbitrate),
            "hasRoutes": bool(direct or network)}


def dongle_args(d, width, height, fps, bitrate):
    """ft-layout remote set's KEY=VALUEs for the dongle row: the display's own settings, and any
    settings a direct route still has of its own go, so the row is the one place they're set."""
    return [f"size={width}x{height}", f"fps={fps}", f"bitrate={bitrate}"] + \
        [f"direct.{key}=" for key in ("size", "fps", "bitrate") if key in _route(d, "direct")]


def network_args(own, width, height, fps, bitrate):
    """ft-layout remote set's KEY=VALUEs for the network row: its own settings, or none (the
    dongle's). A width or height of 0 leaves the size the dongle's (a Mac's main display has one
    size), and a bitrate under 0 the dongle's (macOS sets its own)."""
    if not own:
        return ["network.size=", "network.fps=", "network.bitrate="]
    return [f"network.size={width}x{height}" if width > 0 and height > 0 else "network.size=",
            f"network.fps={fps}", f"network.bitrate={bitrate}" if bitrate >= 0 else "network.bitrate="]
