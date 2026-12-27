# The desk keyboard

A keyboard and a touchpad on your desk, typed on with your tracked hands: Meta's Surface Keyboard, as the Quest 3 has it, for Frametop. Meta's own typing and touchpad models read your hands. They come from your own Quest 3's firmware (Frametop Settings, Hands page, Quest 3 tab), stay on your headset, and aren't part of Frametop.

## Using it

1. Hand tracking on, with the Quest 3 hand model.
2. **Place Desk Keyboard** (a palm menu tile, Frunner, or a mapped button: the `desk_place` action). Rest both hands flat on the desk, side by side, for half a second. The keyboard appears under them.
3. From then on it opens when both hands come to rest at that desk, and goes 6 seconds after they leave. Each desk is remembered.

- **Move it:** pinch the small bar beside it and drag. Turning your hand turns it. Or place it again. Its height follows the desk by itself, from where your fingers press.
- **Shortcuts:** the row above the keys. Ctrl, Alt and Super wait for one key (tap Ctrl, then S). Copy, Paste and Undo work at once.
- **Slides:** slide on the space bar to move the text cursor. Slide left from Backspace to highlight words, and Backspace again deletes them.
- **Held keys:** Backspace and Enter repeat while held. Tap Shift twice for Caps Lock.
- **Touchpad:** one finger moves the pointer, a tap clicks, tap and touch again drags. Two fingers scroll, a two-finger tap right-clicks, a three-finger tap middle-clicks.
- **With a real keyboard connected** it stays away, until you turn it on with the `desk_keyboard` action (off again with the same one).
- It isn't there in VR games, but it is in Steam's menus over one.

Esc and the arrow keys aren't on it: Meta's model types them, but where Meta puts them isn't known.

## Settings

In `~/.config/frametop.conf`:

| Key | Default | |
|---|---|---|
| `DESK_KEYBOARD` | `1` | `0`: off |
| `DESK_TOUCHPAD` | `right` | `left`, or `off` |
| `DESK_POINTER_SPEED` | `12` | pointer pixels for each millimetre your finger moves |
| `DESK_NATURAL_SCROLL` | `0` | `1`: the page follows the fingers |
| `DESK_SOUND` | `0.4` | the key click's loudness, 0 to 1; 0 is off |
| `DESK_AUTOCORRECT` | `0` | `1`: fixes English words when you type a space. Backspace right after puts yours back |
| `DESK_OPACITY` | `1` | how solid the picture is, 0.2 to 1 |

## Privacy

What you type is never logged, stored or sent anywhere but to the program you type in. `state` and the log count keys, and don't name them.

## How it works

`ft-hands` writes each hand's 21 points and the hand model's 128 image features to `/run/user/UID/frametop-hands/desk` on every step (`hands/include/fh_desk.h`), only with `HANDS_ENGINE=quest`. `ft-deskkeys` reads them:

| Files | |
|---|---|
| `ft-deskkeys.cpp` | the program: SteamVR, settings, commands, the loop |
| `session` | when the keyboard opens and closes, and which hand does what |
| `board`, `layout.h`, `handle` | its place on the desk, where the keys are, dragging it |
| `keyboard`, `reader`, `fingers`, `holds`, `slide`, `bar` | hands in, keys out: the typing model's reading, held keys, slides, the shortcut row |
| `touchreader`, `touchpad` | the touchpad model's reading, and pointing, clicks and scrolling from it |
| `models` | the two ONNX models, run with ONNX Runtime on one CPU core |
| `autocorrect` | words, off by default |
| `relay` | what's typed goes to the input relay as a lent keyboard and mouse, and the pointer helper hears which hands are on the desk: they make no ray, pinch or poke |
| `picture`, `sound`, `places` | what you see and hear, and the remembered desks (`~/.config/frametop-desks.txt`) |

`desk/build.sh` builds it. `ft-deskkeys --bench` times the models, `--picture FILE.png` draws the keyboard. Commands go to `@ft_deskkeys`: `place`, `toggle`, `on`, `off`, `auto`, `forget`, `reload`, `state`.

## Credit

The models' inputs and outputs, the key places, the decoder, and much of the touchpad, slides and autocorrect follow [UmeFrame](https://github.com/Minty245/UmeFrame) by Minty245 (MIT), who worked out how Meta's tracker feeds these models. The word list is from SymSpell and SCOWL (`words/README.md`).
