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

- `T worn on`, `T compositor awake`, a head pose facing a screen panel.
- No Vibepollo host is needed: `scripts/shortcut-panel` is an app panel that logs the keys it gets, as
  a remote display would (`@ft_panels`, docs/app-panels.md).

- **A listed app.** `scripts/shortcut-window` opens a window on the desktop that logs its keys. It isn't
  on the list: `T keyboard keys meta+space` opens frunner (`esc` closes it). Open the bar menu of the
  screen it's on (`V ask ft_screens 'barside N menu'`), press Keyboard Shortcuts, and press meta+space
  again: the window logs Meta and Space, and `frametop.frunner` stays hidden.
- **Plasma's.** With it still on, `T keyboard keys alt+tab` and `meta+e`: the window logs them, no
  window switcher and no file manager open. Switched off again, Plasma has them.
- **An app panel.** `scripts/shortcut-panel --ask`, click it, then the same keys.
- **The pill.** `V snapshot` with `--capture` within a second of the click.

## Gotchas

- The active window is KWin's: a panel clicked by a laser gets the typing as a click does.
- `T keyboard keys` holds the modifiers first, as a person does; the relay's log
  (`journalctl --user -u frametop-input-relay`) says why a Meta combination did nothing of Frametop's.
- Put the switches back: the bar menu's are saved in `~/.config/frametop-input.json`.
