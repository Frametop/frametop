"""The progress page: follows the install's (or uninstall's) service through its log until it
ends, answers a sudo that comes after the window was opened again, and shows done or failed. An
uninstall's end is uninstall_page.py's."""
import gi

gi.require_version("Gtk", "4.0")
from gi.repository import GLib, Gtk  # noqa: E402

from . import host, job, quest  # noqa: E402
from .askpass import Helper  # noqa: E402
from .widgets import button, in_thread, label, password_field, vbox  # noqa: E402

CRASH_NOTE = ("If your Steam Frame restarts or crashes while Frametop installs, just open Frametop "
              "Installer again and choose Install again: it picks up where it stopped.")
QUEST_CRASH_NOTE = ("If your Steam Frame restarts or crashes meanwhile, open Frametop Installer again and start "
                    "it again: the model only goes in place at the end, so nothing is left half done.")
UNINSTALL_CRASH_NOTE = ("If your Steam Frame restarts or crashes while Frametop uninstalls, open Frametop "
                        "Installer again and choose Try again: it removes what's left.")


class ProgressPage:
    """Mixed into the Window: uses its page(), stack, helper, password, busy, keypads, dry_run,
    close(), show_versions(), install_again(), uninstall_finished() and forget_password()."""

    def launch(self, pw, start_job, waiting, failed_title):
        """Put the scripts on the host, start the password helper when there's a password, then
        start_job() (job.start or job.start_uninstall: "" or why it didn't start), then the progress."""
        self.page("loading", Gtk.Spinner(spinning=True, height_request=48),
                  label(waiting, css=("title-3",), xalign=0.5))

        def work():
            try:
                host.stage()
            except OSError as e:
                return f"couldn't put the installer's scripts in {host.BIN}: {e}"
            return ""

        def staged(err):
            if err:
                return started(err)
            # The helper listens before the install starts, so its first sudo finds it.
            if pw is not None and self.helper is None:
                try:
                    self.helper = Helper(self.ask_again, self.helper_gone)
                    self.helper.give(pw)
                except OSError as e:
                    return started(f"the password helper didn't start: {e}")
            helper = self.helper if pw is not None else None

            def start():
                if helper and not helper.wait_ready():
                    return "the password helper didn't start, so nothing could answer sudo"
                return start_job()
            in_thread(start, started, failed)

        def started(err):
            if err:
                self.forget_password()
                if self.helper:
                    self.helper.close()
                    self.helper = None
                return self.show_message(failed_title, err)
            self.show_progress()

        def failed(e):
            started(f"{e.__class__.__name__}: {e}")
        in_thread(work, staged, failed)

    def show_progress(self, reattach=False):
        self.offset = 0
        self.finished = False
        state = job.load_state() or {}
        self.state = state
        version = state.get("version", "")
        kind = state.get("kind")
        self.progress = quest.Progress() if kind == "quest" else job.Progress()
        what = {"uninstall": "uninstall", "quest": "copy"}.get(kind, "install")
        title = {"uninstall": "Uninstalling Frametop",
                 "quest": ("Reading the Quest 3 hand model from your export" if state.get("export")
                           else "Taking the hand model off your Quest 3")}
        self.status = label(title.get(kind, f"Installing Frametop {version}"), css=("title-1",))
        self.step = label("Starting...", css=("heading",))
        self.bar = Gtk.ProgressBar(show_text=False)
        self.download = label("", css=("dim-label",))
        note = vbox(spacing=6)
        note.add_css_class("card")
        for w in (label("If it restarts or crashes", css=("heading",), margin_top=10, margin_start=14,
                        margin_end=14),
                  label({"uninstall": UNINSTALL_CRASH_NOTE, "quest": QUEST_CRASH_NOTE}.get(kind, CRASH_NOTE),
                        margin_start=14, margin_end=14),
                  label(f"You can close this window and take the headset off: the {what} keeps going. "
                        "Open Frametop Installer again to see how it's doing."
                        + (f" Keep this window open if the {what} asks for your password."
                           if state.get("sudo") else ""),
                        css=("dim-label",), margin_bottom=10, margin_start=14, margin_end=14)):
            note.append(w)
        self.note = note
        self.log = Gtk.TextView(editable=False, cursor_visible=False, monospace=True,
                                wrap_mode=Gtk.WrapMode.WORD_CHAR, left_margin=8, right_margin=8,
                                top_margin=6, bottom_margin=6)
        logscroll = Gtk.ScrolledWindow(child=self.log, min_content_height=260, vexpand=True)
        self.logscroll = logscroll
        expander = Gtk.Expander(label="Details", child=logscroll)
        # Asked for the password by the install, without it (the window was opened again)
        self.keypads = []
        self.ask_entry, ask_field = password_field("Your SteamOS password, for the next step", self.answer_ask,
                                                   self.keypads)
        self.helper_note = label("The password helper stopped. If the install still needs your password, close "
                                 "this window and open Frametop Installer again. Otherwise it skips the parts "
                                 "that need it.", css=("warning",), visible=False)
        self.ask_error = label("", css=("error",), visible=False)
        self.ask_box = vbox(spacing=8, visible=False)
        for w in (label(f"The {what} needs your password for its next step.", css=("heading",)), ask_field,
                  self.ask_error, Gtk.Box(spacing=8, halign=Gtk.Align.END)):
            self.ask_box.append(w)
        btns = self.ask_box.get_last_child()
        btns.append(button("Skip that part", self.skip_ask))
        btns.append(button("OK", self.answer_ask, css=("suggested-action",)))
        self.stop_box = vbox(spacing=8, visible=False)
        for w in (label("Stop the install?", css=("heading",)),
                  label("What it downloaded stays. Install again goes on from there."),
                  Gtk.Box(spacing=8, halign=Gtk.Align.END)):
            self.stop_box.append(w)
        btns = self.stop_box.get_last_child()
        btns.append(button("Keep installing", lambda: self.ask_stop(False)))
        btns.append(button("Stop install", self.stop_install, css=("destructive-action",)))
        self.done_buttons = Gtk.Box(spacing=10, halign=Gtk.Align.END)
        self.stop_button = button("Stop install…", lambda: self.ask_stop(True))
        self.stop_button.set_visible(kind in (None, "install"))
        self.done_buttons.append(self.stop_button)
        self.done_buttons.append(button("Close", self.close))
        self.page("progress", self.status, self.step, self.bar, self.download, self.note, self.helper_note,
                  self.ask_box, expander, self.stop_box, self.done_buttons)
        if state.get("sudo") and self.helper is None:
            try:
                self.helper = Helper(self.ask_again, self.helper_gone)
                if self.password:
                    self.helper.give(self.password)
            except OSError as e:
                self.add_log([f"(the password helper didn't start: {e}; the parts that need sudo will be skipped)"])
        self.ticks = 0
        self.unit = "activating"
        GLib.timeout_add(500, self.tick)
        self.tick()

    def helper_gone(self):
        """The host helper ended on its own: nothing answers the install's sudo now."""
        if self.helper:
            self.helper.close()
            self.helper = None
        if self.stack.get_visible_child_name() == "progress" and not self.finished and self.state.get("sudo"):
            self.ask_box.set_visible(False)
            self.helper_note.set_visible(True)
            self.add_log(["(the password helper stopped)"])

    def ask_again(self):
        if self.password and self.helper:
            self.helper.give(self.password)
            return
        self.ask_box.set_visible(True)
        self.ask_entry.grab_focus()

    def answer_ask(self):
        text = self.ask_entry.get_text()
        if not text or self.busy:
            return
        pw = bytearray(text.encode())
        self.ask_entry.set_text("")
        self.busy = True

        def done(ok):
            self.busy = False
            if ok and self.helper:
                self.forget_password()
                self.password = pw
                self.helper.give(pw)
                self.ask_box.set_visible(False)
            else:
                pw[:] = bytes(len(pw))
                self.ask_error.set_label("sudo didn't take that password.")
                self.ask_error.set_visible(True)
        in_thread(lambda: self.dry_run or bool(self.state.get("dry_run")) or host.check_password(pw), done,
                  lambda _: done(False))

    def skip_ask(self):
        if self.helper:
            self.helper.refuse()
        self.ask_box.set_visible(False)

    def ask_stop(self, asking):
        self.stop_box.set_visible(asking)
        self.stop_button.set_visible(not asking)

    def stop_install(self):
        """Only says it: tick() sees the service end, as it sees any install end."""
        self.stop_box.set_visible(False)
        self.state = dict(self.state or {}, stopped=True)

        def failed(why):
            if why and not self.finished:
                self.state = dict(self.state, stopped=False)
                self.stop_button.set_visible(True)
                self.add_log([f"(the install didn't stop: {why})"])
        in_thread(job.stop, failed, lambda e: failed(f"{e.__class__.__name__}: {e}"))

    def add_log(self, lines):
        if not lines:
            return
        buf = self.log.get_buffer()
        buf.insert(buf.get_end_iter(), "".join(line + "\n" for line in lines))
        adj = self.logscroll.get_vadjustment()
        GLib.idle_add(lambda: (adj.set_value(adj.get_upper()), False)[1])

    def read_log(self):
        try:
            with open(job.LOG, "rb") as f:
                f.seek(self.offset)
                data = f.read()
                self.offset += len(data)
        except FileNotFoundError:
            data = b""
        if data:
            self.add_log(self.progress.feed(data))

    def tick(self):
        if self.finished or self.stack.get_visible_child_name() != "progress":
            return False
        self.read_log()
        p = self.progress
        self.step.set_label("Stopping..." if self.state.get("stopped") else
                            "Waiting for the network. It goes on by itself once you're connected again."
                            if p.waiting else p.step)
        self.download.set_label(p.download)
        self.download.set_visible(bool(p.download))
        if p.fraction > 0:
            self.bar.set_fraction(p.fraction)
        else:
            self.bar.pulse()
        self.ticks += 1
        if self.ticks % 4 == 1:
            in_thread(job.unit_state, self.unit_seen)
        return True

    def unit_seen(self, unit):
        if self.finished:
            return
        self.unit = unit
        rc = job.result()
        where = job.where_things_are(self.state, unit, rc)
        if where == "running":
            return
        self.read_log()   # what it wrote since the last tick: the end of the log says why it failed
        self.add_log(self.progress.flush())
        self.finish(where, rc)

    def finish(self, where, rc):
        self.finished = True
        self.forget_password()
        if self.helper:
            self.helper.close()
            self.helper = None
        self.ask_box.set_visible(False)
        self.stop_box.set_visible(False)
        self.helper_note.set_visible(False)
        self.note.set_visible(where != "done")
        state = dict(self.state or {})
        state["seen"] = True
        job.save_state(state)
        self.state = state
        while (child := self.done_buttons.get_first_child()) is not None:
            self.done_buttons.remove(child)
        if state.get("kind") == "uninstall":
            return self.uninstall_finished(rc)
        if state.get("kind") == "quest":
            return self.quest_finished(where, rc)
        if where == "done":
            self.bar.set_fraction(1)
            self.status.set_label(f"Frametop {state.get('version', '')} is installed")
            self.step.set_label("Done. " + ("SteamVR restarts now." if state.get("restart") and not state.get("dry_run")
                                            else "Restart SteamVR once, or reboot the headset, so it loads "
                                                 "Frametop. Then open Launch a program, then Desktop."))
            if not state.get("dry_run"):
                self.done_buttons.append(button("FrameSpace runtime…", self.show_framespace))
            self.done_buttons.append(button("Close", self.close, css=("suggested-action",)))
        else:
            self.status.set_label("The install stopped before it finished")
            why = ("You stopped it." if state.get("stopped") else f"It ended with exit status {rc}. The details below say why." if rc is not None else
                   "It stopped without finishing: the headset may have restarted, or something ended it.")
            self.step.set_label(why + " Install again picks up where it stopped.")
            self.done_buttons.append(button("Change choices", self.show_versions))
            self.done_buttons.append(button("Close", self.close))
            self.done_buttons.append(button("Install again", self.install_again, css=("suggested-action",)))
