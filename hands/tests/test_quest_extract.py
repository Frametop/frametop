#!/usr/bin/env python3
"""Tests for taking the Quest 3 hand model off a Quest (hands/quest/extract.py) and the pieces it builds with:
msgpackmini.py (msgpack without the package), onnxwrite.py (ONNX without the package) and umeframe.py (the
pinned decoders). No Quest, no adb, no network and no Meta files: adb, the download and the build are fakes.

  python3 hands/tests/test_quest_extract.py
"""
import hashlib
import io
import json
import os
import struct
import sys
import tempfile
import unittest
import unittest.mock
from contextlib import redirect_stdout

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), 'quest'))
import extract  # noqa: E402
import msgpackmini  # noqa: E402
import onnxpb  # noqa: E402
import umeframe  # noqa: E402
from onnxwrite import Graph  # noqa: E402


class MsgpackTest(unittest.TestCase):
    def test_reads_what_meta_hand_model_reads(self):
        # {"a": [1, -3, 2.5 (float32), None, True], 7: b"\x01\x02", "s": "x" * 40, "big": 70000}
        data = (b'\x84' + b'\xa1a' + b'\x95\x01\xfd\xca' + struct.pack('>f', 2.5) + b'\xc0\xc3'
                + b'\x07' + b'\xc4\x02\x01\x02' + b'\xa1s' + b'\xd9\x28' + b'x' * 40
                + b'\xa3big' + b'\xce' + struct.pack('>I', 70000))
        self.assertEqual(msgpackmini.unpackb(data, raw=False, strict_map_key=False),
                         {'a': [1, -3, 2.5, None, True], 7: b'\x01\x02', 's': 'x' * 40, 'big': 70000})

    def test_raw_keeps_bytes_and_ext(self):
        self.assertEqual(msgpackmini.unpackb(b'\xa2hi', raw=True), b'hi')
        self.assertEqual(msgpackmini.unpackb(b'\xd4\x05\x09'), (5, b'\x09'))

    def test_trailing_bytes_and_unknown_types_fail(self):
        with self.assertRaises(ValueError):
            msgpackmini.unpackb(b'\x01\x02')
        with self.assertRaises(ValueError):
            msgpackmini.unpackb(b'\xc1')


class OnnxWriteTest(unittest.TestCase):
    def graph(self):
        g = Graph('t')
        x = g.input('x', ['n', 2])
        y = g.node('Mul', [x, g.const('k', np.array([2, 3], np.float32))], alpha=0.5, axes=[0, 1], keep=1)
        g.output(g.node('Relu', [y], out='y'), ['n', 2])
        return g

    def test_onnxpb_reads_it_back(self):
        m = onnxpb.Model(self.graph().model())
        self.assertEqual([n.op for n in m.nodes], ['Mul', 'Relu'])
        self.assertEqual((m.inputs, m.outputs), (['x'], ['y']))
        np.testing.assert_array_equal(m.consts['k'], [2, 3])
        self.assertEqual(m.nodes[0].attrs['axes'], [0, 1])
        self.assertEqual(m.nodes[0].attrs['keep'], 1)
        self.assertAlmostEqual(m.nodes[0].attrs['alpha'], 0.5)

    def test_same_calls_same_bytes(self):
        self.assertEqual(self.graph().model(), self.graph().model())

    def test_constants(self):
        g = Graph('t')
        self.assertEqual(g.const('a', np.zeros(2, np.float32)), g.const('a', np.zeros(2, np.float32)))
        self.assertEqual(len(g.inits), 1)
        with self.assertRaises(ValueError):
            g.const('a', np.ones(2, np.float32))
        with self.assertRaises(ValueError):
            g.const('f64', np.zeros(2))


class Reply(io.BytesIO):
    def __enter__(self):
        return self

    def __exit__(self, *_):
        return False


class FetchTest(unittest.TestCase):
    def files(self):
        return {name: f'# {name}\n'.encode() for name in umeframe.FILES}

    def test_checked_files_land_private(self):
        files = self.files()
        pins = {n: hashlib.sha256(d).hexdigest() for n, d in files.items()}
        asked = []

        def opener(req, timeout):
            asked.append((req.full_url, req.get_header('User-agent')))
            return Reply(files[req.full_url[len(umeframe.URL):]])
        with tempfile.TemporaryDirectory() as d, unittest.mock.patch.dict(umeframe.FILES, pins):
            dest = umeframe.fetch(os.path.join(d, 'tools'), opener)
            for name, data in files.items():
                path = os.path.join(dest, name)
                with open(path, 'rb') as f:
                    self.assertEqual(f.read(), data)
                self.assertEqual(os.stat(path).st_mode & 0o777, 0o600)
            self.assertEqual(os.stat(dest).st_mode & 0o777, 0o700)
        self.assertTrue(all(url.startswith(f'https://raw.githubusercontent.com/{umeframe.REPO}/{umeframe.COMMIT}/')
                            for url, _ in asked))
        self.assertEqual({ua for _, ua in asked}, {umeframe.USER_AGENT})

    def test_a_changed_file_stops_it(self):
        with tempfile.TemporaryDirectory() as d, self.assertRaises(umeframe.FetchError):
            umeframe.fetch(d, lambda req, timeout: Reply(b'not the pinned file'))

    def test_a_failed_download_stops_it(self):
        def opener(req, timeout):
            raise OSError('no network')
        with tempfile.TemporaryDirectory() as d, self.assertRaises(umeframe.FetchError):
            umeframe.fetch(d, opener)


