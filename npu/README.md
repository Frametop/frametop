# NPU hand tracking (ft-npud)

ft-npud runs hand tracking's landmark model on the headset's NPU (the Snapdragon's Hexagon DSP) instead of the CPU. ft-hands asks it for each hand's landmarks at `/run/ft-npud` and runs its CPU model whenever the service isn't there or a request fails, so a headset without it tracks as before ([hands/README.md](../hands/README.md), `HANDS_NPU`). With it, the landmark model's work moves off the CPU, which VR needs. It's recommended: `install.sh` and the Frametop Installer offer it with hand tracking, and Frametop Settings' Hands page says when hand tracking uses it.

```
npu/install.sh            # build the tree (a clone; a release brings it built) and install it (sudo)
npu/install.sh status     # what's installed, checked against its MANIFEST (no sudo)
npu/install.sh uninstall  # (sudo)
journalctl -u ft-npud     # "self-test ok" once it serves
```

`--no-npu` (or `--no-hands`) keeps `install.sh` from offering it. `uninstall.sh` removes it with the rest of Frametop.

## What runs

ft-npud is a root system service: the DSP's device, `/dev/cdsp`, is root's, and it works with SteamVR's `dsp_service` (from `deckard-steamvr-rel`), which runs as root. It serves one user, the one who installed it, through `/run/ft-npud`, and one client at a time; ft-hands lets go of it while hand tracking is parked or lent, so the Hand Recorder's tracker gets it. Its unit, [ft-npud.service](ft-npud.service):

- starts after `dsp_service` and, if the DSP isn't ready yet at boot or `dsp_service` restarts, tries again from 5 s to 2 min apart, for as long as it takes (it never gives up for the boot);
- runs the tree's own CPython 3.14 and numpy, not the host's `python3`, so a SteamOS update that changes the host's Python can't stop it;
- runs a self-test on the DSP before it serves, checked bit for bit against the numbers the CPU gets.
- keeps the DSP's matrix unit (HMX) powered only while a client is connected: it powers it off when ft-hands lets go (hand tracking off, parked or lent) and on again, under the DSP's operation gate, when the next client connects, before it answers the client's hello, so the client's first request isn't kept waiting past its timeout (`client connected, HMX power held (N ms)` and `client left after N frames, HMX power off` in its journal). If another DSP user (SteamVR's vision) holds the operation gate for more than 150 ms just then, it turns the client away (`client turned away, HMX power not held`) and ft-hands tries again 2 s later; one that holds it as the client leaves keeps the power on until the next client leaves. A request waits at most 25 ms for the gate, inside ft-hands' 50 ms, and is otherwise answered BAD (`request refused: ...`; that frame runs on the CPU). After 10 s of nothing but refusals it gives up and exits (`refused everything for 10 s: giving up`), and its next start checks the DSP. The budgets are in `app/npud/dspgate.py`. The model stays loaded on the DSP in between, so a client that connects is served at once.
- serves at real-time priority, `SCHED_FIFO` 10 (`real-time priority: FIFO 10` in its journal; `NPUD_RT_PRIORITY` in the unit's environment picks 1 to 19, 0 turns it off; anything else is logged and 10 taken), with its memory locked and its startup garbage frozen; the self-test runs at that priority too. After the DSP finishes a job, the daemon has about 40 ms to collect it; a hot, busy headset once kept it off the CPU that long, and the DSP then needs a reboot. SteamVR's real-time threads still come first; `scripts/update-check.py` checks that they rank above it.
- answers a request it can't run (a refused job, the operation gate held by another DSP user) as failed and keeps serving; ft-hands runs that frame on the CPU.
- when the DSP does need a reboot, writes why to `/run/ft-npud/needs-reboot` and stops. A start that finds HMX left powered on or an earlier run's image still sealed on the DSP counts the same, rather than powering it on again or writing over the image. It keeps trying as before, but only to check whether the DSP has come back (`the DSP still needs a reboot`), and Frametop Settings' Hands page and ft-hands' log say the headset needs restarting. A try that finds the DSP sound again (`the DSP looks sound again: trying it`) keeps the marker until its self-test passes (`the DSP is sound again`); the reboot clears it too.
- runs HMX at 499.2 MHz, one of the operating points of the DSP's shipped table (as [Hexecutor](https://github.com/Futuremappermydud/hexecutor-frame) sets them), where framenpu's own setting divides a 384 MHz PLL by two. On the Quest backbone (2026-12-09, four views at 60 requests a second): 9.7 ms on the DSP against 10.6, about 11.1 ms from request to reply against 12.1, at the same NSP rail power (about 0.77 W) and voltage; 672 MHz and above gain only 0.1 ms more, since the backbone's time goes mostly to its HVX work, not the matrix unit. `NPUD_HMX_MHZ` in the unit's environment picks another (364.8, 499.2, 672, 806.4 or 979.2, or `own` for framenpu's); `HMX clock: ...` in the journal says which.

## The tree

`npu/build.sh` builds `npu/build/tree` (in the dev container; the image build runs it too, so a release brings it built):

| Part | What | From |
| --- | --- | --- |
| `app/npud/` | the daemon: `hnet_serve.py` serves the flat H-net, `trust.py` checks the tree | npu-hands and npu-rethink (`70f7f2a`), vendored here |
| `app/probe/`, `app/spikes/` | the host-side planner and the DSP programs' builders the daemon imports | the same |
| `app/framenpu/` | the DSP driver library (MIT, [its licence](app/framenpu/LICENSE), [notices](app/framenpu/THIRD_PARTY_NOTICES.md)) | NatTheDyke/framenpu `8c9baee`, vendored without the tests, probes and tools Frametop doesn't use (the ones left in `tests/` and `tools/` are imported at run time, or build and check the DSP programs), with three changes: `power.py`'s HMX clock choice (`HmxPower(mhz=...)`) and its cache of the power program (it was read and hashed again at every power on, 70 to 110 ms), and `transport.py`'s `claim`, which waits out another DSP user's callback rather than failing at once |
| the four `.so` helpers | built from `app/npud/deguard.c`, `ticks.c`, `v30a_hostc.c` and `app/probe/hostc.c`, for `armv8.2-a` | `npu/build.sh` |
| `python/` | CPython 3.14.10 (python-build-standalone `20261026`) with numpy 2.5.5, without its tests, Tk, IDLE and pip | downloads pinned by sha256 in `npu/build.sh` |
| `graphs/landmarks.npz` | the model it serves: hdq, the newest tested on the headset | [graphs/hdq.npz](graphs/hdq.npz), sha256 `4625773b...b7` in `npu/build.sh` |

`npu/app` keeps only what Frametop runs, builds from or tests, in its upstreams' style, so `ruff` leaves it out (`pyproject.toml`). A comment there may name an upstream file that isn't here.

## Security

Everything ft-npud runs is root's and writable by root only, from `/` down: the unit's `ExecStartPre` checks `trust.py`'s own path with the host's `python3 -I -S -B`, then `trust.py` checks the whole tree, and after its imports the daemon checks every file it loaded (`--require-root-owned`). `npu/root.sh`, the root half of `npu/install.sh`, puts the tree in place:

- The tree lives in SteamOS's root-owned offload area on the home partition, `/home/.steamos/offload/var/lib/ft-npud` (`/var` is too small for two copies), and the unit binds it read-only at `/var/lib/ft-npud`, the path the unit names. `/home` and `/etc/systemd/system/*.service` survive SteamOS updates.
- Root never opens a file in the user's tree: the tree's owner packs it (links followed, with the owner's own permissions), and root unpacks that into a stage only root can enter, so a link to `/etc/shadow` in the tree can't make root copy it out.
- A new tree is built beside the live one, chowned to root, checked by the same preflight, then swapped in; the one before stays at `ft-npud.prev`. `MANIFEST` lists every file's hash, so `status` sees a change.
- The unit's sandbox: `ProtectHome`, `ProtectSystem=strict`, `PrivateTmp`, `NoNewPrivileges`, and only `/run/ft-npud` writable.

## The Quest hand model (research)

`npu/install.sh install --quest` makes ft-npud serve the image backbone of Meta's Quest 3 hand model instead, made from the wearer's own Quest's model files, for ft-hands' `HANDS_ENGINE=quest`; a plain `install` puts the landmark model back. Its math is int8 (0.84 ms on the DSP for four views); a backbone it has no tuning for isn't served, and runs on the CPU. Nothing of Meta's ships. See [quest/README.md](quest/README.md).

## After a SteamOS update

ft-npud depends on `dsp_service`'s socket and the DSP firmware SteamVR brings (`/opt/steamvr/drivers/cv/bin/linuxarm64/cdsp_sm8650.mbn`), neither documented. `scripts/update-check.py` says when that firmware differs from the one it was tested with, or the service isn't running; its self-test line in `journalctl -u ft-npud` says whether it still works.
