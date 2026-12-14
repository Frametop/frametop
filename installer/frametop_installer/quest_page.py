"""The Quest 3 hand model pages (research): where the model comes from (a Quest 3 over USB, or a firmware export
of one), how to turn on USB debugging on the Quest, the acknowledgement, the password, then the progress page
(progress_page.py, following extract.sh) and how it ended. quest.py says when it's offered and reads extract.sh's
lines."""
import os

import gi

gi.require_version("Gtk", "4.0")
from gi.repository import Gio, GLib, Gtk  # noqa: E402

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
FROM_USB = ("From my Quest 3, over USB", "Plug your Quest 3 into the Frame. It needs Developer mode and USB "
            "debugging, below.")
FROM_EXPORT = ("From a firmware ZIP or runtime export",
               "Choose a full Quest 3 update ZIP (v2.4 through v2.10.0) without unpacking it, or choose the "
               "hand tracking runtime as a ZIP or folder. No headset or Developer mode needed.")
WHAT_IT_DOES = (
    "Frametop copies two files off your Quest 3: its hand pose model and its generic hand. Nothing on the Quest "
    "changes. It checks them against the Quest 3 firmware Frametop was tested with, builds the model files for "
    "the Frame with UmeFrame's decoders (downloaded from GitHub at a fixed version), and puts them in "
    "~/.local/share/frametop-research/quest3, readable by you alone. The copies, the decoders and the USB rule "
    "it needs are removed at the end. Nothing is sent anywhere.")
WHAT_IT_DOES_EXPORT = (
    "Frametop reads two files from the firmware: the hand pose model (dpe/DPEV32MG.ptez) and the generic hand "
    "(common/defaultProfile.msgpack). The original files stay unchanged. It checks them against the Quest 3 firmware "
    "Frametop was tested with, builds the model files for the Frame with UmeFrame's decoders (downloaded from "
    "GitHub at a fixed version), and puts them in ~/.local/share/frametop-research/quest3, readable by you alone. "
    "The copies and the decoders are removed at the end. Nothing is sent anywhere.")
BACK = "To go back to Frametop's own model: Frametop Settings, Hands, Hand tracking engine."
DONE = ("Hand tracking uses Meta's Quest 3 model now. You can unplug the Quest 3, and turn Developer mode off "
        f"again if you like. {BACK}")
DONE_EXPORT = f"Hand tracking uses Meta's Quest 3 model now. You can delete the firmware copy if you like. {BACK}"


