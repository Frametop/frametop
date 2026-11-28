# Frametop

Frametop is a desktop for the Steam Frame that runs on the headset itself, with no PC. Put several monitors around you, pull app windows out to float on their own, and point with a mouse, or with your eyes.

- **Screens that are real monitors.** Each KDE Plasma screen has its own resolution and shape: an ultrawide in front, portrait screens beside it. Move, resize, curve, and roll them, or pin one to your wrist, your head, or the SteamVR dashboard. They come back to your layout when the desktop starts.
- **Windows that float on their own.** Take any app window off the screens into a panel of its own with Meta+Shift+F, its title bar button, or Launch as Standalone. It stays part of the desktop, so drag and drop and the clipboard still work between floating windows and the screens.
- **Your other computers' monitors.** Stream a Windows PC's, a Linux PC's or a Mac's monitors, or a virtual monitor at any size, as screens of their own, with the same controls. See [Remote displays](#remote-displays).
- **Profiles.** Save where your screens are, which ones show, and which apps are open where. Switch to a profile from Frametop Settings, a key, or its launcher entry, or start the desktop in one.
- **One mouse for all of SteamVR.** A Bluetooth mouse drives a small dot anchored in the room. It works the screens, the dashboard, Steam, and overlays, and hands the laser back when you pick up a controller.
- **Your hands (experimental).** Hand tracking from the headset's own cameras: poke a screen to click, pinch and grab screens to move, resize, and throw them, and see your hands over the screens.
- **Look and click (experimental).** In gaze mode the pointer goes where you look. Meta+J and Meta+K, or the mouse buttons, click and fine-tune, and each correction teaches the tracker. Calibration runs in the headset.
- **Made for long sessions.** The displays turn off when the headset isn't used, even on a stand that makes it seem worn. It stays awake on the charger, and you can reach the desktop remotely over VNC.

One settings app comes with it, Frametop Settings: the screens, profiles, remote displays, mice and keyboards, button mappings, gaze, hands, voice, power and remote access, in one window with a search. Optional fixes let Bluetooth LE mice and keyboards like the Swiftpoint Z3 reconnect after they sleep. Install it with the Frametop Installer app or one command: see [Install on the headset](#install-on-the-headset).

Frametop is an independent project, not made by or affiliated with Valve.

Frametop lives at [Frametop/frametop](https://github.com/Frametop/frametop): code, releases, issues, and pull requests. It moved there from DeeJanuz/frametop on 2026-10-09; the old links and clones still work.

Join the [Frametop Discord](https://discord.gg/W3X9f7z3Bc) for questions, ideas, and help with your setup.

## Install on the headset

> **SteamOS 0.4:** SteamOS 0.4 moved the eye tracker's data that gaze mode reads. This version of Frametop reads both SteamOS 0.3's and 0.4's, and it's tested on 0.4.5. Run `scripts/doctor.sh` after the update: it says whether the eye tracker's layout is one Frametop knows. It also says whether the update deleted the Bluetooth fixes or our eye tracker's frame grabber, which happens when they were installed by Frametop 0.3.0-exp.3 or older. Reinstall what it names (`setup/bluetooth/install.sh install`, `gaze/tracker/install.sh`). From then on they're kept through updates.

You need a Steam Frame with an internet connection, a keyboard (Bluetooth, or the on-screen one), and about 3 GB of free space.

### With the Frametop Installer (no terminal)

1. In the launcher, choose Launch a program → Desktop.
2. In a browser on the headset, download [FrametopInstaller.flatpak](https://github.com/Frametop/frametop/releases/latest/download/FrametopInstaller.flatpak) (also on the [releases](https://github.com/Frametop/frametop/releases) page). Until a stable release includes it, that link finds nothing: take it from the newest experimental release on that page instead.
3. Open it from Downloads with a double-click. Discover installs Frametop Installer, plus the GNOME runtime it runs on if the headset doesn't have it yet (about 300 MB, from Flathub). Then open Frametop Installer from the application menu.

It asks which version to install, the latest stable release or the latest experimental one, both built already, and shows whether each is tested on your SteamOS. Then it lists the optional parts as checkboxes, all ticked, and asks for your password once if a part you kept needs it. It shows the install's progress, and the install keeps going if you close the window. If the Frame restarts or crashes during the install, open Frametop Installer again and choose Install again. Open it later to update: it says when a newer Frametop is out, and offers to update itself first when there's a newer Frametop Installer. If something goes wrong, press Debug at the top of the window: it saves a report in Downloads to send to `Deej__` on Discord, or to dj_anuz@protonmail.com. [installer/README.md](installer/README.md) says how it works and what it's allowed to do.

### From a terminal

1. In the launcher, choose Launch a program → Desktop.
2. In the application menu, open System → Konsole.
3. Run:

   ```
   curl -fsSL https://frametop.github.io/frametop/get.sh | bash
   ```

   It asks which version you want: stable (the `main` branch, tested releases) or experimental (the `experimental` branch, the newest features, less tested). Then it clones the repo into `~/frametop` and runs `install.sh`. To choose without the question, add `-s -- --stable` or `-s -- --experimental` after `bash`. By hand, the same is `git clone https://github.com/Frametop/frametop.git ~/frametop`, then `cd ~/frametop` and `./install.sh` (add `--branch experimental` to the clone for experimental).

   The third and fourth choices, stable release and experimental release, download Frametop already built (`Frametop.zip`, about 1.2 GB, from the [releases](https://github.com/Frametop/frametop/releases)) and install it without compiling anything. `-s -- --release` picks the stable release without the question, and `-s -- --release --experimental` the experimental one.

   The installer sets up distrobox in your home folder (the system files aren't touched), a Fedora build container, and everything else. The first run downloads 1–2 GB. It asks every question first, before it installs anything, whether to install each optional part: voice dictation (yes by default; it downloads about 870 MB of speech models), hand tracking (experimental, yes by default), in a release the [Hand Recorder](https://frametop.github.io/frametop/hand-recorder) (yes by default; it records your hands for Frametop's open hand dataset), gaze mode (experimental, yes by default), our own eye tracker for it (yes by default), in a release the Eye Recorder (yes by default, with our eye tracker; it records your eyes for Frametop's eye tracking dataset), [Frametop Together](docs/together.md) (no by default; it needs Tailscale, and stays off until you turn it on), the Bluetooth fixes, and on a headset with the Arcturus camera module [camera recording](camrec/README.md) (yes by default; it records the module's two colour cameras at full size, without its camera app), then whether to restart SteamVR when it finishes. Only if you run [Full Keyboard](keyboard/FRAMETOP.md) yourself does it ask which keyboard to keep. To answer ahead, add options after `-s --`: `--no-together` or `--together`, and `--no-keyboard` to keep your own Full Keyboard ([docs/reference.md](docs/reference.md)). The stable version asks only about gaze mode, the eye tracker, and the Bluetooth fixes. Hand tracking, the Hand Recorder, the eye tracker, the Bluetooth fixes, and camera recording need your `sudo` password, and their questions say so. Once you've answered, it lists the parts you picked that need it and asks for the password once; sudo keeps it until the install ends, then forgets it. The rest runs without asking anything, so you can take the headset off until it finishes. If you've never set a password, run `passwd` first, or skip those parts for now. SteamVR has to restart once at the end, which closes everything open in VR, including the terminal. Rebooting the headset works too.

After the restart, Launch a program → Desktop opens the multi-screen desktop, with its screens arranged around where you're facing. Frametop Settings is in the desktop's application menu, under Settings. In Launch a program, Frametop's apps and commands are in one entry, Frametop, with submenus (Settings, Screens, Profiles, Help, Recorders and tools) and Update Frametop. SteamOS's own single-screen desktop is still there, as Native Desktop in the same list.

The first time the desktop starts, Frametop Tour opens: a page at a time on the screens and the 3D mouse, floating windows, frunner, the keyboard shortcuts, eye tracking, hand tracking (up close and from a distance), pins, profiles, pausing for VR games, and what each page of Frametop's settings is for. Most pages start with short looping videos from a headset, and have buttons to try each thing or open its settings. A page list jumps to any topic, so it doubles as a reference. Closing it, skipping it, or finishing it keeps it from opening again. It's in the application menu, in frunner, under Frametop → Help in SteamVR's Launch a program list, and in Frametop Settings' menu for whenever you want it again, and `tour/ft-tour --reset` has it open at the desktop's next start.

If you work in the desktop for long stretches, or leave the headset on a stand, open Frametop Settings → Power. Turn on Stay awake while plugged in: by default Steam puts the Frame to sleep after an hour without input, even while it charges. And choose when the displays turn off while the headset isn't used. SteamVR turns them off a few seconds after you take the headset off, but a stand or mount that covers the proximity sensor inside it makes the headset seem worn, and its displays stay on all night.

### Add a Bluetooth mouse or keyboard

1. Pair it in Steam, under Settings → Bluetooth.
2. If you installed the Bluetooth fixes, apply them once for the new device with Frametop Settings → Bluetooth → Apply Bluetooth fixes (or `setup/bluetooth/install.sh run`). After that it reconnects on its own.
3. Move the mouse, and the dot appears where you're looking.
4. For a keyboard that isn't US English (Polish, German, French and so on), pick its language in Frametop Settings → Keyboard → Desktop layout. That layout is what every keyboard types on the desktop, Full Keyboard and dictation included; pick the same language in Full Keyboard.

## Use

### Screens

| Do this | To get this |
| --- | --- |
| Point near the bottom of a screen | Its grab bar fades in, and, near a corner, a soft glow round it: press there and drag to resize |
| Drag the bar under a screen | Moves the screen; scroll while dragging to push it away or pull it closer. With the mouse, hold right while dragging to tilt it |
| Click the bar, or poke it with a finger | Opens the screen's menu: Curved (curves it around you, or flattens it), Rotate (hold and drag sideways to roll it, snapping level near straight; a click levels it), Keep in View, Tiled, Move All Windows (hold to carry every window and screen together, tiled or in the room), Bar Position and Reset Layout. Floating windows have Back to Desktop and Close Window; Steam's tile and Steam games have View in Theater |
| Right-click the bar | Opens the menu at Bar Position: put the bar on the screen's bottom, top, left or right edge |
| Drag the tab on a screen's bottom right corner | Resizes the screen |
| While carrying a screen, sweep its laser across your other controller's ring, then let go | Pins it to that wrist, at its size and distance, as you hold it when you let go; it shows while you see its front. Grab its bar to adjust it (it stays pinned); sweep across the ring again to take it off |
| Set a screen to On your head (Frametop Settings, Visibility & pins) | Pins it to your head where it is, like a HUD. Grab its bar to move it; it stays on your head |
| Set a screen to On the dashboard (Frametop Settings, Visibility & pins), or pick On Dashboard under Placement in any panel's grab bar menu, an app's window too | Pins it next to the SteamVR dashboard where it is, as a panel of its own: drag the dashboard, or close it and open it again in front of you, and the screen goes with it, where it was beside it. It isn't one of the dashboard's tiles: they don't move it, nor does Move All Windows. With the dashboard closed it stays where it was (show the screens only with the dashboard on the same tab). Pinned before the dashboard has opened, it waits in the room until it does. Grab its bar to move it; it stays on the dashboard. Tiled (the menu's other dashboard choice, or Tiled on the dashboard in Settings) puts it on the tiles instead |
| Meta+Shift+R in the desktop | Shows a three-second countdown, then brings everything round to where you are and the way you look, in one piece: each screen and window keeps its place among the others, its size and its distance (also Reset Screen Layout in the menu, and mappable to a button). What's pinned to a wrist stays there, and Keep in View ends. To put the screens back where a profile has them, with its apps, open the profile: its name in frunner, or Open profile in Frametop Settings |
| Carry the panel under the pointer (map it in Frametop Settings: a key combination such as Meta+A, or a button) | The panel under the 3D mouse (with the pointer on no panel, the panel nearest the middle of your view) moves with the pointer, facing you, until you click or press Enter; the pointer goes to its centre first. An aqua border with a small gap round it shows it's carried, and pulses outward every 5 seconds; let go, it pulses once more and fades. The click doesn't reach the window. Press it again to turn carry-all on or off: the other panels in the room and the pointer follow your head, each with a fuchsia border. A faint grid round the carried panel shows how it moves: a sphere round where your head was when the carry began (moving your head doesn't move the panel; only the pointer does); with Ctrl held, a flat plane, as it moves sideways in its own plane without turning; with Alt held, red, green and blue rings round its three axes, as it turns where it is, keeping its angle in the room (the pointer stays put; it keeps that turn as you carry it on). Space levels it about its centre, so its bottom edge is parallel to the floor; press Space twice to also turn it to face you. In carry-all, Space does the same to every panel that follows your head. Hold Space to lock the carried panel to your head (it and the pointer follow your head, as in carry-all, but alone) until you let Space go. While your head carries it (Space held, or carry-all), the grid is fuchsia. Tab and Shift+Tab carry the next panel on your right or left instead, with the pointer at its centre (in carry-all, only the panels in view). Scroll to push it away or pull it closer, even with another panel in front of it. Esc or Backspace ends the carry and puts every panel it moved back where it was. Ctrl, Alt, Shift, Tab, Space, Enter, Esc and Backspace pressed while carrying don't reach the window either. With Carry floated windows on (Frametop Settings, Keyboard; off by default), a window you float from the desktop (its title bar's button, or the float shortcut) is carried at once, the same way. Floating windows and remote displays carry too; SteamVR's and Steam's own panels don't |
| Meta+Alt+Tab, or Meta+Alt+Shift+Tab | Spins every screen and floating window around you together, like a lazy susan, so the next one on your right (or left) glides to straight ahead, with the pointer and typing going to it. Their arrangement stays the same: the room turns instead of you. Tap again to keep going; Meta+Shift+R puts the screens back. Pinned screens stay where they are |
| Meta+Space, on any keyboard | Opens frunner, a search pill in front of you: type an app's, a profile's or a remote display's name and press Enter. A running app's window spins to the front, an app that isn't running opens floating, a profile opens with its screens and apps, and a remote display connects and spins to the front. Shift+Enter (or a right click) has more: a private window, a new window, docked on this screen, or one of its windows. Esc closes it. It finds your commands too. See [docs/frunner.md](docs/frunner.md) |
| Add a command (Frametop Settings, Commands) | Saves a shell command of yours under a name, such as `stop-framecorder` for `killall framecorder`. Run it in the background from a controller button, a mouse button, a key combination, frunner, your voice ("run stop framecorder"), or a terminal, where the name is an alias. See [docs/commands.md](docs/commands.md) |
| Meta+H, on any keyboard | Turns hand tracking off, or back on. It stays that way until the desktop or SteamVR starts again; your Hands setting in Frametop Settings is left as it is. Change the combination, or put it on a mouse or controller button, in Frametop Settings (Hand tracking on/off) |
| Meta+Shift+H, on any keyboard | Hides or shows all screens (also in the menu as Hide/Show Screens). Change the combination, or put it on a mouse or controller button, in Frametop Settings (Hide/show desktop screens). If you have a key combination list of your own, installing or updating adds Meta+Shift+H to it once, unless you use that combination for something else; remove it there and it stays removed. The Visibility & pins tab of Frametop Settings can instead show them only with the dashboard open, or while you look at your wrist |
| Ctrl+Alt+Shift+Esc, on any keyboard | Lets go of every key the desktop holds, for when a key seems stuck: clicks move windows (a stuck Meta) or every key types something odd. It works with the screens hidden and while Frametop is paused. Change it, or put it on a mouse or controller button, in Frametop Settings (Release all keys). If you have a key combination list of your own, installing or updating adds Ctrl+Alt+Shift+Esc to it once, unless you use that combination for something else; remove it there and it stays removed |
| Meta+W, on any keyboard | Closes the app you're typing in, as Alt+F4 does. While the 3D mouse is on a remote display's desktop, Meta+W is that PC's own key (Frametop Settings' Remote PC shortcuts page lists the combinations a computer gets). Change the combination, or put it on a mouse or controller button, in Frametop Settings (Close app). If you have a key combination list of your own, installing or updating adds Meta+W to it once, unless you've bound it to something else |
| Meta+/, on any keyboard | Lists every key combination in frunner: what each one does, with its keys under it. Type to filter the list |
| Tap Meta, on any keyboard | Opens the Steam menu in the SteamVR dashboard, or closes the dashboard, wherever you are. The desktop's launcher is still on the taskbar and Alt+F1. Change it in Frametop Settings (Keyboard & shortcuts page), where any key combination or modifier tap can do a Frametop or Steam action, open a profile, or run a command of your own |
| Switch a screen to Hidden (Frametop Settings, Visibility & pins → Screens shown) | Hides just that screen until you switch it back, whatever the other visibility settings say; new windows that would open on it float instead |
| Play a VR game | Frametop pauses so the game gets the headset to itself (see [Pause for VR games](#pause-for-vr-games)): the screens hide and your controllers stay in the game. Click both thumbsticks together twice to bring Frametop back (with one controller, click its thumbstick twice). With the automatic pause off, the screens still hide, and the SteamVR dashboard or Meta+Shift+H shows them; to keep them visible over games, change During VR games on the Visibility & pins tab |

Restarting the desktop (Restart desktop in Frametop Settings) closes its windows, but background work you started in it, such as servers, tmux sessions, or builds, keeps running.

### Mouse and controllers

| Do this | To get this |
| --- | --- |
| Move the mouse | The dot moves around you and snaps onto whatever panel it's over |
| Click, right-click, scroll | Acts on the panel under the dot |
| Pick up a controller | The controller gets its laser back; move the mouse to take over again |

You can map the mouse's extra buttons to actions such as Toggle SteamVR dashboard, Recenter pointer, or Head follow on/off on the Mouse buttons page of Frametop Settings, and the Frame controllers' buttons on its Controllers page. Pointer speed, dot size, and the rest are on its Pointer page and take effect immediately, with a switch for SteamVR's travel mode (tracking in a moving car, train or plane; off by default). If a panel you only look at, such as a performance overlay that follows your view, keeps catching the dot, tick it (or its whole app) on the Click-through panels page, and the pointer passes through it. Head follow, which is experimental and off by default, makes the pointer come along when you turn your head: it stays put until your head turns past the leash angle, then glides back to its place in your view, and a leash of 0 keeps it fixed in your view. It's only lightly tested and not polished; tuning its settings, or improving how it feels, is open to anyone who wants to take it further.

### Floating windows

Any desktop window can float in VR as a panel of its own. It stays a window of the same desktop, so drag and drop and the clipboard work between floating windows and the screens, and it's still in the taskbar and Alt+Tab.

| Do this | To get this |
| --- | --- |
| Meta+Shift+F over a desktop window | Floats that window, or puts it back on its screen if it floats. It acts on the window under the pointer, or the active one if the pointer is over the wallpaper. Rebind it, or map it to a mouse or controller button, in Frametop Settings (Keyboard & shortcuts page, or Mouse buttons and Controllers as Float window in VR) |
| Click the float button, left of Close in a window's title bar | The same. Float in VR is also in every window's menu (Alt+F3). Apps that draw their own title bar, like Chromium and Electron apps, don't have the button: use Meta+Shift+F |
| Right-click an app in the Application Launcher (or the taskbar) and pick Launch as Standalone | Starts the app with its window floating, where that app last floated, or in front of you the first time. From a terminal: `float/ft-float launch org.kde.dolphin`, or `float/ft-float run <command>` |
| Meta+scroll over a floating window | Scales it up or down |
| Set Apps from the SteamVR dashboard to Open as Frametop floating windows (Frametop Settings, Steam & notifications), then pick an app in the dashboard's Launch a program list | The app opens in the Frametop desktop, floating, instead of as a SteamVR window. When the desktop isn't running, Frametop is paused, or all floating windows are in use, it opens as a SteamVR window as before |

### Profiles

A profile is a named setup: where the screens are, with their sizes and pins, which ones are hidden, and which apps are open and where their windows are, on a screen or floating.

| Do this | To get this |
| --- | --- |
| Save as profile… (Frametop Settings, Layout & profiles) | Saves the current setup under a name, or updates the profile you're in |
| Pick a profile under Arrangement and press Open profile | Switches to it: the screens move, open windows of its apps go to their places, and the apps that aren't open start. Nothing closes |
| Pick a profile under Start in profile, or run its entry (Frametop: NAME) from SteamVR's Launch a program list | The desktop starts in that profile, or switches to it if it's running. A profile can also go on a key combination, mouse button, or controller button in Frametop Settings |

### Remote displays

Remote displays bring another computer's monitors into Frametop. Each one is a panel with a screen's controls: move it, resize it, curve it, pin it, and save it in a profile. The mouse, the keyboard and the lasers work on it, and its sound plays on the Frame. The computer streams with Sunshine's protocol, and the Frame decodes the streams in hardware.

Each computer streams with software you set up once:

| Computer | What it streams | Streams with |
| --- | --- | --- |
| Windows PC | Its monitors, and virtual monitors at any size | Frametop's build of Vibepollo |
| Mac with Apple silicon | Its main monitor or a Retina / ultrawide virtual monitor with nothing installed, or every real monitor | Built-in macOS Screen Sharing, or Sunshine for multiple monitors: [host/macos/README.md](host/macos/README.md) |
| Linux PC (Arch, CachyOS) | Its monitors, and virtual monitors | Frametop's build of Vibepollo |

To add a computer:

1. Install Vibepollo on your PC from our fork: [Frametop/frametop-vibepollo](https://github.com/Frametop/frametop-vibepollo). For a Mac, follow [host/macos/README.md](host/macos/README.md) instead.
2. On the Frame, open Frametop Settings, pick Remote displays (or Remote displays in the Frametop menu), and choose Add computer.
3. Sign in with the computer's Web UI login, and pick its displays.

Each display has a Connected switch, a Shown switch, and its stream's resolution, frame rate and bitrate. Meta+Space finds a remote display by name and brings it to the front. While you type on a remote display, Frametop's own key combinations still work, so Meta+J clicks where you look; the Remote PC shortcuts page lists the ones the computer gets instead, as they are or as other keys (Meta+Shift+Space can open the computer's launcher while Meta+Space stays frunner's). The computer gets no other Meta combination from your keyboard, so add the ones you use there (Meta+E, or a tiling window manager's Meta+Enter). A PC with a Steam Link dongle can stream over it, which skips your router.

With Share the clipboard on a computer's card (Vibepollo on Windows or Linux), text or an image you copy on the desktop can be pasted on the computer once you click one of its displays, and what you copy there can be pasted on the desktop once you click back.

A monitor you stream switches to the stream's resolution while it streams (Windows), so pick a size the monitor has, or one with the same shape. A computer that's asleep can't be reached. [docs/reference-apps.md](docs/reference-apps.md#remote-displays) has the details.

### Pause for VR games

Frametop pauses while a VR game runs, so the game gets the headset's CPU and GPU, and comes back a few seconds after the game ends. Paused, the screens hide and the desktop nearly stops drawing, but its windows stay open. Gaze mode's eye tracking stops, and so do remote desktop and hand tracking if they run. The mouse works as a plain mouse in SteamVR.

| Do this | To get this |
| --- | --- |
| Click both thumbsticks together, twice | Pauses Frametop, or brings it back, in a game or not. You hear a short sound. The game sees the clicks too. With only one controller connected, click its thumbstick twice |
| Start a VR game | Frametop pauses, and comes back 5 seconds after the game ends. Bring it back during the game, and it stays on until that game ends |
| Map Pause/resume Frametop to a mouse button, key combination, or controller button | The same, from that button (Frametop Settings) |

The VR games page of Frametop Settings turns the automatic pause off, changes the gesture, closes the desktop instead of hiding it (more for the game, but its windows close), and turns the sound off. From a terminal: `input/ft-pause on`, `off`, or `status`.

### Flatscreen Steam games on a Frametop screen

Steam opens flatscreen games in SteamVR's theater, where Frametop can't rotate or move them. To play one as a window of the Frametop desktop instead, for a portrait (TATE) shmup or a pinball table, set its launch options in Steam (the game's Properties, General) to:

```
/home/steamos/.local/bin/ft-ondesktop %command%
```

`~/.local/bin/ft-ondesktop --launch-option` prints that line with your home folder in it. While the Frametop desktop runs, the game then opens as one of its windows: move it to a portrait screen (add one in Frametop Settings), or float it with Meta+Shift+F and roll it there. When the desktop isn't running, the game opens in the theater as before. `ft-ondesktop --check` says which one a game will get.

- Restarting the Frametop desktop ends a game running on it.
- Mouse and keyboard reach the game like any desktop app. For the controllers as a gamepad, click the game's window and press the Enter Gamepad Mode pill above it: the lasers go, and the buttons and the d-pad reach the game. Squeeze both grips to leave. A game that reads its controller through Steam Input gets the left stick as its d-pad too; what it binds to the right stick and the triggers works only in the theater (the game's View in Theater button). ft-ondesktop leaves Frametop's virtual pad visible to the game.
- Each start adds a line to `~/.local/state/frametop/ondesktop.log`.

### Gaze mode (experimental)

In gaze mode the pointer goes where you look, and the mouse or the keyboard does the last bit. The installer offers it (or run `gaze/run.sh install` later), and then our own eye tracker for it, which is more accurate than SteamVR's (or run `gaze/tracker/install.sh` later; it needs `sudo`). Gaze mode uses ours once it's installed, and SteamVR's until then. Turn it on and calibrate it on the Eye tracking page of Frametop Settings.

| Do this | To get this |
| --- | --- |
| Tap Meta+J, or Meta+K | A left or right click where you look |
| Hold Meta+J, turn your head onto what you meant, and let go | A click there. Held still for half a second, it becomes a press, and turning your head drags |
| Hold the left mouse button, move the mouse onto what you meant, and let go | A click there. The right button does the same for a right click. Held still, the left button drags |
| Double right click (or double Meta+K) while dragging a screen's bar | Pans and tilts the screen |
| Put the headset on | A quick check: look at the dot for a moment, and the pointer lines up again |

By default the mouse only corrects: while the gaze has the pointer, moving the mouse does nothing until you hold a button. Each correction before a click teaches the tracker where it was off. A correction past the learning limit (55 degrees by default, about half of what you can see) starts a quick check instead. Calibrate, on the Eye tracking page, runs a full calibration in a panel in front of you: look at each dot and click. Check headset fit shows how well the eye tracker sees your eyes. [gaze/README.md](gaze/README.md) has the details.

### Hand tracking (experimental)

Hand tracking uses the headset's own cameras, with no controllers. The installer offers it (or run `hands/run.sh install` later; it needs `sudo` once, to let its camera broker read the cameras). Installed, it runs while the Frametop desktop does, and parks while Frametop is paused for a VR game. It uses a lot of the headset's CPU.

| Do this | To get this |
| --- | --- |
| Poke a screen with your index finger | A click there |
| Pinch a screen's bar, edge, or corner, and move | Moves or resizes the screen |
| Hold a screen like a card (an edge between index and middle finger, or all fingertips) | Carries it; turn your wrist to turn it. Flick it away, or let go fast to throw it |
| Close both hands into fists near a screen | Resizes it (fists don't move screens) |
| Hold both hands on a screen and pull them apart | Stretches it |
| Hold an open hand out to a far screen, then make a fist and pull it back ("grab that") | Brings it to arm's reach |
| Turn a hand palm up toward your face and look at it | Quick Access: poke a tile with your other hand, or click it with a laser (at first Steam Menu, Hide Screens, Reset Layout…, Spin Left, Spin Right, Dock Windows). Its top shows CPU, GPU, memory, the CPU's average temperature, and the battery with how fast it charges. Its Quick Settings button opens toggles. Frametop Settings, Quick Settings changes every tile: its text, the action or custom command it runs, and whether it shows. A pinch by the palm's own hand opens the Steam menu (or your first tile, if Steam Menu isn't on the card). With hand tracking always on, this works with the desktop closed too: the card then leaves out the tiles that need the desktop and has Open Frametop |

The Hands page of Frametop Settings sets when it runs (with Frametop, always with SteamVR, or off) and switches each hand interaction on or off, live. `ft-handsctl status` shows how it's doing. [hands/README.md](hands/README.md) has the details.

### Leave the headset on a stand and reach it remotely

To keep the Frame on and connected while you're not wearing it, for SSH, remote desktop, or anything else running on it, open the Power tab in Frametop Settings:

- Turn off when unused for: how long the headset can go unused before its displays turn off (Never by default). Unused means the headset and controllers haven't moved and no mouse, keyboard, or button was used. SteamVR normally turns the displays off when its proximity sensor says the headset came off, but a stand or mount that covers the sensor makes the headset seem worn, so the displays stay on all night. This setting doesn't depend on the sensor. With Pause tracking too (on by default), the headset also goes into SteamVR's standby a few seconds later, as if you had taken it off: tracking, the cameras and rendering pause, and it uses about a third of the power. Any key, mouse or headset button wakes it, and so does the Power tab's Turn displays on. Moving it doesn't, because tracking is paused. With that switch off, only the displays turn off, and picking the headset up brings them back.
- Stay awake while plugged in: stops Steam from putting the Frame to sleep while it charges. By default Steam puts it to sleep after an hour without input, even on the charger, which ends remote sessions. Turn it on if you use Pause tracking too: a headset in standby is one Steam may put to sleep. This is Steam's own Settings → Power → When Plugged In and Idle setting, so the power button still puts the Frame to sleep, and Steam's battery setting still applies.

With only the displays off (Pause tracking too switched off, or SteamVR not going into standby), the headset keeps tracking and rendering, so it uses about as much power as in use. Leave it on a charger that keeps up with that: a USB-C PD charger, not a 5 V one.

## Known limitations

This is an early release, tested on one Steam Frame (SteamOS 0.5.11 beta build 20261125, SteamVR 2.19.5, and 0.5.9 and 0.5.10 before it; before that SteamOS 0.4.5 build 20261007, SteamVR 2.18.2, and SteamOS 0.3.0 build 20260922, SteamVR 2.17.10).

- A SteamOS or SteamVR update can break parts of it until Frametop catches up. After an update, run `cd ~/frametop && scripts/doctor.sh` in a terminal. It checks what Frametop needs from SteamOS, and says what changed since the versions you last marked as working and what to try. Once everything works, `scripts/doctor.sh --mark-good` records the versions. If something stops working, please report it.
- The first install downloads 1–2 GB for the build container and compiles everything on the headset, which takes several minutes.
- During a VR game, mapped controller buttons belong to the game, so they can't bring the screens up. The pause gesture still works: Frametop reads it without taking the thumbsticks from the game. With the automatic pause off, open the SteamVR dashboard, press Meta+Shift+H, or use a mapped mouse button instead.
- Flatscreen games aren't detected as games, so they don't pause Frametop by themselves: click both thumbsticks twice to pause it. To put one on a Frametop screen instead, see Flatscreen Steam games on a Frametop screen. If your controllers end up working the screens instead of the game, set Controllers on the screens to "Only with the SteamVR dashboard open" (Frametop Settings, Visibility & pins tab).
- Typing follows your last click. A controller click on a panel other than the screens (the dashboard, a Steam app) doesn't move typing there; click it with the mouse, or click a screen to bring typing back.
- The screens don't draw a mouse cursor of their own. The 3D mouse's dot or SteamVR's laser shows where you're pointing.
- Profiles reopen apps, not what the apps had open. Tabs, files, and folders are left to each app's own restore.
- Dragging something from one panel to another (a screen and a floating window) works, but the dragged item's icon doesn't show while the pointer is between panels.
- Gaze mode is only as good as its calibration, and that depends on how the headset sits on your face. If the pointer lands off after you adjust the headset, run Quick check or Calibrate on the Eye tracking page of Frametop Settings.
- On SteamVR's Settings page, the 3D mouse shows a laser beam and a larger hit dot, like a controller. SteamVR doesn't tell other programs where that page is (unlike Steam's pages, such as Library), so the mouse used to miss most of it: clicks went through to a desktop screen behind, and the dot disappeared. As a workaround, on that page only, the laser starts near your eye and SteamVR finds the page itself. See docs/design.md.
- Remote desktop over VNC (Remote access in Frametop Settings, or `./desktops.sh remote on`) needs Tailscale on the Frame. It shows the primary screen only. The page turns it on and off, shows the address, and shows, copies, or changes the VNC password. The password is made at random on the Frame and kept in `~/.config/frametop-remote` (only you can read it); VNC limits it to 8 characters, and the tailnet encrypts the connection. Turning it on in a desktop that started with it off takes a desktop restart. It costs almost nothing until a viewer connects; the picture then takes a few seconds to appear.
- The desktop has no blur behind panels and menus, and no window animations, so it leaves the headset's GPU to SteamVR. Turn them back on in the Frametop desktop's System Settings (Desktop Effects, and Animation speed under General Behavior); Frametop won't turn them off again.
- Displays off on a stand with Pause tracking too puts the headset in SteamVR's standby through Frametop's own SteamVR driver, measured on SteamVR 2.19.3. It hasn't been tested yet on a mount that really covers the proximity sensor. If SteamVR doesn't stay in standby there, Frametop falls back to turning only the backlight off, and the headset draws nearly its full power.

## Reporting problems

With the Frametop Installer, press Debug at the top of its window. It saves `frametop-debug-<date>.txt` in Downloads, with this report inside it and what the installer knows; send that file to `Deej__` on Discord (a direct message), or email it to dj_anuz@protonmail.com.

Or, in a terminal on the headset, run:

```
cd ~/frametop && scripts/report.sh
```

From a release, start in `~/.local/share/frametop/releases/current` instead of `~/frametop`.

This writes `frametop-report-<date>.txt` with version numbers, settings, service states, CPU, memory and heat, and the state and recent logs of every part: the desktop (Frametop's keyboard, the Steam menu, the screens), gaze, hand tracking (its models, cameras, and how often it sees each hand), and voice (its models, the microphone, and whether whisper-server transcribes). It takes up to half a minute, because it starts the gaze service for a moment to see whether the eye tracker sends. Bluetooth addresses and the headset's serial number are masked, and what you said to Frametop Voice is left out.

To report on one part only, name it: `--system`, `--desktop`, `--gaze`, `--hands` or `--voice` (several are fine, for example `scripts/report.sh --hands --voice`).

If the problem is something you can make happen, like a window that won't drag, a pinch that doesn't register, or dictation that types nothing, add `--watch`. After the report it records for 60 seconds (`--watch 120` for longer) while you make it happen in the headset, and keeps the logs from that time:

- desktop: when the Steam menu opens and closes, which laser drags what, where typing goes, and when Frametop's keyboard opens or why it doesn't
- gaze: which eye tracker the gaze service uses, and whether its samples come in
- hands: each second, how many frames hand tracking made, how often it saw each hand, and how close the fingertips came
- voice: what Frametop Voice did (the number of words, not the words) and the microphone's level each second (no sound is kept)
- system: every 5 seconds, the CPU's load, clocks and heat, and the busiest programs

If gaze or its calibration doesn't work, run the report while you wear the headset. `scripts/gaze-report.py` prints only the gaze part, with what looks wrong first. Then [open an issue](https://github.com/Frametop/frametop/issues), describe what you did, what you expected, and what happened, and attach the file. Quick questions can go to [Discord](https://discord.gg/W3X9f7z3Bc) instead.

## Update

Run the same command again. It updates `~/frametop` to the latest of the version you have (or switches, if you pick the other one) and installs it:

```
curl -fsSL https://frametop.github.io/frametop/get.sh | bash
```

Or by hand: `cd ~/frametop && git pull && ./install.sh`. Launch a program → Frametop → Update Frametop opens Konsole and runs the same command for you (with `--release` for a release).

If an install or update stops part-way (an error, Ctrl-C, a closed terminal, the headset powering off), run the same command again: it finishes it. Until then some services may run from the new version and some from the old one; `install.sh` says so when it stops early.

## Uninstall

The Frametop Installer can do it without a terminal: its first page has an Uninstall Frametop button, which asks what to keep, runs the steps below, offers to restart the headset, and finishes after the restart when you open it again ([how it works](installer/README.md#uninstall)). Or, in a terminal on the headset, run:

```
curl -fsSL https://frametop.github.io/frametop/uninstall.sh | bash
```

It works in two steps, so it never takes away the keyboard, mouse, or desktop you're using while it runs:

1. It stops Frametop from starting. Launch a program → Desktop opens the stock desktop again, and the Native Desktop entry, Frametop's services, its SteamVR driver, and its menu entries are removed, along with the system files of our eye tracker and the Bluetooth fixes and the file capabilities of hand tracking's camera broker (those need your `sudo` password). If 60 fps hand tracking was on, the tracking cameras go back to SteamVR's own mode, so the controllers track again. Everything running now keeps running until you restart the headset, and it offers to restart it for you.
2. After the restart, run the same command again. It deletes the code in `~/frametop` (or the releases, with their containers and images), and asks whether to delete your settings (the stereo wallpaper too), any eye or hand recordings, voice dictation's speech models, the avatar and hand models you imported, and the build container (1–2 GB) too. Once no other container needs it, it also offers to remove distrobox, which the install put in `~/.local/bin`.

To see what it would do without changing anything, add `-s -- --dry-run` after `bash`. `--yes` asks nothing and takes each question's default (`--delete KEY` and `--keep KEY` change one), which is what the Frametop Installer uses. If the code isn't in `~/frametop`, add `-s -- --dir <folder>`. From the repo, the same script is `./uninstall.sh`.

Don't delete `~/frametop` by hand before you uninstall and restart: the desktop and the input relay run from it, and without it Launch a program → Desktop no longer opens anything. If you've already deleted it, the command above still works, since it doesn't need the repo.

Unless you ask for them to go, your settings stay: `~/.config/frametop.conf`, `frametop-input.json` (button maps and key combinations), `frametop-layout.json` (the layout and profiles), `frametop-float.json`, and `frametop-remote/` in `~/.config`, the gaze calibration and where the screens were last arranged from in `~/.local/state/frametop`, and the desktop's own Plasma setup in `~/.config/frametop`. A later install picks them up again.

The Frametop Installer app stays, so you can install Frametop again. To remove it and its files too, run `flatpak uninstall --delete-data io.github.frametop.Installer`.

## How it works

A Plasma session runs nested inside ft-screens (`screens/`), a small Wayland compositor. KWin opens one window per screen, ft-screens sets each window's size, and each frame goes to SteamVR as an overlay without being copied. An input relay (`input/`) keeps Bluetooth mice working in SteamVR and feeds the mouse to the 3D pointer, which drives a virtual SteamVR controller (`pointer/`). A power service (`power/`) turns the displays off while the headset isn't used. [docs/reference.md](docs/reference.md) covers each piece, and [docs/design.md](docs/design.md) explains the design and what we learned about SteamVR on the Frame. [docs/hazards.md](docs/hazards.md) lists known ways the input handling can go wrong.

| Folder | What it is |
| --- | --- |
| `get.sh` | The one-line installer: picks stable or experimental, clones or updates the repo, and runs `install.sh`; or installs a built release (`--release`). |
| `install.sh` | The one-step installer. Safe to re-run. |
| `uninstall.sh` | The uninstaller: run it, restart the headset, and run it again. It doesn't need the rest of the repo. |
| `desktops.sh` | Start, stop, and configure the desktop, and install the input relay. |
| `screens/` | ft-screens, the compositor (wlroots and OpenVR). |
| `session/` | The desktop session script and its config example. |
| `layout/` | ft-layout: where the screens float, and their sizes. |
| `float/` | Floating windows: ft-floatd and the KWin script that float a desktop window in VR. |
| `decoration/` | The desktop's window decoration: Breeze's look plus the float button. |
| `input/` | The input relay (Bluetooth mice and keyboards, button maps). |
| `keyboard/` | Frametop's keyboard: Full Keyboard for Steam Frame by TaiKeid (its newest release, hosted by `keyboard/host/ft-kbhost`), on the desktop's screens, remote displays, and in place of Steam's own keyboard in Steam's menus and games. See [keyboard/FRAMETOP.md](keyboard/FRAMETOP.md). |
| `pointer/` | The 3D mouse: SteamVR driver, helper service, and a probe tool. |
| `power/` | ft-powerd: turns the displays off while the headset isn't used. |
| `voice/` | Frametop Voice: dictation and wake words, recognised on the headset; the input relay types the text. See [voice/README.md](voice/README.md). |
| `gaze/` | Gaze mode (experimental): the gaze service, its calibration panel, our own eye tracker, and the gaze probe. See [gaze/README.md](gaze/README.md). |
| `hands/` | Hand tracking (experimental): the camera broker and the tracker. See [hands/README.md](hands/README.md). |
| `settings/` | Frametop Settings, the one settings app (Kirigami, Python): the window, the sidebar and search. |
| `display-settings/`, `input-settings/` | Frametop Settings' screen and input pages and their backends. |
| `menu/` | The Frametop menu: one Launch a program entry for Frametop's apps and commands, and Update Frametop. |
| `remote/` | Remote desktop over VNC, and Frametop Settings' Remote access page that turns it on and off. |
| `remote-displays/` | Frametop Settings' Remote displays page, which adds other computers' monitors as screens. |
| `stream/` | ft-stream (Moonlight) and ft-appless (macOS High Performance Screen Sharing), one per remote display: receives and decodes its stream for ft-screens. |
| `host/` | The host kits for remote displays: Windows, macOS and Linux. `host/vibepollo-pin.json` pins the release of Frametop's Vibepollo build that the Windows and Linux kits install; `scripts/pin-vibepollo.py pin` moves it to the fork's latest release and writes it into the kits and their READMEs. |
| `setup/` | The build container and the Bluetooth fixes. See [setup/README.md](setup/README.md). |
| `commands/` | Frametop commands: your own shell commands, saved under a name and run in the background (`ft-cmd`). |
| `frunner/` | frunner, the search for apps, remote displays and your commands (Meta+Space). See [docs/frunner.md](docs/frunner.md). |
| `tour/` | Frametop Tour, the walk through what Frametop does, and the recenter help. |
| `steam/` | ft-steam: Steam's menu and checks, through Steam's own UI. ft-ondesktop: Steam games on the Frametop desktop instead of the theater. |
| `models/` | The hand and eye model versions you pick from, and their catalog. See [models/README.md](models/README.md). |
| `recorder/` | What the hand and eye recorders share: encryption, uploads, the bounty board, privacy checks. |
| `conf/` | The shared readers and writers of Frametop's config and stored files (`ft_conf`, `ft_store`) and its socket helpers. See [docs/config.md](docs/config.md). |
| `pack/` | The OCI image and the release zip (see Packaging below). |
| `framedrop/` | Installing a release with FrameDrop (proof of concept). See [framedrop/README.md](framedrop/README.md). |
| `testbench/` | Frame Testbench, the development tool that fakes the headset, controllers and gaze for tests. See [testbench/README.md](testbench/README.md). |
| `docs/` | The reference, the design notes, and the charts of how the parts fit (`docs/charts`). |
| `scripts/` | Helpers the installers use. They run commands locally on the Frame, or over SSH from a PC. |

## Packaging

`pack/` builds Frametop as an OCI image: the toolchain, the native binaries, and the locked Python environment (via [uv](https://docs.astral.sh/uv/)), built and tested by GitHub Actions. Releases ship it: `Frametop.zip` holds the image, and `get.sh --release` or FrameDrop installs it without building anything on the headset. For development, `./ft dev build` builds the image and `./ft dev test` runs the tests inside it. [pack/design.md](pack/design.md) explains why an image and what is still open, and [pack/README.md](pack/README.md) documents the image itself.

## Developing from a PC

The scripts also work from a Linux or WSL PC over SSH, which is easier for editing code. On the Frame they use the local checkout; on a PC they sync the repo to `~/dev/frametop` on the Frame and run there.

1. On the Frame, turn on developer mode, set a password with `passwd`, and enable SSH with `sudo systemctl enable --now sshd`. Add your public key to `~/.ssh/authorized_keys`. [deck-tailscale](https://github.com/tailscale-dev/deck-tailscale) lets you reach it from anywhere.
2. On the PC, add the Frame to `~/.ssh/config` as host `frame`, or set `FRAME_HOST`:

   ```
   Host frame
       HostName <the Frame's address>
       User steamos
       IdentityFile ~/.ssh/<your-key>
   ```

3. The Bluetooth fixes need `sudo` on the Frame. The installer asks for the password in your terminal (over `ssh -t`). To skip the question, or to install with no terminal, put it in `.env` at the repo root instead. It's gitignored and never synced:

   ```
   steamos_root_pwd="<password>"
   ```

Then run `./install.sh` from the PC. If SteamVR isn't running on the Frame, the services that need it start with it later. Daily use:

```
scripts/doctor.sh                  # is the Frame reachable and ready?
scripts/doctor.sh --mark-good      # and record the versions Frametop works with
scripts/sync.sh                    # copy the repo to ~/dev/frametop on the Frame
scripts/frame.sh '<cmd>'           # run in the dev container, in the Frame's copy
scripts/frame.sh -C <dir> '<cmd>'  # same, in a folder of the repo
scripts/frame.sh --host '<cmd>'    # run on the SteamOS host
```

The sync only goes one way. It makes the Frame's copy match your checkout, deleting files there that you've removed, and skips `.git`, `build/`, `.env`, and anything gitignored. Edit on the PC only, since the next sync overwrites changes made in `~/dev/frametop` on the Frame.

Programs built in the `dev` container link against its glibc, which is newer than the host's, so they run inside the container. The SteamVR driver and the testbench are the exceptions and are built to run on the host (see `pointer/driver/build.sh`). [AGENTS.md](AGENTS.md) has the working rules, including what not to restart while someone is using the headset.

[testbench/](testbench/README.md) fakes the headset's pose and worn state, adds synthetic controllers, and takes SteamVR screenshots, through a CLI and an MCP server, so a change can be tried without wearing the headset. It's a development tool and never ships with Frametop.

## License

MIT. See [LICENSE](LICENSE). `testbench/` is MIT too, copyright Donn Green: see [testbench/LICENSE](testbench/LICENSE).

Anchoring panels to the SteamVR dashboard started from Yoshey's [dashboard-anchor branch](https://github.com/Yoshey/frametop-dashboardanchor/tree/dashboard-anchor); their commit is in the history under their name.

Frametop's keyboard is [Full Keyboard for Steam Frame](https://github.com/TaiKeid/steam-frame-full-keyboard) by TaiKeid and contributors (MIT, Copyright (c) 2026 TaiKeid and contributors). Each build downloads its newest release, unmodified, and Frametop hosts it (`keyboard/host/`); [keyboard/FRAMETOP.md](keyboard/FRAMETOP.md) explains how. The release carries its own licence and its third-party parts' licences.

The rendered hands' 3D models in `screens/assets/hands` (see its [README](screens/assets/hands/README.md); each folder has its licence) are from:

- the W3C Immersive Web Working Group's WebXR Input Profiles, `generic-hand` (MIT, Copyright (c) 2019 Amazon), the default;
- Babylon.js's hand meshes by Patrick Ryan, https://github.com/BabylonJS/Assets (CC BY 4.0, https://creativecommons.org/licenses/by/4.0/), unchanged;
- the Mixed Reality Toolkit: MRTK3's OpenXR hand (BSD-3-Clause, Copyright (c) 2025, Mixed Reality Toolkit Contributors) and MRTK2's rigged hand (MIT, Copyright (c) Microsoft Corporation), converted to glTF;
- Godot XR Tools' hands by DigitalN8m4r3 (Miodrag Sejic), CC0 1.0.
