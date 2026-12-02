"""A remote display's stream settings per route, as Remote Displays shows and saves them (user,
2026-11-29): the display's own size, frame rate and bitrate are the dongle's (a direct link's),
and the network uses the same unless it has its own ("routes": {"network": {...}} in the layout,
stream/route_settings.h). A layout from before can have a direct route with settings of its own,
which ft-stream uses through the dongle alone: the rows say what each route streams with, and
applying one makes them the display's own without changing what the other route streams with.
Pure: what the page's model says, and what ft-layout remote set is asked.
"""
import ft_routes


def _through(d, name):
    """(the route has settings of its own, {"size": (w, h), "fps", "bitrate"} its stream has)."""
    own, size, fps, bitrate = ft_routes.stream(d, name)
    return own, {"size": size or tuple(int(x) for x in d.get("size", [2560, 1440])), "fps": fps, "bitrate": bitrate}


def _own(d):
    """The display's own settings: what a route with none of its own streams with."""
    return _through({k: v for k, v in d.items() if k != "routes"}, "direct")[1]


def _kv(key, value, route=""):
    text = "" if value is None else f"{value[0]}x{value[1]}" if key == "size" else str(value)
    return f"{route}{key}={text}"


def model(d):
    """The model's entries for a display: the dongle row's values (the display's own, or what a
    direct route saved before still has instead; directOwn says it has) and the network row's.
    networkOwn: it doesn't stream with the dongle's, having settings of its own, or the display's
    under a direct route's."""
    own, (direct_own, direct), (network_own, network) = _own(d), _through(d, "direct"), _through(d, "network")
    return {"width": own["size"][0], "height": own["size"][1], "fps": own["fps"], "bitrate": own["bitrate"],
            "directOwn": direct_own, "directWidth": direct["size"][0], "directHeight": direct["size"][1],
            "directFps": direct["fps"], "directBitrate": direct["bitrate"],
            "networkOwn": network_own or network != direct,
            "networkWidth": network["size"][0], "networkHeight": network["size"][1],
            "networkFps": network["fps"], "networkBitrate": network["bitrate"],
            "hasRoutes": direct_own or network_own}


def _direct_cleared(d):
    return [_kv(key, None, "direct.") for key in ft_routes.KEYS if key in ft_routes.of(d, "direct")]


def dongle_args(d, width, height, fps, bitrate):
    """ft-layout remote set's KEY=VALUEs for the dongle row: the display's own settings, and any
    settings a direct route still has of its own go, so the row is the one place they're set. A
    network that streamed with other settings than that direct route's keeps them, as its own:
    each one it has none for that ft-stream takes (one it won't take is replaced), and that a
    route can have (a display's own from a layout written by hand can be past a route's limits:
    asking for it would refuse the whole Apply)."""
    new = {"size": (width, height), "fps": fps, "bitrate": bitrate}
    m, route, network = model(d), ft_routes.of(d, "network"), _through(d, "network")[1]

    def kept(key):
        return m["directOwn"] and m["networkOwn"] and ft_routes.value(route, key) is None \
            and network[key] != new[key] and ft_routes.parsed(key, _kv(key, network[key]).partition("=")[2])[0]
    return [_kv(key, new[key]) for key in ft_routes.KEYS] + _direct_cleared(d) + \
        [_kv(key, network[key], "network.") for key in ft_routes.KEYS if kept(key)]


def network_args(d, own, width, height, fps, bitrate):
    """ft-layout remote set's KEY=VALUEs for the network row: its own settings, or none (the
    dongle's: a direct route's own then become the display's, so both routes have them). A width
    or height of 0 leaves the size the dongle's (a Mac's main display has one size), and a bitrate
    under 0 the dongle's (macOS sets its own)."""
    if not own:
        direct, own = _through(d, "direct")[1], _own(d)
        return [_kv(key, direct[key]) for key in ft_routes.KEYS if direct[key] != own[key]] + _direct_cleared(d) + \
            ["network.size=", "network.fps=", "network.bitrate="]
    return [f"network.size={width}x{height}" if width > 0 and height > 0 else "network.size=",
            f"network.fps={fps}", f"network.bitrate={bitrate}" if bitrate >= 0 else "network.bitrate="]
