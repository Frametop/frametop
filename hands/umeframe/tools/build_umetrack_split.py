#!/usr/bin/env python3
"""Build public UmeTrack ONNX models (both split encoder/head and monolithic) locally.

Fetches Meta's public UmeTrack release (CC BY-NC 4.0) from GitHub on the user's own machine
(model weights are never committed to this repo), folds BatchNorm layers in float64, exports:
  - umetrack_enc.onnx / umetrack_enc_int8.onnx   ([N, 1, 96, 96] -> [N, 72, 6, 6], 95% of compute)
  - umetrack_head_1view.onnx / umetrack_head_2view.onnx / umetrack_head_scale.onnx
  - umetrack_1view[_int8].onnx / umetrack_2view[_int8].onnx / umetrack_scale[_int8].onnx
  - umetrack_hand_model.json + LICENSE
and optionally copies MediaPipe ONNX finder models into <stage>/mediapipe/.

Example:
  build_umetrack_split.py --work ~/.cache/frametop-umetrack-build/work \\
                          --stage ~/.local/share/frametop/hands/umeframe \\
                          --mediapipe-dir /path/to/mediapipe_onnx
"""
import argparse
import hashlib
import json
import os
import pickle
import shutil
import sys
import urllib.request
import zipfile

COMMIT = "e263ec0844abf73457468a050a75853444d33d69"
DATA_COMMIT = "355df534a1c761ac416427925485b311f22ce50e"
REC = "raw_data/real/separate_hand/testing/user_19/recording_00"
DOWNLOADS = {
    "zip": (f"https://github.com/facebookresearch/UmeTrack/archive/{COMMIT}.zip", None),
    f"UmeTrack_data/{REC}.json": (
        f"https://raw.githubusercontent.com/facebookresearch/UmeTrack_data/{DATA_COMMIT}/{REC}.json",
        "45329893f3c1fa22d99e1ceaf3ffa5c60cdbbe1179d9a2d1b7058017d23c5376",
    ),
    f"UmeTrack_data/{REC}.mp4": (
        f"https://media.githubusercontent.com/media/facebookresearch/UmeTrack_data/{DATA_COMMIT}/{REC}.mp4",
        "8df9d21e1843902a6bceb1750e177bd272aaec9a9cf8968363e6cfac7dd1bc3c",
    ),
}
INPUTS = {
    "pretrained_models/pretrained_weights.torch": "72eab0ea2c5c4518188ede4cf62e98f62eb1e4ef13628c0f20ad3fc56d1bf18d",
    "dataset/generic_hand_model.json": "2eb8029a8e1cedc2cf5b40c14c0955e2004277024df3c6304ce0bb74106a7c31",
    "LICENSE": "336255dc30193e8e15d689d9481bb05673d89055718f3a96923a7ffb99adbbaf",
}

PYTORCH3D_SHIM = """import torch

def so3_exp_map(log_rot, eps=1e-4):
    theta2 = (log_rot * log_rot).sum(-1).clamp(min=eps)
    theta = theta2.sqrt()
    k = log_rot / theta[..., None]
    K = torch.zeros(log_rot.shape[:-1] + (3, 3), dtype=log_rot.dtype)
    K[..., 0, 1] = -k[..., 2]; K[..., 0, 2] = k[..., 1]
    K[..., 1, 0] = k[..., 2];  K[..., 1, 2] = -k[..., 0]
    K[..., 2, 0] = -k[..., 1]; K[..., 2, 1] = k[..., 0]
    I = torch.eye(3, dtype=log_rot.dtype).expand_as(K)
    s = theta.sin()[..., None, None]; c = theta.cos()[..., None, None]
    return I + s * K + (1 - c) * (K @ K)
"""


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def download(url, path, want=None):
    if os.path.isfile(path) and (want is None or sha256(path) == want):
        return
    os.makedirs(os.path.dirname(path), exist_ok=True)
    print(f"[umetrack] downloading {url.split('/')[-1]}", flush=True)
    tmp = path + ".part"
    req = urllib.request.Request(url, headers={"User-Agent": "frametop-umetrack-builder"})
    with urllib.request.urlopen(req, timeout=120) as r, open(tmp, "wb") as f:
        shutil.copyfileobj(r, f, 1 << 20)
    if want and sha256(tmp) != want:
        os.remove(tmp)
        raise SystemExit(f"sha256 mismatch for {url}")
    os.replace(tmp, path)


