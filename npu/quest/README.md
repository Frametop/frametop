# ft-npud serving the Quest hand model's backbone

Research only. With `npu/install.sh install --quest`, ft-npud serves the image backbone of Meta's Quest 3 hand pose model instead of hand tracking's landmark model, for ft-hands' `HANDS_ENGINE=quest` ([hands/quest/README.md](../../hands/quest/README.md)). Nothing of Meta's is in this repo or in a release: the backbone is made on the headset from the wearer's own Quest's model files by [hands/quest/convert.py](../../hands/quest/convert.py), and this folder holds only the code that runs it.

Its math is int8 ([int8/README.md](int8/README.md)), which takes the DSP 0.84 ms for four views where FP16 took 9.1. A backbone that `int8/tuning.json` doesn't know, from another firmware than the one Frametop's installer reads, runs in FP16 as before; `npu/install.sh` says so when it happens. The rest of this page is the FP16 server, whose session, protocol and self-test crops the int8 one shares.

```
scripts/in-box /opt/frametop/venv/bin/python hands/quest/convert.py ~/.local/share/frametop-research/quest3
npu/install.sh install --quest            # serve DIR/quest_backbone.npz (DIR: that folder unless named)
npu/install.sh install                    # back to the landmark model
journalctl -u ft-npud                     # "self-test ok" once it serves
```

ft-npud serves one model at a time. While it serves the Quest backbone, ft-hands' landmark model and palm detector run on the CPU, which the Quest engine needs only to find a hand: a hand the Quest model holds skips the landmark model.

## Files

| File | What |
| --- | --- |
| `quest_serve.py` | the daemon: `app/npud/v30a_serve.py`'s session (lease, seal, paced wait, request loop, teardown) with the Quest backbone's plan, link, crop staging and self-test |
| `quest_plan.py` | reads `quest_backbone.npz`, quantizes the weights to int8 (one FP16 scale per output channel) and plans the kernel's descriptors; its reference, with the weights the DSP sees, is what the self-test checks against |
| `build_link.py` | builds the DSP kernel from npu-hands' landmark kernel with five changes (its docstring lists them). Run only when it changes; it needs the npu-hands checkout and its Hexagon clang |
| `link/` | that kernel, committed: `teacher_link.bin` (sha256 `a0f347a230fb...`), its loader and `link.json`. No weights |
| `int8/` | the int8 server, its kernel and what it needs from the model ([int8/README.md](int8/README.md)) |
| `tree.sh` | `tree.sh TREE MODEL_DIR` makes `TREE-quest`: the tree with `graphs/quest_backbone.npz` (0600) and the unit's `ExecStart` running `quest/int8/serve.py` on it, or `quest/quest_serve.py` |

`npu/build.sh` copies both servers with their plans and links into every tree, and checks they import with the tree's Python. `npu/root.sh` installs a Quest tree like any other, after the same checks, and keeps the backbone root's alone. `npu/install.sh uninstall` and `uninstall.sh` remove the whole tree, the backbone with it.

## The protocol

The client writes each view's 96 x 96 gray bytes at the start of a crop slot, up to four a request, and reads 960 floats a view: Meta's features, (60, 4, 4), which go into the model's heads on the CPU. The heads file is version 4: its header names the feature shape, the crop size and the first 8 bytes of the backbone's id (`hands/quest/convert.py`'s `quest_backbone.id`), so ft-hands uses the NPU only with heads cut from the same conversion (`hands/track/npuheads.h`, `hands/track/questfeatures.h`).

## The kernel

Meta's backbone is a small ResNet: a 3x3 stem, a max pool, four stages of residual blocks and a last 3x3, 29 convolutions and 3.89M weights (`quest_plan.py` says how each op maps onto the kernel). On this DSP:

- int8 weights, expanded to FP16 on the DSP before each layer (kind 9 on the kernel's worker pool), so the whole backbone stays resident in VTCM;
- each int8 weight becomes FP16 with integer ops alone: this DSP's HVX has no IEEE half-precision conversion, only qf16;
- the clip comes after the residual add, as Meta's `ReLU(conv + b + shortcut)`, with the top at the largest finite FP16, since the backbone's activations pass 6.

Before it serves, the daemon checks four crops alone against `quest_plan.reference`, then 4-, 3-, 2- and 1-crop requests bit-equal to the crops alone.

Measured on the Frame (2026-12-06, HMX at framenpu's own clock; at ft-npud's 499.2 MHz since 2026-12-09, 9.7 ms against 10.6 in the same bench, [../README.md](../README.md#what-runs)): four views in 10.1 ms on the DSP, about 12 ms from request to reply at 60 requests a second, and the daemon at 9.6% of one core (1.2% of the eight). With `NPUD_PHASES=1` in its environment the daemon logs where a request's time goes when a client leaves: of the 1.8 ms beyond the DSP, staging the crops took 0.26 ms, reading the features 0.09 ms, and framenpu's claim, HMX power and completion check about 0.8 ms; the rest is the paced wait.

The daemon keeps all its memory in RAM (`MemorySwapMax=0` in `npu/ft-npud.service`, and `mlockall` in `quest_serve.py`). A page read back from swap in the middle of a job can miss the DSP's 40 ms completion window, and the DSP then needs a reboot. That happened once, with swap nearly full.
