# Frunner

Frunner is Frametop's search for apps, profiles, remote displays and Frametop's own actions, like Spotlight on a Mac. Press Meta+Space and a glass search pill opens straight ahead of where your head points. Type part of an app's name, or a remote display's `{host} - {display}`, and pick from what it finds:

- **An app that's already running:** its most recent window comes to you. The lazy susan spins the panel it's on, a screen or its own floating window, to straight ahead, and typing goes to it.
- **An app that isn't running:** it starts as a floating window, where that app last floated or in front of you.
- **A profile:** it opens like Open profile in Frametop Settings (`ft-layout open NAME`): its screens, remote displays and apps, as saved. The quick reset only recenters, so this is how a profile comes back whole.
- **A remote display:** frunner connects it if needed, then spins it to the front.
- **A PC's app or window:** a computer whose card on the Remote Displays page has "Show its apps and windows in the launcher" on (or `ft-layout remote host NAME windows=PORT`, [remote displays](remote-displays.md)), Linux with Hyprland or Windows, lists its desktop apps and open windows, as "App on NAME" and "Window on NAME" (", locked" while its screen is locked: its panels stay black). An app starts on the PC as a panel of its own (`ft-layout window launch`); a window leaves the PC's monitor for one (`window open`), or, already a panel, is spun to. Each open asks every such PC in the background (`ft-layout window catalog`, about 0.25 s), and shows the last answer until the new one comes, so a PC that's off never slows typing. Window panels aren't listed again among the remote displays.
- **One of your commands** ([commands.md](commands.md)): it runs in the background, and the pill says so.
- **One of Frametop's own actions:** the input relay does it, as a button bound to it would. See [The OS menu](#the-os-menu).

Use Tab, Shift+Tab, or the arrow keys to move through the results, and Enter or a click to open one. Shift+Enter or a right click opens the item's menu:

- **For an app:** its own launch options, such as a browser's New Private Window, plus Open new window (even when one is open), Open docked on this screen, and each of its open windows.
- **For a profile:** Open profile.
- **For a remote display:** Go to (connecting it first if needed) and Disconnect.
- **For a PC's window:** Open as a panel, or Go to its panel and Back to the PC (the panel goes, the window goes back where it was).
- **For a command:** Run, and Stop (every copy still running).
- **For one of Frametop's actions:** Do it.

Esc goes back from a menu and closes the search. Meta+Space again, or a click anywhere else, closes it too.

Frunner works while the Frametop desktop is running and Frametop isn't paused for a VR game. It's the `frunner` action in Frametop Settings, so a mouse button, a controller button, or another key combination can open it too. The palm menu's Open Frunner tile opens it too. Opened from anything but a keyboard, it opens Frametop's keyboard by the Keyboard setting, as for any text field, and that keyboard stays open for what you launch. An app you launch gets the typing without a click on its window first.

## HelioGlass Launcher

Pair each computer first ([helioglass.md](helioglass.md)).

Press Meta+Space and search for **Launcher** or a paired host. Select **Connect to**
and the host name. An idle host opens its catalog. If another client is using the
host, **Cancel** keeps it connected. **Switch client** hands the session to this
Frame. A prompt expires after 30 seconds.

Search for a monitor, app or window by name. **Enter** opens a streamed
desktop on a HelioGlass display of its own, or goes to the one it has. Apps and windows open in the front
workspace on the HelioGlass display you face. If that workspace contains
a whole desktop, HelioGlass adds a workspace for the app.

A streamed desktop stays on the first workspace of its display and can't be
moved. The panel has the desktop's shape, with the HelioGlass bar on top, so
dragging an edge or corner only makes it bigger or smaller. **+** adds
workspaces for apps beside it. A second desktop always gets another display.

For an app or window, **Shift+Return** or **right-click** offers a new display, a fresh workspace
on a named display, or a compatible existing workspace. The display name appears under each workspace
choice. The same choices on a matching local app start the host's copy.
Use **+** on the panel to add a workspace. Search for **New HelioGlass
display** to open a blank panel. To release a host, right-click its
**Launcher** row and select **Disconnect**.

When a computer disconnects or drops out, its tiles stay where they are.
Connect to it again and each one takes its window back, or has it opened
again if the computer restarted.

A saved tile marked **Offline** has no live app behind it. Press Meta+Space,
choose **Connect to** and the host name, then select the app or window.
The **×** on an offline tile removes its saved place on the Frame.
To close a live window, select **Arrange** and press **×**. The host can
still ask you to save changes. Choose **Done** to interact with that prompt.
On a streamed desktop, **×** stops showing it on the Frame.

