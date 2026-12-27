# Frametop

**Frametop** is a multi-screen KDE Plasma desktop and universal 3D input layer that runs directly on the **Valve Steam Frame**—no PC required. Arrange real monitors around you, float individual windows in VR, stream displays from Windows, Linux, or macOS, and drive everything with a Bluetooth mouse, controllers, bare hands, eyes, or voice.

> Tested on **SteamOS 0.5.11 (Stable)** (build `20261201.6121205`, SteamVR `2.19.5`) and **0.5.12 (Beta)** (build `20261214.6151335`, SteamVR `2.19.7`). Frametop is an independent project, not made by or affiliated with Valve.

Join the [Frametop Discord](https://discord.gg/W3X9f7z3Bc) for questions, setup help, and updates. Source, releases, and issues live at [Frametop/frametop](https://github.com/Frametop/frametop).

---

## Highlights

- **Real multi-screen desktop**: Place KDE Plasma monitors at any size or aspect ratio (ultrawide, portrait, stacked). Move, resize, curve with custom or automatic radius, lock panel sizes, roll, or drag between two adjacent panels to resize both together.
- **Floating windows, dashboard tiling & Desktopless mode**: Pop any app window into its own VR panel (`Meta+Shift+F`, title bar button, or *Launch as Standalone*), tile windows cleanly alongside the SteamVR dashboard, or run in [Desktopless mode](docs/desktopless.md) where every app opens as its own panel.
- **Remote displays**: Stream monitors or virtual displays from Windows, Linux ([Frametop/frametop-vibepollo](https://github.com/Frametop/frametop-vibepollo)), macOS (built-in Screen Sharing or Sunshine), or stock Sunshine/Moonlight hosts with hardware decoding, shared clipboard, PC display control, and separate dongle/network stream profiles.
- **One settings app**: **Frametop Settings** brings displays, layouts, profiles, remote displays, input, gaze, hands, voice, Together, power, and custom commands into one searchable window.
- **Universal 3D mouse & exclusive gamepad mode**: Any Bluetooth or USB mouse drives a room-anchored pointer across screens, the SteamVR dashboard, and Steam overlays, seamlessly handing off to controllers when you pick them up.
- **Hand tracking with NPU offload (experimental)**: Track bare hands from the headset's cameras with optional NPU offload (`ft-npud`), 3D hand models or your real hands from the cameras, near-touch pokes and pinches, far rays, and a customizable palm Quick Access menu.
- **Eye tracking / Gaze mode (experimental)**: Aim with your eyes and refine/click with keyboard, mouse, or hand pinches—powered by SteamVR or Frametop's custom eye tracker, with slip compensation, calibration, and one-eyed mode.
- **Local voice dictation & Full Keyboard**: On-device speech-to-text using Parakeet (25 languages) and whisper fallback, optional wake words, plus TaiKeid's [Full Keyboard](keyboard/FRAMETOP.md) hosted for desktop screens, remote displays, and Steam menus.
- **Frametop Together (experimental)**: Shared rooms over Tailscale with avatars, spatial voice, and interactive screen sharing for up to four Steam Frames ([docs/together.md](docs/together.md)).
- **Arcturus camera recording**: Capture both Arcturus colour cameras at full `2464×2464` / 60 fps with audio directly from SteamVR's stream, without opening the camera app ([camrec/README.md](camrec/README.md)).
- **Long-session power & remote access**: Auto-pause for VR games, display standby on a stand/charger, and VNC remote access over Tailscale.

---

## Install on the headset

You need a Steam Frame running **SteamOS 0.5** (tested on **0.5.11 Stable** and **0.5.12 Beta**), an internet connection, and about 3–4 GB of free space.

### Recommended: Frametop Installer (Flatpak, no terminal)

1. In SteamVR, open **Launch a program → Desktop**.
2. Open a browser on the headset and download **[FrametopInstaller.flatpak](https://github.com/Frametop/frametop/releases/latest/download/FrametopInstaller.flatpak)** (also listed on the [Releases](https://github.com/Frametop/frametop/releases) page).
3. Double-click `FrametopInstaller.flatpak` in Downloads. Discover installs **Frametop Installer** (and the GNOME 51 runtime from Flathub if needed, ~300 MB).
4. Open **Frametop Installer** from the application menu.

What the installer does:
- **Auto-updates itself** on launch whenever a newer `FrametopInstaller.flatpak` is published (verified against `SHA256SUMS`).
- Lets you choose **Latest stable** or **Latest experimental** (both prebuilt—nothing compiles on the headset) and checks SteamOS compatibility before downloading.
- Offers **FrameSpace runtime…** for apps ported from Vision Pro. This opens the separate FrameSpace Installer or offers to download it when a stable release is available. Frametop leaves the runtime, apps and developer SDK separate.
- Lets you toggle optional components:
  - **Voice dictation** (~870 MB of local speech models)
  - **Hand tracking** (`sudo`) and **NPU hand tracking** (`sudo`, recommended)
  - **Hand Recorder** (`sudo` unless hand tracking is picked too; unticked unless it's installed already, and it doesn't need hand tracking)
  - **Eye tracking / Gaze mode**, **Frametop eye tracker** (`sudo`), and **Eye Recorder**
  - **Frametop keyboard (Full Keyboard)**
  - **Frametop Together** (requires Tailscale; off until enabled in Settings)
  - **Bluetooth fixes** (`sudo`, lets BLE mice/keyboards reconnect after sleep)
  - **Camera recording** (`sudo`, automatically enabled on headsets with the Arcturus camera module)
- Prompts for your SteamOS password once if any selected component needs `sudo` (or helps you set a password if your headset doesn't have one yet).
- Runs the install as a background systemd user service—closing the window won't interrupt it, and reopening resumes progress.
- Restarts SteamVR when finished (or lets you reboot manually).

See [installer/README.md](installer/README.md) for architecture, sandbox permissions, and troubleshooting.

### Other install methods (terminal & FrameDrop)

- **Prebuilt release via terminal or SSH** (no compiling):
  ```bash
  curl -fsSL https://frametop.github.io/frametop/get.sh | bash -s -- --release
  ```
  Add `--experimental` for the latest experimental release, or pass flags such as `--no-npu`, `--no-camera`, `--no-voice`, `--no-hands`, `--hand-recorder`, `--no-gaze`, `--no-keyboard`, `--together`, `--bluetooth`, or `--framespace-demo` (`bash -s -- --release ...`).
- **Build from source via terminal**:
  ```bash
  curl -fsSL https://frametop.github.io/frametop/get.sh | bash
  ```
  Clones into `~/frametop`, sets up distrobox and a Fedora build container, and runs `./install.sh`.
- **FrameDrop from a Windows PC**: Download `Frametop.zip` from [Releases](https://github.com/Frametop/frametop/releases), drop it onto your paired headset in [FrameDrop](https://framedropvr.com), and press **Play** on Frametop in your Steam library ([framedrop/README.md](framedrop/README.md)).

### After installing

Restart SteamVR (or reboot the headset). Then open **Launch a program → Desktop** to launch the Frametop desktop.

- **Frametop Tour** opens automatically on first launch with short headset videos and quick-try buttons. Reopen it anytime from **Frametop → Help** or **Frametop Settings**.
- **Frametop Settings** is available in the desktop menu, `frunner` (`Meta+Space`), and **Launch a program → Frametop**.
- SteamOS's stock single-screen desktop stays available as **Native Desktop**.
- **Pair a Bluetooth mouse or keyboard**: Pair it in Steam (**Settings → Bluetooth**). If you installed the Bluetooth fixes, run **Frametop Settings → Bluetooth → Apply Bluetooth fixes** once so it reconnects after sleep. For non-US layouts, set your language in **Frametop Settings → Keyboard & shortcuts → Desktop layout**.

### Optional FrameSpace runtime

[FrameSpace](https://github.com/Frametop/framespace) runs apps ported from Apple Vision Pro on Steam Frame. It has its own installer and update schedule.

If Frametop Installer shows **FrameSpace runtime…**, choose it, then **Get FrameSpace Installer** or **Open installer**. In the separate window, choose **Install runtime**. If the shortcut is missing, open `FrameSpaceInstaller.flatpak` directly in Discover.

To try it, tick **FrameSpace demo apps** in Frametop Installer, or answer yes when `install.sh` offers them (`--framespace-demo` installs them without asking). That installs the newest FrameSpace release's demo pack: the runtime with Blocks, Dicer and FishSlop AR, which you open from the Frametop menu or FRunner. Install other apps separately. Apps with desktop shortcuts appear in the Frametop menu. FrameSpace works with controllers and can also use Frametop hand tracking. See [FrameSpace setup and updates](installer/README.md#framespace-runtime) for details.

---

## Using Frametop

### Screens & panels

| Action | Result |
| --- | --- |
| Point near a panel's edge or corner | Grab bar and resize corner/edge indicators appear |
| Drag the grab bar | Move the panel (scroll to push/pull; squeeze a controller's grip too, or right-drag with the mouse, to turn it) |
| Click or poke the grab bar | Open the panel menu: **Curved** (plus **Curve Radius** slider & **Automatic Radius**), **Rotate**, **Placement** (In the Room, Keep in View, Tiled, Stay Shown, Centre Display), **Float in World** (keep this panel shown in games), **Lock Size**, **Resolution Lock**, **Move All Windows**, **Bar Position**, **Reset Layout…** |
| Right-click the grab bar | Jump directly to **Bar Position** (bottom, top, left, right; inside or outside) |
| Drag a corner / desktop edge | Drag a corner to resize a panel. Drag a desktop edge to change its resolution, or the gap between two panels to resize both |
| Turn on **Resolution Lock** in the grab bar menu | Drag any edge or corner, or use two fists, to resize the display. Text scales with it while the app keeps the same resolution and layout |
| Sweep grab-bar laser across other controller's ring | Pin or unpin the panel to that wrist |
| `Meta+Shift+R` | 3-second countdown, then recenter all room panels around your current pose |
| `Meta+Space` | Open **frunner** to search and launch apps, profiles, remote displays, and custom commands ([docs/frunner.md](docs/frunner.md)) |
| `Meta+Shift+F` (or title bar float button) | Float the focused window into its own VR panel, or dock it back |
| `Meta+Alt+Tab` / `Meta+Alt+Shift+Tab` | Spin panels around you like a lazy susan |
| `Meta+Shift+H` | Hide or show all screens |
| `Meta+H` | Temporarily toggle hand tracking on/off |
| `Meta+W` | Close the active app (passes through to PC when focused on a remote display) |
| `Meta+/` | Open the searchable shortcut reference in frunner |
| `Ctrl+Alt+Shift+Esc` | Release all stuck keys (works even while hidden or paused) |
| Tap `Meta` | Open or close the Steam menu / SteamVR dashboard |
| Tap `Meta` twice | In an app that keeps its own shortcuts (Helioglass): give them to Frametop, or back to the app |

For full panel controls, carry-toggle mode, dashboard tiling shortcuts, and desktopless mode, see [docs/reference.md](docs/reference.md), [docs/floating-windows.md](docs/floating-windows.md), [docs/desktopless.md](docs/desktopless.md), and [docs/resize-corners.md](docs/resize-corners.md).

### Remote displays

Stream monitors or virtual displays from other computers as native Frametop panels with full mouse, keyboard, laser, audio, and profile support.

| Host OS | What it streams | Host software |
| --- | --- | --- |
| **Windows** | Physical monitors + virtual displays at any resolution | [Frametop/frametop-vibepollo](https://github.com/Frametop/frametop-vibepollo) ([host/windows/README.md](host/windows/README.md)) |
| **Linux** (Arch, CachyOS, etc.) | Physical + virtual displays; per-window streaming (KDE / Hyprland) | [Frametop/frametop-vibepollo](https://github.com/Frametop/frametop-vibepollo) ([host/linux/README.md](host/linux/README.md)) |
| **macOS** (Apple silicon) | Main display or Retina/ultrawide virtual display, or all monitors via Sunshine | Built-in macOS Screen Sharing or Sunshine ([host/macos/README.md](host/macos/README.md)) |
| **Other Moonlight hosts** | Standard Sunshine / Moonlight streams | Pair via PIN (*Pair with a PIN instead* in Add computer) |

**Setup:**
1. Install the host software on your PC or Mac (see the table above).
2. On the Frame, open **Frametop Settings → Remote displays → Add computer**.
3. Sign in (or pair by PIN) and pick the displays you want.

Key features: separate **Dongle / direct** and **Network** stream settings (auto-switches to direct route when available), **Shared clipboard** for text and images ([docs/shared-clipboard.md](docs/shared-clipboard.md)), **PC display control** (automatically toggles physical monitors while streaming), **Remote PC shortcuts** (choose which `Meta` combos pass through to the PC), and automatic stream pause when you take the headset off. See [docs/reference-apps.md](docs/reference-apps.md#remote-displays).

### HelioGlass

Stream apps, windows and whole desktops from Windows, Mac and Linux computers into HelioGlass displays, each a Frametop panel with its own workspaces and tiles, opened from Frunner (Meta+Space). HelioGlass is a separate closed-source program bundled with Frametop. Pair each computer once: [docs/helioglass.md](docs/helioglass.md).

### Profiles & flatscreen Steam games

- **Profiles**: Save panel positions, sizes, curve radii, hidden states, remote displays, and open apps in **Frametop Settings → Layout & profiles**. Launch any profile from Settings, `frunner`, a hotkey/button, or SteamVR's **Launch a program** list ([docs/profiles.md](docs/profiles.md)).
- **Flatscreen Steam games on a Frametop screen**: Set a game's Steam Launch Options to:
  ```bash
  /home/steamos/.local/bin/ft-ondesktop %command%
  ```
  While Frametop is running, the game opens as a desktop window you can put on a portrait screen or float and rotate. Click the window and press **Enter Exclusive Gamepad Mode** above it to send the VR controllers' buttons/sticks to the game; squeeze both grips and let go to exit. It shows while the controllers are in use, and the mode ends when the game closes. A Bluetooth or USB gamepad doesn't need it: click the game and play.

### Pause for VR games

Frametop automatically pauses when a VR game launches (hiding screens and suspending eye/hand tracking so the game gets full CPU/GPU) and resumes 5 seconds after the game exits.

- **Manual toggle**: Double-click both thumbsticks together (or one thumbstick twice with a single controller).
- Configure auto-pause, hide vs. close desktop, PC Steam Link behavior, and sound cues in **Frametop Settings → VR games**.

### Hand tracking (experimental)

Runs on the headset's tracking cameras with optional **NPU offload** (`ft-npud`, recommended) so hand tracking uses far less CPU, falling back to CPU automatically when needed.

| Gesture | Result |
| --- | --- |
| Poke a screen with your index finger | Click |
| Pinch a grab bar, edge, or corner | Move or resize |
| Card grip (edge between fingers) & flick | Carry, rotate with wrist, or throw |
| Two hands / both fists on a screen | Resize or stretch |
| Open hand at a far screen → fist & pull back | Pull screen to arm's reach (*Grab that*) |
| Aim your open palm directly at your face and look at it | **Quick Access** menu (customizable tiles, live CPU/GPU/RAM/temp/battery readouts, and Quick Settings toggles) |

Configure tracking mode (*with Frametop*, *always*, *off*), NPU vs. CPU, 3D hand models or your real hands from the cameras, **Smoother hands mode** (60 fps hand tracking, on by default; controllers keep tracking), and individual gestures in **Frametop Settings → Hands** and **Hands & avatar**. See [hands/README.md](hands/README.md) and [npu/README.md](npu/README.md).

### Eye tracking / Gaze mode (experimental)

In gaze mode the 3D pointer follows your eyes, with fine corrections via keyboard, mouse, or hand pinches—and every correction teaches the tracker.

- **Click & refine**: Tap `Meta+J` / `Meta+K` (or left/right mouse button, or index/middle pinch) to click where you look. Hold and nudge with your head, mouse, or hand, then release to click precisely; hold still 0.5 s to drag.
- **Setup**: Enable and calibrate in **Frametop Settings → Eye tracking** (*Calibrate*, *Quick check*, *Check headset fit*). Supports both SteamVR's tracker and Frametop's higher-accuracy custom eye tracker, plus **One-eyed mode** (`GAZE_ONE_EYE`). See [gaze/README.md](gaze/README.md).

### Voice dictation & Full Keyboard

- **Voice dictation**: Tap **Right Ctrl** (or hold **left d-pad down** on the controller), speak, and stop. Parakeet transcribes 25 languages locally on-device (with whisper GPU fallback for other languages) and types directly into the focused window or Steam. Optional wake words can trigger custom voice commands ([voice/README.md](voice/README.md)).
- **Full Keyboard**: Opens automatically for desktop text fields (and replaces Steam's built-in keyboard in Steam menus/games unless configured otherwise in **Frametop Settings → Keyboard & shortcuts**). Type with your hands (tap the keys with your fingertips, or point and pinch), VR controllers, or the 3D mouse ([keyboard/FRAMETOP.md](keyboard/FRAMETOP.md)).

### Camera recording (Arcturus camera module)

On headsets with the Arcturus camera module, **Frametop → Recorders and tools → Start/Stop Camera Recording** (or `camrec/ft-camrec toggle`, bindable to any button, palm tile, or voice command) records both colour cameras at full `2464×2464` / 60 fps HEVC + AAC audio into `~/Videos/Frametop/` without launching the camera app. See [camrec/README.md](camrec/README.md).

### Power, standby & remote access

Open **Frametop Settings → Power & startup** to:
- **Stay awake while plugged in**: Prevents SteamOS from sleeping after an hour of idle time while charging.
- **Turn displays off when unused**: Turns off displays and optionally enters SteamVR standby even if a stand covers the proximity sensor.

Open **Frametop Settings → Remote access** to serve your primary screen over VNC on your Tailscale address.

---

## Documentation

Browse the full documentation on [frametop.github.io/frametop](https://frametop.github.io/frametop/) or directly in the repo:

| Topic | Guide |
| --- | --- |
| Complete reference | [docs/reference.md](docs/reference.md), [docs/reference-apps.md](docs/reference-apps.md), [docs/reference-features.md](docs/reference-features.md) |
| Architecture & SteamVR design notes | [docs/design.md](docs/design.md), [docs/charts/README.md](docs/charts/README.md) |
| Frametop Installer (Flatpak) | [installer/README.md](installer/README.md) |
| Floating windows & Desktopless mode | [docs/floating-windows.md](docs/floating-windows.md), [docs/desktopless.md](docs/desktopless.md), [docs/resize-corners.md](docs/resize-corners.md) |
| Profiles, Frunner & Custom commands | [docs/profiles.md](docs/profiles.md), [docs/frunner.md](docs/frunner.md), [docs/commands.md](docs/commands.md) |
| Remote displays & Host kits | [docs/remote-displays.md](docs/remote-displays.md), [docs/shared-clipboard.md](docs/shared-clipboard.md), [host/windows/README.md](host/windows/README.md), [host/linux/README.md](host/linux/README.md), [host/macos/README.md](host/macos/README.md) |
| HelioGlass | [docs/helioglass.md](docs/helioglass.md), [helioglass/README.md](helioglass/README.md) |
| Hand tracking, NPU & Hand Recorder | [hands/README.md](hands/README.md), [npu/README.md](npu/README.md), [hand-recorder.md](hand-recorder.md) |
| Eye tracking / Gaze mode | [gaze/README.md](gaze/README.md) |
| Voice dictation & Full Keyboard | [voice/README.md](voice/README.md), [keyboard/FRAMETOP.md](keyboard/FRAMETOP.md) |
| Frametop Together | [docs/together.md](docs/together.md) |
| Arcturus camera recording | [camrec/README.md](camrec/README.md) |
| Config file format & Input hazards | [docs/config.md](docs/config.md), [docs/hazards.md](docs/hazards.md) |

---

## Update

- **With Frametop Installer (recommended)**: Open **Frametop Installer** from the application menu—or pick **Frametop → Update Frametop…** in SteamVR. The app auto-updates itself when needed, shows whether a newer Frametop release is out, and updates cleanly while keeping your settings.
- **From a terminal or SSH**:
  ```bash
  curl -fsSL https://frametop.github.io/frametop/get.sh | bash -s -- --release
  ```
  (Omit `-s -- --release` for a source checkout in `~/frametop`, or run `cd ~/frametop && git pull && ./install.sh`.)

If an update is interrupted partway, simply run it again—downloads resume and completed steps are skipped.

You don't need to reboot or start over when the Wi-Fi drops or the headset moves to another network during an install. It waits up to 10 minutes for the connection, then resumes the download where it stopped. **Stop install…** in Frametop Installer ends an install you don't want to wait for, and **Install again** picks it up later.

---

## Uninstall

**Uninstall Frametop** leaves FrameSpace installed. To remove that runtime too, follow the [separate FrameSpace steps](installer/README.md#framespace-runtime).

Frametop uninstalls in two safe steps so it never kills the desktop, keyboard, or mouse you're actively using:

1. **Step 1 (disable & revert system changes)**: Restores the stock **Desktop** entry, removes **Native Desktop**, all Frametop user services, menu entries, helper symlinks, `~/.bashrc` alias hooks, and the `ft_pointer` SteamVR driver; reverts SteamVR / `XRServiceSettings.json` tweaks (90 fps eye cameras, dashboard debugger, 60 fps tracking camera mode, full-size colour camera binning); and (with `sudo`) removes all system services/files (`ft-npud`, `frametop-eyegrab`, `steamframe-bt-fixups`, `/etc/atomic-update.conf.d/` entries) and file capabilities (`setcap -r` on `ft-camd` and `ft-camgrab`).
2. **Step 2 (after reboot)**: Deletes installed releases, containers, images, rebuilt caches, and optionally your settings, voice models, imported avatars, recordings, build container, and distrobox.

A Full Keyboard you installed yourself stays installed. Only Frametop's own copy of it goes.

### With Frametop Installer

Open **Frametop Installer** and click **Uninstall Frametop** on the first page (works offline too). Choose what to remove, restart the headset when prompted, and reopen the installer after reboot to finish Step 2.

To remove the installer app itself afterward:
```bash
flatpak uninstall --delete-data io.github.frametop.Installer
```

### Over SSH or terminal (recovery / worst-case)

`uninstall.sh` is completely self-contained—it works even if Frametop won't boot or `~/frametop` / the release directory has already been deleted:

```bash
# Interactive (use ssh -t when running over SSH):
curl -fsSL https://frametop.github.io/frametop/uninstall.sh | bash

# Non-interactive (takes defaults; add --delete settings to wipe configs too):
curl -fsSL https://frametop.github.io/frametop/uninstall.sh | bash -s -- --yes
```

After Step 1 finishes, reboot (`systemctl reboot`) and run the same command once more to complete Step 2. Add `--dry-run` to preview what would be removed without changing anything.

---

## Reporting problems

1. **Easiest**: Open **Frametop Installer** and click **Debug** in the top bar. It saves a scrubbed diagnostic report (`frametop-debug-<date>.txt`) in `Downloads` (passwords, tokens, IPs, Wi-Fi/Bluetooth addresses, serial numbers, voice transcripts, and app output are masked or excluded). Send it to `Deej__` on Discord or `dj_anuz@protonmail.com`, or attach it to a [GitHub issue](https://github.com/Frametop/frametop/issues).
2. **From a terminal**:
   ```bash
   ~/.local/share/frametop/releases/current/scripts/report.sh
   ```
   (Use `~/frametop/scripts/report.sh` on a source install.) Pass `--watch` to capture 60 seconds of live logs while reproducing an issue, or filter by subsystem (`--system`, `--desktop`, `--gaze`, `--hands`, `--voice`).

---

## Known limitations

- **SteamOS / SteamVR updates**: OS updates can occasionally change internal SteamVR or KWin behavior. Run `scripts/doctor.sh` (from your release or checkout) after an OS update to check compatibility, and `scripts/doctor.sh --mark-good` once confirmed working.
- **VR games & controllers**: Mapped controller buttons belong to the running VR game; use the double-thumbstick pause gesture (or a mapped mouse button / `Meta+Shift+H`) to bring screens back. Flatscreen games in Steam's theater aren't detected as VR scene apps—pause manually or launch them with `ft-ondesktop`.
- **Typing focus**: Typing follows your last mouse/laser click. Controller clicks on non-Frametop SteamVR panels don't always move keyboard focus there; click with the mouse or click a screen to return focus.
- **Profiles**: Reopen apps in their saved positions, but leave open tabs/files to each app's own session restore.
- **Cross-panel drag and drop**: Works between screens and floating windows, though the dragged item preview isn't drawn in the empty space between panels.
- **VNC remote access**: Serves the primary screen only over Tailscale (`REMOTE=1`), requires a desktop restart when toggled on, and uses an 8-character random password stored in `~/.config/frametop-remote`.
- **Desktop visual effects**: Blur and window animations are disabled on first start to save GPU headroom for SteamVR; re-enable them in KDE System Settings if desired.

---

## Repository layout

| Path | Purpose |
| --- | --- |
| `installer/` | **Frametop Installer** Flatpak app (GTK 4 / libadwaita, auto-update, install, uninstall, debug reports) |
| `get.sh`, `install.sh`, `uninstall.sh` | Terminal/SSH installer, component installer, and standalone two-step uninstaller |
| `pack/` | OCI container image (`Containerfile`), SteamOS compatibility table (`steamos.json`), and release scripts |
| `framedrop/` | FrameDrop zip builder and PC sideload installer |
| `screens/` | `ft-screens` nested Wayland compositor (wlroots + OpenVR DMA-BUF overlays) |
| `session/` | Nested Plasma session launcher, autostart, AT-SPI, notification forwarder, VNC bridge |
| `layout/`, `float/`, `decoration/` | Screen arrangement/profiles (`ft-layout`), floating windows (`ft-floatd`), Breeze + float window decoration |
| `input/`, `pointer/` | Input relay (`input-relay.py`), virtual 3D mouse SteamVR driver (`ft_pointer`), helper, and dashboard patch |
| `settings/`, `display-settings/`, `input-settings/` | Unified **Frametop Settings** app (Kirigami/Python) and its backends |
| `menu/`, `frunner/`, `commands/`, `tour/`, `quicksettings/` | Frametop menu, `frunner` search launcher, custom commands (`ft-cmd`), Frametop Tour, palm Quick Settings |
| `remote-displays/`, `stream/`, `host/`, `remote/` | Remote displays UI, `ft-stream`/`ft-appless`/`ft-clip`, PC/Mac host kits, and VNC remote access |
| `hands/`, `npu/`, `avatar/` | Hand tracking (`ft-camd`, `ft-hands`), NPU offload daemon (`ft-npud`), 3D hand/avatar importer |
| `gaze/`, `models/`, `recorder/` | Gaze mode (`ft-gazed`), custom eye tracker (`ft-eyegrab`), model catalog, shared recorder/uploader |
| `voice/`, `keyboard/` | Local voice dictation (Parakeet + whisper.cpp) and hosted Full Keyboard integration |
| `together/` | Frametop Together shared rooms, voice, pointers, and panel sharing |
| `camrec/` | Arcturus colour camera recorder (`ft-camrec`, `ft-camgrab`) |
| `power/`, `steam/`, `setup/`, `conf/`, `scripts/`, `docs/`, `testbench/` | Display standby (`ft-powerd`), Steam helpers (`ft-ondesktop`), Bluetooth fixes, shared config/store helpers, tooling, docs/TLA+ charts, and Frame Testbench |

---

## Packaging & developing from a PC

- **OCI release image**: `pack/Containerfile` builds Frametop's pinned toolchain, native binaries, and locked `uv` Python environment on arm64. Run `./ft dev build` to build locally and `./ft dev test` (or `just test` inside the container) to run the test suite. See [pack/README.md](pack/README.md) and [AGENTS.md](AGENTS.md).
- **Developing over SSH**: Enable Developer Mode and SSH on the Frame (`passwd`, `sudo systemctl enable --now sshd`), add host `frame` to `~/.ssh/config`, and run:
  ```bash
  scripts/doctor.sh                  # check headset readiness & SteamOS compatibility
  scripts/sync.sh                    # one-way sync to ~/dev/frametop on the Frame
  scripts/frame.sh -C <dir> '<cmd>'  # run inside the dev container on the Frame
  scripts/frame.sh --host '<cmd>'    # run directly on the SteamOS host
  ```
  Edit only on the PC—`scripts/sync.sh` overwrites `~/dev/frametop` on the headset. To deploy a commit onto a live release quickly, use `scripts/fast-install`.

---

## License & credits

MIT. See [LICENSE](LICENSE). `testbench/` is MIT, copyright Donn Green ([testbench/LICENSE](testbench/LICENSE)).

- Dashboard panel anchoring began from Yoshey's [dashboard-anchor branch](https://github.com/Yoshey/frametop-dashboardanchor/tree/dashboard-anchor).
- On-screen keyboard is [Full Keyboard for Steam Frame](https://github.com/TaiKeid/steam-frame-full-keyboard) by TaiKeid and contributors (MIT), fetched unmodified at build time ([keyboard/FRAMETOP.md](keyboard/FRAMETOP.md)).
- 3D hand meshes in [screens/assets/hands](screens/assets/hands/README.md): W3C WebXR Input Profiles `generic-hand` (MIT, Amazon), Babylon.js hand meshes by Patrick Ryan (CC BY 4.0), Microsoft MRTK3 (BSD-3-Clause) and MRTK2 (MIT), Godot XR Tools hands by DigitalN8m4r3 (CC0 1.0), and Ultraleap's GenericHand (Apache-2.0, Ultraleap Limited).
