"""Bounded local memory history for ft-plasmawatch. All memory figures are KiB.

Read counters only. Never log command lines, window titles, file names, arbitrary
process names or cgroup paths. A shared buffer can appear in several processes.
"""
import os
from pathlib import Path
import queue
import threading
import time

INTERVAL = 30
MAX_LOG = 4 * 1024 * 1024
MAX_FDS = 1024
MAX_PROCESSES = 32
# Also include large applications regardless of their name. Only these fixed
# labels make it into a report, since a task can set its own comm to anything.
CORE = {"kwin_wayland", "plasmashell", "ft-screens", "Xwayland", "vrcompositor", "ft-plasmawatch"}
KNOWN = CORE | {"steam", "steamwebhelper", "vrserver", "vrwebhelper", "XRServiceLoopTh",
                "chrome", "chromium", "helium", "t3code", "plasma-discover", "ft-hands", "ft-handview"}


def read(path):
    try:
        return path.read_text(errors="replace")
    except OSError:
        return ""


def counters(text):
    """Numeric fields from status, meminfo, memory.stat or fdinfo."""
    out = {}
    for line in text.splitlines():
        row = line.split()
        if len(row) >= 2 and row[1].isascii() and row[1].isdigit() and len(row[1]) <= 20:
            out[row[0].rstrip(":")] = int(row[1])
    return out


def graphics(pid):
    """DMA-BUF sizes by inode and resident DRM memory by device/client.

    The same buffer is often exported by one client and imported by another.
    Do not add these measures together. '?' means inaccessible or incomplete.
    """
    buffers, clients = {}, {}
    partial = False
    try:
        with os.scandir(pid / "fd") as entries:
            for n, entry in enumerate(entries):
                if n >= MAX_FDS:
                    partial = True
                    break
                try:
                    target = os.readlink(entry.path)
                except FileNotFoundError:  # closed between readdir and readlink
                    continue
                dma = target.startswith("/dmabuf:")
                if not dma and not target.startswith("/dev/dri/"):
                    continue
                info = counters(read(pid / "fdinfo" / entry.name))
                if dma and "ino" in info and "size" in info:
                    buffers[info["ino"]] = info["size"]
                elif not dma and "drm-client-id" in info:
                    # msm reports KiB and omits resident-memory for an empty client.
                    if "drm-resident-memory" in info or info.get("drm-total-memory") == 0:
                        clients[target, info["drm-client-id"]] = info.get("drm-resident-memory", 0)
                    else:
                        partial = True
                else:
                    partial = True
    except OSError:
        return "gpu=?"
    if not buffers and not clients:
        return "gpu=?" if partial else ""
    return (f"dma={len(buffers)}/{sum(buffers.values()) // 1024} drm={sum(clients.values())}"
            + (" partial" if partial else ""))


def group(pid):
    for line in read(pid / "cgroup").splitlines():
        if line.startswith("0::/") and ".." not in line.split("/"):
            return line[4:].lstrip("/")
    return None


def group_memory(root, path):
    if path is None:
        return "group=?"
    unit = Path(path).name
    # A desktop opened from Steam can share steam.service with unrelated processes.
    label = unit if unit in ("frametop-desktop.service", "steam.service") else "other"
    base = root / path
    values = counters(read(base / "memory.stat"))
    for name in ("current", "peak", "swap.current", "swap.peak"):
        value = read(base / ("memory." + name)).strip()
        if value.isascii() and value.isdigit():
            values[name] = int(value)
    return "group=" + label + " " + " ".join(
        f"{k}={values[k] // 1024}" if k in values else f"{k}=?"
        for k in ("current", "peak", "anon", "file", "shmem", "kernel", "swap.current", "swap.peak"))


