# Hand controllers

Whenever hand tracking runs, the `ft_pointer` driver puts each tracked hand into SteamVR as a Frame controller (user, 2026-12-06: "Always on works"). SteamVR and its apps see the hand's pose, its fingers as a skeleton, and buttons pressed by touching fingers to the thumb. Games that support hand tracking get the fingers; games that only know controllers get a controller they already have bindings for. SteamVR's own menus, its dashboard and its room setup get a laser from the hand: point, and pinch index to thumb for the trigger.

The design follows UmeFrame's (github.com/Minty245/UmeFrame, MIT): hands that stay controllers, with fixed hand roles, giving a side to a real controller only while one is held.

## When the hands are controllers

- `HANDS_CONTROLLERS` in `~/.config/frametop.conf` isn't `0`. It's on by default. Frametop Settings' Hands page has the switch. The input relay writes `$XDG_RUNTIME_DIR/frametop-hands/controllers` while it's on (`input/game_pause.py`, `update_controllers`), and the driver checks for it twice a second.
- Hand tracking runs (`tracking.h`). ft-hands publishes about once a second with no hand in view, so a hand out of view keeps its controller, shown out of range. A controller comes only once tracking runs, which is slow to say: tracking counts as running once ft-hands' frames have come for 5 s with no 2 s gap, and as stopped after 60 s with none. Parked or stopped, the controllers stay, out of range with nothing pressed, and are the hands again when tracking is back. Until 2026-12-11 both went and came back, four role changes each time the headset came off for a minute, which used up the 150 below in under a day and left the hands out of SteamVR until it restarted. ft-hands restarts with SteamVR and parks when the headset comes off, so its frames come in bursts; the first try followed each gap and moved the hand roles six times in the 20 s after a SteamVR restart.
- No real controller is in that hand (`held.h`, below).

A side connects or goes at most once in 2 s, and the driver logs each change with a count (`ft_pointer: left hand controller connected (role change N)`). Every hand role change makes SteamVR reload every app's input bindings, and near 185 reloads SteamVR refuses its compositor's: the dashboard and the lasers stop working until SteamVR restarts (UmeFrame's finding). The log warns at 100, and after 150 the hand controllers stay as they are (connected or not) until SteamVR restarts.

### In VR games

With `HANDS_CONTROLLERS` on, the input relay keeps hand tracking running through a pause for a game, unparked, as `HANDS_MODE=always` does (`input/game_pause.py`, `update_park`). A game's play space setup comes after the game has started (Frametop is already paused), and parking there left the hand controllers at their last pose with no tracking behind them (2026-12-06). The cost: hand tracking at 60 Hz takes headset CPU a game may need (frame rates fell in The Light Brigade with it running); `HANDS_CONTROLLERS=0` gives it back.

### Picking up a controller

`held.h` decides, per real controller and side, with UmeFrame's rules (its `HeldDetector`):

- A controller the hand is seen holding (the palm within 15 cm), or one moving faster than 0.1 m/s with no hand seen, is held, and that side's hand controller goes (priority -1000, reported disconnected). The 3D mouse and bare hands (UmeFrame's too) aren't real controllers (`conf/vrdevices.h`).
- A held controller stays held until it's put down: it lies within 2 mm and 1 degree for 0.75 s, and then the hand is seen away from it for 0.3 s, or no hand is seen for 4 s. A hand seen elsewhere while the controller still moves doesn't count: that's often the other hand or a false find.
- One that loses tracking stops being held 1.5 s later. Frametop's 60 fps hand tracking (`hands/handsrate.py`) keeps the controllers tracking; its older mode, from before 2026-12-09, didn't.

### Frametop's panels and SteamVR's

A hand's laser is SteamVR's own, from its hand controller, on every panel: SteamVR's and Frametop's. Frametop's pointer, whose beam starts close to what it hits, is for the 3D mouse and the gaze (user, 2026-12-09: "for the hand tracking controls, the laser should always turn on and start just barely ahead of the palm"). Until then the work was split by panel (2026-12-06), and a pinch at Steam's menu was also a press by Frametop's ray on nothing, which closed the menu.