class QuestPages:
    """Mixed into the Window: uses its page(), launch(), show_versions(), close(), dry_run, busy, keypads,
    password, forget_password(), and the progress page's status, step, download, bar, progress and
    done_buttons."""

    def show_quest(self):
        self.quest_usb = Gtk.CheckButton(active=True)
        self.quest_export = Gtk.CheckButton(group=self.quest_usb)
        self.quest_path = Gtk.Entry(placeholder_text="~/Downloads/q3_53145330037100520.zip", hexpand=True)
        pick = Gtk.Box(spacing=8, margin_top=6)
        pick.append(self.quest_path)
        pick.append(button("Choose .zip", lambda: self.quest_choose(folder=False)))
        pick.append(button("Choose folder", lambda: self.quest_choose(folder=True)))
        sources = boxed_list()
        usb_row, _ = check_row(self.quest_usb, *FROM_USB)
        export_row, _ = check_row(self.quest_export, *FROM_EXPORT, pick)
        sources.append(usb_row)
        sources.append(export_row)
        if getattr(self, "quest_from", ""):   # (back from the password page: as it was)
            self.quest_path.set_text(self.quest_from)
            self.quest_export.set_active(True)
        steps = boxed_list()
        for n, (title, detail) in enumerate(SETUP, 1):
            row = vbox(spacing=4, margin_top=10, margin_bottom=10, margin_start=14, margin_end=14)
            row.append(label(f"{n}. {title}", css=("heading",)))
            row.append(label(detail, css=("dim-label",)))
            steps.append(row)
        self.quest_ack = Gtk.CheckButton()
        ack_list = boxed_list()
        ack_row, ack_text = check_row(self.quest_ack, "I understand", quest.ACKNOWLEDGE)
        ack_list.append(ack_row)
        go = button("Next", self.quest_acknowledged, css=("suggested-action",))
        what = label(WHAT_IT_DOES, css=("dim-label",))
        self.quest_pick_error = label("", css=("error",), visible=False)

        def changed(*_):
            from_export = self.quest_export.get_active()
            steps.set_visible(not from_export)
            pick.set_sensitive(from_export)
            what.set_label(WHAT_IT_DOES_EXPORT if from_export else WHAT_IT_DOES)
            ack_text.set_label(quest.ACKNOWLEDGE_EXPORT if from_export else quest.ACKNOWLEDGE)
            self.quest_pick_error.set_visible(False)
            go.set_sensitive(self.quest_ack.get_active() and (not from_export or bool(self.quest_export_path())))
        for w, signal in ((self.quest_ack, "toggled"), (self.quest_export, "toggled"), (self.quest_path, "changed")):
            w.connect(signal, changed)
        changed()
        self.page("quest", label("Quest 3 hand model", css=("title-1",)),
                  label("Research. Experimental Frametop only.", css=("warning",)),
                  label("Use Meta's Quest 3 hand tracking model on your Frame, taken from your own Quest 3 or "
                        "from its firmware. Frametop doesn't include it."),
                  sources, steps, what, ack_list, self.quest_pick_error,
                  buttons=[button("Back", self.show_versions), go])

    def quest_export_path(self):
        """The export picked, as a host path, or "" when the Quest over USB is picked (or nothing's typed)."""
        if not self.quest_export.get_active():
            return ""
        text = self.quest_path.get_text().strip()
        if not text:
            return ""
        path = os.path.expanduser(text)   # (a relative path is from home, where extract.sh runs)
        return path if os.path.isabs(path) else str(host.HOME / path)

    def quest_choose(self, folder):
        """The file chooser (the portal's, in the Flatpak: its path is one the host can read too)."""
        dialog = Gtk.FileDialog(title="Quest 3 runtime folder" if folder else "Quest 3 firmware or runtime ZIP",
                                modal=True)
        downloads = GLib.get_user_special_dir(GLib.UserDirectory.DIRECTORY_DOWNLOAD)
        if downloads:
            dialog.set_initial_folder(Gio.File.new_for_path(downloads))
        if not folder:
            zips = Gtk.FileFilter(name="Zip archives")
            zips.add_suffix("zip")
            every = Gtk.FileFilter(name="All files")
            every.add_pattern("*")
            filters = Gio.ListStore.new(Gtk.FileFilter)
            filters.append(zips)
            filters.append(every)
            dialog.set_filters(filters)
            dialog.set_default_filter(zips)

        def picked(d, result):
            try:
                gfile = d.select_folder_finish(result) if folder else d.open_finish(result)
            except GLib.Error:   # (closed without picking)
                return
            if gfile and gfile.get_path():
                self.quest_path.set_text(gfile.get_path())
        if folder:
            dialog.select_folder(self, None, picked)
        else:
            dialog.open(self, None, picked)

    def quest_acknowledged(self):
        if not self.quest_ack.get_active() or self.busy:
            return
        self.quest_from = self.quest_export_path()
        if self.quest_export.get_active() and not self.quest_from:
            return
        if not self.quest_from:
            return self.quest_password()
        export = self.quest_from
        self.busy = True
        self.quest_reads_firmware = False

        def checked(found):   # from an export, sudo is only for moving ft-npud to the model (when it's there)
            self.busy = False
            there, npud, self.quest_reads_firmware = found
            if not there and not self.dry_run:
                self.quest_pick_error.set_label(f"{export} isn't there, or Frametop can't see it. Pick it with "
                                                "Choose .zip or Choose folder.")
                return self.quest_pick_error.set_visible(True)
            if npud or self.dry_run:
                return self.quest_password()
            self.quest_begin(None)
        # (and whether the installed release reads full ZIPs, else the installer's copy does: asked
        # here, on every way to this page, the reopened window's Try again too)
        in_thread(lambda: (host.exists(export), host.has_npud(), host.quest_extract_reads_firmware()), checked,
                  lambda _: checked((True, True, False)))

    def quest_password(self):
        if self.password:   # typed for an install in this window already
            return self.quest_begin(self.password)
        if not self.dry_run and not host.password_set():
            return self.show_message("Set a password first",
                                     "Taking the model needs sudo, and your user has no password yet. Set one "
                                     "with passwd in a terminal, then open this page again.")
        self.keypads = []
        self.quest_error = label("", css=("error",), visible=False)
        self.quest_pw, field = password_field("Your SteamOS password", self.quest_check_password, self.keypads)
        why = ("Moving the NPU to the Quest model needs sudo." if self.quest_from else
               "Letting Frametop reach the Quest over USB needs sudo, and so does moving the NPU to the Quest "
               "model if it runs Frametop's.")
        self.page("quest-password", label("Your password", css=("title-1",)),
                  label(f"{why} It's kept in this window's memory until it's done."),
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
        """Start extract.sh; PW None: with no password helper (an export, with no ft-npud to move)."""
        dry_run, export = self.dry_run, self.quest_from
        # (the release's extract.sh can't read it: the installer's own copy does)
        bundled = bool(export) and not getattr(self, "quest_reads_firmware", False)
        self.launch(pw, lambda: job.start_quest(pw is not None, dry_run=dry_run, export=export, bundled=bundled),
                    "Starting...", "Taking the Quest 3 hand model didn't start")

    def quest_finished(self, where, rc):
        """The progress page's end for kind "quest": what happened, and what next."""
        p = self.progress
        if where == "done":
            self.status.set_label("The Quest 3 hand model is on your Frame")
            self.step.set_label(DONE_EXPORT if (self.state or {}).get("export") else DONE)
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
                             label(DONE_EXPORT if state.get("export") else DONE),
                             buttons=[button("Back", self.show_versions),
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