def fetch_umetrack(work):
    ume = os.path.join(work, "UmeTrack")
    if not all(os.path.isfile(os.path.join(ume, n)) and sha256(os.path.join(ume, n)) == h for n, h in INPUTS.items()):
        zpath = os.path.join(work, f"UmeTrack-{COMMIT[:7]}.zip")
        download(DOWNLOADS["zip"][0], zpath)
        if os.path.isdir(ume):
            shutil.rmtree(ume)
        with zipfile.ZipFile(zpath) as zf:
            top = zf.namelist()[0].split("/")[0]
            zf.extractall(work)
        os.replace(os.path.join(work, top), ume)
        for n, h in INPUTS.items():
            if sha256(os.path.join(ume, n)) != h:
                raise SystemExit(f"UmeTrack {n} sha256 mismatch")
        vp = os.path.join(ume, "lib", "tracker", "video_pose_data.py")
        with open(vp, encoding="utf-8") as f:
            src = f.read()
        with open(vp, "w", encoding="utf-8") as f:
            f.write(src.replace("{int(stream.average_rate)} fps", "{float(stream.average_rate or 0)} fps"))
    for n, (url, h) in DOWNLOADS.items():
        if n != "zip":
            download(url, os.path.join(ume, n), h)
    return ume


def fold_batchnorm(model):
    import numpy as np
    import torch
    import torch.nn as nn

    folded = 0
    for parent in model.modules():
        kids = list(parent.named_children())
        for i, (name, bn) in enumerate(kids):
            if not isinstance(bn, nn.BatchNorm2d):
                continue
            conv = None
            if name.startswith("bn") and isinstance(getattr(parent, "conv" + name[2:], None), nn.Conv2d):
                conv = getattr(parent, "conv" + name[2:])
            elif isinstance(parent, nn.Sequential) and i > 0 and isinstance(kids[i - 1][1], nn.Conv2d):
                conv = kids[i - 1][1]
            if conv is None:
                continue
            w_bn = bn.weight.detach().double().numpy()
            s = w_bn / np.sqrt(bn.running_var.detach().double().numpy() + bn.eps)
            w = conv.weight.detach().double().numpy() * s.reshape(-1, 1, 1, 1)
            b_conv = conv.bias.detach().double().numpy() if conv.bias is not None else 0.0
            b = bn.bias.detach().double().numpy() + (b_conv - bn.running_mean.detach().double().numpy()) * s
            conv.weight = nn.Parameter(torch.from_numpy(w.astype(np.float32)), requires_grad=False)
            conv.bias = nn.Parameter(torch.from_numpy(b.astype(np.float32)), requires_grad=False)
            setattr(parent, name, nn.Identity())
            folded += 1
    return folded


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--work", required=True, help="cache folder for downloads and intermediate exports")
    ap.add_argument("--stage", required=True, help="target staging folder (e.g. ~/.local/share/frametop/hands/umeframe)")
    ap.add_argument("--mediapipe-dir", help="optional folder containing Apache-2.0 MediaPipe ONNX models to copy")
    ap.add_argument("--calib-frames", type=int, default=300, help="recording frames to sample for INT8 calibration")
    args = ap.parse_args()

    work = os.path.abspath(os.path.expanduser(args.work))
    stage = os.path.abspath(os.path.expanduser(args.stage))
    ume_stage = os.path.join(stage, "umetrack")
    os.makedirs(work, exist_ok=True)
    os.makedirs(ume_stage, exist_ok=True)

    ume = fetch_umetrack(work)
    shim_root = os.path.join(work, "umeshim")
    os.makedirs(os.path.join(shim_root, "pytorch3d"), exist_ok=True)
    with open(os.path.join(shim_root, "pytorch3d", "__init__.py"), "w", encoding="utf-8") as f:
        f.write("")
    with open(os.path.join(shim_root, "pytorch3d", "transforms.py"), "w", encoding="utf-8") as f:
        f.write(PYTORCH3D_SHIM)

    sys.path.insert(0, shim_root)
    sys.path.insert(0, ume)

    import numpy as np
    import onnx
    import onnxruntime as ort
    import torch
    import torch.nn as nn
    from lib.models import model_utils
    from lib.models.model_loader import load_pretrained_model
    from lib.models.regressor import _gen_rigid_features
    from onnxruntime.quantization import (
        CalibrationDataReader,
        CalibrationMethod,
        QuantFormat,
        QuantType,
        quantize_static,
    )
    from onnxruntime.quantization.shape_inference import quant_pre_process

    class UmeEnc(nn.Module):
        def __init__(self, m):
            super().__init__()
            self.backbone = m._feature_extractor._image_backbone

        def forward(self, crops):
            return self.backbone(crops)

    class UmeStage03(nn.Module):
        def __init__(self, m):
            super().__init__()
            self.layers = nn.Sequential(*list(m._feature_extractor._image_backbone[0]._layers[:4]))

        def forward(self, crops):
            return self.layers(crops)

    class UmeStage4(nn.Module):
        def __init__(self, m):
            super().__init__()
            bb = m._feature_extractor._image_backbone
            self.s4 = bb[0]._layers[4]
            self.proj = bb[1]

        def forward(self, s3):
            return self.proj(self.s4(s3))

    class UmeHead(nn.Module):
        def __init__(self, m, views):
            super().__init__()
            self.m = m
            self.views = views

        def forward(self, feats, xf_view, xf_canon, mem_in, xf_mem, skel_axes, skel_rest):
            fe = self.m._feature_extractor
            v = self.views
            b = xf_view.shape[0]
            if v == 1:
                img = model_utils.apply_ftl_to_feature_maps(xf_view.reshape(b, 4, 4), feats, fe._ftl_ratio)
            else:
                f = model_utils.apply_ftl_to_feature_maps(xf_view.reshape(b * v, 4, 4), feats, fe._ftl_ratio)
                f = f.reshape(b, v * f.shape[1], f.shape[2], f.shape[3])
                img = model_utils.apply_ftl_to_feature_maps(xf_canon, fe._multi_view_fusion(f), fe._ftl_ratio)
            tm = self.m._temporal
            mem = model_utils.apply_ftl_to_feature_maps(xf_mem, mem_in, tm._temporal_ftl_ratio)
            mem_out, fused = tm.forward_one_step(mem, img)
            skel = self.m._skeleton_enc._layers(torch.cat((skel_axes, skel_rest), dim=-1).reshape(b, -1))
            reg = self.m._regressor_k
            out = torch.flatten(reg._pose_regression_layers(torch.cat([fused, skel], dim=1)), 1)
            r = reg._output_index_ranges
            ja = out[:, r["joint_angles"][0] : r["joint_angles"][1]]
            wp = out[:, r["wrist_xfs"][0] : r["wrist_xfs"][1]].reshape(b, -1, 3)
            sg = torch.clamp(
                nn.functional.softplus(out[:, r["landmark_uncertainty_sigmas"][0] : r["landmark_uncertainty_sigmas"][1]]),
                min=1e-5,
            )
            return ja, wp, sg, mem_out

    class UmeHeadScale(nn.Module):
        def __init__(self, m):
            super().__init__()
            self.m = m

        def forward(self, feats, xf_view, xf_canon, mem_in, xf_mem):
            fe = self.m._feature_extractor
            b = xf_view.shape[0]
            f = model_utils.apply_ftl_to_feature_maps(xf_view.reshape(b * 2, 4, 4), feats, fe._ftl_ratio)
            f = f.reshape(b, 2 * f.shape[1], f.shape[2], f.shape[3])
            img = model_utils.apply_ftl_to_feature_maps(xf_canon, fe._multi_view_fusion(f), fe._ftl_ratio)
            tm = self.m._temporal
            mem = model_utils.apply_ftl_to_feature_maps(xf_mem, mem_in, tm._temporal_ftl_ratio)
            _, fused = tm.forward_one_step(mem, img)
            reg = self.m._regressor_u
            out = torch.flatten(reg._pose_regression_layers(fused), 1)
            r = reg._output_index_ranges
            return torch.exp(out[:, r["skel_scales"][0] : r["skel_scales"][1]].reshape(-1))

    with torch.no_grad():
        m = load_pretrained_model(os.path.join(ume, "pretrained_models", "pretrained_weights.torch")).eval()
        print(f"[umetrack] folded {fold_batchnorm(m)} batch norms", flush=True)
        h, w = m._feature_extractor.output_feature_sizes
        enc = UmeEnc(m).eval()
        torch.onnx.export(
            enc,
            (torch.rand(4, 1, 96, 96),),
            os.path.join(ume_stage, "umetrack_enc.onnx"),
            input_names=["crops"],
            output_names=["feats"],
            dynamic_axes={"crops": {0: "crops"}, "feats": {0: "crops"}},
            opset_version=17,
            dynamo=False,
        )
        stage4 = UmeStage4(m).eval()
        torch.onnx.export(
            stage4,
            (torch.rand(4, 128, 12, 12),),
            os.path.join(ume_stage, "umetrack_stage4.onnx"),
            input_names=["s3"],
            output_names=["feats"],
            dynamic_axes={"s3": {0: "crops"}, "feats": {0: "crops"}},
            opset_version=17,
            dynamo=False,
        )
        for v in (1, 2):
            b = 2
            head = UmeHead(m, v).eval()
            targs = (
                torch.rand(b * v, 72, h, w),
                torch.eye(4).repeat(b, v, 1, 1),
                torch.eye(4).repeat(b, 1, 1),
                torch.zeros(b, 18, h, w),
                torch.eye(4).repeat(b, 1, 1),
                torch.rand(b, 22, 3),
                torch.rand(b, 22, 3),
            )
            names = ["feats", "xf_view", "xf_canon", "mem_in", "xf_mem", "skel_axes", "skel_rest"]
            torch.onnx.export(
                head,
                targs,
                os.path.join(ume_stage, f"umetrack_head_{v}view.onnx"),
                input_names=names,
                output_names=["joint_angles", "wrist_pts", "sigmas", "mem_out"],
                dynamic_axes={n: {0: "batch"} for n in names + ["joint_angles", "wrist_pts", "sigmas", "mem_out"]},
                opset_version=17,
                dynamo=False,
            )
        b = 2
        shead = UmeHeadScale(m).eval()
        sargs = (
            torch.rand(b * 2, 72, h, w),
            torch.eye(4).repeat(b, 2, 1, 1),
            torch.eye(4).repeat(b, 1, 1),
            torch.zeros(b, 18, h, w),
            torch.eye(4).repeat(b, 1, 1),
        )
        snames = ["feats", "xf_view", "xf_canon", "mem_in", "xf_mem"]
        torch.onnx.export(
            shead,
            sargs,
            os.path.join(ume_stage, "umetrack_head_scale.onnx"),
            input_names=snames,
            output_names=["scale"],
            dynamic_axes={n: {0: "batch"} for n in snames + ["scale"]},
            opset_version=17,
            dynamo=False,
        )

    # Export hand model JSON (meters)
    with open(os.path.join(ume, "dataset", "generic_hand_model.json"), encoding="utf-8") as f:
        hm = json.load(f)
    mm = 0.001
    out_hm = {
        "source": "UmeTrack dataset/generic_hand_model.json (CC BY-NC 4.0)",
        "units": "metres; left hand; joint angles in radians",
        "joint_rotation_axes": hm["joint_rotation_axes"],
        "joint_rest_positions": (np.array(hm["joint_rest_positions"]) * mm).tolist(),
        "landmark_rest_positions": (np.array(hm["landmark_rest_positions"]) * mm).tolist(),
        "landmark_rest_bone_indices": hm["landmark_rest_bone_indices"],
        "landmark_rest_bone_weights": hm["landmark_rest_bone_weights"],
        "joint_limits": hm["joint_limits"],
        "wrist_rigid_points": _gen_rigid_features().numpy().tolist(),
    }
    with open(os.path.join(ume_stage, "umetrack_hand_model.json"), "w", encoding="utf-8") as f:
        json.dump(out_hm, f)
    shutil.copy(os.path.join(ume, "LICENSE"), os.path.join(ume_stage, "LICENSE"))

    # Quantize split encoder using cached calibration crops (or sample from the recording).
    calib_pkl = os.path.join(work, "ume_calib.pkl")
    crops = []
    if os.path.isfile(calib_pkl):
        with open(calib_pkl, "rb") as f:
            calib = pickle.load(f)
        for v in (1, 2):
            for feed in calib.get(v, [])[::2]:
                crops.append({"crops": feed["images"].reshape(-1, 1, 96, 96)})
    else:
        from lib.tracker.tracker import HandTracker, HandTrackerOpts, _warp_image
        from lib.tracker.video_pose_data import SyncedImagePoseStream

        stream = SyncedImagePoseStream(os.path.join(ume, f"UmeTrack_data/{REC}.mp4"))
        ref = HandTracker(m, HandTrackerOpts())
        hm_obj = stream._hand_pose_labels.hand_model
        for i, (frame, gt) in enumerate(stream):
            if i >= args.calib_frames:
                break
            cc_map = ref.gen_crop_cameras(
                [v.camera for v in frame.views], stream._hand_pose_labels.camera_angles, hm_obj, gt, 1
            )
            for hand_idx in (0, 1):
                if hand_idx not in cc_map:
                    continue
                imgs = [
                    _warp_image(frame.views[k].camera, cc, frame.views[k].image).astype(np.float32) / 255.0
                    for k, cc in cc_map[hand_idx].items()
                ]
                crops.append({"crops": np.stack(imgs)[:, None, :, :].astype(np.float32)})

    class EncReader(CalibrationDataReader):
        def __init__(self, items):
            self.it = iter(items)

        def get_next(self):
            return next(self.it, None)

    pre = os.path.join(work, "pre_enc.onnx")
    quant_pre_process(os.path.join(ume_stage, "umetrack_enc.onnx"), pre)
    convs = [n.name for n in onnx.load(pre).graph.node if n.op_type == "Conv"]
    keep_float = [c for c in convs if "backbone.0/" not in c or "_layers.0/_layers.0.0" in c]
    quantize_static(
        pre,
        os.path.join(ume_stage, "umetrack_enc_int8.onnx"),
        EncReader(crops),
        quant_format=QuantFormat.QDQ,
        per_channel=True,
        weight_type=QuantType.QInt8,
        activation_type=QuantType.QUInt8,
        op_types_to_quantize=["Conv"],
        nodes_to_exclude=keep_float,
        calibrate_method=CalibrationMethod.MinMax,
    )
    so = ort.SessionOptions()
    so.intra_op_num_threads = 1
    ort.InferenceSession(os.path.join(ume_stage, "umetrack_enc_int8.onnx"), so)

    # Quantize Stage 4 + 1x1 projection ([N, 128, 12, 12] -> [N, 72, 6, 6]) on real Stage 3 features
    # so Phase 2 Hexagon HMX (Stages 0-3) finishes Stage 4 in ~0.8 ms (1 hand) / ~1.5 ms (2 hands) on CPU.
    s03 = UmeStage03(m).eval()
    s3_calib = []
    with torch.no_grad():
        for item in crops:
            s3_calib.append({"s3": s03(torch.from_numpy(item["crops"])).numpy()})
    pre_s4 = os.path.join(work, "pre_stage4.onnx")
    quant_pre_process(os.path.join(ume_stage, "umetrack_stage4.onnx"), pre_s4)
    quantize_static(
        pre_s4,
        os.path.join(ume_stage, "umetrack_stage4_int8.onnx"),
        EncReader(s3_calib),
        quant_format=QuantFormat.QDQ,
        per_channel=True,
        weight_type=QuantType.QInt8,
        activation_type=QuantType.QUInt8,
        op_types_to_quantize=["Conv"],
        calibrate_method=CalibrationMethod.MinMax,
    )
    ort.InferenceSession(os.path.join(ume_stage, "umetrack_stage4_int8.onnx"), so)
    print(f"[umetrack] staged split + stage4 models in {ume_stage} ({len(crops)} calibration batches)", flush=True)

    if args.mediapipe_dir:
        mp_dst = os.path.join(stage, "mediapipe")
        os.makedirs(mp_dst, exist_ok=True)
        for fn in ("palm_detection_lite.onnx", "hand_landmark_lite.onnx", "LICENSE"):
            src = os.path.join(os.path.expanduser(args.mediapipe_dir), fn)
            if os.path.isfile(src):
                shutil.copy(src, os.path.join(mp_dst, fn))
        print(f"[umetrack] staged MediaPipe finder models in {mp_dst}", flush=True)


if __name__ == "__main__":
    main()
