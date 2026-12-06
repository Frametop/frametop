# ft-umehands: UmeFrame's hands as Frametop's hands

[UmeFrame](https://github.com/Minty245/UmeFrame) (by Minty245, MIT) is a hand tracker for the Steam Frame. It reaches SteamVR as two controllers of type `fht_hand`. `ft-umehands` makes its tracking a producer of Frametop's hands and gestures files ([the "Producers" contract](../include/fh_hands.md#producers)). Frametop's own hand features then run on UmeFrame's joints instead of ft-hands': the hand ray, pinch clicks and drags, resizing from a corner, the grab bar, pokes, fists, the palm menu.

It is a working reference, not a finished feature. "What was tested" says what held up in the headset.

## What it does

### It sits between UmeFrame's tracker and its driver

UmeFrame's tracker (`fht-trackerd`) sends each camera frame's hands (a 1802-byte `wire::Packet`) to its SteamVR driver, and the driver sends the head pose back. `ft-umehands` sits between them on loopback:

| Traffic | From | To | Port |
| --- | --- | --- | --- |
| hands | the tracker (`pc_driver_port` in handtracking.conf) | `ft-umehands` | 27870 |
| hands | `ft-umehands` | UmeFrame's SteamVR driver (`port` in driver.txt) | 27875 |
| head poses | the driver (`head_pose_port` in driver.txt) | `ft-umehands` | 27876 |
| head poses | `ft-umehands` | the tracker (`head_pose_port` in handtracking.conf) | 27871 |

The tracker's two ports stay as UmeFrame has them. The driver's two move (`install.sh` sets them). The link to the PC doesn't pass through: the tracker sends to the PC itself. The driver reads driver.txt when SteamVR starts, so a port change takes a SteamVR restart. Until then the driver gets the hands straight from the tracker, and `ft-umehands` waits to bind 27870.

### It owns the hands while the Frametop desktop runs

While an `ft-screens` process exists and `run_dir/park` doesn't (Frametop isn't paused for a game), the program takes over the hands and gestures files as `include/fh_hands.md` describes. It touches `held` every second, waits 0.6 s for ft-hands to park and for `seq` to stop moving, and writes in place under the sequence lock, carrying `seq` and the gesture counters on. If `seq` still moves (ft-hands is recording), it waits and looks again. The producer name in both files is `umeframe`.

It lets go when UmeFrame stops sending for 1 s, the desktop closes, or Frametop pauses. Every gesture then ends as lost, the hands file goes empty, and `held` is removed.

Otherwise it relays the packets unchanged and publishes nothing, so games, and the SteamVR dashboard with Frametop closed, get UmeFrame's hands as before.

### It takes the inputs away from SteamVR while it owns the hands

The packets that go on to UmeFrame's driver while Frametop owns the hands have every button, the four pinch strengths, the grip and the microgestures cleared. SteamVR still draws UmeFrame's hands and has their poses and skeletons, but it gets no click, fist or dashboard gesture. Only Frametop acts, so a pinch clicks once. UmeFrame's dashboard gesture (its `system` input) is cleared too: Frametop's palm menu is the one that opens.

A read-only tap on the traffic was tried first. Each pinch clicked twice, once from SteamVR's laser on the `fht_hand` device and once from Frametop, and the laser flipped between devices. That is why the program relays.

### Where each part of the files comes from

