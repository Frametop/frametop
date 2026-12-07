"""A profile's PC window panels, opened again with it (docs/profiles.md, How it works, "PC apps"; user, 2026-12-07:
"let frametop remote displays open apps on remote devices that are closed if those apps are saved in
the profile").

A window panel's id names its window's address on the PC, and the address dies with the window. A
profile keeps the panel's place by that id (profiles[NAME]["remote"][ID]) and, when the panel's PC
app can be started again (pc_app: a desktop file, a Start menu shortcut or a Store app), what to start:
"window": {"host", "app", "size"}. Opening the profile (ft-layout use, and the desktop's start in it)
opens each of its window panels that isn't open: a panel of that app the profile doesn't have (moved
to the old one's place, so the app isn't started twice), else a window of that app on the PC with no
panel yet, else the app started there. The panel goes where the old one was, and takes its id in
every profile that kept it. A new panel's id is never one a profile keeps for a closed window (it
would take that window's place).

A PC that desktopless mode pulls is left to it: it starts that PC's apps by place
(ft_desktopless.launch_missing).
"""
import json

import ft_layout as L
import ft_windows as W
import ft_windowscale


def spec(host, d):
    """What opens window panel d again: None when its app can't be started (a window known by its
    class alone)."""
    app = d.get("pc_app")
    if not isinstance(app, str) or not W.WINDOW_APP.fullmatch(app):
        return None
    size = d.get("asked_size") or d.get("size") or W.WINDOW_SIZE
    return {"host": host.get("name") or host["address"], "app": app, "size": [int(v) for v in size]}


def record(layout, remote):
    """What opens them again into a profile's remote entries for the window panels in it (ft-layout save)."""
    for _, host, d in L.remote_displays(layout):
        s = spec(host, d) if d.get("window") and d.get("id") in remote else None
        if s:
            remote[d["id"]]["window"] = s


def keep(layout, host, d):
    """Window panel d is going (ft_windows.window_forget): the profiles that keep it keep what opens it
    again (the size each was saved with), and forget it where nothing can."""
    s = spec(host, d)
    for profile in layout.get("profiles", {}).values():
        remote = profile.get("remote", {})
        if d["id"] not in remote:
            continue
        if s:
            remote[d["id"]].setdefault("window", s)
        else:
            del remote[d["id"]]


def kept(layout):
    """The ids profiles keep for window panels to open again."""
    return {key for profile in layout.get("profiles", {}).values() for key, entry in profile.get("remote", {}).items()
            if isinstance(entry, dict) and isinstance(entry.get("window"), dict)}


def rekey(layout, old, new):
    """Every profile's place and dashboard tile for panel `old` is panel `new`'s now (not in a profile that
    has a place for `new` already)."""
    for profile in layout.get("profiles", {}).values():
        remote = profile.get("remote", {})
        if old not in remote or new in remote:
            continue
        remote[new] = remote.pop(old)
        tiles = profile.get("tiles")
        if isinstance(tiles, list):
            profile["tiles"] = [[f"remote:{new}", t[1]] if isinstance(t, list) and len(t) == 2 and t[0] == f"remote:{old}"
                                else t for t in tiles]


def wanted(remote, host_name, live):
    """[(id, entry, app)]: the profile's window panels of that PC that aren't open."""
    out = []
    for key, entry in remote.items():
        ws = entry.get("window") if isinstance(entry, dict) else None
        if key in live or not isinstance(ws, dict) or ws.get("host") != host_name:
            continue
        app = ws.get("app")
        if isinstance(app, str) and W.WINDOW_APP.fullmatch(app):
            out.append((key, entry, app))
    return out


def asked_size(ws):
    """The size a profile's window panel is asked at, within what a window panel may be."""
    size = ws.get("size")
    if not (isinstance(size, list) and len(size) == 2):
        return W.WINDOW_SIZE
    return tuple(int(W.number(size[i], W.WINDOW_SIZE[i], W.WINDOW_RESIZE_MIN[i], W.WINDOW_RESIZE_MAX[i])) for i in (0, 1))


def place_of(entry):
    """A profile's place for a panel, as a panel's fields."""
    place = json.loads(json.dumps({k: entry[k] for k in L.REMOTE_KEPT if k in entry}))
    if entry.get("hidden"):
        place["hidden"] = True
    return place


