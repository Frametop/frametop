# The Quest backbone in int8

What ft-npud serves with `npu/install.sh install --quest` ([../README.md](../README.md)): the Quest hand model's image backbone with its math in int8 rather than FP16, from Meta's own int8 model, on an HMX kernel of our own.

Nothing of Meta's is here. `../tree.sh` makes the weights file on the headset, at install, from the wearer's own `fwdpe_2view_int8.onnx`. `tuning.json` holds only our own numbers: how far to move some of Meta's scales, and the ranges we measured on the last layer's outputs. It names the backbones it is for by their id. Another backbone isn't served on the NPU (`../tree.sh` refuses it), and runs on the CPU.

## Result (2026-12-10, on the Frame, HMX at 499.2 MHz, 60 requests a second)

Against the FP16 server it replaced (removed 2026-12-12):

| | FP16 | int8 |
| --- | --- | --- |
| Four views, on the DSP, p50 / p99 | 9.11 / 9.19 ms | 0.84 / 0.86 ms |
| Four views, request to reply, p50 / p99 | 10.89 / 11.75 ms | 2.42 / 3.13 ms |
| Two views, on the DSP, p50 / p99 | 4.58 / 4.63 ms | 0.84 / 0.86 ms |
| Two views, request to reply, p50 / p99 | 6.21 / 7.22 ms | 2.40 / 3.25 ms |

A pass takes the same time for one to four views: they share it. Of FP16's 9.11 ms, 1.75 went to unpacking the int8 weights and 5.39 to the 3x3 convs. What is left of an int8 request is the session around the kernel: `claim` 0.29 ms, power 0.17, the reply's checks 0.30. Worn, camera to hand fell from about 17 ms to 8 to 11.

Tracking, 13 recordings replayed with `ft-handreplay --quest` through each (the time both hands were held):

- Eleven hold the same to 1 point.
- `flagwalk-20261011-183024` holds 60% against FP16's 57%.
- `rec-20260929-214213-bright`, fast hands in a bright room, holds less: from 12 start points 64% on average (59 to 70) against FP16's 67.5% (63 to 75).
- Fingertips are 1.0 mm from FP16's (median; 90%: 2 to 5 mm), palms 0.6. Lag is the same. A still hand's shake changes by -3 to +6%.

## Files

| File | What |
| --- | --- |
| `serve.py` | the daemon: `app/npud/v30a_serve.py`'s session with this backbone's plan, link, heads header and self-test crops. `INT8_CHECK=1` in its environment checks every layer's map against the reference as it starts |
| `plan.py` | the scales, parameter images and descriptors, and the reference in integers |
| `extract.py` | the wearer's int8 ONNX and `tuning.json` -> the weights and scales, an `.npz` for `plan.py`. It holds Meta's weights: never commit or send it |
| `tuning.json` | `calibrate.py`'s changes for each backbone it ran on |
| `calibrate.py` | finds them, off the headset (torch, onnxruntime and recorded crops) |
| `kernel.c`, `link/` | the DSP kernel, and the sealed image built from it, committed. No weights |
| `build_link.py` | builds `link/`. Run only when `kernel.c` changes; it needs npu-hands and its Hexagon clang |

```
npu/quest/int8/calibrate.py MODEL_DIR FLOAT.onnx CROPS.npy npu/quest/int8/tuning.json   # another backbone
npu/quest/int8/build_link.py npu/quest/int8/link                                        # another kernel
```

## What it took

- HMX rounds 2% of a conv's bytes one step off the integer reference, as often up as down. Adds are exact.
- A deep load across 0x31400000, where VTCM's 4 MiB pages meet, faults. `plan.py` keeps parameters off it and the kernel refuses one that isn't.
- A kernel that ends with an error status wedges the NPU session until the DSP service restarts. So a refused descriptor ends normally and says which one it was in its metadata.
- The int8 error against the float model (1.8% of the features' rms; with the tuning, 1.4%) is nearly all rounding between layers. It is largest on dark crops.