Right-click a workspace's name for its menu, to rename the workspace or
close it. Closing a workspace leaves its app windows open on their
computers. Search FRunner for a window's title to bring it back. Closing a display's only
workspace closes the display. The **×** at the right end of a display's top
bar, beside **Mic off**, closes the display with all its workspaces; their
windows stay open on their computers, and a streamed monitor goes back to
FRunner.

A display closes when its last tile across all workspaces is gone. Saved
offline tiles count. **New HelioGlass display** keeps a blank display open
for you to fill during this session. Empty panels stay closed on restart.

### Arranging tiles

Click **?** between **Arrange** and **Shelf** to see the active profile's
keybindings, plus shortcuts for sharing, naming workspaces and launching
apps. On short panels, use the arrows to turn pages. Press **Esc** or
click outside the tooltip to close it and resume typing.

Point near the top center of a tile to reveal its three-dot grip. Drag it
to the middle of another tile to swap, to an edge to dock, or onto a
workspace name to move it there. Drag a divider to resize a split.
Tap the grip or select **Arrange** to drag anywhere on the tile.
Each computer has its own outline color. The selected tile gets a thicker,
brighter outline. When there is room, the workspace bar shows the selected
computer's name and matching dot. Arrange shows the computer name on each
tile, including on displays that mix apps from several computers.

Use these default keys while arranging.

| Key | Action |
| --- | --- |
| F8 | Toggle Arrange on the focused HelioGlass display |
| Arrow keys | Select a neighboring tile |
| Shift + arrow | Swap with that neighbor |
| H | Place all tiles in the current workspace side by side |
| V | Stack all tiles in the current workspace vertically |
| Space | Flip only the split around the selected tile |
| Esc | Finish arranging |

**Done** also exits Arrange. While arranging, tile input stays local.
Outside Arrange, arrows and Space go to the focused app.

### HelioGlass Settings

