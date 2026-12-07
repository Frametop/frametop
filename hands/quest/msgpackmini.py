"""A MessagePack reader, standard library only: what UmeFrame's meta_hand_model.py asks of msgpack.

The release image has no msgpack package. build.py puts this module in its place while that script reads
the Quest's defaultProfile.msgpack, so `unpackb(data, raw=False, strict_map_key=False)` must decode the
way msgpack-python does: str as str, bin as bytes, float32 widened to a Python float, maps as dicts.
"""
import struct


class ExtType(tuple):
    """An ext value: (code, data)."""


def unpackb(data, raw=False, strict_map_key=True, **_):
    value, end = _read(memoryview(bytes(data)), 0, raw)
    if end != len(data):
        raise ValueError(f'msgpack: {len(data) - end} bytes after the value')
    return value


def _read(b, i, raw):
    t = b[i]
    i += 1
    if t <= 0x7F:
        return t, i
    if t >= 0xE0:
        return t - 0x100, i
    if 0x80 <= t <= 0x8F:
        return _map(b, i, t & 0x0F, raw)
    if 0x90 <= t <= 0x9F:
        return _array(b, i, t & 0x0F, raw)
    if 0xA0 <= t <= 0xBF:
        return _str(b, i, t & 0x1F, raw)
    fixed = {0xC0: None, 0xC2: False, 0xC3: True}
    if t in fixed:
        return fixed[t], i
    sized = {0xC4: ('B', 'bin'), 0xC5: ('>H', 'bin'), 0xC6: ('>I', 'bin'),
             0xD9: ('B', 'str'), 0xDA: ('>H', 'str'), 0xDB: ('>I', 'str'),
             0xDC: ('>H', 'array'), 0xDD: ('>I', 'array'), 0xDE: ('>H', 'map'), 0xDF: ('>I', 'map')}
    if t in sized:
        fmt, kind = sized[t]
        (n,) = struct.unpack_from(fmt, b, i)
        i += struct.calcsize(fmt)
        if kind == 'bin':
            return bytes(b[i:i + n]), i + n
        return {'str': _str, 'array': _array, 'map': _map}[kind](b, i, n, raw)
    numbers = {0xCA: '>f', 0xCB: '>d', 0xCC: 'B', 0xCD: '>H', 0xCE: '>I', 0xCF: '>Q',
               0xD0: 'b', 0xD1: '>h', 0xD2: '>i', 0xD3: '>q'}
    if t in numbers:
        fmt = numbers[t]
        (v,) = struct.unpack_from(fmt, b, i)
        return v, i + struct.calcsize(fmt)
    exts = {0xD4: 1, 0xD5: 2, 0xD6: 4, 0xD7: 8, 0xD8: 16}
    if t in exts or t in (0xC7, 0xC8, 0xC9):
        if t in exts:
            n = exts[t]
        else:
            fmt = {0xC7: 'B', 0xC8: '>H', 0xC9: '>I'}[t]
            (n,) = struct.unpack_from(fmt, b, i)
            i += struct.calcsize(fmt)
        (code,) = struct.unpack_from('b', b, i)
        return ExtType((code, bytes(b[i + 1:i + 1 + n]))), i + 1 + n
    raise ValueError(f'msgpack: unknown type byte {t:#x} at {i - 1}')


def _str(b, i, n, raw):
    s = bytes(b[i:i + n])
    return (s if raw else s.decode()), i + n


def _array(b, i, n, raw):
    out = []
    for _ in range(n):
        v, i = _read(b, i, raw)
        out.append(v)
    return out, i


def _map(b, i, n, raw):
    out = {}
    for _ in range(n):
        k, i = _read(b, i, raw)
        v, i = _read(b, i, raw)
        out[tuple(k) if isinstance(k, list) else k] = v
    return out, i
