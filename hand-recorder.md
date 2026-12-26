---
title: Install the Frametop Hand Recorder
---

# Install the Frametop Hand Recorder

The **Hand Recorder** captures your hands using the Steam Frame's tracking cameras for Frametop's open hand dataset ([DeeJanuz/frametop-hands](https://huggingface.co/datasets/DeeJanuz/frametop-hands) on Hugging Face), which trains Frametop's hand-tracking models.

- **Bounty rounds** (~4 minutes): Guided tasks targeting whatever the hand tracker needs most right now. Interactive panels appear in front of you to poke, tap, pinch, and grab. Afterward you can review every clip, delete anything you don't want to share, and upload from your Hugging Face account. Nothing leaves the headset until you click **Upload**.
- **Testing sessions** (with Frametop hand tracking installed): Up to 3 minutes of normal Frametop use. Press the headset button whenever tracking misbehaves to mark the moment. Testing sessions are encrypted on-device so only the maintainer can decrypt them for evaluation—they are never published or used for training.

Need help? Ask in the [Frametop Discord](https://discord.gg/W3X9f7z3Bc).

There are two ways to install the Hand Recorder; both record the same rounds for the same dataset:
- **[Without Frametop](#without-frametop)**: Standalone app launched directly from SteamVR's dashboard.
- **[With Frametop](#with-frametop)**: Included as an optional component in Frametop 0.4+ (via **Frametop Installer**).

## Before you start

- You must be **18 or older**, and you cannot currently participate if you reside in **Illinois, Texas, or Washington (USA)**. Review the [consent text](https://github.com/Frametop/frametop/blob/main/hands/rec/CONSENT.md) (shown again before your first round).
- You need a Steam Frame running **SteamOS 0.5** (tested on **0.5.11 Stable**), an internet connection, and a keyboard (Bluetooth or on-screen).
- A **`sudo` password** is required once so the camera broker (`ft-camd`) can read the tracking cameras. If you haven't set one yet, **Frametop Installer** can set it for you, or run `passwd` in Konsole.
- Each round and its export take up to ~30 GB of temporary space (deletable right after upload). Check free space with `df -h ~`.

## Without Frametop

1. In the headset, open the SteamVR dashboard → **Launch a program → Konsole**.
2. Run:
   ```bash
   curl -fsSL https://raw.githubusercontent.com/Frametop/frametop-hand-recorder/main/get-hand-recorder.sh | bash
   ```
   Enter your `sudo` password once when prompted.
3. Open **Launch a program → Frametop Hand Recorder**.

Run the same command again to update. To uninstall:
```bash
~/.local/share/frametop-hand-recorder/current/get-hand-recorder.sh --uninstall
```

See the [standalone recorder README](https://github.com/Frametop/frametop-hand-recorder#readme) for details.

## With Frametop

### Using Frametop Installer (recommended)

1. Open **Launch a program → Desktop**, download **[FrametopInstaller.flatpak](https://github.com/Frametop/frametop/releases/latest/download/FrametopInstaller.flatpak)**, and install it via Discover.
2. Open **Frametop Installer**, pick **Latest stable** (or **Latest experimental**), and tick **Hand Recorder** (it starts unticked unless it's installed already). It doesn't need **Hand tracking**.
3. Enter your `sudo` password when asked and restart SteamVR once the install finishes.
4. Open **Frametop Hand Recorder** from the desktop application menu or **Launch a program → Frametop → Recorders and tools**.

### Using a terminal or SSH

```bash
curl -fsSL https://frametop.github.io/frametop/get.sh | bash -s -- --release
```

Say yes to **Hand Recorder** when prompted (it says no by default and doesn't need hand tracking), or add `--hand-recorder` to install it without asking. To add the Hand Recorder to an existing Frametop release:

```bash
~/.local/share/frametop/releases/current/hands/rec/install.sh
```

(On a source clone in `~/frametop`, run `~/frametop/hands/rec/install.sh`.)

## Recording a round

If no bounty fits, choose **Custom clip** on the **Bounties** page. Describe what you'll do in up to 240 characters. After the hand-size check, record your movement for up to a minute. Hold the headset button to finish early.

In **Review**, open a session and choose **Describe** or **Edit description** beside a take. You can also describe older training clips. Descriptions are public when you upload, so leave out names and personal details. If you change a description after exporting, export again before uploading.

For a guided round, follow these steps.

1. Open **Frametop Hand Recorder**—it starts on **Bounties**, with the highest-priority rounds at the top.
2. Click **Record** on a bounty. Accept the consent prompt (first run only), pass the quick camera check, and begin.
3. Use the **button on the right side of the headset** while recording:
   - **Single press**: Start each step (or mark a tracking issue during a testing session)
   - **Double press**: Re-record the current step
   - **Hold**: Stop and finish
4. When done, click **Export and upload**, sign in to Hugging Face, and submit your pull request to the dataset.

## Uninstall

- **Standalone recorder**: See [Without Frametop](#without-frametop).
- **Frametop's Hand Recorder only**: Run `~/.local/share/frametop/releases/current/hands/rec/install.sh uninstall` (or `~/frametop/hands/rec/install.sh uninstall`). This removes the menu entry and revokes `ft-camd`'s camera permissions unless live hand tracking is still installed. Recordings stay in `~/.local/share/frametop/hands/contrib`.
- **All of Frametop**: Use **Uninstall Frametop** in **Frametop Installer**, or see [Uninstall](https://github.com/Frametop/frametop#uninstall) in the README.

## Help

Questions or issues? Reach out on the [Frametop Discord](https://discord.gg/W3X9f7z3Bc), [GitHub Issues](https://github.com/Frametop/frametop/issues), or the [Hugging Face dataset discussions](https://huggingface.co/datasets/DeeJanuz/frametop-hands/discussions).
