"""The Quest 3 hand model (research): what the window needs to offer it and follow it, without GTK.

The installed release's hands/quest/extract.sh does the work, in the install's service (job.start_quest), from a
Quest 3 over USB or from a firmware export of one (a .zip or folder of its hand tracking runtime folder,
extract.sh --export PATH). It prints a `quest: {json}` line at each step (hands/quest/extract.py has the list). Progress reads them
for the progress page: the step, what the user has to do now (plug the Quest in, allow USB debugging), and
why it stopped.

It's offered only with an experimental Frametop installed whose release has extract.sh (user, 2026-12-07:
"experimental + acknowledge"): it reads Meta's files off the user's own Quest 3, and Meta's terms may not
allow that, so the page asks the user to say they understand first.
"""
import json
import os

from . import job

ACKNOWLEDGE = ("This reads Meta's hand tracking files from my own Quest 3 for use on my own Frame. Meta's "
               "terms may not allow this.")
ACKNOWLEDGE_EXPORT = ("This reads Meta's hand tracking files from a Quest 3 firmware export for use on my own Frame. "
                      "Meta's terms may not allow this.")
# extract.sh's steps, in order (extract.py's STEPS between access and engine; host only when it's needed). From a
# firmware export (--export) it's read, then fetch on: no access, usb, host or pull.
STEPS = ("access", "usb", "host", "pull", "read", "fetch", "build", "split", "install", "engine", "check")
PREFIX = "quest: "


FORCE = "FRAMETOP_INSTALLER_QUEST"   # 1: offer it with a stable Frametop too, for testing (still needs extract.sh)


def available(channel, has_extract, env=os.environ):
    """Offer it: an experimental Frametop is installed (or FORCE is 1), and its release has extract.sh."""
    return (channel == "experimental" or env.get(FORCE) == "1") and bool(has_extract)


def parse(line):
    """A `quest: {json}` line's dict, or None for any other line."""
    if not line.startswith(PREFIX):
        return None
    try:
        what = json.loads(line[len(PREFIX):])
    except ValueError:
        return None
    return what if isinstance(what, dict) else None


class Progress(job.Progress):
    """job.Progress for extract.sh's log: `step` is what it's doing, `download` (the line under it) what
    the user has to do now, `error` why it stopped, `done` where the model went."""

    def __init__(self):
        super().__init__()
        self.step = "Starting"
        self.error = ""
        self.done = ""

    def _take(self, chunks):
        new = []
        for line in chunks:
            what = parse(line)
            if what is None:   # the rest of the log (sudo, npu/install.sh, ft-hands' line): as the install's
                new += super()._take([line])
                continue
            text = str(what.get("say", ""))
            if "step" in what:
                if what["step"] in STEPS:
                    self.fraction = max(self.fraction, STEPS.index(what["step"]) / len(STEPS))
                self.step, self.download = text or self.step, ""
            elif "wait" in what:
                self.download = text
            elif "error" in what:
                self.error, self.download = str(what["error"]), ""
                text = f"Stopped: {self.error}"
            elif "done" in what:
                self.done = str(what["done"])
                text = f"The model is in {self.done}"
            if text:
                self.lines.append(text)
                new.append(text)
        return new
