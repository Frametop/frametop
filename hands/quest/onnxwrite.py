"""Writes an ONNX model from scratch, in the standard library and numpy (onnxpb.py's wire format).

The release image has numpy but not the onnx package, so build.py writes the Quest model's graphs with
this. Only what those graphs need: float, uint8, int8, int32 and int64 tensors, initializers, and
int, ints and float attributes. The same calls write the same bytes, so a build can be pinned by sha256.

  g = Graph('fwdpe')
  x = g.input('images', ['hands', 2, 96, 96])
  y = g.node('Conv', [x, g.const('w', w), g.const('b', b)], pads=[1, 1, 1, 1])
  g.output(y, ['hands', 60, 4, 4])
  data = g.model()
"""
import struct

import numpy as np

import onnxpb
from onnxpb import LEN, VARINT, I32, encode

ELEM = {np.dtype(np.float32): 1, np.dtype(np.uint8): 2, np.dtype(np.int8): 3, np.dtype(np.int32): 6,
        np.dtype(np.int64): 7}
ATTR_TYPE_FLOAT, ATTR_TYPE_INT, ATTR_TYPE_INTS = 1, 2, 7
ATTR_TYPE_FIELD = 20
GRAPH_NAME = 2
MODEL_IR, MODEL_PRODUCER, MODEL_OPSET = 1, 2, 8
IR_VERSION, OPSET = 8, 17


def tensor_proto(name, array):
    a = np.asarray(array)
    if a.dtype not in ELEM:
        raise ValueError(f'{name}: no ONNX type for {a.dtype}')
    fields = [(onnxpb.TENSOR_DIMS, VARINT, int(d)) for d in a.shape]
    fields += [(onnxpb.TENSOR_TYPE, VARINT, ELEM[a.dtype]), (onnxpb.TENSOR_NAME, LEN, name.encode()),
               (onnxpb.TENSOR_RAW, LEN, np.ascontiguousarray(a, a.dtype.newbyteorder('<')).tobytes())]
    return encode(fields)


def attribute(name, value):
    fields = [(onnxpb.ATTR_NAME, LEN, name.encode())]
    if isinstance(value, float):
        fields += [(onnxpb.ATTR_F, I32, struct.pack('<f', value)), (ATTR_TYPE_FIELD, VARINT, ATTR_TYPE_FLOAT)]
    elif isinstance(value, int):
        fields += [(onnxpb.ATTR_I, VARINT, value), (ATTR_TYPE_FIELD, VARINT, ATTR_TYPE_INT)]
    elif isinstance(value, (list, tuple)):
        fields += [(onnxpb.ATTR_INTS, VARINT, int(v)) for v in value] + [(ATTR_TYPE_FIELD, VARINT, ATTR_TYPE_INTS)]
    else:
        raise ValueError(f'attribute {name}: {type(value).__name__}')
    return encode(fields)


class Graph:
    def __init__(self, name):
        self.name = name
        self.nodes, self.inits, self.inputs, self.outputs = [], [], [], []
        self.consts = {}
        self.count = 0

    def input(self, name, shape):
        self.inputs.append(onnxpb.value_info(name, shape))
        return name

    def output(self, name, shape):
        self.outputs.append(onnxpb.value_info(name, shape))
        return name

    def const(self, name, array):
        """An initializer; the same name twice must be the same array."""
        if name in self.consts:
            if not np.array_equal(self.consts[name], array):
                raise ValueError(f'{name}: two different constants')
            return name
        self.consts[name] = np.asarray(array)
        self.inits.append(tensor_proto(name, array))
        return name

    def node(self, op, inputs, out=None, **attrs):
        """Adds a node with one output (named `out`, or a fresh name) and returns that name."""
        self.count += 1
        out = out or f'{op.lower()}_{self.count}'
        fields = [(onnxpb.NODE_INPUT, LEN, i.encode()) for i in inputs]
        fields += [(onnxpb.NODE_OUTPUT, LEN, out.encode()), (onnxpb.NODE_NAME, LEN, f'n{self.count}_{op}'.encode()),
                   (onnxpb.NODE_OP, LEN, op.encode())]
        fields += [(onnxpb.NODE_ATTR, LEN, attribute(k, v)) for k, v in sorted(attrs.items())]
        self.nodes.append(encode(fields))
        return out

    def model(self, producer='frametop-quest'):
        graph = [(onnxpb.GRAPH_NODE, LEN, n) for n in self.nodes]
        graph.append((GRAPH_NAME, LEN, self.name.encode()))
        graph += [(onnxpb.GRAPH_INITIALIZER, LEN, t) for t in self.inits]
        graph += [(onnxpb.GRAPH_INPUT, LEN, v) for v in self.inputs]
        graph += [(onnxpb.GRAPH_OUTPUT, LEN, v) for v in self.outputs]
        opset = encode([(1, LEN, b''), (2, VARINT, OPSET)])
        return encode([(MODEL_IR, VARINT, IR_VERSION), (MODEL_PRODUCER, LEN, producer.encode()),
                       (onnxpb.MODEL_GRAPH, LEN, encode(graph)), (MODEL_OPSET, LEN, opset)])