def sample(proc=Path("/proc"), groups=Path("/sys/fs/cgroup")):
    system = counters(read(proc / "meminfo"))
    summary = [f"{k}={system.get(k, '?')}" for k in ("MemAvailable", "SwapFree")]
    for line in read(proc / "pressure/memory").splitlines():
        fields = line.split()
        if len(fields) > 1 and fields[0] in ("some", "full") and fields[1].startswith("avg10="):
            summary.append(f"{fields[0]}10={fields[1][6:]}")
    rows = []
    desktop = group(proc / "self")
    session_unit = Path(desktop or "").name in ("frametop-desktop.service", "steam.service")
    for pid in proc.iterdir():
        if not pid.name.isdecimal():
            continue
        try:
            if pid.stat().st_uid != os.getuid():
                continue
        except OSError:
            continue
        status = read(pid / "status")
        if not status.startswith("Name:"):
            continue
        name = status.split("\n", 1)[0][5:].strip()
        mem = counters(status)
        if "VmRSS" not in mem:
            continue
        if name == "kwin_wayland" and not session_unit:
            desktop = group(pid) or desktop
        if name not in KNOWN:
            name = "other"
        rows.append((name, pid, mem, group(pid)))

    # First the compositors, then the largest residents (including swapped
    # pages). Keep room for browser GPU processes even with many large apps.
    rows.sort(key=lambda r: r[2]["VmRSS"] + r[2].get("VmSwap", 0), reverse=True)
    in_group = [r for r in rows if desktop is not None and r[3] == desktop]
    browsers = [r for r in rows if r[0] in ("chrome", "chromium", "helium")]
    chosen = ([r for r in rows if r[0] in CORE] + rows[:10] + in_group[:8]
              + browsers[:10] + [r for r in rows if r[0] in KNOWN])
    summary.append(group_memory(groups, desktop))
    seen = set()
    for name, pid, mem, scope in chosen:
        if pid in seen:
            continue
        if len(seen) >= MAX_PROCESSES:
            break
        seen.add(pid)
        if scope and "io.github.chromium_frame.ChromiumFrame." in scope:
            name = "chromium-frame"
        if scope is not None and scope == desktop:
            name += "*"
        metrics = " ".join(f"{key}={mem.get(key, '?')}" for key in ("VmRSS", "RssAnon", "VmSwap", "VmHWM"))
        summary.append(f"{name}[{pid.name}] {metrics} {graphics(pid)}".rstrip())
    return " | ".join(summary)


def append(path, line):
    data = (line + "\n").encode()
    path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    if path.exists() and path.stat().st_size + len(data) > MAX_LOG:
        path.replace(path.with_suffix(".log.1"))
    fd = os.open(path, os.O_APPEND | os.O_WRONLY | os.O_CREAT | os.O_NOFOLLOW, 0o600)
    with os.fdopen(fd, "ab") as out:
        out.write(data)


class History:
    """A single slow or blocked read must never hold up the D-Bus watchdog."""

    def __init__(self, log):
        self.log = log
        self.path = Path.home() / ".local/state/frametop/plasmawatch-memory.log"
        self.requests = queue.Queue(maxsize=1)

    def start(self):
        try:
            threading.Thread(target=self.run, name="memory", daemon=True).start()
        except (RuntimeError, OSError):
            self.log("cannot start memory history")

    def stalled(self, name):
        try:
            self.requests.put_nowait(name)
        except queue.Full:
            pass  # one pending snapshot is enough for simultaneous stalls

    def run(self):
        # On Linux nice applies to the calling thread only.
        try:
            os.nice(10)
        except OSError:
            pass
        reason = "start"
        failed = False
        while True:
            try:
                stamp = time.strftime("%Y-%m-%dT%H:%M:%S%z")
                append(self.path, f"{stamp} {reason} KiB {sample()}")
                failed = False
            except Exception as exc:
                # Keep polling even across /proc races, missing counters or a full disk.
                if not failed:
                    self.log(f"memory history unavailable ({type(exc).__name__})")
                failed = True
            try:
                reason = "stall=" + self.requests.get(timeout=INTERVAL)
            except queue.Empty:
                reason = "periodic"