Press Meta+Space and search for **HelioGlass Settings**. Its **Computers**
tab lists the paired computers, forgets one, and pairs a new one by the
six-digit code it shows ([HelioGlass](helioglass.md#2-pair-it)). The
**Profiles** tab lets you choose the pixel dimensions for future displays, and rename
displays and workspaces. A streamed desktop's display takes the desktop's
size instead. Names start at **Display 1** and **Workspace 1**.

Under **Tile Controls**, choose when the grip appears. It can show near
the pointer, always, or only in Arrange mode. Pick a function key to toggle
Arrange, arrows, WASD or HJKL to select tiles, and Shift, Ctrl or Alt to
swap. **Horizontal / vertical** lets you choose H/V, X/Y or 1/2. With
HJKL navigation, H moves left, so the default pair becomes X/Y.
Choose Space, Enter or Tab to flip a split. Escape always exits.

Choose **New profile**, enter a name and select **Create and apply**.
To switch back, select a saved profile and choose **Save and apply**. Names
follow display numbers and workspace order. Switching leaves running apps, panel
sizes and host connections alone. Use **Reload** after adding a display or
workspace while the settings window is open.

Drag an edge of a HelioGlass panel to change width or height, or a corner to
change both. Release to redraw the apps at that size. Each display remembers
its dimensions. If a panel keeps its shape, turn off **Resolution Lock** in
the grab bar menu. **Lock Size** disables the handles entirely.

With a HelioGlass app focused, ordinary typing goes to that app. Meta+Space
opens FRunner and the tiling shortcuts move the panel on the dashboard.
Click inside a whole host desktop to use your Remote PC shortcuts there.

The player reads `~/.local/share/hg-frame/hosts.json`, an object keyed by host
name. Each entry has an `address` (IP and UDP port) and a `key` (the host's
public key). The existing private Frame identity stays in that same directory
as `frame.key`. Pairing data stays outside the release. Only the selected
computer receives a connection request. Clipboard access depends on that host's
sharing settings.

### The primary profile

Open the displays, apps and desktops you want to start with. In HelioGlass
Settings, turn on **Primary profile** and select **Save and apply**. The
profile keeps that layout. To change it later, select **Save what's open now**.

The first time HelioGlass starts after the Frame reboots, it opens the primary
profile's layout and connects to the computers in it. A computer that is off
leaves its tiles marked **Offline** until you connect. HelioGlass starts when
you first use it in FRunner: search for **Start HelioGlass**, or connect to a
computer.

If only the Frametop desktop restarts, HelioGlass goes back to what was open
instead, and you connect to the computers yourself. Without a primary profile
it does the same after a reboot.

## The key list

The `keys_list` action (`Meta+/` by default) opens frunner as a list of every key combination the input relay has bound (`frunner/keylist.py`). Each row leads with what the combination does, with its keys in the smaller line under it. Typing filters it. Enter on a dashboard tiling key or one of the OS menu's actions does it; on any other it says which keys to press. The first item, Rebind keys, opens Frametop Settings' Keyboard page.

## The OS menu

The `os_menu` action opens frunner as an OS menu: before you type, it lists Frametop's own actions instead of nothing. Pick one with Tab, the arrow keys, the lasers or the 3D mouse, and Enter or a click does it. Typing searches everything as usual, and an empty query lists the actions again. `os_menu` has no default. Bind it to a controller button, a mouse button or a key combination in Frametop Settings. Frametop's keyboard opens with it as with `frunner`.

The actions, in the menu's order (`MENU_ACTIONS` in `conf/ft_input_actions.py`):

| Row | Action |
|---|---|
| Steam menu | `steam_menu`: open Steam's menu, or close the dashboard |
| Hide or show the screens | `screens_toggle` |
| Spin to the next panel, Spin to the previous panel | `spin_next`, `spin_prev` |
| Put every floating window back | `dock_all` |
| Hand tracking on or off | `hands_toggle` |
| Laser height limit on or off | `laser_floor_toggle` |
| Pause for a VR game | `pause_toggle` |
| Let go of every key | `release_keys` |

Each one is an action that works without pointer mode. Frunner closes first, then sends `action NAME` to the input relay's control socket (`@frametop_relay`). The relay runs only the names in `MENU_ACTIONS`, and only from the same user, so the socket can't be used to run `run:`, `command:` or `keys:` actions. When the relay refuses one (paused, say), the pill shows why.

## Not built

- Searching open windows by title (decision 4).
- In the OS menu: a passthrough switch (Frametop has no passthrough action; double-pressing the Steam button toggles it), a radial layout, and a "hold both mouse buttons" trigger (decision 14).
- Moving the caret within the query. Typing and Backspace work at the end only.
- A setting for its distance and size (`--distance` and `--width` on ft-spotpanel; 0.75 m and 0.42 m, `frunner/reserve.h`).

## Decisions

These were settled with the user on 2026-10-10. The numbers may be cited in the code, so they stay as they are.

| # | Question | Decision |
|---|---|---|
| 1 | The look | A rounded glass pill with a results card under it. The glass is faux, because SteamVR's overlays have alpha but no backdrop blur: a translucent dark tint, a soft sheen from the top, a bright rim fading down the edges, and a shadow outside. Real blur would mean reading the panels back every frame on the Frame's GPU |
| 2 | Where it opens | Fixed in the room, centred where the head points (not the eye gaze), at 0.75 m, upright, tilted no more than 60° up or down. The card hangs below the pill, so the pill stays put as results change. That spot is reserved (2026-10-17): the lazy susan's front slot stays at least 0.15 m behind it, and the search draws over any panel nearer than it |
| 3 | An app with several windows | One row per app. Enter goes to its most recently active window, and Shift+Enter or a right click lists the others with the menu items |
| 4 | What it searches | Apps and remote displays only. Hidden remote displays are left out, and disconnected ones show with Connect |
| 5 | Disconnected remote displays | Enter connects the display (`ft-layout remote connect`), waits for its panel, then spins to it |
| 6 | When it works | Only while Frametop is running and active: the session starts it, and the input relay doesn't run the action while Frametop is paused. A pause while it's open closes it |
| 7 | Without a keyboard | `frunner` is an action like the others, so it can be bound to a mouse button or a controller button. Opened that way, Frametop's keyboard opens too, by its setting, and stays for what you launch |
| 8 | The menu | The app's desktop actions, Open new window (the app's own new-window action when it has one, else a plain launch), Open docked on this screen (the screen nearest straight ahead), and its windows |
| 9 | An app that isn't running | It floats, where ft-floatd puts any launched app (where it last floated, or in front of you) |
| 10 | A window on a pinned panel | Pinned panels don't spin. Typing goes to it where it is (`front N`), and a short note says where it is ("on your left wrist") |
| 11 | Shortcut | Meta+Space by default. Plasma's KRunner has Alt+Space, and nothing in Frametop used Meta+Space |
| 12 | Branch | `spotwatch` (its first name; renamed frunner 2026-10-20), off `experimental`, merged into `experimental` |
| 13 | Profiles (2026-10-26) | Found by their launchers (`X-Frametop-Profile=true`, written by ft-layout), and opened with `ft-layout open NAME` rather than as an app through ft-floatd. They came with PR #67, which made the quick reset only recenter |
| 14 | Frametop's actions and the OS menu (2026-11-07, DEE-172) | Frametop's own actions are in the search, and the `os_menu` action opens frunner with them listed, rather than a new radial panel. That's a small change, and it reuses frunner's keys, lasers and 3D mouse |

## How it works

Frunner has three parts, and needs changes in ft-screens, ft-floatd and the input relay:

- **`frunner/ft-frunner`** (`ft_frunner.py`) runs inside the desktop's Plasma session, started from its autostart like ft-floatd, so it's up exactly while the desktop is. It keeps the app index (Gio's, so it sees what the desktop's menus see), the remote displays from the layout, the usage counts, and the search state. It decides what each key and click does. Its log is `/tmp/frametop-frunner.log`.
- **`frunner/ft-spotpanel.cpp`** is the pill: a SteamVR overlay drawn on the CPU, like ft-gazepanel, built by `screens/build.sh` and run by ft-frunner in the container. It holds no state beyond the picture. ft-frunner sends it the whole state each time, and it sends back hovers, clicks, right clicks, scrolls, and clicks beside the card. Its clear area catches those clicks.
- **`frunner/spotsearch.py`** ranks the results with plain Python, so its test runs anywhere. Name matches come first, from the strongest kind of match to the weakest: the name's start, a word's start, initials, anywhere in the name, then letters in order. Generic names, keywords, and program names count for less and never match fuzzily. Every word of the query must match. Use counts and use in the last day raise an item, and so does an app that's running.

The search has to take the typing from wherever it went, Steam included. While it's open, ft-screens sends every key to `@ft_frunner` instead of KWin or a remote display's stream, from keyboards and Frametop's keyboard alike, and tells the input relay that typing goes to the desktop, so the relay grabs the keyboards. ft-frunner holds this with `frunner on`, renewed every second. ft-screens lets it lapse after 3 seconds, so a crashed ft-frunner can't keep the keys. A click on any other panel, or a pause, ends it, and ft-screens says `dismiss` so the pill closes.

ft-frunner turns key codes into text on the desktop's keyboard layout (Plasma's `kxkbrc`) through libxkbcommon, and falls back to a US layout without it. The input relay sends no key repeats, so ft-frunner repeats a held Backspace or arrow key itself.

