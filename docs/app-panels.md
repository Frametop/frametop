# App panels: standalone apps that show their own panels (design, 2026-12-19)

Status: the socket, `panel`, the ring, the input words, `away`, resizing and shortcut routing are built in ft-screens (`screens/apppanels.c`, `screens/remote.c`). `open`, `close`, drag and drop, ft-layout's profiles and Frametop Settings' listing are not yet.

An app panel is a Frametop panel whose picture comes from a separate program that runs on its own, not from KWin and not from a child that ft-screens starts. The program draws its panel, and Frametop does everything else a panel gets: placement, the bar and its menu, pinning, tiling to the dashboard, curve, lasers, hands, gaze, attention, profiles and Reset Layout.

The first program to use it is a standalone streamer that shows windows from other computers. It keeps its own workspaces and tiles inside each of its displays, and each of its displays is one Frametop panel. The remote displays that Vibepollo and Sunshine stream ([remote-displays.md](remote-displays.md)) are not affected, and they stay (user decision, 2026-12-19: both stay for good, with overlapping features).

## Decisions

| Decision | Choice |
| --- | --- |
| Who draws the panel | The app. It hands Frametop finished RGBA pictures, three buffers it reuses, as a remote display's child does |
| How it connects | It connects to ft-screens' panel socket. ft-screens does not start it. A panel lasts as long as its connection |
| One connection per panel | Each panel is its own connection, so the words below are the ones remote screens already use (`screens/remote.c`, `together/ft-peerpanel.cpp`), with no panel number in them |
| Licences | The interface is Frametop's and MIT. An app that uses it can have its own licence. Local releases bundle HelioGlass as a separate executable |
| Vibepollo and Sunshine | Unchanged and kept |

## Why not one more child type

ft-screens already runs three kinds of child for remote screens: ft-stream, ft-appless and ft-peerpanel. Each one is started for one panel and ends with it. A standalone app is different in three ways:

- It shows several panels from one process, sharing one network connection per computer and one set of decoders.
- It has state of its own (paired computers, workspaces, what each tile shows) that outlives any one panel.
- It runs when the Frametop desktop doesn't, and it should work with `desktops.sh streams` too.

So the app connects to Frametop, rather than Frametop starting it. Inside ft-screens an app panel is a remote screen with no process: the same slot in `g_remotes`, the same ring of three imported buffers, the same input path. Only how it begins and ends differs.

## The socket

ft-screens listens on the abstract socket `@ft_panels` (`SOCK_SEQPACKET`). It takes a connection only from its own user (`SO_PEERCRED`). The first message names the panel:

```
panel <app> <key> <W>x<H> <metres> [label]
```

- `app`: the program's own id, such as `helioglass`. Letters, digits, `.`, `_` and `-`.
- `key`: the panel's id within the app, kept by the app, such as `display-2`. Frametop remembers a panel's place, size, pin and hidden state under `app/key`, for this run and in profiles.
- `W`x`H`: the picture's size in pixels. `metres`: its width in the room, until the layout says otherwise.

ft-screens answers `ok <N>` with the screen number the panel got (117 to 132: 101 to 116 are the remote displays' and a room's), or `no <why>`. From then on both sides speak the words a remote screen's child speaks: `remotes` lists the panel with the remote screens, and `remote N start` and `stop` refuse it: only its own program ends it. A layout or a profile knows remote displays by number, and none of theirs is ever an app panel's.

| From the app | Meaning |
| --- | --- |
| `resize free` | Opt into independent width and height. With Resolution Lock off, dragging an edge changes one axis and a corner changes both. On release, ft-screens sends `size W H` (320–4096 wide, 240–4096 high). The app reflows its contents and sends new buffers. The old picture stretches until the first frame at that size |
| `resize locked` | Back to the start: dragging an edge or corner makes the panel bigger or smaller in the shape its picture has, and no `size` is sent. The app can still change its picture's size with new `buffers`; the panel keeps its width. HelioGlass says it while a display shows a whole monitor |
| `shortcuts local` or `shortcuts desktop` | Keep Frametop bindings and tiling keys local, or allow the user's Remote PC shortcuts for a focused whole desktop. Ordinary typing still goes to the panel. Applies only to this connection |
| `buffers W H FORMAT MODIFIER OFFSET STRIDE` with three dmabuf fds | Its ring, after each change of size |
| `frame I` | Buffer I holds a new picture |
| `state connecting\|live\|lost ...` | Shown in the panel's info and, its first word (letters, digits, `_` and `-`), in `remotes` |