- **Skeleton.** UmeFrame's own joints, with their orientations and radii, in the head frame at capture time. UmeFrame sends its joints placed in the room, so the program places them back with the driver's head poses (the last 2 s, interpolated to the frame's capture time, `head_time_offset_ms` applied). A frame with no head pose within 50 ms is dropped. The 21 landmarks are MediaPipe's, taken from OpenXR's 26 joints. The elbow comes from ft-hands' arm model. The 26 joint angles stay zero: they are ft-hands' fit parameters, and none of Frametop's hand features reads them. Frametop's own skeleton fit, run on UmeTrack's joints, ended up 2.9 cm off on average in the thumb-to-index distance, so it isn't used.
- **Pinch and middle pinch.** UmeFrame's own pinch buttons (the packet's `buttons` bits), which are Meta's pinch rule: on near 2.0 cm between the thumb and finger tips, off near 3.5 cm (14 and 20 mm between the last bones). Frametop's pinch detector, run on UmeFrame's joints, began at 1.3-2.0 cm and let go only at 4.5-7.6 cm, which made drags clunky. `--frametop-pinch` publishes Frametop's detectors instead, for comparison.
- **Bunched-hand pinch.** Meta's rule doesn't fire when the thumb touches the index and middle tips together (thumb to index 0.3-0.6 cm, thumb to middle 0.9-1.2 cm, UmeFrame's pinch strength 0.08-0.09, no button). Frametop's card grab and three-finger pinch use that hand. While UmeFrame's button is up, the program begins an index pinch when the thumb tip is within 1.5 cm of both tips, and holds it until either is more than 3.0 cm away. UmeFrame's button takes over when it goes down, with no end or begin between. The journal says `pinch right begin (bunched)`.
- **Fist.** Frametop's grip detector (`Grip` in `track/pinch.h`), on the 21 landmarks. No pinch begins on a fist.
- **Frames.** The real frames only: UmeFrame's look-ahead packets (flag `kAhead`) are relayed to SteamVR and not processed. The tracker sent about 340 frames in 10 s. The status line's "capture to publish", the average age of a frame when it reaches the files, had a median of 15.9 ms over 250 lines (14.2 ms at best, 37.6 ms at the 90th percentile).

### Options

```
ft-umehands [--dry-run] [--log-gestures] [--frametop-pinch] [--ports LISTEN,DRIVER,DRIVER_HEAD,TRACKER_HEAD]
```

- `--dry-run`: relay everything unchanged and publish nothing. It never touches `held` or the files.
- `--log-gestures`: the detectors' distances and curls, 10 times a second.
- `--frametop-pinch`: see above.
- `--ports`: the four ports of the table, instead of UmeFrame's config files, for tests.

It reads ft-hands' pinch and grip settings (`HANDS_PINCH_*`, `HANDS_GRIP_TAKEOVER_S` in `~/.config/frametop.conf`) for the detectors it runs, and UmeFrame's `pc_driver_port`, `head_pose_port`, `head_time_offset_ms` and `local_driver` (handtracking.conf) and `port` and `head_pose_port` (driver.txt).

## Frametop needs two changes for UmeFrame

**`POINTER_IGNORE=fht.handview.*`** in `~/.config/frametop.conf` (Frametop Settings, Click-through panels). UmeFrame draws ghost hands as SteamVR overlays named `fht.handview.left` and `fht.handview.right`, on the hands themselves. ft-screens took each for a SteamVR panel the hand touches (`screens.log`: `SteamVR panel fht.handview.right: pressed`). The hand ray never showed, and Frametop's touch laser aimed into the ghost hand. With the setting, Frametop leaves those overlays out. `install.sh` adds it and restarts the pointer helper.

**The pointer helper has to leave `fht_hand` devices out of its controller handoff** while `held` is fresh (`Controller::handTracker` in `pointer/helper/handoff.h`). They are SteamVR controllers with no touch sensors, so without that a hand held still for 3 s gives up its side, and a moving hand releases the laser as if a controller had been picked up.

## Build and install

```
hands/umeframe/build.sh            # ft-umehands into hands/build/, in the build container (make -C hands umeframe)
hands/umeframe/install.sh          # build, move UmeFrame's driver ports, add POINTER_IGNORE, start the service
hands/umeframe/install.sh uninstall
```

`install.sh` needs UmeFrame installed (its driver.txt must exist). It checks that, builds, sets `port = 27875` and `head_pose_port = 27876` in driver.txt, adds `fht.handview.*` to `POINTER_IGNORE`, installs `frametop-umehands.service` (`scripts/install-lib.sh`) and restarts it. Then restart SteamVR once. Run it again after a Frametop update (the unit names this tree's build) and after an UmeFrame update (its installer writes driver.txt again).

The program runs on the host, linked statically as ft-camd is. `make umeframe` needs ncnn's headers (`track/io.h` reaches them) but not its library, so a first build also builds ncnn, as `hands/build.sh` does; `NCNN=DIR` uses an install already built. It isn't part of `make` or `hands/build.sh`, and a release's image doesn't bring it: `build.sh` builds it in the release's own container (`scripts/in-box`).

Logs: `journalctl --user -u frametop-umehands.service`. It prints each pinch and fist begin and end with the distance, "Frametop owns the hands" and "hands back to SteamVR" with the reason, and a status line every 10 s.

## Undo

`hands/umeframe/install.sh uninstall` stops and removes the service and puts `port = 27870` and `head_pose_port = 27871` back in driver.txt. Restart SteamVR after it. By hand it is the same three steps.

`uninstall.sh` removes the unit with the other `frametop-*.service` units, but it doesn't know about UmeFrame's driver.txt. Run the undo above first, or UmeFrame's driver is left listening where nothing sends to it.

## What was tested

In the headset, with UmeFrame 1.0.2 (UmeTrack's models, then Meta's Quest 3 models), Frametop 0.4.2 and SteamOS 0.5.11. ft-hands was off (`HANDS_MODE=off`).

- **Worked:** click, pinch-drag, resizing from a corner, the grab bar near a panel's edge with an open hand, the palm menu (it still jumps when the hands overlap, which is UmeFrame's tracking), and pokes: 8 of 8 deliberate pointing taps pressed.
- **Needs more:** fists. The wearer saw nothing happen. The log shows three near fist grabs that did take a panel, and in two of them the tracker lost the closed hand for about 1 s.
- **Not tested yet:** two-hand stretch, and the card grab since the bunched-hand pinch went in.

## Limits

- **SteamVR's hands depend on this process** while the driver's ports are moved. The unit restarts it after 3 s on failure. An UmeFrame reinstall that writes the default ports into driver.txt makes it exit with code 3 and say what to set; UmeFrame then works as before, without Frametop's hands.
- **One wire format.** It reads UmeFrame's wire version 2 and relays anything of another size or magic unchanged.
- **Microgestures** (thumb tap, swipes along the index finger, sent with Meta's models) are cleared along with the buttons, so they do nothing. Mapping them to a click or a scroll would be a small addition here.

## Credits

The wire structs in `ft-umehands.cpp` mirror UmeFrame's `protocol.h` (wire version 2), from [UmeFrame](https://github.com/Minty245/UmeFrame) by Minty245 (MIT). The detectors and the files' layouts are Frametop's.
