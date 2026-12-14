"""Offline firmware ZIP imports with a tiny Android update payload and synthetic model files."""
import bz2
import hashlib
import lzma
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import warnings
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'quest'))
import extract
import onnxpb
import questota


def message(*fields):
    return onnxpb.encode([(n, onnxpb.VARINT if isinstance(v, int) else onnxpb.LEN, v) for n, v in fields])


def payload(chunks, partition=b'odm', count=1):
    """One 4 KiB extent per operation, with a signature and other data before odm."""
    data = bytearray(b'other partition')
    ops = []
    for block, (kind, raw) in enumerate(chunks):
        packed = {1: bz2.compress, 8: lzma.compress}.get(kind, bytes)(raw)
        extent = message((1, block), (2, count))
        ops.append((8, message((1, kind), (2, len(data)), (3, len(packed)), (6, extent),
                               (8, hashlib.sha256(packed).digest()))))
        data.extend(packed)
    manifest = message((3, 4096), (13, message((1, b'boot'))), (13, message((1, partition), *ops)))
    return struct.pack('>4sQQI', b'CrAU', 2, len(manifest), 3) + manifest + b'sig' + data


class FirmwareTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.src = self.root / 'renamed.zip'
        self.out = self.root / 'firmware'
        self.out.mkdir()
        self.model = b'm' * 4096 + b'tail'
        self.profile = b'p' * 4096
        self.files = {'DPEV32MG.ptez': self.model, 'defaultProfile.msgpack': self.profile}
        starts = {hashlib.sha256(data[:4096]).hexdigest(): (name, len(data)) for name, data in self.files.items()}
        inputs = {name: (extract.INPUTS[name][0], hashlib.sha256(data).hexdigest()) for name, data in self.files.items()}
        self.enterContext(patch.object(questota, 'STARTS', starts))
        self.enterContext(patch.object(extract, 'INPUTS', inputs))
        self.chunks = [(8, bytes(4096)), (1, self.profile), (0, self.model[:4096]), (8, b'tail'.ljust(4096, b'!'))]

    def read(self, data, duplicate=False):
        with zipfile.ZipFile(self.src, 'w') as z:
            z.writestr('payload.bin', data)
            if duplicate:
                with warnings.catch_warnings():
                    warnings.simplefilter('ignore', UserWarning)
                    z.writestr('payload.bin', data)
        extract.read_export(self.src, self.out)

    def test_reads_only_the_two_files_across_replacement_boundaries(self):
        self.read(payload(self.chunks))
        self.assertEqual({p.name: p.read_bytes() for p in self.out.iterdir()}, self.files)
        for p in self.out.iterdir():
            self.assertEqual(p.stat().st_mode & 0o777, 0o600)

    def test_first_block_is_not_enough_to_pass_the_firmware_check(self):
        self.chunks[-1] = (8, bytes(4096))
        with self.assertRaises(extract.Stop) as error:
            self.read(payload(self.chunks))
        self.assertEqual(error.exception.code, extract.EXIT_FIRMWARE)

    def test_older_firmware_names_the_missing_model(self):
        with self.assertRaisesRegex(extract.Stop, 'DPEV32MG.*v2.4'):
            self.read(payload(self.chunks[:2]))

    def test_installer_uses_its_own_reader_with_a_runtime_only_release(self):
        # The release's build and convert put their own directory first on sys.path.
        bundled, old = self.root / 'bundle', self.root / 'release'
        bundled.mkdir()
        old.mkdir()
        source = Path(extract.__file__).parent
        for name in ('extract.py', 'fwexport.py', 'questota.py'):
            shutil.copy(source / name, bundled)
        for name in ('build.py', 'convert.py'):
            shutil.copy(source / name, old)
        (old / 'fwexport.py').write_text('raise RuntimeError("loaded the old reader")')
        with zipfile.ZipFile(self.src, 'w') as z:
            z.writestr('payload.bin', payload(self.chunks))
        env = dict(os.environ, PYTHONPATH=os.pathsep.join(map(str, (old, source))))
        result = subprocess.run([sys.executable, str(bundled / 'extract.py'), '--out', str(self.out),
                                 '--export', str(self.src)], env=env, capture_output=True, text=True, timeout=30)
        # Synthetic model bytes must reach the new reader and stop before the decoder download.
        self.assertIn('no matching DPEV32MG.ptez', result.stdout, result.stderr)
        self.assertFalse(list(self.out.iterdir()))

    def test_rejects_duplicate_payload(self):
        with self.assertRaisesRegex(extract.Stop, 'more than one payload'):
            self.read(payload(self.chunks), duplicate=True)

    def test_bad_payloads_stop_before_writing(self):
        bad_hash = payload(self.chunks[:1])[:-1] + b'!'
        for data in (b'CrAU', struct.pack('>4sQQI', b'CrAU', 2, 1, 0) + b'\x80',
                     payload(self.chunks, partition=b'vendor'), bad_hash, payload([(3, bytes(4096))]),
                     payload(self.chunks, count=513), payload([(8, bytes(4097))]), payload([(1, bytes(4097))])):
            with self.subTest(header=data[:32]), self.assertRaises(extract.Stop):
                self.read(data)
            self.assertFalse(list(self.out.iterdir()))


if __name__ == '__main__':
    unittest.main()