| From ft-screens | Meaning |
| --- | --- |
| `modifiers M ...` | What SteamVR imports, sent right after `ok <N>` |
| `release I` | Buffer I is off the panel. |
| `attention focused\|view\|hidden` | How much of the panel the wearer sees, when that changes. It goes on during `away`, and `away off` doesn't repeat it: an app keeps the two apart, and streams a panel that is seen while it isn't away |
| `move X Y`, `button B 0\|1`, `scroll DX DY`, `key CODE 0\|1`, `focus`, `blur`, `leave`, `pad ...` | Input in the panel's pixels, as a remote screen gets it |

A program that reads nothing for a while loses what doesn't fit in its socket. `release`, `attention`, `away` and a button or key coming up are said again until they are taken, so once it reads it has its buffers back, knows where things stand and holds nothing down.

New words, which remote screens don't have:

| Word | Direction | Meaning |
| --- | --- | --- |
| `away on [game]\|off` | from ft-screens | The headset came off, or Frametop paused for a VR game. The app should stop its streams, as `ft-layout remote away` does for remote displays |
| `drop X Y URI...` | from ft-screens | Files dragged from the desktop or a floating window were let go at X Y (below) |
| `drag URI...` | from the app | The app holds files the wearer is dragging out of the panel (below) |
| `open <key> <W>x<H> <metres> [label]` | from the app | The app wants another panel. ft-screens answers `ok` and the app makes a new connection for it with `panel` |
| `close` | from the app | The panel goes. Closing the connection does the same |

`modifiers`, `attention`, the input words and `release` are what [ft-peerpanel.cpp](../together/ft-peerpanel.cpp) already speaks, so an app panel's code in ft-screens can share theirs.

## Drag and drop

Files dragged between the Frametop desktop and an app's panel, both ways. The app does what happens past the panel, such as sending the files to another computer and dropping them into a window there.

KWin runs the drag protocols, and an app panel is not a KWin window, so neither side of a drag can reach it directly. The catcher doesn't help either: it is a SteamVR overlay that catches a release in a gap, not a Wayland drop target ([floating-windows.md](floating-windows.md#drag-and-drop-between-panels)). The bridge is a new small Wayland client in the desktop session, `ft-dropd`, with one invisible window on a spare output.

- **Into an app panel.** While a drag that started in KWin (a screen or a floating window) has its laser on an app panel, ft-screens puts KWin's pointer on ft-dropd's window instead of clearing it. KWin's drag enters that window, and ft-dropd accepts `text/uri-list`. When it's let go there, ft-dropd reads the URIs and ft-screens sends the panel `drop X Y URI...` in the panel's pixels. The files stay where they are; the app reads them.
- **Out of an app panel.** The app says `drag URI...` while the wearer holds a button down on it, with files it has saved under `$XDG_RUNTIME_DIR`. When the laser leaves the panel with the button still held, ft-screens puts KWin's pointer on ft-dropd's window and presses there, so ft-dropd has the press a Wayland drag needs and starts one with those URIs. From then on the drag is KWin's, and a window under the laser takes the drop as from any desktop app.
- **Between two of the app's panels.** ft-screens already hit-tests the laser against a host's other remote screens while a button is held. App panels get the same: moves of a held button go to the panel under the laser, and the release goes back to the panel the press began on. The app sees one drag.

Without the desktop (`desktops.sh streams`) there is no KWin, so only drags between the app's own panels work.

## What else changes in Frametop

