# Frametop Installer

A GTK 4 / libadwaita desktop app for installing, updating, uninstalling, and troubleshooting Frametop on a Steam Frame without a terminal. Shipped as `FrametopInstaller.flatpak` on every GitHub release. For the user-facing quick start, see [Install on the headset](../README.md#install-on-the-headset).

## How it works

1. **Auto-update check**: On startup (unless an install/uninstall is already active), checks GitHub for a newer `FrametopInstaller.flatpak` and installs it automatically (see [Auto-updates](#auto-updates)).
2. **Release lookup & SteamOS check**: Fetches the latest **stable** release (GitHub's latest non-prerelease) and latest **experimental** release (newest public release with `Frametop.zip`), displaying version, download size, and compatibility status against `main`'s `pack/steamos.json` (falling back to the release's own `frametop-release.json`). Known-broken SteamOS builds cannot be selected.
3. **Optional components**: Displays checkboxes for every optional component supported by the selected release (`install_options` in `frametop-release.json`, falling back to `pack/install-release.sh` or the 0.3.0 baseline), including **Voice dictation**, **Hand tracking**, **NPU hand tracking**, **Hand Recorder**, **Eye tracking / Gaze mode**, **Frametop eye tracker**, **Eye Recorder**, **Full Keyboard**, **Frametop Together**, **Bluetooth fixes**, and **Camera recording (Arcturus camera module)**.
   - Dependent parts (e.g., NPU hand tracking depends on Hand tracking; Eye Recorder depends on Frametop eye tracker) lock unticked when their parent is unticked.
   - **Hand Recorder** is an opt-in of its own: unticked unless it's installed already, and independent of Hand tracking (`--hand-recorder`). Releases from before `--hand-recorder` still tie it to Hand tracking.
   - Camera recording checks whether the headset has the Arcturus camera module (`arcimx616` on `/sys/bus/i2c/devices/*/name`) and disables the option automatically on headsets without it so `sudo` isn't requested unnecessarily.
4. **Password handling**: If any kept component needs `sudo`, prompts once and verifies with `sudo -v` (or guides the user through setting a SteamOS password via `passwd` on a pty if none is set yet).
5. **Background systemd job**: Runs `get.sh --release --version V --yes` with the selected flags inside a transient systemd user service (`frametop-installer`) so closing the window never interrupts an install. Progress is parsed from `~/.cache/frametop-installer/install.log`, and `run-install.sh` writes the exit code to `~/.cache/frametop-installer/result` before optionally restarting SteamVR.

## FrameSpace runtime

FrameSpace is optional. Its installer manages the native server and launcher. Apps and the developer SDK ship separately.

**Open the installer.** In builds with the **FrameSpace runtime…** shortcut, look on the version page or the confirmation page after a successful install. Choose **Get FrameSpace Installer** to download it or **Open installer** to use an existing copy offline. If the shortcut is missing, install `FrameSpaceInstaller.flatpak` from a [FrameSpace release](https://github.com/Frametop/framespace/releases) in Discover when available.

| Task | Steps |
|---|---|
| Install | Choose **Install runtime** in FrameSpace Installer. Start SteamVR and open a separately installed app. |
| Update | Close FrameSpace apps and wait ten seconds. Choose **Get latest installer** if offered, or install the new Flatpak in Discover. Then choose **Replace runtime**. |
| Remove | Close FrameSpace apps and wait ten seconds. Choose **Remove runtime…** → **Remove runtime** in FrameSpace Installer, then remove the installer in Discover. |

**Uninstall Frametop** leaves FrameSpace alone. Removing the runtime keeps independent apps and saved hand permissions. Demo pack users should run the pack's installed `uninstall.sh` instead. See the [FrameSpace removal guide](https://github.com/Frametop/framespace#remove-framespace).

On request, Frametop downloads `FrameSpaceInstaller.flatpak` from the latest public stable release of `Frametop/framespace`. It verifies the SHA-256 against that release's `SHA256SUMS` and installs the Flatpak for the current user. The tag must follow `vMAJOR.MINOR.PATCH` and both assets must be present. Frametop's release channel and automatic updates have no effect on FrameSpace.

**Demo apps.** The **FrameSpace demo apps** box (off unless a FrameSpace pack is installed already), `install.sh`'s question and `--framespace-demo` run `scripts/framespace-demo.py install`. It takes the same kind of release, downloads `FrameSpaceDemo-<tag>.tar.gz`, checks it against the release's `FrameSpaceDemo-<tag>.tar.gz.sha256` and GitHub's digest, and runs the pack's own `install.sh` into `~/.local/share/framespace`, with a menu entry for each app. No password is needed, and the download is deleted afterwards. The same release is left as it is, and so is a FrameSpace installed from a checkout (`--force` replaces either). The pack's `uninstall.sh` removes it; **Uninstall Frametop** does not.

### Verify the shortcut before a release

- Check the latest public stable release in `Frametop/framespace`. The shortcut requires a `vMAJOR.MINOR.PATCH` tag, `FrameSpaceInstaller.flatpak` and `SHA256SUMS`. It skips drafts and prereleases.
- Test the download from Frametop Installer. Confirm it checks the bundle's SHA-256 against that release, installs it for the current user and lets the user confirm runtime installation separately.
- Check that FrameSpace removal leaves Frametop working and that Frametop updates or removal leave FrameSpace installed. The Frametop channel selection does not change the FrameSpace version.

## Auto-updates

Because standalone Flatpak bundles have no remote repository, neither `flatpak update` nor Discover checks for newer builds. **Frametop Installer** handles this automatically in `selfupdate.py` and `update_page.py`:

- **Channel tracking**: An installer from an experimental release—or one that detects an experimental Frametop installed—tracks the newest public release with a `FrametopInstaller.flatpak`. All others track GitHub's latest stable release. Local/dev builds without a release version skip update checks.
- **Verification & install**: Downloads `FrametopInstaller.flatpak` and `SHA256SUMS` from fixed GitHub release URLs derived from the validated tag, verifies the SHA-256 checksum, runs `flatpak install --user --bundle --or-update --noninteractive --assumeyes`, and relaunches the new version via `flatpak-spawn --latest-version`.
- **No password**: The update always installs for the current user, which polkit has no say in. Installing a bundle system-wide (where Discover puts it) needs an admin's password (polkit's `install-bundle`, which SteamOS's Flatpak rules don't waive), and fails with `Flatpak system operation InstallBundle not allowed for user` on a headset with no password set, no polkit agent (Game Mode), or a dialog the wearer can't see. After installing, it removes the system-wide copy with `flatpak uninstall --system --noninteractive`, which SteamOS allows the headset's user without a password; its data in `~/.var/app` stays for the user's copy. If that removal is refused, the leftover copy is harmless (`flatpak run` picks the user's copy first) and the next update tries again.
- **Non-blocking fallback**: If you are offline or an error occurs, the app shows the reason with **Try again** and **Not now** so nothing ever blocks an install. With `--dry-run`, the update screen is shown interactively and verifies the download without installing.
- **Frametop updates**: On the version screen, if a newer Frametop release is out for your installed channel, the page switches to **Update Frametop** and highlights the new version.

## Resuming interrupted installs

Install choices are saved to `~/.cache/frametop-installer/state.json` on start. On reopen:

| Detected state | Behavior |
| --- | --- |
| `frametop-installer` service running | Reattaches to the live progress view (skips auto-update check) |
| Saved state, no result, service stopped | Offers **Install again** (same version & choices; downloads resume) or **Change choices** |
| Unseen result | Shows completion screen or failure summary with log tail |
| Clean state / seen result | Opens the version selection screen |

Installs also detect an active FrameDrop install (`frametop-framedrop-install`) and refuse to overlap.

## When the network drops

A connection whose network went away (another Wi-Fi network, a new address, the headset waking up) isn't told so, and waits for bytes that never come. Every download in an install therefore has a stall limit, and waits for the network instead of failing:

- **The install** (`get.sh`, the speech models, source builds): [scripts/net.sh](../scripts/net.sh) drops a connection that stalls for 20 seconds, waits until the server answers again, and resumes the file. It gives up after 10 minutes without one more byte (`FRAMETOP_NET_WAIT` seconds) and keeps what it has. `get.sh` carries a copy of those lines, since it runs from a pipe.
- **The window and the Python downloads** (releases, self-update, FrameSpace Installer, FrameSpace's demo apps): [scripts/netretry.py](../scripts/netretry.py) does the same for `urllib`, with shorter waits. A look at GitHub waits 13 seconds in all, then offers **Look again** or **Try again**.
- **The progress page** says it's waiting for the network. **Stop install…** ends the service, as a power-off would, so a stuck install never needs a reboot.

A new download on the headset should use one of the two, not `curl` or `urlopen` alone. FrameSpace Installer downloads nothing: its runtime is inside its bundle.

## Uninstall

**Uninstall Frametop** is always available on the version screen—even offline—using the bundle's own copy of `uninstall.sh` staged into `~/.cache/frametop-installer/bin/`. That copy can also be run directly from a terminal if needed:

```bash
bash "$(flatpak info --show-location io.github.frametop.Installer)/files/share/frametop-installer/uninstall.sh"
```

1. Runs `uninstall.sh --plan` to inspect active components, `sudo` requirements, running Frametop processes, and Step 2 cleanup choices with disk sizes.
2. Runs `uninstall.sh --yes --from-installer --delete KEY ... --keep KEY ...` inside `frametop-installer.service`, using the askpass helper when `sudo` is needed.
3. Because `uninstall.sh` never kills your active desktop, keyboard, or mouse mid-session, Step 1 exits with status `3` if Frametop is running and offers **Restart now** (`systemctl reboot`). Reopening the installer after reboot offers **Finish uninstalling** to complete Step 2 and clean up `~/.cache/frametop-installer`.

The installer app itself stays installed for future reinstalls; remove it with `flatpak uninstall --delete-data io.github.frametop.Installer`. For worst-case SSH recovery without the GUI, run `curl -fsSL https://frametop.github.io/frametop/uninstall.sh | bash` (see [Uninstall](../README.md#uninstall)).

## Quest 3 hand model (research)

With an experimental Frametop installed whose release has `hands/quest/extract.sh`, the first screen shows **Quest 3 model setup** (`quest_page.py`, `quest.py`): on the version screen, and on the screen after an install that finished or didn't, so taking the model never means installing again. It takes Meta's hand tracking model, for ft-hands' Quest engine, from one of two places:

- **From my Quest 3, over USB**: the user's own Quest 3, plugged into the Frame with Developer mode on.
- **From a firmware ZIP or runtime export** accepts the original Quest 3 update ZIP or a copy of the hand tracking runtime as a ZIP or folder. Use **Choose .zip** or **Choose folder**, or type the path. See [compatible firmware](../hands/quest/README.md#from-a-firmware-zip-or-runtime-export). The file chooser portal gives a path under `/run/user/UID/doc` that the host and the release container can read.

When the release includes `questota.py`, the installer runs the release's own reader. For older releases with USB or runtime export support, `host.stage_quest` stages the bundled `extract.sh`, `extract.py`, `fwexport.py` and `questota.py` in `~/.cache/frametop-installer/bin/quest`. It sets `FRAMETOP_RELEASE` to use the installed release's container, protobuf reader, build and conversion tools, settings and NPU installer.

1. For USB, the page explains how to turn on Developer mode. Both options ask the user to acknowledge that Meta's terms may restrict this use.
2. It asks for the password, then runs the installed release's `hands/quest/extract.sh` (with `--export PATH` for an export) in `frametop-installer.service`, as an install runs, with `state.json`'s `kind` `quest`. Over USB, a udev rule and ft-npud (if it's installed) need sudo; from an export only ft-npud does, so with no ft-npud installed it starts without asking. A path the host can't see stops on the page, before anything starts.
3. The progress page reads extract.sh's `quest: {json}` lines: each step, what the user has to do now (plug the Quest in, allow USB debugging on it), and why it stopped (an export that isn't one, or is missing a file or holds other firmware). A run that ended with the window closed is shown once when it opens again.

[hands/quest/README.md](../hands/quest/README.md#the-model-files) says what extract.sh does and what it cleans up. `--dry-run` runs `host/fake-quest.sh` instead (with `--export PATH` too). To try it with a stable Frametop: `flatpak run --env=FRAMETOP_INSTALLER_QUEST=1 io.github.frametop.Installer`.

## Debug report

The **Debug** button in the title bar opens a separate window that runs `host/debug-report.sh` and saves a scrubbed report to `~/Downloads/frametop-debug-<date>.txt` (works with or without Frametop installed).

Collected sections include headset/SteamOS/SteamVR versions, installed releases and containers, user/system units, settings, recent warnings, per-feature logs (`host/debug-features.sh` covering desktop, input/pointer, power, gaze/eye tracker, hand tracking, NPU `ft-npud`, Voice, Together, remote displays, floating windows/frunner, custom commands, Arcturus camera recording, FrameDrop/Bluetooth fixes, and `vrcompositor`), and `scripts/report.sh` output.

Before saving, `host/debug-mask.py` masks secrets, passwords, tokens, keys, URL credentials, emails, IPs, Tailscale names, Wi-Fi SSIDs, Bluetooth MACs, headset serials, hostnames, and strips private user content (Voice transcripts, typed/command output, app window titles, and Together room member names). Nothing is uploaded automatically.

## Password askpass & sandbox permissions

Because installs run on the host via `flatpak-spawn --host`, `sudo` authenticates through a local socket (`/run/user/UID/frametop-installer/askpass`, mode `0700`) served by `host/helper.py`. The helper verifies peer credentials and cgroup membership so only processes inside `frametop-installer.service` can receive the password. The password is sent hex-encoded over a pipe, never written to disk or argv, and zeroed in memory when done.

Flatpak permissions (`installer/flatpak/build.sh`):

| Permission | Purpose |
| --- | --- |
| `--talk-name=org.freedesktop.Flatpak` | `flatpak-spawn --host` for host installs, systemd units, `sudo`, and `passwd` (full host escape, required for a system/driver installer) |
| `--filesystem=~/.cache/frametop-installer:create` | Staged host scripts (`bin/`), logs, state, results, and verified auto-update bundles (`update/`) |
| `--filesystem=xdg-download:ro` | Reading generated debug reports in Downloads to copy or reveal in Dolphin |
| `--share=network` | GitHub API, `raw.githubusercontent.com`, and release downloads for self-updates |
| `--socket=wayland`, `--socket=fallback-x11`, `--device=dri`, `--share=ipc` | GUI window |

## Files

- `frametop_installer/`: Python/GTK 4 app (`ui.py`, `options.py`, `releases.py`, `selfupdate.py`, `update_page.py`, `host.py`, `job.py`, `askpass.py`, `password_pages.py`, `progress_page.py`, `framespace.py`, `netretry.py` (a link to `scripts/netretry.py`), `quest.py`, `quest_page.py`, `uninstall.py`, `uninstall_page.py`, `debug_page.py`, `widgets.py`).
- `host/`: Host-side scripts (`helper.py`, `askpass`, `run-install.sh`, `debug-report.sh`, `debug-features.sh`, `debug-lib.sh`, `debug-mask.py`, `fake-install.sh`, `fake-quest.sh`); `get.sh` and `uninstall.sh` are bundled from the repo root.
- `flatpak/`: Launcher, desktop file, AppStream metainfo, SVG icon, and `build.sh`.
- `tests/`: Offline test suite (included in `just test`).

## Build & test locally

Nothing compiles, so the bundle builds directly on the Frame:

```bash
flatpak install --user flathub org.gnome.Platform//51   # usually already installed on SteamOS
installer/flatpak/build.sh
flatpak install --user installer/build/FrametopInstaller.flatpak
flatpak run io.github.frametop.Installer --dry-run
```

`--dry-run` (or `FRAMETOP_INSTALLER_DRY_RUN=1`) exercises every page using `host/fake-install.sh` without downloading or modifying the system. Outside Flatpak, run `cd installer && python3 -m frametop_installer --dry-run`. Release CI (`.github/workflows/release.yml`) builds `FrametopInstaller.flatpak` on arm64, attaches it to each release, and records its checksum in `SHA256SUMS`.
