# Meta's Quest hand model in ft-hands (research)

Research only, and off unless you set it up. ft-hands can track your hands with the hand pose model from your own Quest 3, in place of Frametop's landmark model, for the hands that model is sure of. Nothing of Meta's is in this repo or in a release: you supply the firmware or connect your headset. The model files stay on your Frame.

## The model files

With experimental Frametop installed, open **Quest 3 model setup** in the newest `FrametopInstaller.flatpak` from the [releases page](https://github.com/Frametop/frametop/releases). The latest stable installer may be too old. Choose a firmware file or connect your Quest 3 over USB. Both options ask you to acknowledge that Meta's terms may restrict this use.

### From a firmware ZIP or runtime export

Select **From a firmware ZIP or runtime export**, then **Choose .zip**. Pick the original Quest 3 update ZIP, for example `q3_53145330037100520.zip`. Leave it zipped. This needs no headset, USB access or Developer mode.

All 49 builds listed on the [Quest 3 Firmware Archive](https://cocaine.trade/Quest_3_firmware) under v2.4, v2.5, v2.6.0, v2.7.0, v2.9.0 and v2.10.0 as of 2026-12-14 contain both files with the expected SHA-256 hashes. The oldest match was `q3_52168470022300520.zip`. The six v2.3 builds have V31 and lack the required V32 model. Compatibility depends on the files inside each update, so a new build can work if the layout and files still match.

[questota.py](questota.py) reads the full update's `payload.bin` in bounded chunks. It finds the two files in the Android `odm` partition by the hash of their first 4 KiB. It never mounts or flashes the image. [extract.py](extract.py) checks both complete files before the model build starts. These checks cover the model inputs. They do not authenticate the whole update.

You can also select a ZIP of the Quest 3's `/odm/etc/handtracking/runtime` folder or use **Choose folder** for an unpacked copy. [fwexport.py](fwexport.py) looks for `dpe/DPEV32MG.ptez` and `common/defaultProfile.msgpack`. The filenames alone work when each is unique. The installer bundles the reader for [older releases](../../installer/README.md#quest-3-hand-model-research) that have Quest setup.

The installer runs the following command, skipping the USB steps below. It leaves the source file alone.

```
hands/quest/extract.sh --export ~/Downloads/q3_53145330037100520.zip
```

### From my Quest 3, over USB

Turn on Developer mode on your Quest 3 (a Meta developer account, then the Meta Horizon app, your Quest 3, Headset settings, Developer mode). Connect it to the Frame with a USB-C data cable and allow USB debugging on the Quest when prompted. The page runs [extract.sh](extract.sh), which:

1. lets your user's adb reach a Quest while it's plugged in, with a udev rule for Meta's USB vendor (`2833`), [usb-access.sh](usb-access.sh) `on` (sudo);
2. runs [extract.py](extract.py) in the release's container. It waits for the Quest and says what to do (plug it in, allow USB debugging), copies two files off it with adb (the hand pose model `DPEV32MG.ptez` and the generic hand `defaultProfile.msgpack`), and stops unless both match, by sha256, the Quest 3 firmware Frametop was checked with. When the Frame came up as the USB device on the cable, `usb-access.sh host` makes it the host and it tries once more;
3. builds the model files (below), checks them by sha256 too, splits them with convert.py, and moves them into the model folder;
4. sets `HANDS_ENGINE=quest`, moves ft-npud to the Quest backbone if it's installed (`npu/install.sh install --quest`), restarts hand tracking and waits for ft-hands to say `Quest hand model:`.

### Cleanup and model build

However it ends, the udev rule comes out again (`usb-access.sh off`; `uninstall.sh` takes it out too if a run was cut short), and so does everything in between: the copied firmware files, the decoders and adb's key all live in one private folder beside the model folder, deleted at the end, and adb's server, on a port of its own, is stopped. adb's key is new each time, so the Quest asks to allow USB debugging on every run. Nothing goes anywhere but the model folder.

The build needs no PyTorch and no onnx package, only the release image's numpy, and takes seconds on the Frame. [umeframe.py](umeframe.py) downloads the numpy-only decoders of UmeFrame ([Minty245/UmeFrame](https://github.com/Minty245/UmeFrame), `docs/meta_runtime/tools`, MIT) at a pinned commit, each file checked by sha256. [decode.py](decode.py) runs them with a stand-in for the few torch calls their loaders make, and [msgpackmini.py](msgpackmini.py) stands in for msgpack. [build.py](build.py) then writes the same network UmeFrame's PyTorch export does, op for op, with [onnxwrite.py](onnxwrite.py): its output matched UmeFrame's to 2.6e-6 in ONNX Runtime, `hand_model.json` byte for byte, and convert.py found the same backbone in it. It's the same bytes on x86 and on the Frame, which is why extract.py can pin them. A new Quest firmware with another model stops at the first check until Frametop is checked against it.

By hand, UmeFrame's own tools rebuild the model as ONNX files from your Quest 3's firmware. Put them in a private folder, by default `~/.local/share/frametop-research/quest3`:

- `fwdpe_1view.onnx`, `fwdpe_2view.onnx`, `fwdpe_scale.onnx`, and their `_int8.onnx` versions;
- `hand_model.json`, the hand skeleton.

Then split them for the NPU, with the release image's Python (numpy only), from the Frametop folder:

```
scripts/in-box /opt/frametop/venv/bin/python hands/quest/convert.py ~/.local/share/frametop-research/quest3
```

[convert.py](convert.py) writes, beside them and readable by you alone:

- `quest_backbone.npz`: the image backbone the three models share, as plain ops and float32 weights, which ft-npud runs on the DSP;
- `quest_backbone.id`: its id, which ft-npud names, so ft-hands only reads features from the backbone its heads were cut from;
- `fwdpe_<name>_head.onnx`: each model without the backbone, taking its features as input, which ft-hands runs on the CPU.

It checks every op of the backbone and stops with what differs when a model isn't the one it was written for. Run it again after replacing the model files.

A source install (`get.sh` without `--release`, a clone in `~/frametop`) has no image venv. There the Hands page and extract.sh take the first Python with numpy that the install's own builds made: NPU hand tracking's CPython (`npu/build/tree/python/bin/python3`, which `npu/build.sh` builds), then Frametop Voice's `voice/build/venv`, then our eye tracker's `gaze/tracker/build/venv`. Each writes the same files as the image's Python. With none of them, both stop and say so. ft-hands takes its ONNX Runtime from Voice's `voice/build/venv` in its own tree when the image has none, so on a source install without Voice, set `HANDS_QUEST_ORT` to a `libonnxruntime.so`. By hand:

```
npu/build/tree/python/bin/python3 hands/quest/convert.py ~/.local/share/frametop-research/quest3
```

## Switching it on

Frametop Settings' Hands page does it under Hand tracking engine ([input-settings/quest_engine.py](../../input-settings/quest_engine.py)): it lists the files still missing from the folder, picking "Meta's Quest 3 model" runs convert.py when the files are new and sets `HANDS_ENGINE=quest`, and picking "Frametop's model" sets `HANDS_ENGINE=frametop`. Moving the backbone to the NPU needs the password, so while the Quest model runs on the CPU the page shows the `npu/install.sh` command for a terminal. By hand:

```
npu/install.sh install --quest            # ft-npud serves the backbone (sudo)
echo HANDS_ENGINE=quest >> ~/.config/frametop.conf
systemctl --user restart frametop-hands.service
```

Back to Frametop's own tracking: take the `HANDS_ENGINE` line out (or set it to `frametop`), run `npu/install.sh install` so ft-npud serves the landmark model again, and restart `frametop-hands.service`. [npu/quest/README.md](../../npu/quest/README.md) covers the NPU side.

The settings, in `~/.config/frametop.conf`:

- `HANDS_ENGINE=quest`: the Quest model leads the hands it's sure of (below). `frametop`, or unset, is Frametop's own tracking.
- `HANDS_QUEST`: the model folder (`~/.local/share/frametop-research/quest3` unless set). Set alone, without `HANDS_ENGINE=quest`, the model only replaces the points of hands Frametop's models tracked.
- `HANDS_QUEST_INT8` (`1`): `0` runs the float files when the whole model runs on the CPU.
- `HANDS_QUEST_THREADS` (`2`): the CPU threads for the whole model. The heads always run on one.
- `HANDS_QUEST_FILTER` (`1`): the hands the model leads are smoothed in its own terms (below). `0` smooths them as Frametop's own hands.
- `HANDS_QUEST_FALLBACK` (`0`): `1` also publishes the hands the model doesn't have, tracked by Frametop's models (How it tracks).
- `HANDS_QUEST_ONE_VIEW` (`0`): `1` gives each hand one view a step, its two best cameras in turn, with the 1-view head. It halves the NPU's work but loses too much (What it costs).
- `HANDS_QUEST_ORT`: a `libonnxruntime.so` to use instead of the one the release image already has (Frametop's voice brings it).

## How it tracks

Each step, a hand the model was sure of at its last run is the model's alone:

1. Its crops come from its own points of the step before, moved on by its palm's speed (for at most 50 ms). The two cameras that see the most of its points each get a 96 x 96 crop, head up, mirrored for a right hand.
2. All hands' views go to ft-npud in one request (four views at most), and the backbone's features come back.
3. The 2-view head (the 1-view head with one camera) runs on the CPU, the two hands' at the same time, each with the hand's memory from its last step. It gives joint angles and a wrist pose, which the hand's skeleton turns into the 21 points.
4. When the model's hand-existence score and its own uncertainty say it's sure, the hand takes its points, and its views in this step's cameras are set from them. Neither the landmark model nor the triangulation runs on it. Frametop's skeleton fit leaves its points as they are (fitting Meta's points to Frametop's skeleton shrank the hand and bent the thumb), and the pinch, grip and curl tests read Meta's points as its views' world landmarks.

A hand the model leads keeps its points through two doubtful runs in a row (the hand-existence score passed, only the uncertainty didn't): handing it back costs a landmark-model step on the CPU, about 6 ms, and the model often takes it again a step later. After that, or when the model says the hand is gone, Frametop's palm finder and landmark model take it back, and the model is tried on it again from their points. The 10-second log line says how many unsure runs were used. Hands are found by Frametop's models either way.

Only the model's hands are published. A hand Frametop's models are tracking for it, one it let go of or hasn't taken yet, goes no further than ft-hands until the model is sure of it, and the 10-second log line counts those frames as held back. Hands held together are why (2026-12-07): the model lets go of them, and then Frametop's palm finder can merge the two palms into one box, and its duplicate test drops a view whose palm is within half a hand of another's in the same camera. A missing hand is the smaller harm: what it holds stays held for `HANDS_HOLD_LOST_MS`. `HANDS_QUEST_FALLBACK=1` publishes them as before.

### Smoothing

A hand the model leads is smoothed in the model's own terms ([track/questfilter.h](../track/questfilter.h)): its wrist's position, its wrist's turn, and each digit's four joint angles, each a One Euro filter opened by its own speed. Frametop's own hands are smoothed point by point with one cutoff for the whole hand, opened by the palm's speed ([track/handsmooth.h](../track/handsmooth.h)), so a finger that moved while the palm rested trailed it. Posing the hand from the filtered angles keeps its bones their length.

`ft-handreplay --quest DIR --quest-lead --quest-runs FILE` writes each run the model gave, and `ft-questtune DIR FILE...` ([track/questtune.cpp](../track/questtune.cpp)) scores both filters on them, against the unfiltered points smoothed both ways in time. On the three recordings that ran the model on every set (`lit-head`, `pr41-closeup`, `pr41-handsize`: 30 sets a second, 1241 hand frames, 2026-12-06), at the fingertips:

| | Moving: distance, lag | A finger moving on a resting palm: distance, lag | Still: distance, shake | Palm 30 ms ahead |
| --- | --- | --- | --- | --- |
| unfiltered | 2.3 mm, -1.0 ms | 2.8 mm, 4.8 ms | 0.51 mm, 1.43 mm | |
| Frametop's filter | 5.2 mm, 12.0 ms | 6.7 mm, 36.7 ms | 0.86 mm, 0.61 mm | 8.0 mm |
| this one | 3.7 mm, 6.6 ms | 3.8 mm, 18.0 ms | 0.95 mm, 0.60 mm | 4.8 mm |

Shake is the rms of a resting fingertip's second difference from frame to frame. The settings were picked from a grid of 2,600 on these recordings: lag and shake trade against each other almost in a line, and these halve the lag at a little less shake. Scaling each digit's cutoffs by the model's uncertainty for its landmarks (`QuestFilterParams::sigma_ref`) moved that line by 0.2 ms, so it's off. No recording yet runs at the live 60 sets a second.

Its last row, `carried`, is the palm carried on as the drawn hands carry it (ft-handview, `screens/handcut.cpp`: the palm's velocity followed from the published points, then `fhpredict::Carry`): 5.4 mm off 30 ms ahead against the filter's own velocity's 4.8, and closer at 45 and 60 ms ([rendered-hands.md](../rendered-hands.md), Timing), so the filter's velocity isn't published.

When ft-npud doesn't serve this conversion's backbone (not installed with `--quest`, another conversion's, or down), the whole model runs on the CPU instead, and ft-hands says so once in its log. Its status line counts the views whose backbone ran on the NPU and on the CPU.

## What it costs

Measured on the Frame (2026-12-06) with ft-hands' own NPU client and heads, real crops, 60 frames a second for 20 s:

| A frame | Latency, p50 / p99 | CPU, one core's | With the whole model on the CPU instead |
| --- | --- | --- | --- |
| one hand, two views | 7.5 / 9.6 ms (5.1 ms on the DSP) | 14%: ft-hands 5.3, ft-npud 8.9 | 14.7 / 24.1 ms, 139% |
| two hands, two views each | 13.5 / 16.3 ms (10.1 ms on the DSP) | 19%: ft-hands 9.2, ft-npud 10.2 | 27.9 / 44.0 ms, 156%, 35 frames a second at most |

Latency here is from the views' bytes going in to both heads' outputs; the crops before it and the rest of ft-hands' step come on top. The crops take about 0.14 ms a view: the camera's fisheye model is worked out exactly on a 25 x 25 grid and interpolated between (`hands/tests/questgeom_test.cpp` checks it against the exact model). The NPU's results agree with the whole float model on the CPU to 0.024 rad in the joint angles and 0.007 in the hand-existence score.

- While ft-npud serves the Quest backbone, Frametop's landmark model and palm finder run on the CPU. With the Quest engine they run only until the model holds a hand.
- The sizing model runs on two-view frames while it learns your hand's size: every one until it has 40 samples, then every 8th until it has 500.
- The two hands' heads run at the same time, on a thread each (ORT runs one session's calls concurrently). On the replays of two-hand recordings (`desk-work`, `fists`: both hands in about nine sets of ten), that took a step from 15.1 to 14.8 ms: ft-npud's request for the four views takes 11.7 ms (10.3 ms of it on the DSP), and the heads about 1 ms together.
- `HANDS_QUEST_ONE_VIEW=1` halves the request: each hand gets one of its two cameras a step, in turn, and both on the steps the sizing model runs. On the three recordings above, against both hands' two views every step, a resting fingertip shook 6.7 mm unfiltered (1.4 mm with two views) and 2.2 mm filtered (0.6), fingers lagged 25.6 ms (17.4), and fingertips were 4.2 mm off two views' (13.5 mm for the worst tenth). So it's off. `ft-questtune DIR FILE --against OTHER` measures how far two runs' hands are apart, matched by time and side.
- Requests are not overlapped with the next frame's cropping: at 60 Hz a request and the heads fit in the 16.7 ms between frames, and a frame waiting behind another would only add latency.
