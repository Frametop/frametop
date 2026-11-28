# Full Keyboard in Frametop

Frametop's keyboard is [Full Keyboard for Steam Frame](https://github.com/TaiKeid/steam-frame-full-keyboard) by TaiKeid and contributors, under the MIT License (Copyright (c) 2026 TaiKeid and contributors; the release carries its `LICENSE` and its third-party parts' licences). Frametop runs TaiKeid's own release package, unmodified, as a hosted keyboard: Frametop is its shell, through the keyboard's hosted protocol (protocol 1, [its integration guide](https://github.com/TaiKeid/steam-frame-full-keyboard/blob/main/docs/integration.md)). It shows on the desktop's screens and remote displays, under the SteamVR dashboard, and in place of Steam's own keyboard in Steam's menus and games.

Until 2026-11-20 this folder held a patched copy of the source (0.8.1, `git subtree`). Now nothing of theirs is in the repository: every build downloads the newest release.

## The release

`keyboard/build.sh` (`keyboard/fetch.py`, standard library only) puts the newest stable release in `keyboard/build/release`, as Daenon asked (2026-11-20): "on future builds, we actually just install the latest version of the keyboard rather than pinning a specific version". It's the one input the root AGENTS.md lets go unpinned. The fetch still:

- takes only TaiKeid's repository, over HTTPS, and only a published, stable release whose tag is a plain version no older than 0.19.1, the first release Frametop's host was tested with;
- checks the package against the release's `SHA256SUMS` and GitHub's own digest of it, and unpacks it with tarfile's `data` filter, every entry under the package's folder;
- runs its program where it can (on the Frame, with SteamVR's `libopenvr_api`) to check it says that version and speaks hosted protocol 1;
- writes what went in to `keyboard/build/release/RELEASE` (version, sha256, where from); ft-kbhost logs it at each start.

`FULLKB_VERSION=x.y.z keyboard/build.sh` takes that exact release instead, for going back to a known-good one while a new release has a problem. `ft dev build` passes it to the image as a build argument (`pack/Containerfile`). `GITHUB_TOKEN`, when set, goes to api.github.com only, for GitHub's rate limit of 60 unauthenticated requests an hour; `ft dev build` passes it as a build secret, which no image layer keeps. CI doesn't set it.

A protocol 1 change upstream (it's marked experimental) could break the host. The tag floor and the program check catch a release that drops protocol 1; a change within it would show in ft-kbhost's log, and `FULLKB_VERSION` goes back meanwhile.

## The host (`keyboard/host/`)

`frametop-keyboard.service` runs `keyboard/host/ft-kbhost` with SteamVR, on the host. It starts the keyboard as `framekeyboard --vr --hosted FD --input ei --start-enabled`, with its settings in `~/.config/frametop-keyboard`, and does what Frametop's patches did before:

- `hosted.py`: the socket pair, the `ready` / `hello` / `subscribe` handshake, the lease (a ping every 2/3 s), one JSON line at a time. A request the keyboard refuses is logged with its name. The keyboard asks a standalone copy of itself to quit when it starts; one too old to understand that (exit 11) is stopped by ft-kbhost as the guide says (its `framekeyboard-autostart.service`, or SIGTERM), and the service starts again.
- `host.py`: what shows, where, and where typing goes. Typing goes to Frametop's desktop while the relay says typing goes there (the sink, then the relay as `kbtext` / `kbkey`, `keys.py`); otherwise to gamescope's focus through the keyboard's own libei output, with the sink off. The panel's "Stop shell typing" sends typing to gamescope until the route changes.
- `placement.py`: where it opens. Over the screens it opens 0.70 m ahead and 0.45 m under the eyes, facing them, tilted 26.6°, so a hand's laser reaches its bottom row without lowering the hand past where Frametop puts the laser away. In the dashboard it hangs 14 cm under the bottom edge of Frametop's tile of Steam's page (`frametop.steamdash`) or Steam's own main overlay. ft-screens says which (`screens/vrkbspot.cpp`).
- `touch.py`: fingertips, as forwarded pointers. ft-screens sends `kbpoke SIDE VERB [x y z]` (hover, press, move, up, end; the fingertip's point in the standing universe), the relay passes it on as `kb poke ...`, and this puts it on the panel as the keyboard last reported its pose. Forwarding turns the keyboard's own lasers off, so it's on only from a fingertip's first poke until 0.6 s after the last; a press heard nothing more of for 3 s is cancelled.
- Steam's PIN lock (`conf/ft_pinlock.py`): while it holds, or its state is uncertain, the keyboard hides and opens for nothing, Steam's own keyboard isn't kept shut and its asks go nowhere, so its PIN screen stays usable.
- Quitting it from its panel ends the keyboard; ft-kbhost then exits with 3, and the service leaves it closed until SteamVR starts again or someone asks for it: the Open/close keyboard action (a mapped button, the palm's Quick Settings, the button on Settings' Keyboard page) starts the unit again and opens the keyboard once it says hello (`input/kb_revive.py`). A text field or an ask of Steam's doesn't bring a quit keyboard back; while it's quit, Steam's own keyboard works again (nothing renews the hook). A release without hosted protocol 1 exits with 4 and also stays closed, with a log line naming `FULLKB_VERSION`. A keyboard ft-kbhost closed itself (it stopped reading, or sent a line over 1 MiB) exits with 1 and is restarted, at most 5 times in 2 minutes.

### In Steam (`steamhook.js`, `steamhook.py`)

Full Keyboard is the keyboard in Steam too: Steam's menus, its text fields, and games that ask Steam for a keyboard (Daenon, 2026-11-28: "the full keyboard is typing into steam fine so let's just make it the keyboard across the board"). Earlier that day Steam's windows had been given back Steam's own keyboard, and from 2026-11-20 until then Full Keyboard replaced it only in Steam's editable fields, with a hook that put the text in itself. Neither is how it works now: Full Keyboard types into Steam as a keyboard does, through its own output to gamescope's focus, so the hook only has to keep Steam's keyboard shut and pass on what it's asked for. Frametop Settings' "In Steam's text fields" option is gone (`steam_fields_keyboard`, which the relay ignores).

`steamhook.py` keeps one connection to Steam's SharedJSContext (`steam/steamui.py`) and installs `steamhook.js` there. Each of Steam's own windows (`valve.steam.gamepadui.main`, `.barpopup`, `.appoverlay.*`) shows Steam's keyboard through its `VirtualKeyboardManager.SetVirtualKeyboardShownInternal`. While the hook's lease is renewed and the relay says Frametop's keyboard is in service (the third word of its `kb` message: every Keyboard setting but `never`), a show doesn't happen, and a keyboard of Steam's that's up then is closed, once. The show is an ask instead: ft-kbhost sends the relay `kbsteam 1`, and the relay opens Full Keyboard as it would for a text field on the desktop (`always`, or `no_keyboard` while no keyboard counts as connected), through ft-screens (`vrkeyboard show steam`, which opens with the screens hidden too) or, while ft-screens isn't running, in place (`kb show`). Steam putting its keyboard away after an ask goes as `kbsteam 0`, and closes a keyboard a field opened when Keep it open is off.

Steam shows its keyboard again by itself for a field that keeps its focus (its window taking focus back, say). That isn't a new ask, so a keyboard closed with its X stays closed: the same field asks again only after the user's own press in that Steam window (a laser's or finger's tap, a gamepad's button, within a second before) or once focus has left it. An ask with no field focused (a game's, Steam's keyboard button) always counts. A click on Frametop's tile of Steam's page (`frametop.steamdash`, `.steammenu`, `.steampopup.*`) moves typing to Steam, as a click on Steam's own overlay does. The hook never reads a field's text. Without renewal for 1.5 s it takes itself out, and it holds nothing shut during Steam's PIN lock or while the relay's word is stale, so Steam's own keyboard is the fallback whenever Frametop's can't serve. ft-kbhost logs each ask and each time it kept Steam's keyboard shut. Not carried over from the 2026-11-20 hook: the steps that kept a Steam Controller's navigation from taking focus off the field (issue 102); a gamepad still types on Full Keyboard through upstream's own controller navigation.

## Names

The release's programs keep upstream's names, `framekeyboard` and `framekeyboard-native-guard`, instead of Frametop's `ft-` names. This is a waiver from the root AGENTS.md: they're TaiKeid's, unmodified. `framekeyboard` fits in 15 characters for `pgrep -x`. Frametop's own program is `ft-kbhost`.

## How it works with the relay

Frametop's desktop runs in a nested KWin that gamescope never sees, so keys sent to gamescope can't reach it. The input relay (`input/input-relay.py`) owns typing for the desktop already: it knows where typing goes (the panel clicked last, from ft-screens), and it types Frametop Voice's text there. ft-kbhost talks to it over the relay's abstract datagram socket, `@frametop_relay` (`relaylink.py`):

- ft-kbhost says `kbhello OPEN` every second, and at once when the panel opens or closes. The relay answers each hello, and any change, with `kb DESKTOP SURFACE SHUT`: whether typing goes through the relay (to the Frametop desktop, or to Native Desktop while it has gamescope's focus); whether the screens show with Frametop not paused (the panel it opened over them hides when they go); whether Steam's own keyboard stays shut (every Keyboard setting but `never`). What Steam asks its keyboard for goes to the relay as `kbsteam 1`, and Steam putting it away as `kbsteam 0`.
- While typing goes to the desktop, keys go to the relay as `kbkey CODE 0|1` and committed text as `kbtext TEXT`. The relay types them on the desktop's seat through ft-screens, in order with dictation's typing; the text goes through the desktop's keyboard layout and isn't logged. A release the relay doesn't take (its socket full) is sent again until it goes; a press that doesn't go isn't, since a late press would type.
- Native Desktop (SteamOS's own desktop, which runs in gamescope) reads keys with its own layout, not gamescope's, so text gamescope types for a US layout comes out wrong there: "a" as "q" on AZERTY, and an accent as the key gamescope borrows for it ("1"). While Native Desktop has gamescope's focus, the relay says DESKTOP 1 and types its text as Native Desktop's own keys (`~/.config/kxkbrc`), dead-key accents included, on its virtual keyboard.
- Shortcuts: the sink names a Ctrl, Alt or Super shortcut by its letter (the key that shows "a" comes as `KeyA` on every language, AZERTY's too; Cyrillic and IME languages send the Latin letter of the key's place). The relay presses the key that types that letter on the layout typing goes through, the Frametop desktop's or Native Desktop's (`input/kb_shortcuts.py`), so Ctrl+A selects all and Ctrl+Z undoes on an AZERTY or QWERTZ desktop whatever Full Keyboard's language is. A letter that layout has no plain key for (a Russian or Greek desktop) keeps its place, where the desktop's Latin fallback finds it.
- Opening it: the relay tells ft-screens it runs (`fullkb OPEN`), and ft-screens then passes on its `vrkeyboard` commands (a desktop text field gets focus, a mapped button, frunner, a layout reset) as `kbpanel show SPOT | hide`, which the relay sends as `kb show SPOT | hide`. SPOT is `head` or `dash` and a 3x4 pose. It's the only on-screen keyboard: while it isn't running, ft-screens opens nothing.
- A click on its panel (`org.framekeyboard.*` overlays) doesn't take typing away from the desktop.

Only same-user messages count on either side. ft-kbhost takes word only from the relay's own name, and sends desktop typing only while that word is under 3 seconds old, so a stopped relay never leaves typing addressed to a name another process could take. The relay takes keys and text only from the address that said hello.

## Known limits

- Keys other than text and a shortcut's letter go by their place on the keyboard, so Ctrl+1 is Ctrl+& on an AZERTY desktop. A key that shows punctuation where another layout has a letter goes as that letter with Ctrl, Alt or Super (Full Keyboard names it so): Ctrl+, on AZERTY is Ctrl+M, and on Dvorak Ctrl+, is Ctrl+W (which closes a tab), Ctrl+; is Ctrl+Z and Ctrl+' is Ctrl+Q. Text the desktop's layout has no key for (Chinese, Japanese, Korean, emoji) can't be typed on the desktop yet; it reaches Steam's fields and games.
- Touch typing with a controller's tip (the old patch's `touch.cpp`) is gone: the release has no such setting. Fingertips and lasers type.
- fast-install downloads a release only when `keyboard/fetch.py` or `keyboard/build.sh` change; a full build always takes the newest.

## Building and running

```
keyboard/build.sh                          # the newest release, in keyboard/build/release
FULLKB_VERSION=0.19.1 keyboard/build.sh    # an exact one
keyboard/run.sh install | uninstall        # frametop-keyboard.service, starts with SteamVR
keyboard/run.sh status | restart | log [lines]
keyboard/test/                             # the host's tests, offline (fakes for the keyboard, relay and Steam)
input/test/keys-test.py                    # the relay's side, offline
```