class FakeAdb:
    """adb's answers: `devices` goes through STATES in turn (the last one stays); `pull` writes FILES."""

    def __init__(self, states, files=None, props=None):
        self.states, self.files, self.props = list(states), files or {}, props or {}
        self.calls = []

    def __call__(self, argv, timeout):
        self.calls.append(argv)
        if argv == ['devices']:
            state = self.states.pop(0) if len(self.states) > 1 else self.states[0]
            return 0, 'List of devices attached\n' + ''.join(f'{s}\t{st}\n' for s, st in state)
        if argv[2:4] == ['shell', 'getprop']:
            return 0, self.props.get(argv[4], '') + '\n'
        if argv[2:3] == ['pull']:
            remote, local = argv[3], argv[4]
            name = os.path.basename(remote)
            if name not in self.files:
                return 1, f"adb: error: failed to stat remote object '{remote}'"
            with open(local, 'wb') as f:
                f.write(self.files[name])
            return 0, '1 file pulled'
        return 0, ''


class Clock:
    def __init__(self):
        self.t = 0.0

    def __call__(self):
        return self.t

    def sleep(self, s):
        self.t += s


def quiet(fn, *a, **k):
    out = io.StringIO()
    with redirect_stdout(out):
        try:
            return fn(*a, **k), [json.loads(line[len('quest: '):]) for line in out.getvalue().splitlines()]
        except extract.Stop as e:
            e.said = [json.loads(line[len('quest: '):]) for line in out.getvalue().splitlines()]
            raise


class WaitTest(unittest.TestCase):
    def wait(self, states, device_role=lambda: False, timeout=600):
        clock = Clock()
        adb = extract.Adb('/nonexistent', FakeAdb(states))
        return quiet(extract.wait_for_quest, adb, timeout, clock, clock.sleep, device_role)

    def test_says_what_to_do_until_the_quest_answers(self):
        serial, said = self.wait([[], [], [('2G0Y', 'unauthorized')], [('2G0Y', 'device')]])
        self.assertEqual(serial, '2G0Y')
        self.assertEqual([s['wait'] for s in said], ['none', 'unauthorized'])

    def test_no_permissions(self):
        serial, said = self.wait([[('???', 'no permissions (missing udev rules?); see [http://x]')],
                                  [('2G0Y', 'device')]])
        self.assertEqual(said[0]['wait'], 'no permissions')

    def test_several_devices(self):
        _, said = self.wait([[('a', 'device'), ('b', 'device')], [('a', 'device')]])
        self.assertEqual(said[0]['wait'], 'several')

    def test_adbs_own_lines_arent_devices(self):
        # (run's output is stdout and stderr: the server starting and a warning aren't devices)
        out = ('* daemon not running; starting now at tcp:5041\n* daemon started successfully\n'
               'adb: warning: cannot open /dev/bus/usb\nList of devices attached\n2G0Y\tdevice\n\n')
        adb = extract.Adb('/nonexistent', lambda argv, timeout: (0, out))
        self.assertEqual(adb.devices(), [('2G0Y', 'device')])

    def test_a_line_with_no_serial_isnt_a_device(self):
        adb = extract.Adb('/nonexistent', lambda argv, timeout: (0, 'List of devices attached\n\tdevice\n2G0Y\tdevice\n'))
        self.assertEqual(adb.devices(), [('2G0Y', 'device')])

    def test_frame_as_the_device_asks_for_host(self):
        with self.assertRaises(extract.Stop) as e:
            self.wait([[]], device_role=lambda: True)
        self.assertEqual(e.exception.code, extract.EXIT_HOST)
        self.assertIn({'need': 'usb-host'}, e.exception.said)

    def test_gives_up(self):
        with self.assertRaises(extract.Stop) as e:
            self.wait([[]], timeout=30)
        self.assertEqual(e.exception.code, extract.EXIT_NO_QUEST)


