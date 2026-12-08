# Steam Link PCVR hand streaming (`ft-handspcvr`)

Opt-in companion daemon that streams Frametop's tracked hands over UDP to a Windows or Linux PC running [UmeFrame](https://github.com/Minty245/UmeFrame)'s OpenVR skeletal hand driver (`driver_fht`, MIT) during Steam Link PCVR sessions.

> **Untested by Frametop's maintainers.** It builds, its packet and discovery code have offline tests (`hands/pcvr/pcvr-test.cpp`), and the unit installs and idles on a Frame. Nobody here has run it against a PC with UmeFrame's `driver_fht`, so whether hands show up in a Steam Link game is unproven. If you have UmeFrame installed, [Testing wanted](#testing-wanted) lists what to check and what to report.

Frametop's built-in hand controllers ([pointer/driver/hands/README.md](../../pointer/driver/hands/README.md)) drive standalone VR games and SteamVR menus on the Frame itself, whereas Steam Link does not forward custom OpenVR skeletal hand drivers from the headset to the PC. `ft-handspcvr` bridges that gap directly from Frametop's standard hand rings (`/run/user/UID/frametop-hands/hands` and `gestures`), so it works with every Frametop hand-tracking engine (Frametop `v30a`, Quest 3 DPE, or public UmeTrack).

## How it works

- **Reads Frametop's standard rings:** Maps `fh_hand_fit_t`'s 21 OpenXR joints to OpenXR `XR_EXT_hand_tracking`'s 26 joints (using the same 20% wrist-to-knuckle metacarpals as [pointer/driver/hands/skeleton.h](../../pointer/driver/hands/skeleton.h)), converts `fh_gestures_t` index pinch, middle pinch, and fist grip plus ring/pinky pinch distance, and packs UmeFrame's `FHT1` v2 UDP packet (`fht_wire.h`).
- **Room-space poses:** Uses `fh_hands_v3_t::src` (`FH_HEAD_VALID`, `FH_SPACE_STANDING`) when present, falling back to OpenVR's Standing HMD pose so the PC's `driver_fht` places hands directly in the shared Steam Link room space (`kRoomSpace`).
- **Auto-discovery and controller handover:** Listens on UDP `27871` for `driver_fht`'s `FHTP` discovery beacons and `FHTH` live head-pose packets (carrying `pc_controllers`), and runs [pointer/driver/hands/held.h](../../pointer/driver/hands/held.h) on real controllers ([conf/vrdevices.h](../../conf/vrdevices.h)) so `driver_fht` yields whenever you pick up a physical controller.
- **Who gets the poses:** a beacon is a plain UDP packet, so anything on the network can send one. A PC found by its beacons must have a private or link-local IPv4 address, and while its beacons keep coming (5 s) no other machine's take the stream over. `HANDS_PCVR_HOST=<ip>` names the PC instead: only that address is sent to, and only its beacons count. Use it on a network you don't trust, and for a PC reached over a VPN.
- **What it asks SteamVR:** once a second, which app the scene is and which devices are the real controllers; the poses once per hands frame it sends. Outside a Steam Link session it asks nothing else and sends nothing.
- **Steam Link only:** Checks `ftscene::Classify() == ftscene::Kind::Link` ([conf/vrscene.h](../../conf/vrscene.h)) and sends nothing on the Frametop desktop or in standalone Frame VR games.

## Build and install

A release has `ft-handspcvr` built (in `hands/pcvr/build/`, where the unit runs it from), so only the unit is left to install:

```sh
hands/pcvr/install.sh install
```

From a checkout with the dev container, build it first with `hands/pcvr/build.sh`.

Add to `~/.config/frametop.conf` (reloaded every second without restarting the unit):

```sh
HANDS_PCVR=1              # enable Steam Link PCVR streaming (default 0)
HANDS_PCVR_HOST=auto      # auto-discover a PC on this network via UDP 27871, or set a fixed IPv4 address
HANDS_PCVR_PORT=27870     # UDP port on the PC where driver_fht listens
HANDS_PCVR_HEAD_PORT=27871 # local UDP port for PC driver_fht beacons
```

Keep hand tracking unparked during games (`HANDS_MODE=always` or `HANDS_CONTROLLERS=1`). On the PC, install UmeFrame's `driver_fht` into SteamVR and ensure the PC firewall permits UDP `27870` inbound and UDP `27871` outbound to the Frame.

## Testing wanted

On a Frame with hand tracking installed and a PC with UmeFrame's `driver_fht` in SteamVR, on the same network:

1. Run `hands/pcvr/install.sh install`, set `HANDS_PCVR=1` in `~/.config/frametop.conf`, and watch `journalctl --user -u frametop-handspcvr -f`. Before a session it should say `idle (waiting for Steam Link)`.
2. Start a Steam Link session to the PC. The log should go to `Steam Link active, waiting for PC driver_fht beacon`, then `streaming hands to PC <address>` once the PC's beacons arrive.
3. In a SteamVR game or SteamVR Home on the PC, hold your hands up with no controllers. Do both hands show, in the right place and on the right sides? Do index pinch, middle pinch and a fist do what UmeFrame's own tracker does?
4. Pick up a controller. Does that hand go back to the controller, and come back as a hand after you put it down?
5. End the session. The log should return to `idle`, and nothing should be sent (`ss -u` on the PC, or a packet capture).
6. Set `HANDS_PCVR_HOST` to the PC's address and repeat step 2, then to a wrong address: with the wrong one nothing should be sent.

Please report the Frametop release or commit, the UmeFrame version, the PC's OS, which steps passed, and the log lines for any that didn't, in a [Frametop issue](https://github.com/Frametop/frametop/issues).

To remove: `hands/pcvr/install.sh uninstall`. Frametop's `uninstall.sh` removes the unit too, with its other `frametop-*.service` units.
