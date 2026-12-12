# ft-npud serving the Quest hand model's backbone

Research only. With `npu/install.sh install --quest`, ft-npud serves the image backbone of Meta's Quest 3 hand pose model instead of hand tracking's landmark model, for ft-hands' `HANDS_ENGINE=quest` ([hands/quest/README.md](../../hands/quest/README.md)). Nothing of Meta's is in this repo or in a release: the backbone is made on the headset from the wearer's own Quest's model files by [hands/quest/convert.py](../../hands/quest/convert.py), and this folder holds only the code that runs it.

Its math is int8 ([int8/README.md](int8/README.md)): the DSP takes 0.84 ms for four views. The FP16 server that came first (9.1 ms for the same four) is gone since 2026-12-12, so a backbone that `int8/tuning.json` doesn't know, from another firmware than the one Frametop's installer reads, isn't served: `tree.sh` refuses it, and the Quest model's backbone runs on the CPU (Frametop's installer then installs ft-npud with Frametop's model).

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
| `int8/` | the server, its plan, its kernel and what it needs from the model ([int8/README.md](int8/README.md)) |
| `tree.sh` | `tree.sh TREE MODEL_DIR` makes `TREE-quest`: the tree with `graphs/quest_backbone.npz` (0600), made from the wearer's int8 model, and the unit's `ExecStart` running `quest/int8/serve.py` on it |

`npu/build.sh` copies the server with its plan and link into every tree, and checks it imports with the tree's Python. `npu/root.sh` installs a Quest tree like any other, after the same checks, and keeps the backbone root's alone. `npu/install.sh uninstall` and `uninstall.sh` remove the whole tree, the backbone with it.

## The protocol

The client writes each view's 96 x 96 gray bytes at the start of a crop slot, up to four a request, and reads 960 floats a view: Meta's features, (60, 4, 4), which go into the model's heads on the CPU. The heads file is version 4: its header names the feature shape, the crop size and the first 8 bytes of the backbone's id (`hands/quest/convert.py`'s `quest_backbone.id`), so ft-hands uses the NPU only with heads cut from the same conversion (`hands/track/npuheads.h`, `hands/track/questfeatures.h`).

The server is `app/npud/v30a_serve.py`'s session (lease, seal, paced wait, request loop, teardown, [../README.md](../README.md)) with the backbone's plan, link, crop staging and self-test. Before it serves, it checks four crops alone against the plan's integer reference, then 4-, 3-, 2- and 1-crop requests bit-equal to the crops alone.