class FrameRoleTest(unittest.TestCase):
    def test_reads_typec(self):
        with tempfile.TemporaryDirectory() as d:
            self.assertFalse(extract.frame_is_device(d))
            os.mkdir(os.path.join(d, 'port0'))
            with open(os.path.join(d, 'port0', 'data_role'), 'w') as f:
                f.write('host [device]\n')
            self.assertFalse(extract.frame_is_device(d))   # nothing plugged in
            os.mkdir(os.path.join(d, 'port0-partner'))
            self.assertTrue(extract.frame_is_device(d))
            with open(os.path.join(d, 'port0', 'data_role'), 'w') as f:
                f.write('[host] device\n')
            self.assertFalse(extract.frame_is_device(d))


class ExtractTest(unittest.TestCase):
    """The whole run with fakes: the pinned hashes are patched to the fakes' bytes."""

    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.root = self.dir.name
        self.dest = os.path.join(self.root, 'research', 'quest3')
        self.inputs = {n: f'firmware {n}'.encode() for n in extract.INPUTS}
        self.outputs = {n: f'built {n}'.encode() for n in extract.OUTPUTS}
        pins = {n: (remote, hashlib.sha256(self.inputs[n]).hexdigest())
                for n, (remote, _) in extract.INPUTS.items()}
        self.patches = [unittest.mock.patch.dict(extract.INPUTS, pins),
                        unittest.mock.patch.dict(extract.OUTPUTS, {n: hashlib.sha256(d).hexdigest()
                                                                   for n, d in self.outputs.items()})]
        for p in self.patches:
            p.start()

    def tearDown(self):
        for p in self.patches:
            p.stop()
        self.dir.cleanup()

    def build(self, tools, firmware, out):
        self.seen = {}
        for n in os.listdir(firmware):
            with open(os.path.join(firmware, n), 'rb') as f:
                self.seen[n] = f.read()
        os.makedirs(out)
        for n, d in self.outputs.items():
            with open(os.path.join(out, n), 'wb') as f:
                f.write(d)

    @staticmethod
    def convert(out):
        for n in extract.SPLIT:
            with open(os.path.join(out, n), 'wb') as f:
                f.write(b'split')

    def run_extract(self, adb, **kw):
        args = dict(adb_run=adb, fetch=lambda dest: os.makedirs(dest) or dest, build_fn=self.build,
                    convert_fn=self.convert, device_role=lambda: False)
        args.update(kw)
        return quiet(extract.extract, self.dest, 60, **args)

    def leftovers(self):
        return [n for n in os.listdir(os.path.dirname(self.dest)) if n != 'quest3']

    def test_builds_installs_and_cleans_up(self):
        adb = FakeAdb([[('2G0Y', 'device')]], self.inputs, {'ro.product.model': 'Quest 3',
                                                            'ro.build.version.incremental': '123'})
        os.makedirs(self.dest)
        with open(os.path.join(self.dest, 'notes.txt'), 'w') as f:
            f.write('mine')
        (model, build), said = self.run_extract(adb)
        self.assertEqual((model, build), ('Quest 3', '123'))
        self.assertEqual(self.seen, self.inputs)
        self.assertEqual(sorted(os.listdir(self.dest)), sorted([*extract.OUTPUTS, *extract.SPLIT, 'notes.txt']))
        self.assertEqual(self.leftovers(), [])
        self.assertEqual([s['step'] for s in said if 'step' in s], [k for k, _ in extract.STEPS])
        self.assertIn(['kill-server'], adb.calls)
        pulled = [c[3] for c in adb.calls if c[2:3] == ['pull']]
        self.assertEqual(pulled, [remote for remote, _ in extract.INPUTS.values()])

    def test_other_firmware_stops_before_anything_is_built(self):
        files = dict(self.inputs, **{'DPEV32MG.ptez': b'another firmware'})
        adb = FakeAdb([[('2G0Y', 'device')]], files)
        with self.assertRaises(extract.Stop) as e:
            self.run_extract(adb, build_fn=lambda *a: self.fail('built'))
        self.assertEqual(e.exception.code, extract.EXIT_FIRMWARE)
        self.assertFalse(os.path.exists(self.dest))
        self.assertEqual(self.leftovers(), [])
        self.assertIn(['kill-server'], adb.calls)

    def test_a_different_build_isnt_installed(self):
        self.outputs['hand_model.json'] = b'something else'   # (the pin is the original's)
        adb = FakeAdb([[('2G0Y', 'device')]], self.inputs)
        with self.assertRaises(extract.Stop):
            self.run_extract(adb)
        self.assertFalse(os.path.exists(self.dest))
        self.assertEqual(self.leftovers(), [])

    def test_out_folder(self):
        self.assertEqual(extract.out_folder('/x/y'), '/x/y')
        self.assertEqual(extract.out_folder(None, lambda: {'HANDS_QUEST': '/m'}), '/m')
        self.assertEqual(extract.out_folder(None, lambda: {}), os.path.expanduser(extract.DEFAULT_OUT))


if __name__ == '__main__':
    unittest.main()
