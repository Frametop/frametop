"""Automatic self-update for Frametop Installer: on launch it checks GitHub for a newer
FrametopInstaller.flatpak, downloads and verifies it against SHA256SUMS, installs it, and
relaunches into the new version (selfupdate.py does the work)."""
import gi

gi.require_version("Gtk", "4.0")
from gi.repository import Gtk  # noqa: E402

from . import host, selfupdate  # noqa: E402
from .widgets import button, in_thread, label  # noqa: E402


class UpdatePage:
    """Mixed into the Window: uses its page(), get, dry_run, busy, close() and its application."""

    def look_for_installer_update(self, then):
        """Check for a newer Frametop Installer and auto-update when one is available.
        Nothing blocks then(): no newer version, a local build, offline, or a failed/cancelled
        update lets the user continue with the current version."""
        own = selfupdate.own_version()
        if not own:
            return then()
        self.page("loading", Gtk.Spinner(spinning=True, height_request=48),
                  label("Checking for Frametop Installer updates...", css=("title-3",), xalign=0.5))

        def found(update):
            if not update:
                return then()
            if self.dry_run:
                return self.show_installer_update(update, own, then)
            self.update_installer(update, own, then)

        in_thread(lambda: selfupdate.check(own, self.get, host.installed()[1] == "experimental"),
                  found, lambda error: then())

    def show_installer_update(self, update, own, then, error=""):
        where = selfupdate.installation() or "user"
        widgets = [label("A newer Frametop Installer is available", css=("title-1",)),
                   label(f"You are running Frametop Installer {own}; version {update.version} is available. "
                         "Updating takes a few seconds and relaunches the app automatically.")]
        if where == "system":
            widgets.append(label("Installed system-wide: SteamOS will ask for your password to update it.",
                                 css=("dim-label",)))
        if self.dry_run:
            widgets.append(label("Test run: the update is downloaded and verified, not installed.",
                                 css=("dim-label",)))
        if error:
            widgets.append(label(f"Auto-update failed: {error}. You can continue with this version, try again, "
                                 "or download FrametopInstaller.flatpak from the GitHub releases page.",
                                 css=("error",)))
        self.page("update", *widgets,
                  buttons=[button("Not now", then),
                           button("Try again" if error else "Update",
                                  lambda: self.update_installer(update, own, then),
                                  css=("suggested-action",))])

    def update_installer(self, update, own, then):
        if self.busy:
            return
        self.busy = True
        dry_run = self.dry_run
        where = selfupdate.installation() or "user"
        widgets = [Gtk.Spinner(spinning=True, height_request=48),
                   label(f"Updating to Frametop Installer {update.version}...", css=("title-3",), xalign=0.5)]
        if where == "system" and not dry_run:
            widgets.append(label("SteamOS may ask for your password to finish the update.",
                                 css=("dim-label",), xalign=0.5))
        self.page("loading", *widgets)

        def work():
            path = selfupdate.download(update)
            if not dry_run:
                selfupdate.install(path, where)

        def done(_):
            self.busy = False
            if dry_run:
                return then()
            if selfupdate.reopen():
                return self.get_application().quit()
            self.page("update", label(f"Frametop Installer {update.version} is installed", css=("title-1",)),
                      label("Close this window and open Frametop Installer again to use the new version."),
                      buttons=[button("Close", self.close, css=("suggested-action",))])

        def failed(e):
            self.busy = False
            text = str(e) if isinstance(e, selfupdate.UpdateError) else f"{e.__class__.__name__}: {e}"
            self.show_installer_update(update, own, then, error=text)
        in_thread(work, done, failed)