- `pointer/helper/ft-pointer.cpp` (`HandsUseSteamVRLaser`) takes no hand rays and no pinches while the controllers file is there, except in gaze mode with gaze pinches, and on Full Keyboard's panel: its keys take no SteamVR laser outside the dashboard, so the hand ray works them, forwarded as `kbpoke` (`RayAtKeyboard`).
- On Frametop's panels the hand's buttons do what a controller's do. The ray's own gestures there (the aim from before the fingers closed, the two-hand turn) went with it. The three-finger scroll is the thumbstick now, which SteamVR's laser scrolls with ("The stick" below), and the middle pinch is a right click or a scroll again ("The right pinch").
- A hand on a real keyboard is out of range in SteamVR, with nothing pressed, so it draws no laser and clicks nothing (user, 2026-12-07: "we need to stop the laser from activating when hands are detected on the keyboard"). The pointer helper's typing guard (`pointer/helper/typing.h`) decides which hands it holds back and writes them to `$XDG_RUNTIME_DIR/frametop-hands/typing` on a change and every second (`typinggate.h`); a file older than 3 s holds nothing back. A pinch held onto the keyboard lets go, and the hand has to open before its next chord counts. It stays connected, so no hand role moves. Not in a VR game with the view (`game-aim`).
- Where Frametop's pointer already does a hand's work, that hand is out of range the same way, outside VR games only (user, 2026-12-07: "when nudging with the laser pointer or using the eye tracking it turns the laser pointer on the hands off. This shouldn't be the case in games"). That's both hands in gaze mode with gaze pinches, since a pinch clicks at the gaze and the hand's trigger would click twice; a hand whose Frametop hand ray is on Full Keyboard's panel; and a hand touching a Frametop panel or using the palm menu, whose pokes and pinches are ft-screens'. The helper adds these as `quiet L R` to the same file (`typing L R quiet L R`); the driver logs `ft_pointer: typing holds back the ..., Frametop's pointer quiets the ...`.
- The pointer helper's handoff, the hand view and the input relay's controller reader (`input/vrws.py`) leave the hand controllers out: they're hands, not controllers anyone holds.
- A chord that presses a Frame controller button Frametop maps (the Controllers page) does that button's action too, and the Controllers page's capture takes it. The driver sends the chords' buttons to the pointer helper itself (`buttonlink.h`; the messages are in `conf/handbuttons.h`), since SteamVR input gives the helper nothing from the hand controllers while the headset is worn (2026-12-15), and the helper handles them in `pointer/helper/mappedbuttons.h`. What SteamVR gets of such a chord is the wearer's choice (user, 2026-12-15): outside games `HANDS_MAPPED` is `both` (the action, and the button in SteamVR) or `frametop` (the action only); in games `HANDS_MAPPED_GAMES` is `game` (the default: the game's button, no action), `both` or `frametop`. The helper writes the buttons that are Frametop's alone to `$XDG_RUNTIME_DIR/frametop-hands/taken`, and the driver keeps those from SteamVR. A real controller's mapped button is always Frametop's alone. The right pinch below is SteamVR's right click only, never a mapped `thumbstick`.

## What SteamVR sees

Each hand is a device of its own, `ft_hand_left` or `ft_hand_right` (`handdevice.h`):

- `Prop_ControllerType_String` is `frame_controller`, with the Frame's input profile. Games bind it as they bind the Frame's controllers, and SteamVR's remapping of Touch, Index and other controllers' bindings to the Frame (`frame_controller_remapping.json`) applies to it too.
- Its render model, `{ft_pointer}/rendermodels/ft_hand_{left,right}`, is invisible, with the Frame model's pose components (`tip`, `openxr_aim`, `openxr_grip`, `handgrip` and so on) copied from SteamVR's `frame_controller` driver. A game that aims from `tip` aims along the hand.
- The pose: outside games, the aim is Frametop's hand ray (`rayaim.h`), with the Frame model's `tip` offset taken back off, so a laser starts just ahead of the knuckles; in games, the grip pose is the hand's (below, "The pose in games").
- The skeleton (`/input/skeleton/{left,right}`, full tracking) has SteamVR's 31 bones from ft-hands' 21 joints (`/run/user/UID/frametop-hands/hands`, version 2, `HANDS_SKELETON`). The joints are posed with the head where it was when the cameras took the frame. The metacarpals, which ft-hands doesn't fit, sit a fifth of the way from the wrist to each knuckle.
- Its role hint is its hand, always (UmeFrame found a hand device hinted opt-out stuck with no clicks at all). `Prop_ControllerHandSelectionPriority_Int32` is 1000 while it's connected, above any controller's, and -1000 while a real controller has the hand.

### Touches that meet

In VRChat and other games that put the skeleton on an avatar, the avatar gets the bones' turns but not your lengths, so a thumb touching a finger often stops short of it on the avatar, or goes through it. While your real thumb tip is within 45 mm of a fingertip, `touch.h` bends the skeleton's thumb (and a little of that finger, more for the ring and little fingers) so that on a typical adult hand the two tips meet 8 mm apart, and blends that in fully by 20 mm. Only the thumb's and the touched finger's turns change: the bones keep your lengths, and an open hand is left as it was. `HANDS_TOUCH_MEET=0` in `frametop.conf` turns it off (read within a second); Frametop Settings' Hands page has it as a switch under Hands as controllers (On an avatar, `input-settings/hand_buttons.py`).

## Buttons

Touching fingers to the thumb makes a chord (`chords.h`): any set of index, middle, ring and little, or a fist. A finger touches once its tip is within 22 mm of the thumb's and lets go past 40 mm. Each finger's pair is `HANDS_TAP_<FINGER>_PRESS` and `_RELEASE` in `frametop.conf` (`conf/fttaps.h`, read within a second), which Frametop Settings' Hands page sets under Finger taps; ft-hands' index and middle pinches go by the same keys (`hands/track/tapwatch.h`). A chord the map uses is pressed once its fingers have touched for 60 ms. A contact that could still grow into a larger mapped chord waits that long to see if it does; one that can't presses at once. A tap shorter than that still presses for one frame. A fist takes over from finger chords, and after a fist the thumb has to open before the next tap counts.

The map lives in `~/.config/frametop/hand-buttons.conf` (`buttonmap.h` reads it; `input-settings/hand_buttons.py` writes it from the Hands page). The driver reads it again within a second of a change. Without the file, the defaults are:

| Chord | Button |
|---|---|
| index to thumb | trigger |
| fist | grip |
| middle to thumb | in a VR game, A on the right, X on the left; elsewhere a right click, or held and moved a scroll |
| ring to thumb | B on the right, Y on the left |
| pinky to thumb | menu on the right, view on the left |
| index + middle to thumb | the thumbstick: in a VR game, hold and move the hand, and a quick tap clicks it; elsewhere the three-finger scroll |
| middle + ring to thumb | in a VR game, the bumper; elsewhere as the middle |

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

In a VR game with the dashboard closed, the fist is a gun grip (user, 2026-12-06): it needs only the middle, ring and little fingers curled, so you can hold grip with the index and thumb out, and tapping the straightened index to the thumb presses the trigger on top of the grip. A full fist, with the thumb lying on the curled index, is still the grip alone. Outside games a fist is all four fingers, as before.

### The pose in games

In a VR game with the dashboard closed (the input relay's `$XDG_RUNTIME_DIR/frametop-hands/game-aim`), each hand is held as a controller (`heldpose.h`): the Frame controller's `openxr_grip` pose sits on the palm and its aim points from the wrist through the middle knuckle, where a fist points, twisting with the wrist. Games anchor their hands and what they hold to the grip, so the game's hands follow the wrists. Until 2026-12-07 the grip pose took that turn instead, and the aim, 43 degrees below a Frame controller's grip, pointed that far down. Elsewhere (Frametop, the dashboard, SteamVR's menus) the aim is Frametop's shoulder-to-knuckles hand ray (`rayaim.h`). Both are One Euro filtered. The filter is read every SteamVR frame, on its way from one tracker frame to the next, and the pose goes to SteamVR with its velocity and how old what it shows is (`motion.h`), so SteamVR moves it on to when it's shown, at 30 or 60 Hz tracking alike. Until 2026-12-08 it was read only as a tracker frame came, which showed the frame before, a step at a time and with no velocity.

The held aim's centre (the controller's grip) is the middle finger's first knuckle. Its trim is `HANDS_GAME_TILT` (up), `HANDS_GAME_TURN` (inward) and `HANDS_GAME_ROLL` (the top outward) in degrees, then `HANDS_GAME_FORWARD`, `HANDS_GAME_INWARD` and `HANDS_GAME_UP` in millimetres along the turned hand, all in `frametop.conf`, mirrored on the left hand and read within a second. Frametop Settings' Hands page sets them, with a pose guide: while it's on (`$XDG_RUNTIME_DIR/frametop-hands/pose-guide`), the hands are held this way everywhere and the pointer helper puts labelled arrows on each one, centred on the grip (`pointer/helper/poseguide.h`): front, back, left and right on a level card, top and bottom on an upright one.

Games hold their controllers differently, so a game can have its own trim for each hand (`gamepose.h`, user 2026-12-09), which replaces `HANDS_GAME_*` while that game runs. They're in `~/.config/frametop/hand-game-poses.conf`, one line a game, by SteamVR's app key (`conf/ft_game_poses.py` has the format). The pointer helper names the game that runs in `$XDG_RUNTIME_DIR/frametop-hands/game-app` (`pointer/helper/gameapp.h`), and the driver uses its line, read again within a quarter of a second, while the relay's `in-game` holds. Frametop Settings' Hands page shows and edits each game's (Hand pose per game), and a keyboard nudges them during the game: the input relay's game keys (`input/game_pose_keys.py`, the rules' `game_key_bindings`), only while a VR game the helper names runs (a PC game over Steam Link keeps its combinations) and then before its other key combinations but `release_keys`, paused or not. The relay and Settings change the file under its lock (`ft_game_poses.update`), and the driver notices a rewrite by its inode too. Meta+Alt moves the left hand and Meta+Shift the right, 2 degrees or 5 mm a press: W and S aim down and up, A and D left and right, Q and E roll left and right, Z and C move down and up, comma and period back and forward, R and F left and right. A game's first nudge starts from `HANDS_GAME_*`, so nothing jumps. The Hands page rebinds them.

In a VR game (`in-game`, the dashboard open or not), index to thumb with the palm turned toward the eyes, open, presses the Steam button (`palmup.h`, the palm menu's own test: `screens/palmmenu.cpp`), which opens and closes Steam's menu. Frametop's hand view stays off over the game meanwhile.

The stick (`StickTracker`) measures how far the hand has moved since the chord closed, on the level plane the head faced then: 1 cm is the dead zone and 5 cm is full deflection. A hold shorter than 0.3 s that moved less than 1.5 cm clicks the stick instead.

Outside a VR game with the view the same chord is the three-finger scroll: the hand's height is the stick's y, so moving up or down scrolls what the laser is on (sideways too), from 0.5 cm to full speed at 4 cm, the content going the way the hand does. On Frametop's own panels it scrolls as a touch screen does instead, following the hand, with a fling when it lets go moving: the driver sends ft-screens how far the hand has moved (`scrolllink.h`), and ft-screens drops SteamVR's scroll there (`screens/handscroll.h`). The laser holds still until the fingers let go, a tap doesn't click (SteamVR's laser makes the stick's click a right click), and the second finger joins more easily (`ChordParams::loose_m`). `POINTER_RAY_SCROLL` sets its speed, and -1 inverts it (the Hands page's Invert pinch scroll).

The right pinch (`RightPinch` in `buttonmap.h`): outside a VR game with the view, the middle pinch and middle + ring are the mouse's right button. Let go within 0.6 s and 1 cm it right-clicks (the thumbstick's click, which SteamVR's laser makes a right click); held and moved it scrolls, as the three fingers do. It's only while those chords press what they do by default: SteamVR's laser makes A its Home and the bumper a second left click, so on a panel a middle pinch went Home, middle + ring left-clicked, and hands had no right click (user report, 2026-12-11). A chord you map to something else presses that everywhere.

## Files

| File | What it does |
|---|---|
| `pose.h` | Quaternions and rigid poses, in doubles (the host's libm is older than the container's float functions) |
| `skeleton.h` | ft-hands' joints to the controller's pose and SteamVR's bones |
| `touch.h` | Thumb and finger touches that meet on the avatar's hand |
| `chords.h` | The finger chords and the drag stick |
| `scrolllink.h` | The three-finger scroll, to ft-screens |
| `buttonmap.h` | The chord-to-button map and its file |
| `buttonlink.h` | The hands' buttons, to the pointer helper for Frametop's own mappings |
| `handdevice.h`, `handdevice.cpp` | One hand as a SteamVR device |
| `held.h` | Whether a real controller is in a hand (UmeFrame's rules) |
| `heldpose.h` | Where a hand held as a game's controller goes, and its trim |
| `gamepose.h` | Each game's own trim for each hand, from `hand-game-poses.conf` |
| `tracking.h` | Whether hand tracking runs, slow to change so its bursts of frames don't move the hand roles |
| `handcontrollers.h`, `handcontrollers.cpp` | Both hands: the relay's file, the map file, ft-hands' frames, and real controllers in the hand |

`pointer/tests/handskeleton-test.cpp` (with `heldpose.h` and `gamepose.h`), `handtouch-test.cpp`, `handchords-test.cpp`, `handbuttons-test.cpp`, `handheld-test.cpp` and `mappedbuttons-test.cpp` (with the helper's side of `buttonlink.h`) test them offline, and `vrdevices-test.cpp` which controllers count as held.

## Open questions

- Whether Battle Group VR 2 and other Frame-aware games take a device whose model number is "Frametop hand" as a Frame controller. They bind by controller type, so they should; test on the headset.
- Haptics go nowhere. A game's rumble on a hand controller is dropped.
