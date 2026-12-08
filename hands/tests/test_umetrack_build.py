"""Offline tests for hands/quest/umetrack.py and UmeTrack (72, 6, 6) NPU planning in npu/quest."""
import collections
import io
import json
import os
import pickle
import struct
import sys
import tempfile
import unittest
import zipfile

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(REPO, 'hands', 'quest'))
sys.path.insert(0, os.path.join(REPO, 'npu', 'quest'))
import convert  # noqa: E402
import onnxpb  # noqa: E402
import quest_plan  # noqa: E402
import quest_serve  # noqa: E402
import umetrack  # noqa: E402


def _write_fake_torch_zip(path, arrays):
    """Write a minimal PyTorch zip checkpoint readable by umetrack.load_torch_state_dict."""
    # Use the pure-Python pickler so save_global can emit torch.* globals without torch installed.
    class _StorageRef:
        def __init__(self, key, numel):
            self.key, self.numel = key, numel

    class _FloatStorage:
        pass

    def _rebuild_fn(*args):
        raise AssertionError('not called during dump')

    class _TorchPickler(pickle._Pickler):
        dispatch = pickle._Pickler.dispatch.copy()

        def persistent_id(self, obj):
            if isinstance(obj, _StorageRef):
                return ('storage', _FloatStorage, obj.key, 'cpu', obj.numel)
            return None

        def save_global(self, obj, name=None):
            if obj is _FloatStorage:
                self.write(b'ctorch\nFloatStorage\n')
                self.memoize(obj)
                return
            if obj is _rebuild_fn:
                self.write(b'ctorch._utils\n_rebuild_tensor_v2\n')
                self.memoize(obj)
                return
            return super().save_global(obj, name=name)

        dispatch[type(_rebuild_fn)] = save_global
        dispatch[type] = save_global

    class _Tensor:
        def __init__(self, key, shape):
            self.key, self.shape = key, shape

        def __reduce__(self):
            stride = []
            acc = 1
            for d in reversed(self.shape):
                stride.append(acc)
                acc *= d
            stride.reverse()
            return (_rebuild_fn, (_StorageRef(self.key, int(np.prod(self.shape)) if self.shape else 1),
                                  0, self.shape, tuple(stride), False, collections.OrderedDict()))

    sd = collections.OrderedDict()
    blobs = {}
    for idx, (k, arr) in enumerate(arrays.items()):
        a = np.ascontiguousarray(arr, dtype='<f4')
        blobs[str(idx)] = a.tobytes()
        sd[k] = _Tensor(str(idx), a.shape)

    buf = io.BytesIO()
    _TorchPickler(buf, protocol=2).dump(sd)
    with zipfile.ZipFile(path, 'w') as zf:
        zf.writestr('archive/data.pkl', buf.getvalue())
        for key, raw in blobs.items():
            zf.writestr(f'archive/data/{key}', raw)


def _synthetic_umetrack_sd():
    """All keys and shapes of UmeTrack's resnet_layers_2352-f32 checkpoint with small random weights."""
    rng = np.random.default_rng(7)
    sd = {}

    def add_conv(pfx, cout, cin, k, bias=False):
        sd[f'{pfx}.weight'] = rng.normal(0, 0.05, (cout, cin, k, k)).astype(np.float32)
        if bias:
            sd[f'{pfx}.bias'] = rng.normal(0, 0.01, (cout,)).astype(np.float32)

    def add_bn(pfx, c):
        sd[f'{pfx}.weight'] = np.ones(c, np.float32)
        sd[f'{pfx}.bias'] = np.zeros(c, np.float32)
        sd[f'{pfx}.running_mean'] = np.zeros(c, np.float32)
        sd[f'{pfx}.running_var'] = np.ones(c, np.float32)

    def add_block(pfx, cin, cout, ds=False):
        add_conv(f'{pfx}.conv1', cout, cin, 3)
        add_bn(f'{pfx}.bn1', cout)
        add_conv(f'{pfx}.conv2', cout, cout, 3)
        add_bn(f'{pfx}.bn2', cout)
        if ds:
            add_conv(f'{pfx}.downsample.0', cout, cin, 1)
            add_bn(f'{pfx}.downsample.1', cout)

    bb = '_feature_extractor._image_backbone.0._layers'
    add_conv(f'{bb}.0.0', 32, 1, 3, bias=True)
    add_bn(f'{bb}.0.1', 32)
    stage_ch = [(1, 2, 32, 32, False), (2, 3, 32, 64, True), (3, 5, 64, 128, True), (4, 2, 128, 256, True)]
    for st, nb, cin, cout, ds0 in stage_ch:
        for b in range(nb):
            add_block(f'{bb}.{st}.{b}', cin if b == 0 else cout, cout, ds=(b == 0 and ds0))
    add_conv('_feature_extractor._image_backbone.1', 72, 256, 1, bias=True)

    mv = '_feature_extractor._multi_view_fusion'
    add_conv(f'{mv}.0', 108, 144, 1, bias=True)
    add_bn(f'{mv}.1', 108)
    add_conv(f'{mv}.3', 72, 108, 1, bias=True)
    add_bn(f'{mv}.4', 72)
    add_conv(f'{mv}.6', 72, 72, 1, bias=True)

    tm = '_temporal._temporal_module'
    for i in (0, 2, 4):
        add_conv(f'{tm}.{i}', 90, 90, 1, bias=True)

    sd['_skeleton_enc._layers.0.weight'] = rng.normal(0, 0.05, (144, 132)).astype(np.float32)
    sd['_skeleton_enc._layers.0.bias'] = np.zeros(144, np.float32)
    add_bn('_skeleton_enc._layers.2', 4)

    for rp, c, out_c in (('_regressor_k._pose_regression_layers', 76, 62),
                         ('_regressor_u._pose_regression_layers', 72, 63)):
        add_block(f'{rp}.0', c, c)
        add_block(f'{rp}.1', c, c)
        add_conv(f'{rp}.2', out_c, c, 1, bias=True)
    return sd


