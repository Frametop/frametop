#!/usr/bin/env python3
"""One camera recording, from start to stop: frametop-camrec.service's program (ft-camrec starts it).

  recording.py DIR

It records the headset's microphone (pw-record, DIR/mic.wav) and runs ft-camgrab beside it, which
writes the two eyes into DIR. SIGINT or SIGTERM ends the recording; so does ft-camgrab ending by
itself (the headset taken off, Room View out of colour), and a disk about to fill. What was
recorded is then handed to saving.py in a unit of its own, so the next recording can start while
this one is saved. The wearer hears and reads each step (tell.py).
"""
import os
import shutil
import signal
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.realpath(__file__))
sys.path.insert(0, HERE)
import tell  # noqa: E402
import units  # noqa: E402

GRAB = os.path.join(HERE, "build", "ft-camgrab")
MARK = f"/run/user/{os.getuid()}/frametop-camrec"   # the folder being recorded into, for ft-camrec status
# Saving needs the recording's size again beside it; stop while that and this much are still free.
SPARE = 2 << 30
# ft-camgrab's exit codes that need more words than its own last line.
WHY = {3: "No pictures came from the colour cameras. They run while the headset is worn and Room View is in colour.",
       5: "The colour cameras run at half size. Turn their full size on first: ft-camrec fullsize on --now"}


def last_line(path):
    try:
        with open(path, errors="replace") as f:
            lines = [line.strip() for line in f if line.strip()]
    except OSError:
        lines = []
    return lines[-1].removeprefix("ft-camgrab: ") if lines else ""


def used(folder):
    return sum(e.stat().st_size for e in os.scandir(folder) if e.is_file())


def main(folder):
    stop = []
    for sig in (signal.SIGINT, signal.SIGTERM):
        signal.signal(sig, lambda *_: stop.append("asked"))
    os.makedirs(folder, exist_ok=True)
    with open(MARK, "w") as f:
        f.write(folder + "\n")
    quiet = dict(stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        # The sound starts first and stops last, so it covers the pictures; saving.py lines them up.
        mic = subprocess.Popen(["pw-record", "--rate", "48000", "--channels", "2", "--format", "s16",
                                os.path.join(folder, "mic.wav")], **quiet)
    except OSError:
        mic = None
    log = os.path.join(folder, "grab.log")
    with open(log, "w") as out:
        grab = subprocess.Popen([GRAB, folder], stdin=subprocess.DEVNULL, stdout=out, stderr=out)
    started, told_stop, full, checked = False, False, False, time.monotonic()
    while grab.poll() is None:
        if not started and os.path.exists(os.path.join(folder, "started")):
            started = True
            tell.say("Recording both cameras.", "start")
        if started and time.monotonic() - checked > 5:
            checked = time.monotonic()
            full = shutil.disk_usage(folder).free < used(folder) + SPARE
        if (stop or full) and not told_stop:
            told_stop = True
            grab.send_signal(signal.SIGINT)
        time.sleep(0.1)
    if mic:
        stopped = time.time_ns()
        mic.send_signal(signal.SIGINT)
        try:
            mic.wait(5)
        except subprocess.TimeoutExpired:
            mic.kill()
        with open(os.path.join(folder, "mic_stopped"), "w") as f:
            f.write(f"{stopped}\n")
    os.unlink(MARK)

    if not started:
        tell.say(WHY.get(grab.returncode) or last_line(log) or f"ft-camgrab ended ({grab.returncode})", "error", problem=True)
        shutil.rmtree(folder, ignore_errors=True)
        return 1
    why = ("" if stop else "The disk is nearly full. " if full
           else "The cameras stopped (headset off, or Room View out of colour). ")
    tell.say(why + "Recording stopped, saving it.", "stop", problem=bool(why))
    name = os.path.basename(folder).lstrip(".")
    problem = units.start(f"{units.SAVE_PREFIX}{name}.service", f"Frametop camera recording {name}: save",
                          [sys.executable, os.path.join(HERE, "saving.py"), folder],
                          ["Nice=10", "IOSchedulingClass=idle"])
    if problem:
        tell.say(f"The recording is in {folder}, but saving it didn't start ({problem}): ft-camrec save {folder}",
                 "error", problem=True)
        return 1
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit("usage: recording.py DIR   (ft-camrec start runs it)")
    sys.exit(main(os.path.abspath(sys.argv[1])))
