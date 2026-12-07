# Hand controllers

While Frametop is paused for a VR game, and while SteamVR sets up the room for one, the `ft_pointer` driver puts each tracked hand into SteamVR as a Frame controller. A game sees the hand's pose, its fingers as a skeleton, and buttons pressed by touching fingers to the thumb. Games that support hand tracking get the fingers; games that only know controllers get a controller they already have bindings for.

## When the hands are controllers

- `HANDS_CONTROLLERS` in `~/.config/frametop.conf` is `1`. It's off by default (`0`). Frametop Settings' Hands page has the switch.
- Frametop is paused and a VR game is running. The input relay writes `$XDG_RUNTIME_DIR/frametop-hands/controllers` while both hold (`input/game_pause.py`, `update_controllers`), and the driver checks for it twice a second. A pause by hand doesn't bring the hand controllers. On the desktop, Frametop's own hand input stays as it was.
- Or SteamVR is setting up for a game, with any hand tracking on (`POINTER_HANDS=1`, `HANDS_NEAR=on`, `HANDS_MODE=always` or `HANDS_CONTROLLERS=1`), whether `HANDS_CONTROLLERS` is on or not. SteamVR's room setup takes only controllers, and when a game is launched in a room it has no bounds for, room setup runs before the game's process does, so the relay doesn't count a game yet. The pointer helper says "vrsetup 1" while the scene app is starting, or after SteamVR's room-setup event until it's committed, the dashboard comes back, a game runs or 10 minutes pass (`pointer/helper/vrsetup.h`). Point with the hand and pinch index to thumb for the trigger. Frametop's own hand ray steps aside while the controllers file is there, outside the dashboard, so one pinch doesn't click twice.
- The hand has been seen since the file appeared. Each side connects on its own.
- No other controller of that side is within 15 cm of that palm. Pick up a real Frame controller and that side goes back to it; put it 22 cm away and the hand takes the side again.

With hand controllers on, the pause keeps hand tracking running and unparked through the game (as `HANDS_MODE=always` does), so it costs headset CPU in games. Hand tracking still has to be running when the game starts: with `HANDS_MODE=frametop` and `pause_desktop` set to close the desktop, it stops with the desktop.

A hand lost for a moment keeps its controller, shown out of range. After 0.25 s lost, nothing is pressed.

## What SteamVR sees

Each hand is a device of its own, `ft_hand_left` or `ft_hand_right` (`handdevice.h`):

- `Prop_ControllerType_String` is `frame_controller`, with the Frame's input profile. Games bind it as they bind the Frame's controllers, and SteamVR's remapping of Touch, Index and other controllers' bindings to the Frame (`frame_controller_remapping.json`) applies to it too.
- Its render model, `{ft_pointer}/rendermodels/ft_hand_{left,right}`, is invisible, with the Frame model's pose components (`tip`, `openxr_aim`, `openxr_grip`, `handgrip` and so on) copied from SteamVR's `frame_controller` driver. A game that aims from `tip` aims along the hand.
- The pose is the hand's aim (`skeleton.h`, `HandAim`): from the wrist through the index and middle knuckles, the thumb's side up, with the Frame model's `tip` offset taken back off. A game's laser starts at the knuckles and points where the fingers do.
- The skeleton (`/input/skeleton/{left,right}`, full tracking) has SteamVR's 31 bones from ft-hands' 21 joints (`/run/user/UID/frametop-hands/hands`, version 2, `HANDS_SKELETON`). The joints are posed with the head where it was when the cameras took the frame. The metacarpals, which ft-hands doesn't fit, sit a fifth of the way from the wrist to each knuckle.
- Its role hint is the hand's while it's connected, and opt-out while it isn't, as `ft_pointer`'s own device does: a hand role kept by a gone device stays reserved.

## Buttons

Touching fingers to the thumb makes a chord (`chords.h`): any set of index, middle, ring and little, or a fist. A chord the map uses is pressed once its fingers have touched for 60 ms. A contact that could still grow into a larger mapped chord waits that long to see if it does; one that can't presses at once. A tap shorter than that still presses for one frame. A fist takes over from finger chords, and after a fist the thumb has to open before the next tap counts.

The map lives in `~/.config/frametop/hand-buttons.conf` (`buttonmap.h` reads it; `input-settings/hand_buttons.py` writes it from the Hands page). The driver reads it again within a second of a change. Without the file, the defaults are:

| Chord | Button |
|---|---|
| index to thumb | trigger |
| fist | grip |
| middle to thumb | A on the right, X on the left |
| ring to thumb | B on the right, Y on the left |
| pinky to thumb | menu on the right, view on the left |
| index + middle to thumb | the thumbstick: hold and move the hand; a quick tap clicks it |
| middle + ring to thumb | bumper |

The file has one line per chord, `[left.|right.]chord = button`, and `#` starts a comment:

```
middle+ring = system        # both hands
right.ring+little = y
left.index+middle = none
```

- A chord is fingers joined by `+` (`index`, `middle`, `ring`, `little`; `pinky` works too), or `fist`.
- A button is `trigger`, `grip`, `primary`, `secondary`, `menu`, `bumper`, `thumbstick` (the stick's click), `system`, `stick` (the drag stick), `none`, or one of a side's own: `a`, `b`, `x`, `y` and `menu` on the right, `dpad_up`, `dpad_down`, `dpad_left`, `dpad_right` and `view` on the left.
- `primary`, `secondary` and `menu` name the button where SteamVR puts a Touch or Index controller's A/X, B/Y and menu on each side of a Frame controller. The left Frame controller has a d-pad where the right has letters, and SteamVR's remapping sends X to the d-pad's down and Y to its other three directions.
- A line without a side is for both hands. A later line for a chord replaces an earlier one. Each hand has one stick: a later `stick` line takes it from another chord. A fist can't be the stick.
- Lines that don't parse are logged to SteamVR's log (`ft_pointer: hand-buttons.conf line N: ...`) and skipped.

The stick (`StickTracker`) measures how far the hand has moved since the chord closed, on the level plane the head faced then: 1 cm is the dead zone and 5 cm is full deflection. A hold shorter than 0.3 s that moved less than 1.5 cm clicks the stick instead.

## Files

| File | What it does |
|---|---|
| `pose.h` | Quaternions and rigid poses, in doubles (the host's libm is older than the container's float functions) |
| `skeleton.h` | ft-hands' joints to the controller's pose and SteamVR's bones |
| `chords.h` | The finger chords and the drag stick |
| `buttonmap.h` | The chord-to-button map and its file |
| `handdevice.h`, `handdevice.cpp` | One hand as a SteamVR device |
| `handcontrollers.h`, `handcontrollers.cpp` | Both hands: the relay's file, the map file, ft-hands' frames, and other controllers in the hand |

`pointer/tests/handskeleton-test.cpp`, `handchords-test.cpp` and `handbuttons-test.cpp` test the first four offline.

## Open questions

- Whether Battle Group VR 2 and other Frame-aware games take a device whose model number is "Frametop hand" as a Frame controller. They bind by controller type, so they should; test on the headset.
- Haptics go nowhere. A game's rumble on a hand controller is dropped.