- **ft-layout.** `ft-layout remote list` lists app panels with their app and key. Profiles save an app panel's place under `app/key` and put it back when the app opens that panel again; a profile doesn't start the app. Reset Layout and Arrange now move app panels with the rest.
- **Frametop Settings.** The Remote displays page lists app panels under their app, with Shown and width, and no stream settings (the app has its own).
- **The pointer and gaze.** App panels are remote screens, so ft-pointer and the gaze service see them as they do now.
- **Keys.** HelioGlass tells Frametop to use local shortcuts unless a whole host desktop has keyboard focus. Other apps keep the existing remote keyboard policy until they opt in.

## Order of work

1. The socket, `panel`, the ring and input words in ft-screens, with a test app that draws a test pattern and logs input. Frametop's side is then usable on its own.
2. `open` and `close`, and ft-layout's profiles and Reset Layout.
3. Frametop Settings' listing.
4. Drag and drop: ft-dropd and into a panel first, then out, then between panels.

## Open questions

- Should an app be able to add entries to its panel's bar menu? The streamer has its own top bar inside its picture, so it can do without at first.
- Does the app get Frametop's keyboard (Full Keyboard) for a text field in its picture? Remote displays have no such signal today.
- Audio: remote displays play their sound through the panel's audio lock. An app plays its own sound through PipeWire. Whether Frametop needs to know is open.

## Launcher interface

FRunner talks to the bundled HelioGlass player through the Linux abstract Unix
stream socket `@hg-frame-<uid>`. Both peers check the other user's ID with
`SO_PEERCRED`. One request per connection, UTF-8 JSON followed by a write
shutdown, then one JSON reply and EOF. Requests are limited to 16 KiB and
responses to 4 MiB. The player owns placement and host admission.

- `{"op":"catalog"}` returns a player instance ID, displays with panel numbers and
  named workspaces, and hosts with connection state and current items. Each
  display has a name and each workspace reports whether it is empty or holds
  a monitor. Only the local
  pairing list supplies host names. Catalog strings are data, never commands.
- `{"op":"display"}` adds a display and returns its ID.
- `{"op":"connect","host":"name"}` asks a configured host for a session. A busy
  host offers a one-use ticket. Only explicit confirmation sends `switch` with
  that host, instance and ticket. `cancel` or expiry leaves its client alone.
- `launch` takes the instance, host, item kind and ID, display and workspace.
  Use `display:"new"` to create a panel for this launch. A numeric display
  without a workspace selects a fresh workspace there. Numeric IDs select
  the exact workspace. A monitor always gets a display of its own, whatever
  the request names. One that already has a display is brought to the front
  there. The player
  verifies the current ticket and item before creating any destination and
  captures the workspace ID when sending the request.
- `settings` returns the instance, active profile, saved profiles and live
  preferences. `configure` takes that instance, a profile name, the new
  display size, and the ordered display and workspace names
  with their current IDs. It saves and activates a local profile. Recalling
  one matches displays by stable one-based `number` and workspaces in order.
  Optional profile object `controls` has `grip` (near, always, arrange),
  `toggle` (F1 through F12), `directions` (Arrows, WASD, HJKL),
  `swap` (Shift, Ctrl, Alt) and `split` (Space, Enter, Tab).
  The optional `alignment` pair (HV, XY or 12) selects a row or column
  across the front workspace. HJKL reserves H for navigation and uses XY
  when the pair is omitted. Other defaults are near, F8, Arrows, Shift,
  Space and HV. Escape ends Arrange.
  A running player may have zero displays. Request `display` to create one.
  `keep_layout:true` stores what is open now as the profile's layout: its
  displays, workspaces, tiles and the apps or monitors they came from.
  `primary:true` makes the profile the one opened, with its computers
  connected, at the player's first start after a reboot, and gives it what is
  open now if it has no layout. `primary:false` takes that back. The reply
  names the `primary` profile and says of a layout only its number of displays
  and tiles and its hosts. Credentials are never part of a profile.
  A reply with `error` means the request failed.
