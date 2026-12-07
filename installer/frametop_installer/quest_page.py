"""The Quest 3 hand model pages (research): how to turn on USB debugging on the Quest, the acknowledgement,
the password, then the progress page (progress_page.py, following extract.sh) and how it ended. quest.py
says when it's offered and reads extract.sh's lines."""
import gi

gi.require_version("Gtk", "4.0")
from gi.repository import Gtk  # noqa: E402

from . import host, job, quest  # noqa: E402
from .widgets import boxed_list, button, check_row, in_thread, label, password_field, vbox  # noqa: E402

SETUP = (
    ("Turn on Developer mode",
     "You need a Meta developer account (developers.meta.com/horizon: create or join an organization, and verify "
     "the account once). Then, in the Meta Horizon app on your phone: Devices, your Quest 3, Headset settings, "
     "Developer mode: on."),
    ("Plug the two headsets together",
     "Use a USB-C data cable from the Quest 3 to the Frame. A charge-only cable won't work."),
    ("Allow USB debugging",
     "When this page says so, put the Quest 3 on and choose Allow in \"Allow USB debugging?\". It asks each time: "
     "Frametop keeps no key for it."),
)
WHAT_IT_DOES = (
    "Frametop copies two files off your Quest 3: its hand pose model and its generic hand. Nothing on the Quest "
    "changes. It checks them against the Quest 3 firmware Frametop was tested with, builds the model files for "
    "the Frame with UmeFrame's decoders (downloaded from GitHub at a fixed version), and puts them in "
    "~/.local/share/frametop-research/quest3, readable by you alone. The copies, the decoders and the USB rule "
    "it needs are removed at the end. Nothing is sent anywhere.")
DONE = ("Hand tracking uses Meta's Quest 3 model now. You can unplug the Quest 3, and turn Developer mode off "
        "again if you like. To go back to Frametop's own model: Frametop Settings, Hands, Hand tracking engine.")


class QuestPages:
    """Mixed into the Window: uses its page(), launch(), show_versions(), close(), dry_run, busy, keypads,
    password, forget_password(), and the progress page's status, step, download, bar, progress and
    done_buttons."""

    def show_quest(self):
        steps = boxed_list()
        for n, (title, detail) in enumerate(SETUP, 1):
            row = vbox(spacing=4, margin_top=10, margin_bottom=10, margin_start=14, margin_end=14)
            row.append(label(f"{n}. {title}", css=("heading",)))
            row.append(label(detail, css=("dim-label",)))
            steps.append(row)
        self.quest_ack = Gtk.CheckButton()
        ack_list = boxed_list()
        ack_row, _ = check_row(self.quest_ack, "I understand", quest.ACKNOWLEDGE)
        ack_list.append(ack_row)
        go = button("Next", self.quest_acknowledged, css=("suggested-action",))
        go.set_sensitive(False)
        self.quest_ack.connect("toggled", lambda c: go.set_sensitive(c.get_active()))
        self.page("quest", label("Quest 3 hand model", css=("title-1",)),
                  label("Research. Experimental Frametop only.", css=("warning",)),
                  label("Use Meta's Quest 3 hand tracking model on your Frame, taken from your own Quest 3. "
                        "Frametop doesn't include it: it reads it from your headset."),
                  steps, label(WHAT_IT_DOES, css=("dim-label",)), ack_list,
                  buttons=[button("Back", self.show_versions), go])

    def quest_acknowledged(self):
        if not self.quest_ack.get_active():
            return
        if self.password:   # typed for an install in this window already
            return self.quest_begin(self.password)
        if not self.dry_run and not host.password_set():
            return self.show_message("Set a password first",
                                     "Taking the model off the Quest needs sudo, and your user has no password "
                                     "yet. Set one with passwd in a terminal, then open this page again.")
        self.keypads = []
        self.quest_error = label("", css=("error",), visible=False)
        self.quest_pw, field = password_field("Your SteamOS password", self.quest_check_password, self.keypads)
        self.page("quest-password", label("Your password", css=("title-1",)),
                  label("Letting Frametop reach the Quest over USB needs sudo, and so does moving the NPU to the "
                        "Quest model if it runs Frametop's. It's kept in this window's memory until it's done."),
                  field, self.quest_error,
                  buttons=[button("Back", self.show_quest),
                           button("Start", self.quest_check_password, css=("suggested-action",))])
        self.quest_pw.grab_focus()

    def quest_check_password(self):
        text = self.quest_pw.get_text()
        if not text or self.busy:
            return
        pw = bytearray(text.encode())
        self.quest_pw.set_text("")
        self.busy = True

        def done(ok):
            self.busy = False
            if not ok:
                pw[:] = bytes(len(pw))
                self.quest_error.set_label("sudo didn't take that password. Try again.")
                return self.quest_error.set_visible(True)
            self.forget_password()
            self.password = pw
            self.quest_begin(pw)
        in_thread(lambda: self.dry_run or host.check_password(pw), done, lambda _: done(False))

    def quest_begin(self, pw):
        dry_run = self.dry_run
        self.launch(pw, lambda: job.start_quest(True, dry_run=dry_run), "Starting...",
                    "Taking the model off the Quest didn't start")

    def quest_finished(self, where, rc):
        """The progress page's end for kind "quest": what happened, and what next."""
        p = self.progress
        if where == "done":
            self.status.set_label("The Quest 3 hand model is on your Frame")
            self.step.set_label(DONE)
            self.bar.set_fraction(1)
        else:
            self.status.set_label("It stopped")
            self.step.set_label(p.error or ("It stopped without finishing." if rc is None
                                            else f"It ended with exit status {rc}."))
            self.done_buttons.append(button("Try again", self.show_quest))
        self.download.set_visible(False)
        self.done_buttons.append(button("Close", self.close, css=("suggested-action",)))

    def show_quest_state(self, where, state, rc):
        """Opened after a run ended with the window closed: how it went, once."""
        job.save_state(dict(state, seen=True))   # (shown once, an unfinished run too: Try again starts afresh)
        if where == "done":
            return self.page("quest-state", label("The Quest 3 hand model is on your Frame", css=("title-1",)),
                             label(DONE), buttons=[button("Back", self.show_versions),
                                                   button("Close", self.close, css=("suggested-action",))])
        p = quest.Progress()
        try:
            p.feed(job.LOG.read_bytes()[-20000:])
            p.flush()
        except OSError:
            pass
        why = p.error or ("It stopped without finishing: the headset may have restarted."
                          if where == "unfinished" else f"It ended with exit status {rc}.")
        log = label("\n".join(p.lines[-25:]) or "(empty)", css=("monospace", "dim-label"), selectable=True)
        self.page("quest-state", label("Taking the Quest 3 hand model didn't finish", css=("title-1",)),
                  label(why), Gtk.Expander(label="The end of its log", child=log),
                  buttons=[button("Back", self.show_versions),
                           button("Try again", self.show_quest, css=("suggested-action",))])