def adopt(d, entry):
    """Panel d (open already) to a profile's place, shown or hidden as the profile has it."""
    for k in L.SPATIAL:
        d.pop(k, None)
    d.update(place_of(entry))
    if not entry.get("hidden"):
        d.pop("hidden", None)


def place_now(layout, ids):
    """Panels already open moved to their places now, if the desktop runs."""
    try:
        sock = L.screens_socket()
        eye, heading = L.remote_anchor(sock, layout)
        L.place_remotes(sock, layout, L.native_count(layout), eye, heading, only=ids)
    except (L.NoAnswer, RuntimeError) as e:
        L.log(f"not placed now: {e}")


def open_one(layout, host, port, answer, free, app, entry):
    """Panel for `app` at the profile's place: a window of it with no panel (taken from `free`), else
    the app started. RuntimeError: the PC didn't, or there's no room for another panel."""
    if len(L.remote_displays(layout)) >= L.REMOTE_MAX:   # (before starting an app nothing would show)
        raise RuntimeError(f"at most {L.REMOTE_MAX} remote displays and windows")
    place = place_of(entry)
    size, scaled = W.window_opening(host, answer, app, asked_size(entry["window"]))
    w = next((w for w in free if ft_windowscale.app_of(w) == app), None)
    if w is not None:
        free.remove(w)
        address, title = str(w.get("address", "")), str(w.get("title") or w.get("class") or "")
    else:
        opened = W.window_launch(host, port, app, size, scaled)
        address, title = str(opened.get("address", "")), W.window_app_title(app, opened)
    return W.window_add(layout, host, port, address, title, size, fields={**scaled, "pc_app": app, **place}), w is None


def pulled(layout, name):
    """The PCs desktopless mode starts the apps of in profile `name`."""
    import ft_desktopless
    if not ft_desktopless.profile_wants(layout, name):
        return set()
    return {ft_desktopless.host_name(h) for h, _ in ft_desktopless.pulled_hosts(layout)}


def reopen(name):
    """Profile `name`'s window panels that aren't open, opened (see the module). Returns how many."""
    layout = L.load_layout()
    remote = layout.get("profiles", {}).get(name, {}).get("remote", {})
    if not remote:
        return 0
    skip = pulled(layout, name)
    count, moved = 0, set()
    for host in layout.get("hosts", []):
        host_name = host.get("name") or host["address"]
        port = host.get("windows", {}).get("port") if isinstance(host.get("windows"), dict) else None
        live = {d["id"] for _, _, d in L.remote_displays(layout)}
        stale = any(d.get("window") and d["id"] in remote for d in host.get("displays", []))
        if not isinstance(port, int) or host_name in skip or not (stale or wanted(remote, host_name, live)):
            continue
        try:
            answer = W.window_api(host, port, "GET", "/api/frametop/windows")
        except RuntimeError as e:
            L.log(f"profile {name!r}: {host_name}'s window panels weren't opened: {e}")
            continue
        windows = answer.get("windows", [])
        W.window_prune(layout, host, windows)   # a closed window's panel: what opens it again stays in the profiles
        live = {d["id"] for _, _, d in L.remote_displays(layout)}
        panelled = {W.address_of(d) for d in host.get("displays", []) if d.get("window")}
        free = [w for w in windows if w.get("address") not in panelled]
        others = [d for d in host.get("displays", []) if d.get("window") and not d.get("off") and d.get("id") not in remote]
        for old, entry, app in wanted(remote, host_name, live):
            d = next((d for d in others if d.get("pc_app") == app), None)
            if d is not None:
                others.remove(d)
                adopt(d, entry)
                moved.add(d["id"])
                how = "moved"
            else:
                try:
                    d, started = open_one(layout, host, port, answer, free, app, entry)
                except RuntimeError as e:
                    L.log(f"profile {name!r}: {app} on {host_name}: {e}")
                    continue
                how = "started" if started else "opened"
            rekey(layout, old, d["id"])
            count += 1
            L.log(f"profile {name!r}: {how} {app} on {host_name} as {d['id']}")
    if count:
        L.save_layout(layout)
    if moved:
        place_now(layout, moved)
    return count