def _synthetic_generic_hand():
    return json.dumps({
        'joint_rotation_axes': [[1.0, 0.0, 0.0]] * 22,
        'joint_rest_positions': [[10.0, 0.0, 0.0]] * 22,
        'landmark_rest_positions': [[20.0, 0.0, 0.0]] * 21,
        'landmark_rest_bone_indices': [[0, 0, 0]] * 21,
        'landmark_rest_bone_weights': [[1.0, 0.0, 0.0]] * 21,
        'joint_limits': [[-1.0, 1.0]] * 22,
    }).encode('utf-8')


class UmeTrackBuild(unittest.TestCase):
    def test_restricted_unpickler_rejects_arbitrary_global(self):
        tmp = tempfile.mkdtemp(prefix='ft-ume-sec-')
        bad = os.path.join(tmp, 'evil.torch')
        # Craft a pickle referencing os.system inside a PyTorch zip shell.
        payload = b'\x80\x02cos\nsystem\n(X\x04\x00\x00\x00true\ntR.'
        with zipfile.ZipFile(bad, 'w') as zf:
            zf.writestr('archive/data.pkl', payload)
        with self.assertRaisesRegex(ValueError, 'disallowed pickle global'):
            umetrack.load_torch_state_dict(bad)

    def test_fold_bn_matches_conv_then_bn(self):
        rng = np.random.default_rng(1)
        w = rng.normal(size=(4, 2, 3, 3)).astype(np.float32)
        b = rng.normal(size=(4,)).astype(np.float32)
        bw = rng.uniform(0.5, 2.0, size=(4,)).astype(np.float32)
        bb = rng.normal(size=(4,)).astype(np.float32)
        mean = rng.normal(size=(4,)).astype(np.float32)
        var = rng.uniform(0.2, 3.0, size=(4,)).astype(np.float32)
        wf, bf = umetrack.fold_bn(w, b, bw, bb, mean, var)
        x = rng.normal(size=(2, 3, 3)).astype(np.float32)
        raw = np.einsum('oijk,ijk->o', w, x) + b
        want = bw * (raw - mean) / np.sqrt(var + umetrack.BN_EPS) + bb
        got = np.einsum('oijk,ijk->o', wf, x) + bf
        self.assertLess(float(np.abs(got - want).max()), 1e-5)

    def test_hand_model_json_scales_mm_to_metres(self):
        out = json.loads(umetrack.hand_model_json(_synthetic_generic_hand()).decode('utf-8'))
        self.assertEqual(len(out['joint_rest_positions']), 22)
        self.assertAlmostEqual(out['joint_rest_positions'][0][0], 0.01)
        self.assertAlmostEqual(out['landmark_rest_positions'][0][0], 0.02)
        self.assertEqual(len(out['wrist_rigid_points']), 7)

    def test_end_to_end_build_convert_and_npu_plan(self):
        src = tempfile.mkdtemp(prefix='ft-ume-src-')
        out = tempfile.mkdtemp(prefix='ft-ume-out-')
        os.makedirs(os.path.join(src, 'pretrained_models'))
        os.makedirs(os.path.join(src, 'dataset'))
        _write_fake_torch_zip(os.path.join(src, 'pretrained_models', 'pretrained_weights.torch'),
                              _synthetic_umetrack_sd())
        with open(os.path.join(src, 'dataset', 'generic_hand_model.json'), 'wb') as f:
            f.write(_synthetic_generic_hand())
        with open(os.path.join(src, 'LICENSE'), 'wb') as f:
            f.write(b'CC BY-NC 4.0\n')

        meta = umetrack.build(src, out, verify=False, run_convert=True, include_int8=True)
        self.assertEqual(meta['features'], [72, 6, 6])
        for name in ('fwdpe_1view', 'fwdpe_2view', 'fwdpe_scale'):
            for sfx in ('.onnx', '_int8.onnx', '_head.onnx'):
                self.assertTrue(os.path.isfile(os.path.join(out, name + sfx)))
        h2 = onnxpb.Model.load(os.path.join(out, 'fwdpe_2view_head.onnx'))
        self.assertIn(convert.UMETRACK_FEATURES, h2.inputs)
        self.assertNotIn('images', h2.inputs)

        # Full 29-conv UmeTrack backbone lowers cleanly onto npu/quest for batch 1 and 4
        model = quest_serve.load(os.path.join(out, 'quest_backbone.npz'))
        srv = quest_serve.Served(model, b'dummy', chunk=4)
        self.assertEqual(srv.features, (72, 6, 6))
        self.assertEqual(srv.floats, 72 * 6 * 6)
        self.assertEqual(quest_serve.IO.FLOATS, 72 * 6 * 6)
        hdr = struct.unpack('<12I', quest_serve._HEADS[srv.gid])
        self.assertEqual(hdr[1], 4)
        self.assertEqual(hdr[3:6], (72, 6, 6))
        self.assertEqual(hdr[11], 96)
        ref = quest_plan.features(quest_plan.reference(model, quest_plan.stage_input(np.zeros((96, 96), np.float32))),
                                  srv.features)
        self.assertEqual(ref.shape, (72, 6, 6))


if __name__ == '__main__':
    unittest.main()
