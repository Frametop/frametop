"""A profile's PC window panels, opened again with it (docs/profiles.md, How it works, "PC apps"; user, 2026-12-07:
"let frametop remote displays open apps on remote devices that are closed if those apps are saved in
the profile").

A window panel's id names its window's address on the PC, and the address dies with the window. A
profile keeps the panel's place by that id (profiles[NAME]["remote"][ID]) and, when the panel's PC
app can be started again (pc_app: a desktop file, a Start menu shortcut or a Store app), what to start:
"window": {"host", "app", "size"}. Opening the profile (ft-layout use, and the desktop's start in it)
opens each of its window panels that isn't open: a window of that app on the PC with no panel yet,
else the app started there. The new panel goes where the old one was, and takes its id in every
profile that kept it.

A PC that desktopless mode pulls is left to it: it starts that PC's apps by place
(ft_desktopless.launch_missing).
"""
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
    again, and forget it where nothing can."""
    s = spec(host, d)
    for profile in layout.get("profiles", {}).values():
        remote = profile.get("remote", {})
        if d["id"] not in remote:
            continue
        if s:
            remote[d["id"]]["window"] = s
        else:
            del remote[d["id"]]


def rekey(layout, old, new):
    """Every profile's place and dashboard tile for panel `old` is panel `new`'s now."""
    for profile in layout.get("profiles", {}).values():
        remote = profile.get("remote", {})
        if old in remote:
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


def open_one(layout, host, port, answer, free, app, entry):
    """Panel for `app` at the profile's place: a window of it with no panel (taken from `free`), else
    the app started. RuntimeError: the PC didn't."""
    place = {k: entry[k] for k in L.REMOTE_KEPT if k in entry}
    if entry.get("hidden"):
        place["hidden"] = True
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
    count = 0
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
        for old, entry, app in wanted(remote, host_name, live):
            try:
                d, started = open_one(layout, host, port, answer, free, app, entry)
            except RuntimeError as e:
                L.log(f"profile {name!r}: {app} on {host_name}: {e}")
                continue
            rekey(layout, old, d["id"])
            count += 1
            L.log(f"profile {name!r}: {'started' if started else 'opened'} {app} on {host_name} as {d['id']}")
    if count:
        L.save_layout(layout)
    return count
