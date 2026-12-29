# Keyboard shortcuts follow focus

While you type in a window on the shortcuts list, every key combination is its own: an app switched on
(or one whose desktop file asks), a remote display's computer, an app panel. Everywhere else they are
Frametop's, and what Frametop doesn't bind is Plasma's. A pill says whose they are when they change
hands. `docs/floating-windows.md`, "Apps with their own shortcuts", has the rules.

## Sub-features

- `listed-app` gets Meta combinations, a Meta tap, and Plasma's own (Alt+Tab, Meta+E).
- `unlisted-app` leaves them to Frametop (`meta+space` opens frunner).
- `remote` a computer, or an app panel that says `shortcuts desktop`, gets them all; switched off, no Meta.
- `click-outside` gives them back.
- `pill` says `Shortcuts: NAME` when they change hands.
- `bar-menu` has Keyboard Shortcuts, a switch, on a panel that can have them.
- `settings-page` is Frametop Settings > App shortcuts.

## How to get to it (user POV)

- Click into the window and press a shortcut.
- Tap a panel's grab bar, then Keyboard Shortcuts.
- Frametop Settings > App shortcuts: switches for computers and apps, and Add an app.

## Driving it with the testbench

Preconditions:

- `T worn on`, `T compositor awake`, SteamVR's dashboard closed (it opens by itself after a SteamVR
  restart; `dashboard.md` closes it), and `P` for `.claude/skills/verify-frametop/scripts`.
- No Vibepollo host is needed: `P/shortcut-panel` stands in for a remote display.
- To click a panel: a head pose looking straight at the spot (its angles from `T pointer measure KEY`),
  `T pointer recenter`, `T mouse move 1 0`, `T mouse click`. The first click after a while without the
  mouse only wakes the cursor: click again, and see that a letter reaches the window's log.

Steps (all proved 2026-12-29):

- **Not on the list.** `P/shortcut-window LOG` opens a window on the desktop that logs its keys. Click
  it. `T keyboard keys meta+space`: `frametop.frunner` is visible (`esc` closes it), and the log has no
  Space. `ctrl+t` reaches the log.
- **Bar menu.** `V ask ft_screens 'barside N menu'` (N: the panel in `V ask frametop_float spotlist`;
  sent again, it closes the menu) and a capture: a Keyboard Shortcuts row. Click it: `screens.log` says
  `grab bar menu: Keyboard Shortcuts`, and a capture within a second has the pill
  (`Shortcuts: NAME`).
- **On the list.** `meta+space`, `meta`, `alt+tab`, `meta+e`, `meta+d`: each is in the log, down and up,
  and no frunner, window switcher or file manager opens. While it lasts,
  `$XDG_RUNTIME_DIR/frametop/frametop-shortcuts-blocked` is there. `ctrl+alt+shift+esc` still releases
  every key (`release_keys` in the relay's journal), and its Esc isn't in the log.
- **Click outside.** Look at empty space and click: the pill says `Shortcuts: Frametop`, the file above is
  gone, and `meta+space` opens frunner. Click the window again: they're its own.
- **An app that asks.** `P/shortcut-window LOG --asks`: its keys with nothing switched on.
- **An app panel.** `P/shortcut-panel LOG` (off until its bar menu switches it on), and with
  `--say "shortcuts desktop"` (on).
- **A computer.** Needs ft-screens started with `FT_APPLESS=P/shortcut-panel` (`systemctl --user
  set-environment`, then a desktop restart; unset it and restart after). `V ask ft_screens 'remote 112
  start FTShortcutTest 127.0.0.1 apple:test 1280x720 30 5000 1.4'`: on from the start, its row in the
  bar menu checked, its log in `$XDG_RUNTIME_DIR/frametop-shortcut-panel.log`. Switched off,
  `meta+space` opens frunner, and `alt+tab` and `ctrl+shift+t` still reach it. `remote 112 stop`.
- **Settings.** `settings/ft-settings app-shortcuts`, started with the environment of the desktop's
  ft_floatd.py. Click a switch: it's in force at once, and the row stays where it is.

## Gotchas

- Put the switches back: copy `~/.config/frametop-input.json` before the run and back after, then
  `V ask frametop_relay reload`. Without the reload the relay keeps the old list.
- ft-floatd remembers for a minute that a window's app has no desktop file, and KWin says which window is
  active only when that changes: open `--asks` more than a minute after the same window without it.
- `meta+e` with the shortcuts Frametop's opens the file manager, and a `meta` tap the Steam menu: close them.
- A real computer's own system (its Start menu, its window switcher) needs a real stream, and so a
  headset test.
