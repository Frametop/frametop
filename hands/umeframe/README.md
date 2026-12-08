# UmeFrame Experimental Hand Tracking (`ft-hands-ume`)

Experimental multi-view temporal hand tracking backend ported from [Minty245/UmeFrame](https://github.com/Minty245/UmeFrame) (MIT) into Frametop as the `"Leeroy's experimental"` (`HANDS_MODEL=leeroy-exp`) option in **Frametop Input Settings → Hands → Model**.

## Architecture

1. **Frametop camera & pose bridge (`main.cpp`, `bridge.h/.cpp`):**
   - Reads raw frames from Frametop's `ft-camd` shared-memory ring (no `sudo` or `camd` changes).
   - Polls OpenVR Standing HMD poses (`IVRSystem::GetDeviceToAbsoluteTrackingPose`) into a timestamped `UmeHeadHistory` ring so UmeTrack/DPE runs in room space (eliminating head-turn lag) and smooths joints in room space with `PoweredOneEuroFilterV3`.
   - Publishes Frametop's full `fh_hands_v4_t`, `fh_gestures_t`, and `fh_calib_t` rings so `ft-screens`, `ft-handview`, `ft-pointer-helper`, aim-lock click pinning, shoulder-anchored rays, cutouts, typing guards, and gaze pinch all work unchanged.
   - Respects `park`, `held`, `needed`, `testbench`, `hands-want`, `want-hz`, pidfile, and `ft-camd` restarts. If no UmeTrack/Quest models are staged locally, `ft-hands-ume` falls back cleanly to stock `ft-hands`.
2. **Pluggable split crop encoder (`backends/umetrack/crop_encoder.h/.cpp`):**
   - Public UmeTrack is split cleanly at its `96x96 -> 72x6x6` ResNet backbone (~95.2% of total FLOPs): `umetrack_enc[_int8].onnx` + `umetrack_head_{1view,2view,scale}.onnx`.
   - **Phase 1 (CPU):** `OrtCropEncoder` runs on ARM64 via the ONNX Runtime shared library already shipped in Frametop's container/install, batching 1–4 hand crops across both hands into one encoder call and reusing cached features for free hand sizing.
   - **Phase 2 (Hexagon v75 HMX NPU):** `NpuCropEncoder` connects automatically to `ft-npud-ume.sock` (`UME1` `AF_UNIX` `SOCK_SEQPACKET` + sealed `memfd`), served by [`npu/app/npud/ume_serve.py`](../../npu/app/npud/ume_serve.py) and lowered onto Frametop's existing signed Hexagon v75 HMX kernel (`npu/app/spikes/hmx/link/teacher_link.bin`) by [`npu/app/probe/ume_plan.py`](../../npu/app/probe/ume_plan.py). In default `--mode stage3`, Stages 0–3 (84.3% of encoder MACs, 52 descriptors, 3.67 MB resident FP16 weights) run on HMX and return `[N, 128, 12, 12]` via early answer; C++ ORT in `ft-hands-ume` finishes Stage 4 + 1x1 projection (`umetrack_stage4_int8.onnx` by default, or `umetrack_stage4.onnx` with `FT_HANDS_UME_STAGE4=fp32`) in ~0.8–1.5 ms. Install and toggle the dedicated root unit (`ft-npud-ume.service`, mutually exclusive with stock `ft-npud.service`) via [`npu/ume-npu.sh`](../../npu/ume-npu.sh). If `ft-npud-ume.sock` is absent or busy, `NpuCropEncoder` falls back silently to CPU `OrtCropEncoder`.
3. **Optional VR-game skeletal hands (`driver/`, `vr_games.h/.cpp`, `HANDS_VR_GAMES=1`):**
   - Ports UmeFrame's OpenVR skeletal driver (`driver_fht.so`, installed and registered via [`hands/umeframe/driver/install.sh`](driver/install.sh) into `~/.local/share/frametop/fht`), exposing `FHT-HAND-L` and `FHT-HAND-R` with 31-bone `VRSkeletalTracking_Full` (`XR_EXT_hand_tracking`), Index/Touch/Frame controller remapping, and automatic physical-controller handover (`HeldDetector`, skipping `ft_pointer`).
   - Toggled live from **Frametop Input Settings → Hands → VR games (experimental)** (`HANDS_VR_GAMES=0|1`, reloaded every ~1 s with no SteamVR restart once `driver_fht` is loaded).
   - Smart auto-gating via [`conf/vrscene.h`](../../conf/vrscene.h): stays completely dormant on the Frametop desktop (no laser or click fights with `ft_pointer`), streams localhost UDP `27870` to local `driver_fht` during standalone VR games (suppressing duplicate Frametop pinch clicks), and keeps local `driver_fht` dormant during Steam Link PCVR while streaming directly to an auto-discovered or configured PC running UmeFrame's `driver_fht` (`HANDS_VR_GAMES_PC_HOST=auto|<ip>`).

## Staging Models Locally

Model weights are never committed to this repository (public UmeTrack is CC BY-NC 4.0; Quest 3 firmware models are proprietary to Meta).

### Option A: Public UmeTrack (built locally)

```bash
python3 hands/umeframe/tools/build_umetrack_split.py \
  --work ~/.cache/frametop-umetrack-build/work \
  --stage ~/.local/share/frametop/hands/umeframe \
  --mediapipe-dir /path/to/mediapipe_onnx

# Optional: pack numpy-only weights for Phase 2 Hexagon HMX NPU daemon
python3 npu/app/probe/ume_plan.py pack \
  ~/.local/share/frametop/hands/umeframe/umetrack/umetrack_enc.onnx \
  ~/.local/share/frametop/hands/umeframe/umetrack/umetrack_hmx.npz
```

### Option B: User-supplied Quest 3 models (zero code changes)

Drop `fwdpe_1view.onnx`, `fwdpe_2view.onnx`, `fwdpe_scale.onnx`, `hand_model.json`, and optionally `det_v81_int8.onnx`, `mg_v32.onnx`, and `emm_v1_q.onnx` into `~/.local/share/frametop/hands/umeframe/umetrack/`. `ft-hands-ume` detects Meta DPE models automatically and enables `DET_V81`, `MGV32` hybrid pinch confirmation, and `EMM` prediction.

## Building & Testing

```bash
./hands/umeframe/build.sh
python3 npu/tests/test_ume_npu.py
```

See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) and [LICENSE.UmeFrame](LICENSE.UmeFrame) for licensing and attribution.
