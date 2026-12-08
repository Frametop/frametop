# Third-Party Notices (`hands/umeframe`)

This experimental hand-tracking backend (`ft-hands-ume`) incorporates and adapts code from the following third-party projects:

## UmeFrame (MIT License)

Core tracking backend, wire protocol, skeletal conversion, and optional SteamVR skeletal driver (`fht/`, `common/`, `gestures/`, `backends/`, `output/`, `daemon/`, `driver/`) adapted from [Minty245/UmeFrame](https://github.com/Minty245/UmeFrame).
See [`LICENSE.UmeFrame`](LICENSE.UmeFrame) for the full MIT license text.

## UmeTrack Model Architecture & Public Weights (CC BY-NC 4.0)

No UmeTrack model weights are stored in or distributed by this repository. Local ONNX exports built by `tools/build_umetrack_split.py` fetch Meta's public [facebookresearch/UmeTrack](https://github.com/facebookresearch/UmeTrack) weights at runtime on the user's machine under the Creative Commons Attribution-NonCommercial 4.0 International (CC BY-NC 4.0) license.

## MediaPipe Hand Models (Apache-2.0)

Local MediaPipe hand finder models (`palm_detection_lite.onnx`, `hand_landmark_lite.onnx`) are Apache-2.0 licensed and kept locally in `~/.local/share/frametop/hands/umeframe/mediapipe/` outside this repository.

## ONNX Runtime (MIT License)

Built against the ONNX Runtime C API header (`onnxruntime_c_api.h`, MIT License, Copyright (c) Microsoft Corporation) and linked against the container's `libonnxruntime.so`.
