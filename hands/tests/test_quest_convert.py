#!/usr/bin/env python3
"""Tests for hands/quest/convert.py's heads: Meta's models read the views' and hands' counts from the
images' shape, which the heads take from xf_view instead (shape_source), so the cut heads need no images.
A made-up graph, written with onnxpb's own encoder: no Meta files and no ONNX package.

  python3 hands/tests/test_quest_convert.py
"""
import os
import sys
import unittest

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), 'quest'))
import convert  # noqa: E402
import onnxpb as pb  # noqa: E402

F = convert.FEATURES


def node(op, inputs, outputs):
    return pb.encode([*((pb.NODE_INPUT, pb.LEN, i.encode()) for i in inputs),
                      *((pb.NODE_OUTPUT, pb.LEN, o.encode()) for o in outputs), (pb.NODE_OP, pb.LEN, op.encode())])


def const(name, value):
    a = np.asarray(value, np.int64)
    return pb.encode([*((pb.TENSOR_DIMS, pb.VARINT, d) for d in a.shape), (pb.TENSOR_TYPE, pb.VARINT, 7),
                      (pb.TENSOR_NAME, pb.LEN, name.encode()), (pb.TENSOR_RAW, pb.LEN, a.astype('<i8').tobytes())])


def model(reader=('Gather', 0)):
    """images -> Reshape -> Relu -> FEATURES -> Mul by the images' size (READER of Shape(images)) -> out."""
    op, index = reader
    graph = [(pb.GRAPH_INPUT, pb.LEN, pb.value_info('images', ['H', 2, 96, 96])),
             (pb.GRAPH_INPUT, pb.LEN, pb.value_info('xf_view', ['H', 2, 4, 4])),
             (pb.GRAPH_INITIALIZER, pb.LEN, const('shp', [-1, 1, 96, 96])),
             (pb.GRAPH_INITIALIZER, pb.LEN, const('idx', index)),
             (pb.GRAPH_NODE, pb.LEN, node('Reshape', ['images', 'shp'], ['r'])),
             (pb.GRAPH_NODE, pb.LEN, node('Relu', ['r'], [F])),
             (pb.GRAPH_NODE, pb.LEN, node('Shape', ['images'], ['s'])),
             (pb.GRAPH_NODE, pb.LEN, node(op, ['s', 'idx'], ['n'])),
             (pb.GRAPH_NODE, pb.LEN, node('Mul', [F, 'n'], ['out'])),
             (pb.GRAPH_OUTPUT, pb.LEN, pb.value_info('out', ['H']))]
    return pb.Model(pb.encode([(pb.MODEL_GRAPH, pb.LEN, pb.encode(graph))]))


class Heads(unittest.TestCase):
    def test_the_head_reads_its_sizes_from_xf_view(self):
        m = model()
        self.assertEqual(convert.shape_source(m), {'images': 'xf_view'})
        head = pb.Model(m.cut(F, ['hands_views', 60, 4, 4], convert.shape_source(m)))
        self.assertEqual(sorted(head.inputs), sorted(['xf_view', F]))
        self.assertEqual([(n.op, n.inputs) for n in head.nodes],
                         [('Shape', ['xf_view']), ('Gather', ['s', 'idx']), ('Mul', [F, 'n'])])
        self.assertEqual(head.outputs, ['out'])

    def test_the_views_dimension_is_shared_too(self):
        self.assertEqual(convert.shape_source(model(('Gather', 1))), {'images': 'xf_view'})

    def test_a_dimension_xf_view_does_not_share_is_refused(self):
        with self.assertRaisesRegex(ValueError, 'shape'):
            convert.shape_source(model(('Gather', 2)))

    def test_any_other_read_of_the_shape_is_refused(self):
        with self.assertRaisesRegex(ValueError, 'shape'):
            convert.shape_source(model(('Slice', 0)))

    def test_without_the_rewire_the_head_still_needs_images(self):
        head = pb.Model(model().cut(F, ['hands_views', 60, 4, 4]))
        self.assertIn('images', head.inputs)

    def test_detects_umetrack_backbone_node(self):
        uf = convert.UMETRACK_FEATURES
        graph = [(pb.GRAPH_INPUT, pb.LEN, pb.value_info('images', ['H', 2, 96, 96])),
                 (pb.GRAPH_INPUT, pb.LEN, pb.value_info('xf_view', ['H', 2, 4, 4])),
                 (pb.GRAPH_INITIALIZER, pb.LEN, const('shp', [-1, 1, 96, 96])),
                 (pb.GRAPH_NODE, pb.LEN, node('Reshape', ['images', 'shp'], ['r'])),
                 (pb.GRAPH_NODE, pb.LEN, node('Relu', ['r'], [uf])),
                 (pb.GRAPH_NODE, pb.LEN, node('Relu', [uf], ['out'])),
                 (pb.GRAPH_OUTPUT, pb.LEN, pb.value_info('out', ['H']))]
        m = pb.Model(pb.encode([(pb.MODEL_GRAPH, pb.LEN, pb.encode(graph))]))
        self.assertEqual(convert.detect_backbone(m), (uf, convert.UMETRACK_FEATURE_SHAPE))
        head = pb.Model(m.cut(uf, ['hands_views', *convert.UMETRACK_FEATURE_SHAPE]))
        self.assertEqual(head.inputs, [uf])



class DamagedFiles(unittest.TestCase):
    """A cut-off or damaged model file ends in convert.py's one-line message for Frametop Settings, not a
    traceback."""
    def run_main(self, data):
        import contextlib
        import io
        import tempfile
        folder = tempfile.mkdtemp()
        for name in convert.MODELS:
            with open(os.path.join(folder, f'fwdpe_{name}.onnx'), 'wb') as f:
                f.write(data)
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            code = convert.main(['convert.py', folder])
        return code, err.getvalue()

    def test_cut_off(self):
        whole = pb.encode([(pb.MODEL_GRAPH, pb.LEN, b'x' * 40)])
        code, err = self.run_main(whole[:5])
        self.assertEqual((code, err), (1, 'convert.py: truncated field\n'))

    def test_a_float_attribute_of_the_wrong_size(self):
        attr = pb.encode([(pb.ATTR_NAME, pb.LEN, b'alpha'), (pb.ATTR_F, pb.LEN, b'xx')])
        n = pb.encode([(pb.NODE_OP, pb.LEN, b'LeakyRelu'), (pb.NODE_ATTR, pb.LEN, attr)])
        code, err = self.run_main(pb.encode([(pb.MODEL_GRAPH, pb.LEN, pb.encode([(pb.GRAPH_NODE, pb.LEN, n)]))]))
        self.assertEqual(code, 1)
        self.assertIn('cut off or not an ONNX model', err)


    def test_a_number_too_big_for_int64(self):
        t = pb.encode([(pb.TENSOR_DIMS, pb.VARINT, 1), (pb.TENSOR_TYPE, pb.VARINT, 7),
                       (pb.TENSOR_NAME, pb.LEN, b'big'), (pb.TENSOR_INT64S, pb.LEN, b'\x80' * 9 + b'\x7f')])
        code, err = self.run_main(pb.encode([(pb.MODEL_GRAPH, pb.LEN,
                                              pb.encode([(pb.GRAPH_INITIALIZER, pb.LEN, t)]))]))
        self.assertEqual(code, 1)
        self.assertNotIn('Traceback', err)
        self.assertTrue(err.startswith('convert.py: '), err)


if __name__ == '__main__':
    unittest.main()
