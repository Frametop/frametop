"""The few parts of ONNX's protobuf format the Quest converter needs, in the standard library and numpy.

The release image has numpy but not the onnx package, and a user's model is converted on the headset,
so this reads and writes the wire format itself (onnx/onnx.proto, proto2). A message decodes to a list
of fields (number, wire type, value) in file order: varints as ints, length-delimited fields as bytes,
fixed32/fixed64 as their raw bytes. Encoding the same list gives back the same bytes, so a graph keeps
every field this module doesn't understand.
"""
import struct

import numpy as np

VARINT, I64, LEN, I32 = 0, 1, 2, 5

# onnx.proto field numbers
MODEL_GRAPH = 7
GRAPH_NODE, GRAPH_INITIALIZER, GRAPH_INPUT, GRAPH_OUTPUT, GRAPH_VALUE_INFO = 1, 5, 11, 12, 13
NODE_INPUT, NODE_OUTPUT, NODE_NAME, NODE_OP, NODE_ATTR = 1, 2, 3, 4, 5
ATTR_NAME, ATTR_F, ATTR_I, ATTR_S, ATTR_T, ATTR_INTS = 1, 2, 3, 4, 5, 8
TENSOR_DIMS, TENSOR_TYPE, TENSOR_FLOATS, TENSOR_INT32S, TENSOR_INT64S, TENSOR_NAME, TENSOR_RAW = 1, 2, 4, 5, 7, 8, 9
TENSOR_DATA_LOCATION = 14
VI_NAME, VI_TYPE = 1, 2

DTYPES = {1: np.float32, 2: np.uint8, 3: np.int8, 5: np.int16, 6: np.int32, 7: np.int64, 9: np.bool_,
          10: np.float16, 11: np.float64}
FLOAT = 1


def _varint(buf, i):
    v = shift = 0
    while True:
        b = buf[i]
        i += 1
        v |= (b & 0x7F) << shift
        if b < 0x80:
            return v, i
        shift += 7
        if shift > 63:
            raise ValueError('varint too long')


def decode(buf):
    """[(field, wire, value)] of one message."""
    out, i, n = [], 0, len(buf)
    mv = memoryview(buf)
    while i < n:
        key, i = _varint(buf, i)
        field, wire = key >> 3, key & 7
        if wire == VARINT:
            v, i = _varint(buf, i)
        elif wire == LEN:
            size, i = _varint(buf, i)
            if i + size > n:
                raise ValueError('truncated field')
            v, i = bytes(mv[i:i + size]), i + size
        elif wire == I64:
            v, i = bytes(mv[i:i + 8]), i + 8
        elif wire == I32:
            v, i = bytes(mv[i:i + 4]), i + 4
        else:
            raise ValueError(f'wire type {wire}')
        if i > n:
            raise ValueError('truncated field')
        out.append((field, wire, v))
    return out


def _put_varint(v):
    if v < 0:
        v += 1 << 64
    out = bytearray()
    while True:
        b = v & 0x7F
        v >>= 7
        if v:
            out.append(b | 0x80)
        else:
            out.append(b)
            return bytes(out)


def encode(fields):
    parts = []
    for field, wire, v in fields:
        parts.append(_put_varint(field << 3 | wire))
        if wire == VARINT:
            parts.append(_put_varint(v))
        elif wire == LEN:
            parts.append(_put_varint(len(v)))
            parts.append(v)
        else:
            parts.append(v)
    return b''.join(parts)


def first(fields, number, default=None):
    return next((v for f, _, v in fields if f == number), default)


def strings(fields, number):
    return [v.decode() for f, _, v in fields if f == number]


def _ints(fields, number):
    """A repeated int64 field, packed or not."""
    out = []
    for f, wire, v in fields:
        if f != number:
            continue
        if wire == VARINT:
            out.append(v - (1 << 64) if v >> 63 else v)
        else:
            i = 0
            while i < len(v):
                x, i = _varint(v, i)
                out.append(x - (1 << 64) if x >> 63 else x)
    return out


def tensor(buf):
    """A TensorProto's values as a numpy array (raw_data, float_data, int32_data or int64_data)."""
    t = decode(buf)
    if first(t, TENSOR_DATA_LOCATION, 0):
        raise ValueError('external tensor data is not supported')
    dims = _ints(t, TENSOR_DIMS)
    code = first(t, TENSOR_TYPE)
    if code not in DTYPES:
        raise ValueError(f'tensor type {code}')
    dtype = np.dtype(DTYPES[code]).newbyteorder('<')
    raw = first(t, TENSOR_RAW)
    if raw is not None:
        a = np.frombuffer(raw, dtype)
    elif code == FLOAT:
        a = np.concatenate([np.frombuffer(v, '<f4') if w == LEN else np.frombuffer(v, '<f4')
                            for f, w, v in t if f == TENSOR_FLOATS] or [np.zeros(0, '<f4')])
    elif code == 7:
        a = np.array(_ints(t, TENSOR_INT64S), np.int64)
    else:
        a = np.array(_ints(t, TENSOR_INT32S), np.int64).astype(dtype)
    size = int(np.prod(dims)) if dims else 1
    if a.size != size:
        raise ValueError(f'tensor holds {a.size} values for dims {dims}')
    return a.reshape(dims).astype(dtype.newbyteorder('='))


