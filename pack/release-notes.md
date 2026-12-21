## Install

For a Steam Frame running SteamOS (VR variant; tested on **SteamOS 0.5.11 Stable** and **0.5.12 Beta**).

### Recommended: Frametop Installer (no terminal)

1. On the headset desktop, download **`FrametopInstaller.flatpak`** from the assets below.
2. Double-click it in Downloads to install via Discover, then open **Frametop Installer** from the application menu.
3. Pick **Latest stable** (or **Latest experimental**), choose your optional components, and enter your SteamOS password once if any selected component needs `sudo`.

Frametop Installer checks SteamOS compatibility before downloading, updates itself automatically when newer versions are released, and also handles Frametop updates, uninstalls, and debug reports. Nothing is compiled on the headset.

### Other install methods

- **Terminal on the headset (or over SSH):** `curl -fsSL https://frametop.github.io/frametop/get.sh | bash -s -- --release`
  Pass flags after `--release` to pre-answer prompts (e.g., `--together`, `--no-npu`, `--no-camera`, `--no-keyboard`).
- **FrameDrop from a PC:** Download **`Frametop.zip`** (~1.2 GB) and drop it onto your paired headset in [FrameDrop](https://framedropvr.com), then press Play on Frametop in your Steam library.
- **Manual zip on the headset:** Unpack **`Frametop.zip`** and run `Frametop/frametop-install.sh`.

Restart SteamVR once after installing (or reboot the headset).

### HelioGlass

To stream apps and windows from Windows, a Mac or Linux into HelioGlass displays, install the host from this release's assets on each computer and pair it with the Frame ([docs/helioglass.md](https://github.com/Frametop/frametop/blob/main/docs/helioglass.md)):
- **Windows 11 24H2+:** `helioglass-host-<version>-windows-x86_64.zip`
- **Mac (Apple silicon):** `helioglass-host-<version>-macos-arm64.zip`
- **Linux (NVIDIA, Hyprland or sway):** `xr-host-linux` as `.pkg.tar.zst`, `.deb`, `.rpm` or `.tar.gz`

Hosts must come from the same release as the headset's HelioGlass.

### Remote displays

To stream monitors from another computer into Frametop:
- **Windows / Linux PC:** Install our fork of Vibepollo from [Frametop/frametop-vibepollo](https://github.com/Frametop/frametop-vibepollo).
- **Mac (Apple silicon):** Use built-in macOS Screen Sharing or the [macOS host kit](https://github.com/Frametop/frametop/releases/tag/macos-host-1).
