"""Read the two pinned hand model files from a full Quest 3 update ZIP.

The archive's payload.bin is an Android update_engine v2 payload. Its manifest
(update_metadata.proto) describes a stream of replacements for each partition.
On the Quest 3 the two files are contiguous and block-aligned in odm. Find them
by the SHA-256 of their first block, without mounting an untrusted filesystem or
unpacking a whole image. extract.check_inputs still verifies both complete files.
"""
import bz2
import hashlib
import lzma
import struct
import zipfile

import onnxpb   # the release's protobuf wire reader

BLOCK = 4096
MAX_CHUNK = 2 << 20
MAX_ODM = 512 << 20
# First block SHA-256 -> (name, exact byte length) for extract.INPUTS.
STARTS = {
    'c2f6a6d638525da62cde380252355831828772474481ed2f341248ad891ea6b4': ('DPEV32MG.ptez', 4864293),
    '4f2fbeb3d3155a12e85ca927c64a4d4a00917fea46d368e68b2fa8f9aba490dc': ('defaultProfile.msgpack', 196371),
}


def _messages(fields, number):
    for field, wire, value in fields:
        if field == number and wire == onnxpb.LEN:
            yield onnxpb.decode(value)


def _number(fields, number, default=None):
    value = onnxpb.first(fields, number, default)
    if not isinstance(value, int):
        raise ValueError('invalid update manifest')
    return value


def _chunk(kind, data, size):
    # InstallOperation.Type: REPLACE, REPLACE_BZ, REPLACE_XZ. Never apply a patch.
    if kind == 0:
        return data
    if kind == 1:
        decoder = bz2.BZ2Decompressor()
    elif kind == 8:
        decoder = lzma.LZMADecompressor(format=lzma.FORMAT_XZ, memlimit=64 << 20)
    else:
        raise ValueError('this reader needs a full Quest 3 update ZIP')
    raw = decoder.decompress(data, max_length=size + 1)
    if not decoder.eof or decoder.unused_data:
        raise ValueError('invalid compressed block in the Quest 3 update')
    return raw


def _blocks(stream):
    header = stream.read(24)
    if len(header) != 24:
        raise ValueError('truncated update header')
    magic, version, length, signature = struct.unpack('>4sQQI', header)
    if magic != b'CrAU' or version != 2 or length > 512 << 10 or signature > 64 << 10:
        raise ValueError('expected a full Quest 3 update ZIP')
    encoded = stream.read(length)
    if len(encoded) != length:
        raise ValueError('truncated update manifest')
    manifest = onnxpb.decode(encoded)
    # DeltaArchiveManifest.partitions -> PartitionUpdate.partition_name, operations.
    odm = [p for p in _messages(manifest, 13) if onnxpb.first(p, 1) == b'odm']
    if len(odm) != 1 or _number(manifest, 3, BLOCK) != BLOCK:
        raise ValueError('expected one Quest 3 odm partition with 4 KiB blocks')
    base = 24 + length + signature
    end = next_block = 0
    for op in _messages(odm[0], 8):
        offset, length = _number(op, 2, 0), _number(op, 3)
        extents = list(_messages(op, 6))
        if len(extents) != 1 or _number(extents[0], 1, 0) != next_block:
            raise ValueError('unsupported Quest 3 partition layout')
        count = _number(extents[0], 2)
        size = count * BLOCK
        next_block += count
        if not 0 < size <= MAX_CHUNK or next_block * BLOCK > MAX_ODM:
            raise ValueError('invalid Quest 3 partition size')
        if offset < end or not 0 < length <= size or offset + length > 4 << 30:
            raise ValueError('invalid update data range')
        end = offset + length
        stream.seek(base + offset)
        data = stream.read(length)
        if len(data) != length or hashlib.sha256(data).digest() != onnxpb.first(op, 8):
            raise ValueError('damaged Quest 3 update, try downloading the ZIP again')
        raw = _chunk(_number(op, 1), data, size)
        if len(raw) != size:
            raise ValueError('invalid update block size')
        for pos in range(0, size, BLOCK):
            yield raw[pos:pos + BLOCK]


def files(archive, payload):
    """Yield only known names and bounded data. The caller checks the full hashes."""
    if payload.compress_type != zipfile.ZIP_STORED or payload.file_size > 4 << 30:
        raise ValueError('choose the original Quest 3 firmware ZIP')
    with archive.open(payload) as stream:
        blocks = _blocks(stream)
        missing = STARTS.copy()
        for block in blocks:
            match = missing.pop(hashlib.sha256(block).hexdigest(), None)
            if match:
                name, size = match
                data = bytearray(block)
                while len(data) < size:
                    part = next(blocks, None)
                    if part is None:
                        raise ValueError(f'truncated {name} in the update')
                    data.extend(part)
                yield name, data[:size]
                if not missing:
                    return
        name, _ = next(iter(missing.values()))
        raise ValueError(f'no matching {name} in this update. Choose a Quest 3 firmware ZIP from v2.4 to v2.10.0.')