class Node:
    """A NodeProto: its fields, and the parts the converter reads."""

    def __init__(self, raw):
        self.raw = raw
        f = decode(raw)
        self.inputs = strings(f, NODE_INPUT)
        self.outputs = strings(f, NODE_OUTPUT)
        self.op = (first(f, NODE_OP) or b'').decode()
        self.name = (first(f, NODE_NAME) or b'').decode()
        self.attrs = {}
        for a in (decode(v) for n, _, v in f if n == NODE_ATTR):
            name = first(a, ATTR_NAME).decode()
            if first(a, ATTR_T) is not None:
                self.attrs[name] = tensor(first(a, ATTR_T))
            elif any(n == ATTR_INTS for n, _, _ in a):
                self.attrs[name] = _ints(a, ATTR_INTS)
            elif first(a, ATTR_I) is not None:
                v = first(a, ATTR_I)
                self.attrs[name] = v - (1 << 64) if v >> 63 else v
            elif first(a, ATTR_F) is not None:
                self.attrs[name] = struct.unpack('<f', first(a, ATTR_F))[0]
            elif first(a, ATTR_S) is not None:
                self.attrs[name] = first(a, ATTR_S)


    def with_input(self, old, new):
        """This node's bytes with every input OLD read as NEW."""
        return encode([(f, w, new.encode() if f == NODE_INPUT and v == old.encode() else v)
                       for f, w, v in decode(self.raw)])


class Model:
    """A ModelProto, with its graph's nodes and every constant (Constant nodes and initializers)."""

    def __init__(self, data):
        self.fields = decode(data)
        graph = first(self.fields, MODEL_GRAPH)
        if graph is None:
            raise ValueError('not an ONNX model (no graph)')
        self.graph = decode(graph)
        self.nodes = [Node(v) for f, _, v in self.graph if f == GRAPH_NODE]
        self.consts = {}
        for n in self.nodes:
            if n.op == 'Constant' and 'value' in n.attrs:
                self.consts[n.outputs[0]] = n.attrs['value']
        for f, _, v in self.graph:
            if f == GRAPH_INITIALIZER:
                name = (first(decode(v), TENSOR_NAME) or b'').decode()
                self.consts[name] = tensor(v)
        self.inputs = [first(decode(v), VI_NAME).decode() for f, _, v in self.graph if f == GRAPH_INPUT]
        self.outputs = [first(decode(v), VI_NAME).decode() for f, _, v in self.graph if f == GRAPH_OUTPUT]

    @classmethod
    def load(cls, path):
        with open(path, 'rb') as f:
            return cls(f.read())

    def producer(self):
        return {o: n for n in self.nodes for o in n.outputs}

    def cut(self, new_input, shape, rewire=None):
        """This model with `new_input` as a graph input of `shape` (ints, or strings for named dims)
        and only the nodes the outputs still need: everything that made `new_input` is dropped, and
        so are graph inputs nothing reads any more and the value_info entries (shape hints).
        `rewire` ({old: new}) makes the kept nodes read tensor `new` where they read `old`."""
        prod = self.producer()
        if new_input not in prod:
            raise ValueError(f'{new_input} is not made by any node')
        keep, todo = set(), list(self.outputs)
        seen = set()
        while todo:
            t = todo.pop()
            if t in seen or t == new_input:
                continue
            seen.add(t)
            n = prod.get(t)
            if n is None:
                continue
            if id(n) not in keep:
                keep.add(id(n))
                todo.extend(i for i in n.inputs if i)
        rewire = rewire or {}
        nodes = [n for n in self.nodes if id(n) in keep]
        raws = [n.raw for n in nodes]
        for old, new in rewire.items():
            raws = [Node(r).with_input(old, new) if old in Node(r).inputs else r for r in raws]
        read = {i for r in raws for i in Node(r).inputs}
        fields = []
        for f, w, v in self.graph:
            if f == GRAPH_NODE or f == GRAPH_VALUE_INFO:
                continue
            if f == GRAPH_INPUT and first(decode(v), VI_NAME).decode() not in read:
                continue
            if f == GRAPH_INITIALIZER and (first(decode(v), TENSOR_NAME) or b'').decode() not in read:
                continue
            fields.append((f, w, v))
        fields += [(GRAPH_NODE, LEN, r) for r in raws]
        fields.append((GRAPH_INPUT, LEN, value_info(new_input, shape)))
        model = [(f, w, encode(fields) if f == MODEL_GRAPH else v) for f, w, v in self.fields]
        return encode(model)


def value_info(name, shape, elem=FLOAT):
    dims = []
    for d in shape:
        dims.append((1, LEN, encode([(2, LEN, d.encode())] if isinstance(d, str) else [(1, VARINT, int(d))])))
    tensor_type = encode([(1, VARINT, elem), (2, LEN, encode(dims))])
    return encode([(VI_NAME, LEN, name.encode()), (VI_TYPE, LEN, encode([(1, LEN, tensor_type)]))])