Bringing a window to the front takes three commands:

1. ft-floatd's `activate ID` makes the window KWin's active window, unminimized.
2. ft-screens' `spin to N` brings panel N to the front slot at reading distance (or, with `SCREEN_SPIN_BRING=0`, turns the ring of panels the short way so it ends straight ahead). Screens are 1 to S, floating windows come after them, and remote displays start at 101.
3. When the spin settles, ft-screens gives that panel the typing, as any spin does. When the panel can't spin (pinned, or a floating window that's minimized), `front N` gives it the typing where it is.

ft-floatd's `spotlist` lists every app window with its desktop file name, title, panel, and when it was last active. The KWin script keeps that timestamp.

Launching uses ft-floatd's `launch APP.desktop`, which now takes `action=ACTION` (one of the desktop file's actions) and `screen=N` (open docked on screen N; the KWin script's `to-output`). Without ft-floatd (`FLOAT_SLOTS=0`), frunner launches through Gio itself, and nothing counts as running.

Apps' icons come from the desktop's icon theme (`kdeglobals`, then breeze and hicolor). GdkPixbuf rasterizes them to 64x64 RGBA files in `~/.cache/frametop/frunner` for the panel, one at a time in idle moments after the desktop starts. Use counts are kept in `~/.config/frametop-frunner.json`.

```
frunner/test/frunner-test.py    # the ranking, then ft-frunner against a fake ft-screens and ft-floatd (offline)
frunner/tools/render.py OUT.png    # what the panel draws, without a headset (ft-spotpanel --render)
```

## Risks

- **Stray key releases.** A key pressed before the search opened is released to wherever it went, so nothing stays held. A key pressed in the search and released after it closes (the Enter that opened something) reaches the window that now has the typing as a release without a press. Apps ignore those.
- **Laser input.** While the pill shows, it makes SteamVR's lasers active (`MakeOverlaysInteractiveIfVisible`), as Frametop's keyboard does. The search is short-lived, but during that time a game loses its controllers.
- **Matching windows to apps.** Matching uses KWin's desktop file name, then the window class. An app whose windows report neither, such as some X11 apps under Flatpak, doesn't show as running, and Enter starts it again.
