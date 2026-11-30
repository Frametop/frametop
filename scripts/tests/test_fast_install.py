#!/usr/bin/python3
"""Offline tests for scripts/fast-install: a made-up repo and release tree, no headset."""
import hashlib
import importlib.machinery
import importlib.util
import json
import os
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest import mock

SCRIPTS = Path(__file__).resolve().parents[1]
loader = importlib.machinery.SourceFileLoader('fast_install', str(SCRIPTS / 'fast-install'))
spec = importlib.util.spec_from_loader('fast_install', loader)
fi = importlib.util.module_from_spec(spec)
loader.exec_module(fi)


def sh(cwd, *args):
    return subprocess.run(args, cwd=cwd, check=True, capture_output=True, text=True).stdout.strip()


class Paths(unittest.TestCase):
    def test_ignored_follows_dockerignore(self):
        patterns = fi.parse_ignore((SCRIPTS.parent / '.dockerignore').read_text())
        for path in ('screens/build/ft-screens', 'testbench/README.md', '.claude/skills/x/SKILL.md',
                     'hands/models/student/a.bin', 'hands/models/.student-v1', 'gaze/x.pyc',
                     'a/b/__pycache__/c.py', 'scripts/fast-install', 'scripts/tests/test_fast_install.py'):
            self.assertTrue(fi.ignored(path, patterns), path)
        for path in ('screens/vr.cpp', 'scripts/in-box', 'hands/models.pin'):
            self.assertFalse(fi.ignored(path, patterns), path)

    def test_ignore_pattern_forms(self):
        patterns = fi.parse_ignore('# a comment\n**/build/\ntop/\nreport-*.txt\n')
        self.assertTrue(fi.ignored('a/b/build/x', patterns))
        self.assertTrue(fi.ignored('top/x/y', patterns))
        self.assertFalse(fi.ignored('a/top/y', patterns))      # no **/: only at the top
        self.assertTrue(fi.ignored('report-1.txt', patterns))
        self.assertFalse(fi.ignored('docs/report-1.txt', patterns))

    def test_component_is_the_deepest_folder(self):
        self.assertEqual(fi.component_of('gaze/tracker/grab.c'), 'gaze/tracker')
        self.assertEqual(fi.component_of('gaze/ft-gaze.cpp'), 'gaze')
        self.assertEqual(fi.component_of('hands/rec/panel.cpp'), 'hands/rec')
        self.assertIsNone(fi.component_of('frunner/ft-spotpanel.cpp'))

    def test_what_a_build_reads(self):
        base = {p: ('100644', p) for p in (
            'screens/vr.cpp', 'screens/README.md', 'screens/tests/t.cpp', 'frunner/ft-spotpanel.cpp',
            'frunner/reserve.h', 'frunner/ft_frunner.py', 'scripts/openvr.sh', 'gaze/tracker/grab.c',
            'hands/include/fh_hands.h', 'hands/handsmode.py', 'keyboard/fetch.py',
            'keyboard/host/host.py', 'keyboard/build.sh', 'keyboard/FRAMETOP.md', 'voice/build.sh', 'stream/mic.patch',
            'screens/glyphs.h', 'layout/countdown/ft-reset-timer.cpp')}
        includes = {'layout/countdown/ft-reset-timer.cpp': b'#include "../../screens/glyphs.h"\n'}

        def rebuilt(path):
            after = dict(base, **{path: ('100644', 'z')})
            hashes = [{c: fi.inputs_hash(c, t, fi.include_graph(t, read)) for c in fi.COMPONENTS}
                      for t in (base, after)
                      for read in [lambda blobs, t=t: {t[p][1]: includes.get(p, b'') for p in t}]]
            return {c for c in fi.COMPONENTS if hashes[0][c] != hashes[1][c]}

        self.assertEqual(rebuilt('screens/vr.cpp'), {'screens'})
        self.assertEqual(rebuilt('screens/README.md'), set())
        self.assertEqual(rebuilt('screens/tests/t.cpp'), set())
        self.assertEqual(rebuilt('frunner/ft-spotpanel.cpp'), {'screens'})
        self.assertEqual(rebuilt('frunner/reserve.h'), {'screens'})
        self.assertEqual(rebuilt('frunner/ft_frunner.py'), set())
        self.assertEqual(rebuilt('gaze/tracker/grab.c'), {'gaze/tracker'})
        self.assertEqual(rebuilt('hands/include/fh_hands.h'), {'hands', 'screens', 'pointer/helper'})
        self.assertEqual(rebuilt('hands/handsmode.py'), set())       # Python runs as it is
        self.assertEqual(rebuilt('keyboard/fetch.py'), {'keyboard'})   # what it downloads
        self.assertEqual(rebuilt('keyboard/build.sh'), {'keyboard'})
        self.assertEqual(rebuilt('keyboard/host/host.py'), set())   # ft-kbhost runs as it is
        self.assertEqual(rebuilt('keyboard/FRAMETOP.md'), set())
        self.assertEqual(rebuilt('stream/mic.patch'), {'stream'})
        self.assertEqual(rebuilt('stream/protocols/wlr-data-control-unstable-v1.xml'), {'stream'})
        self.assertEqual(rebuilt('stream/ft-clip.c'), {'stream'})
        self.assertEqual(rebuilt('voice/build.sh'), {'voice'})
        openvr = rebuilt('scripts/openvr.sh')
        self.assertTrue({'screens', 'power'} <= openvr)
        self.assertFalse({'voice', 'hands', 'gaze/tracker', 'keyboard'} & openvr)
        self.assertEqual(rebuilt('scripts/stb.sh'), {'screens', 'layout/countdown', 'gaze', 'hands/rec', 'avatar'})
        self.assertEqual(rebuilt('screens/glyphs.h'), {'screens', 'layout/countdown'})   # its include line
        self.assertEqual(rebuilt('avatar/modelfile.cpp'), {'avatar', 'screens', 'together'})   # built into ft-handview and ft-together too
        self.assertEqual(rebuilt('avatar/import/main.cpp'), {'avatar'})
        for path in ('avatar/bodyfile.cpp', 'avatar/pose/bodypose.cpp', 'avatar/view/bodygpu.cpp', 'avatar/face/micear.cpp', 'avatar/face/face.h'):   # ft-avatars is built with ft-handview
            self.assertEqual(rebuilt(path), {'avatar', 'screens'})
        self.assertEqual(rebuilt('avatar/ftmodel.py'), set())
        self.assertEqual(rebuilt('avatar/tests/test_import.py'), set())
        self.assertEqual(rebuilt('scripts/modeldeps.sh'), {'avatar'})
        for path in ('avatar/room/room.cpp', 'avatar/abstract/abstract.cpp'):   # a shared room's people, in ft-avatars
            self.assertEqual(rebuilt(path), {'avatar', 'screens'})
        self.assertEqual(rebuilt('avatar/room/client.cpp'), {'avatar', 'screens', 'together'})   # built into ft-roomvoice too
        self.assertEqual(rebuilt('together/net/quiclinks.cpp'), {'together'})
        self.assertEqual(rebuilt('together/build.sh'), {'together'})
        for path in ('together/ft-roompanels', 'together/roomaway/teller.py', 'together/roominput/giver.py', 'together/ft-roommove', 'together/roommove/grab.py', 'together/ft-roomgaze', 'together/roomgaze/feeder.py', 'together/tests/voice-test.cpp', 'together/README.md'):
            self.assertEqual(rebuilt(path), set())
        self.assertIn('together', openvr)

    def test_included_headers_are_build_inputs(self):
        # DEE-329: a header another component's sources include, found from the include lines.
        files = {'gaze/panel/ft-gazepanel.cpp': b'#include "../../conf/ftsock.h"\n  # include "../../screens/overlaypanel.h"\n'
                                               b'#include <stdio.h>\n#include "glyphs.h"\n// #include "../../x/y.h"\n',
                 'screens/overlaypanel.h': b'#include "rendernode.h"\n', 'screens/rendernode.h': b'',
                 'conf/ftsock.h': b'', 'screens/vr.cpp': b'#include "overlaypanel.h"\n',
                 'gaze/tests/t.cpp': b'#include "../../screens/label.h"\n', 'screens/label.h': b'',
                 'x/y.h': b''}
        tree = {p: ('100644', p) for p in files}
        graph = fi.include_graph(tree, lambda blobs: {b: files[b] for b in blobs})
        self.assertEqual(fi.outside_includes('gaze', tree, graph),   # through overlaypanel.h too
                         {'conf/ftsock.h', 'screens/overlaypanel.h', 'screens/rendernode.h'})
        self.assertEqual(fi.outside_includes('screens', tree, graph), set())   # its own folder
        after = dict(tree, **{'screens/rendernode.h': ('100644', 'new')})
        graph2 = fi.include_graph(after, lambda blobs: {b: files.get(b, b'') for b in blobs})
        self.assertNotEqual(fi.inputs_hash('gaze', tree, graph), fi.inputs_hash('gaze', after, graph2))

    def test_the_panels_shared_headers_at_head(self):
        # The real tree (its files, not git: the dev box's git refuses this checkout): the gaze and
        # hands panels read screens/ and conf/ headers (DEE-329).
        root = SCRIPTS.parent
        tree = {}
        for folder, dirs, names in os.walk(root):
            dirs[:] = [d for d in dirs if d not in ('.git', 'build', 'work', 'node_modules')]
            for name in names:
                if os.path.splitext(name)[1] in fi.SOURCES:
                    path = os.path.relpath(os.path.join(folder, name), root)
                    tree[path] = ('100644', path)
        graph = fi.include_graph(tree, lambda blobs: {b: (root / b).read_bytes() for b in blobs})
        for comp in ('gaze', 'hands/rec'):
            self.assertLessEqual({'screens/overlaypanel.h', 'conf/ftsock.h', 'screens/glyphs.h'},
                                 fi.outside_includes(comp, tree, graph), comp)
        self.assertIn('conf/ftsock.h', fi.outside_includes('stream', tree, graph))
        self.assertIn('conf/ft_conf.h', fi.outside_includes('power', tree, graph))
        self.assertIn('screens/glyphs.h', fi.outside_includes('layout/countdown', tree, graph))

    def test_install_steps(self):
        self.assertIsNone(fi.install_step('screens/x.py'))
        self.assertIsNone(fi.install_step('scripts/in-box'))
        for path in ('pointer/driver/build/driver_ft_pointer.so', 'install.sh', 'pack/release-box.sh',
                     'gaze/install.sh', 'screens/frametop-handview.service', 'tour/frametop-tour.desktop',
                     'setup/bluetooth/main.conf', 'gaze/tracker/atomic-update.conf', 'hands/models.pin'):
            self.assertIsNotNone(fi.install_step(path), path)

    def test_what_runs(self):
        for path in ('input/relay.py', 'screens/build/ft-screens', 'keyboard/build/release/bin/framekeyboard'):
            self.assertTrue(fi.runs(path), path)
        for path in ('screens/README.md', 'screens/vr.cpp', 'hands/include/fh.h', 'float/test/t.py',
                     'docs/design.md'):
            self.assertFalse(fi.runs(path), path)

    def test_units_and_the_folders_they_use(self):
        tree = Path('/r/0.1')
        (roots) = ('/r/0.1/', '/r/current/')
        with mock.patch.object(Path, 'is_dir', lambda self: str(self) == '/r/0.1/keyboard'):
            self.assertEqual(fi.dirs_used(tree, 'frametop-pointer.service',
                                          ['/r/0.1/scripts/in-box', '/r/0.1/pointer/helper/build/ft-pointer'],
                                          roots), {'pointer/helper'})
            self.assertEqual(fi.dirs_used(tree, 'frametop-gaze.service', ['python3', '/r/0.1/gaze/ft-gazed'],
                                          roots), {'gaze', 'models', 'conf'})
            self.assertEqual(fi.dirs_used(tree, 'frametop-keyboard.service',
                                          ['/usr/bin/python3', '-I', '/r/0.1/keyboard/host/ft-kbhost'],
                                          roots), {'keyboard', 'keyboard/host', 'conf', 'steam'})
            self.assertEqual(fi.dirs_used(tree, 'frametop-room-away.service', ['python3', '/r/0.1/together/ft-roomaway'],
                                          roots), {'together', 'conf'})
            self.assertEqual(fi.dirs_used(tree, 'frametop-room-input.service', ['python3', '/r/0.1/together/ft-roominput'],
                                          roots), {'together', 'conf'})
            self.assertEqual(fi.dirs_used(tree, 'frametop-room-move.service', ['python3', '/r/0.1/together/ft-roommove'],
                                          roots), {'together', 'conf', 'input'})
            self.assertEqual(fi.dirs_used(tree, 'frametop-room-gaze.service', ['python3', '/r/0.1/together/ft-roomgaze'],
                                          roots), {'together', 'conf'})
            self.assertEqual(fi.dirs_used(tree, 'frametop-room-points.service',
                                          ['/r/0.1/scripts/in-box', '/r/0.1/together/build/ft-roompoints'],
                                          roots), {'together'})
            self.assertEqual(fi.dirs_used(tree, 'frametop-room-people.service',
                                          ['/r/0.1/scripts/in-box', '/r/0.1/screens/build/ft-avatars', '--room'],
                                          roots), {'screens'})
            desktop = fi.dirs_used(tree, fi.DESKTOP, ['/r/current/session/../input/ft-textinput'], roots)
            self.assertIn('input/ft-textinput', desktop)   # that file only, not all of input/
            self.assertNotIn('input', desktop)
            self.assertIn('conf', desktop)   # ftipc.py and ft_conf.py: floatd, frunner, the settings apps
            self.assertEqual(fi.dirs_used(tree, 'frametop-camd.service', ['/r/0.1/hands/build/ft-camd'], roots),
                             {'hands/build/ft-camd'})   # not all of hands/
            # a failed unit has no processes: its ExecStart, as systemctl shows it, still names them
            shown = '{ path=/usr/bin/python3 ; argv[]=/usr/bin/python3 /r/0.1/input/input-relay.py ; ignore_errors=no }'
            self.assertEqual(fi.dirs_used(tree, 'frametop-input-relay.service', shown.split(), roots),
                             {'input', 'commands', 'conf'})


class Restarts(unittest.TestCase):
    def setUp(self):
        units = {'frametop-input-relay.service': {'input', 'commands'},
                 'frametop-voice.service': {'voice', 'input', 'commands'},
                 fi.DESKTOP: {'screens', 'session', 'input/ft-textinput'}}
        self.calls = []
        for p in (mock.patch.object(fi, 'unit_dirs', lambda tree: units),
                  mock.patch.object(fi, 'say', lambda *a: None),
                  mock.patch.object(fi.subprocess, 'run',
                                    lambda cmd, **kw: self.calls.append(cmd) or mock.Mock(returncode=0))):
            p.start()
            self.addCleanup(p.stop)

    def restarted(self, changed, worn=False, worn_ok=False, enabled=True):
        with mock.patch.object(fi, 'frame_status', lambda: (worn, 1)):
            done, left, ok = fi.restart(Path('/r'), changed, enabled, worn_ok)
        self.assertTrue(ok)
        return done, sorted(left), [c[-1] for c in self.calls]

    def test_runtime_files_only(self):
        self.assertEqual(self.restarted(['screens/README.md', 'screens/vr.cpp', 'input/test/t.py']), ([], [], []))

    def test_desktop_goes_last(self):
        done, left, calls = self.restarted(['screens/build/ft-screens', 'commands/ft_commands.py'])
        self.assertEqual(done, ['frametop-input-relay.service', 'frametop-voice.service', fi.DESKTOP])
        self.assertEqual(calls, ['frametop-input-relay.service', 'frametop-voice.service', 'restart'])

    def test_conf_change_restarts_the_desktop(self):
        with mock.patch.object(fi, 'unit_dirs', lambda tree: {
                'frametop-input-relay.service': {'input', 'commands', 'conf'},
                fi.DESKTOP: fi.dirs_used(Path('/r'), fi.DESKTOP, [], ())}):
            done, left, calls = self.restarted(['conf/ftipc.py'])
        self.assertEqual(done, ['frametop-input-relay.service', fi.DESKTOP])
        self.assertEqual(calls, ['frametop-input-relay.service', 'restart'])

    def test_worn_headset_keeps_the_desktop(self):
        self.assertEqual(self.restarted(['screens/build/ft-screens'], worn=True), ([], [fi.DESKTOP], []))
        self.assertEqual(self.restarted(['screens/build/ft-screens'], worn=True, worn_ok=True),
                         ([fi.DESKTOP], [], ['restart']))

    def test_no_restart(self):
        self.assertEqual(self.restarted(['input/vrws.py'], enabled=False),
                         ([], ['frametop-input-relay.service', 'frametop-voice.service'], []))

    def test_failed_restart(self):
        with mock.patch.object(fi.subprocess, 'run', lambda cmd, **kw: mock.Mock(returncode=1)), \
                mock.patch.object(fi, 'frame_status', lambda: (False, 1)):
            done, left, ok = fi.restart(Path('/r'), ['input/vrws.py'], True, False)
        self.assertEqual((done, sorted(left), ok),
                         ([], ['frametop-input-relay.service', 'frametop-voice.service'], False))


class Release(unittest.TestCase):
    """A repo with a base commit and a release tree made from it."""

    FILES = {'.dockerignore': '**/build/\ntestbench/\n', 'input/relay.py': 'v1\n', 'input/old.py': 'gone soon\n',
             'docs/a.md': 'same\n', 'testbench/t.py': 'dev\n', 'uv.lock': 'lock1\n',
             'hands/track/main.cpp': 'track1\n', 'hands/camd/camd.c': 'camd1\n', 'power/powerd.c': 'p1\n',
             'hands/include/fh_hands.h': 'api1\n', 'screens/vr.cpp': 's1\n', 'gaze/tracker/ft-eyegrab.c': 'g1\n'}
    BUILT = {'hands/build/ft-hands': b'hands1', 'hands/build/ft-camd': b'camd1', 'power/build/ft-powerd': b'p1',
             'screens/build/ft-screens': b's1', 'gaze/tracker/build/ft-eyegrab': b'g1'}

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        top = Path(self.tmp.name)
        self.repo = top / 'repo'
        self.repo.mkdir()
        sh(self.repo, 'git', 'init', '-q')
        sh(self.repo, 'git', 'config', 'user.email', 't@example.com')
        sh(self.repo, 'git', 'config', 'user.name', 't')
        self.commit(self.FILES)
        base = sh(self.repo, 'git', 'rev-parse', 'HEAD')

        releases = top / 'releases'
        self.tree = releases / '0.1-test'
        sh(top, 'git', 'clone', '-q', str(self.repo), str(self.tree))
        sh(self.tree, 'rm', '-rf', '.git', 'testbench')
        (self.tree / '.frametop-release').write_text(f'VERSION=0.1-test\nCOMMIT={base}\nBOX=frametop-x\n')
        (releases / 'current').symlink_to('0.1-test')
        for rel, data in self.BUILT.items():
            (self.tree / rel).parent.mkdir(parents=True, exist_ok=True)
            (self.tree / rel).write_bytes(data)
            (self.tree / rel).chmod(0o755)

        self.stage = top / 'stage'
        self.builds = []
        self.restarts = []
        for p in (mock.patch.object(fi, 'ROOT', self.repo), mock.patch.object(fi, 'RELEASES', releases),
                  mock.patch.object(fi, 'STAGE', self.stage),
                  mock.patch.object(fi, 'restart', self.fake_restart),
                  mock.patch.object(fi, 'say', lambda *a: None),
                  mock.patch.object(fi, 'frame_status', lambda: (False, 1)),
                  mock.patch.object(fi, 'stage_checkout', lambda rev, box: None),
                  mock.patch.object(fi, 'build', self.fake_build)):
            p.start()
            self.addCleanup(p.stop)
        self.outputs = {}

    left = {}   # what fake_restart leaves to restart

    def fake_restart(self, tree, changed, enabled, worn_ok):
        self.restarts.append(sorted(changed))
        return [], dict(self.left), True

    def fake_build(self, comp, box, cpus):
        self.builds.append(comp)
        if comp in getattr(self, 'failing', ()):
            raise fi.Refused(f'{comp}/build.sh failed')
        for rel, data in self.outputs.items():
            if rel.startswith(comp + '/build/'):
                (self.stage / rel).parent.mkdir(parents=True, exist_ok=True)
                (self.stage / rel).write_bytes(data)
                (self.stage / rel).chmod(0o755)

    def commit(self, edits):
        for path, text in edits.items():
            f = self.repo / path
            if text is None:
                f.unlink()
            else:
                f.parent.mkdir(parents=True, exist_ok=True)
                f.write_text(text)
        sh(self.repo, 'git', 'add', '-A')
        sh(self.repo, 'git', 'commit', '-qm', 'change', '--allow-empty')

    def install(self, **kw):
        args = dict(dry=False, restart_units=False, worn_ok=False, partial=False)
        return fi.install('HEAD', **{**args, **kw})

    def text(self, rel):
        return (self.tree / rel).read_text()


class InstallAndUndo(Release):
    def test_install_stack_and_undo(self):
        self.commit({'input/relay.py': 'v2\n', 'input/old.py': None, 'input/new.py': 'new\n',
                     'testbench/t.py': 'dev2\n'})
        self.assertEqual(self.install(), 0)
        self.assertEqual(self.text('input/relay.py'), 'v2\n')
        self.assertEqual(self.text('input/new.py'), 'new\n')
        self.assertFalse((self.tree / 'input/old.py').exists())
        self.assertFalse((self.tree / 'testbench').exists())   # .dockerignore: never in a release
        state = fi.load_state(self.tree)
        self.assertEqual(state['commit'], sh(self.repo, 'git', 'rev-parse', 'HEAD'))
        self.assertEqual(state['files'], {'input/new.py': 'absent', 'input/old.py': 'saved',
                                          'input/relay.py': 'saved'})
        self.assertNotIn('installing', state)
        self.assertEqual(self.restarts, [['input/new.py', 'input/old.py', 'input/relay.py']])

        # a second commit on top: the first original stays the one kept
        self.commit({'input/relay.py': 'v3\n'})
        self.assertEqual(self.install(), 0)
        self.assertEqual(self.text('input/relay.py'), 'v3\n')
        self.assertEqual(self.text('.fast-install/orig/input/relay.py'), 'v1\n')

        self.assertEqual(fi.undo(restart_units=False, worn_ok=False), 0)
        self.assertEqual(self.text('input/relay.py'), 'v1\n')
        self.assertEqual(self.text('input/old.py'), 'gone soon\n')
        self.assertFalse((self.tree / 'input/new.py').exists())
        self.assertFalse((self.tree / '.fast-install').exists())

    def test_mode_change_alone(self):
        os.chmod(self.repo / 'input/relay.py', 0o755)
        self.commit({})
        self.assertEqual(self.install(), 0)
        self.assertTrue(os.access(self.tree / 'input/relay.py', os.X_OK))
        self.assertEqual(self.text('input/relay.py'), 'v1\n')
        os.chmod(self.repo / 'input/relay.py', 0o644)
        self.commit({})
        self.assertEqual(self.install(), 0)
        self.assertFalse(os.access(self.tree / 'input/relay.py', os.X_OK))

    def test_dry_run_changes_nothing(self):
        self.commit({'input/relay.py': 'v2\n', 'power/powerd.c': 'p2\n', 'gaze/install.sh': 'x\n'})
        self.assertEqual(self.install(dry=True), 3)   # the installer is a step left
        self.assertEqual(self.text('input/relay.py'), 'v1\n')
        self.assertEqual(self.builds, [])
        self.assertIsNone(fi.load_state(self.tree))

    def test_image_change_needs_the_full_build(self):
        self.commit({'uv.lock': 'lock2\n', 'input/relay.py': 'v2\n'})
        with self.assertRaises(fi.Refused):
            self.install()
        self.assertEqual(self.text('input/relay.py'), 'v1\n')
        # --partial installs the rest, and lists the image change as a step left
        self.assertEqual(self.install(partial=True), 3)
        self.assertEqual(self.text('input/relay.py'), 'v2\n')
        self.assertIn('uv.lock', fi.load_state(self.tree)['steps'])

    def test_steps_stay_until_done(self):
        self.commit({'input/frametop-relay.service': '[Service]\n'})
        self.assertEqual(self.install(), 3)
        self.commit({'input/relay.py': 'v2\n'})
        self.assertEqual(self.install(), 3)   # still left
        self.assertEqual(fi.done(['input/frametop-relay.service'], False), 0)
        self.assertEqual(self.install(), 0)
        with self.assertRaises(fi.Refused):
            fi.done(['input/nothing.service'], False)


class Builds(Release):
    def test_native_change_builds_that_component(self):
        self.commit({'power/powerd.c': 'p2\n', 'input/relay.py': 'v2\n'})
        self.outputs = {'power/build/ft-powerd': b'p2'}
        self.assertEqual(self.install(), 0)
        self.assertEqual(self.builds, ['power'])
        self.assertEqual((self.tree / 'power/build/ft-powerd').read_bytes(), b'p2')
        self.assertTrue(os.access(self.tree / 'power/build/ft-powerd', os.X_OK))
        self.assertIn('power/build/ft-powerd', self.restarts[0])

        # the same inputs again: no build; a revert to the release's: a build
        self.commit({'input/relay.py': 'v3\n'})
        self.install()
        self.assertEqual(self.builds, ['power'])
        self.commit({'power/powerd.c': 'p1\n'})
        self.outputs = {'power/build/ft-powerd': b'p1'}
        self.install()
        self.assertEqual(self.builds, ['power', 'power'])
        self.assertEqual((self.tree / 'power/build/ft-powerd').read_bytes(), b'p1')

        self.assertEqual(fi.undo(restart_units=False, worn_ok=False), 0)
        self.assertEqual((self.tree / 'power/build/ft-powerd').read_bytes(), b'p1')

    def test_failed_build_changes_nothing(self):
        self.commit({'power/powerd.c': 'p2\n', 'input/relay.py': 'v2\n'})
        self.failing = {'power'}
        with self.assertRaises(fi.Refused):
            self.install()
        self.assertEqual(self.text('input/relay.py'), 'v1\n')
        self.assertIsNone(fi.load_state(self.tree))

    def test_interrupted_install_can_be_undone(self):
        self.commit({'input/relay.py': 'v2\n', 'input/zz.py': 'new\n'})
        real = fi.Live.put

        def crash_on_second(live, rel, data, mode):
            if rel == 'input/zz.py':
                raise KeyboardInterrupt
            real(live, rel, data, mode)

        with mock.patch.object(fi.Live, 'put', crash_on_second), self.assertRaises(KeyboardInterrupt):
            self.install()
        state = fi.load_state(self.tree)
        self.assertEqual(state['installing'], sh(self.repo, 'git', 'rev-parse', 'HEAD'))
        self.assertEqual(self.text('input/relay.py'), 'v2\n')
        self.assertEqual(fi.undo(restart_units=False, worn_ok=False), 0)
        self.assertEqual(self.text('input/relay.py'), 'v1\n')
        self.assertFalse((self.tree / 'input/zz.py').exists())

    def test_build_noise_in_camd_is_ignored(self):
        self.commit({'hands/track/main.cpp': 'track2\n'})
        self.outputs = {'hands/build/ft-hands': b'hands2', 'hands/build/ft-camd': b'camd1-other-path'}
        self.assertEqual(self.install(), 0)
        self.assertEqual((self.tree / 'hands/build/ft-hands').read_bytes(), b'hands2')
        self.assertEqual((self.tree / 'hands/build/ft-camd').read_bytes(), b'camd1')   # caps kept

    def test_eyegrab_goes_in_the_tree_with_its_step(self):
        self.commit({'gaze/tracker/ft-eyegrab.c': 'g2\n'})
        self.outputs = {'gaze/tracker/build/ft-eyegrab': b'g2'}
        self.assertEqual(self.install(), 3)
        self.assertEqual((self.tree / 'gaze/tracker/build/ft-eyegrab').read_bytes(), b'g2')
        self.assertIn('gaze/tracker/build/ft-eyegrab', fi.load_state(self.tree)['steps'])

    def test_api_change_holds_its_readers_with_hands(self):
        self.commit({'hands/camd/camd.c': 'camd2\n', 'hands/include/fh_hands.h': 'api2\n'})
        self.outputs = {'screens/build/ft-screens': b's2', 'hands/build/ft-hands': b'hands2'}
        self.assertEqual(self.install(dry=True), 3)   # a dry run knows too
        self.assertEqual(self.install(), 3)
        self.assertEqual(self.builds, [])
        self.assertEqual((self.tree / 'screens/build/ft-screens').read_bytes(), b's1')

    def test_camd_change_holds_hands_back(self):
        self.commit({'hands/camd/camd.c': 'camd2\n', 'hands/track/main.cpp': 'track2\n'})
        self.outputs = {'hands/build/ft-hands': b'hands2', 'hands/build/ft-camd': b'camd2'}
        self.assertEqual(self.install(), 3)
        self.assertEqual((self.tree / 'hands/build/ft-hands').read_bytes(), b'hands1')
        self.assertEqual((self.tree / 'hands/build/ft-camd').read_bytes(), b'camd1')
        self.assertIn('hands/build/ft-camd', fi.load_state(self.tree)['steps'])
        self.assertNotIn('hands', fi.load_state(self.tree)['built'])
        self.assertNotIn('hands', self.builds)

    def test_camd_docs_dont_hold_hands_back(self):
        self.commit({'hands/camd/fhring.md': 'ring spec\n', 'hands/camd/LICENSE.x': 'l\n',
                     'hands/track/main.cpp': 'track2\n', 'hands/include/fh_hands.h': 'api2\n'})
        self.outputs = {'hands/build/ft-hands': b'hands2', 'hands/build/ft-camd': b'camd1-other-path',
                        'screens/build/ft-screens': b's2'}
        self.assertEqual(self.install(dry=True), 0)
        self.assertEqual(self.install(), 0)
        self.assertEqual((self.tree / 'hands/build/ft-hands').read_bytes(), b'hands2')
        self.assertEqual((self.tree / 'screens/build/ft-screens').read_bytes(), b's2')   # its readers too
        self.assertEqual((self.tree / 'hands/build/ft-camd').read_bytes(), b'camd1')     # caps kept
        self.assertNotIn('hands/build/ft-camd', fi.load_state(self.tree)['steps'])

    def test_camd_header_change_holds_hands_back(self):
        self.commit({'hands/camd/fhring.h': 'ring2\n', 'hands/camd/fhring.md': 'ring spec\n'})
        self.assertEqual(self.install(dry=True), 3)
        self.assertEqual(self.install(), 3)
        self.assertNotIn('hands', self.builds)
        self.assertIn('hands/build/ft-camd', fi.load_state(self.tree)['steps'])

    def test_rerun_after_an_interrupt_keeps_steps_and_restarts(self):
        self.commit({'input/frametop-relay.service': '[Service]\n', 'input/zz.py': 'new\n'})
        real = fi.Live.put

        def crash(live, rel, data, mode):
            if rel == 'input/zz.py':
                raise KeyboardInterrupt
            real(live, rel, data, mode)

        with mock.patch.object(fi.Live, 'put', crash), self.assertRaises(KeyboardInterrupt):
            self.install()
        self.assertEqual(self.install(), 3)
        self.assertIn('input/frametop-relay.service', fi.load_state(self.tree)['steps'])
        self.assertEqual(self.restarts, [['input/frametop-relay.service', 'input/zz.py']])
        self.assertNotIn('restart', fi.load_state(self.tree))

    def test_a_restart_left_is_a_step(self):
        self.commit({'input/relay.py': 'v2\n'})
        self.left = {fi.DESKTOP: 'desktops.sh restart'}
        self.assertEqual(self.install(), 3)
        self.assertIn(f'restart:{fi.DESKTOP}', fi.load_state(self.tree)['steps'])


class Prebuilt(Release):
    """--prebuilt: programs prebuild made elsewhere, in the release's image, go in without a build."""

    def setUp(self):
        super().setUp()
        self.base = sh(self.repo, 'git', 'rev-parse', 'HEAD')
        self.dir = Path(self.tmp.name) / 'prebuilt'

    def inputs(self, comp):
        entries = fi.tree_entries(sh(self.repo, 'git', 'rev-parse', 'HEAD'))
        return fi.inputs_hash(comp, entries, fi.include_graph(entries))

    def write(self, components, base=None):
        manifest = {'format': fi.PREBUILT_FORMAT, 'base': base or self.base, 'components': {}}
        for comp, (inputs, files) in components.items():
            entry = manifest['components'][comp] = {'inputs': inputs, 'files': {}}
            for rel, data in files.items():
                f = self.dir / 'files' / rel
                f.parent.mkdir(parents=True, exist_ok=True)
                f.write_bytes(data)
                entry['files'][rel] = {'sha256': hashlib.sha256(data).hexdigest(), 'mode': 0o755}
        self.dir.mkdir(parents=True, exist_ok=True)
        (self.dir / 'manifest.json').write_text(json.dumps(manifest))

    def test_prebuilt_programs_go_in_without_a_build(self):
        self.commit({'power/powerd.c': 'p2\n', 'input/relay.py': 'v2\n'})
        self.write({'power': (self.inputs('power'), {'power/build/ft-powerd': b'p2-mac'})})
        self.assertEqual(self.install(dry=True, prebuilt=str(self.dir)), 0)
        self.assertEqual(self.install(prebuilt=str(self.dir)), 0)
        self.assertEqual(self.builds, [])
        self.assertEqual((self.tree / 'power/build/ft-powerd').read_bytes(), b'p2-mac')
        self.assertTrue(os.access(self.tree / 'power/build/ft-powerd', os.X_OK))
        self.assertEqual(self.text('input/relay.py'), 'v2\n')
        self.assertIn('power', fi.load_state(self.tree)['built'])
        self.assertEqual(fi.undo(restart_units=False, worn_ok=False), 0)
        self.assertEqual((self.tree / 'power/build/ft-powerd').read_bytes(), b'p1')

    def test_nothing_to_build_needs_no_manifest(self):
        self.commit({'input/relay.py': 'v2\n'})
        self.assertEqual(self.install(prebuilt=str(self.dir)), 0)
        self.assertEqual(self.text('input/relay.py'), 'v2\n')

    def refused(self, why):
        with self.assertRaisesRegex(fi.Refused, why):
            self.install(prebuilt=str(self.dir))
        self.assertEqual(self.builds, [])
        self.assertEqual(self.text('input/relay.py'), 'v1\n')   # nothing changed
        self.assertIsNone(fi.load_state(self.tree))

    def test_other_sources_are_refused(self):
        self.commit({'power/powerd.c': 'p2\n', 'input/relay.py': 'v2\n'})
        self.write({'power': ('0' * 16, {'power/build/ft-powerd': b'p2-mac'})})
        self.refused('no power built from these sources')

    def test_a_missing_component_is_refused(self):
        self.commit({'power/powerd.c': 'p2\n', 'screens/vr.cpp': 's2\n', 'input/relay.py': 'v2\n'})
        self.write({'power': (self.inputs('power'), {'power/build/ft-powerd': b'p2-mac'})})
        self.refused('no screens built')

    def test_another_release_is_refused(self):
        self.commit({'power/powerd.c': 'p2\n', 'input/relay.py': 'v2\n'})
        self.write({'power': (self.inputs('power'), {'power/build/ft-powerd': b'p2-mac'})}, base='f' * 40)
        self.refused('built in the image of ffffffffffff')

    def test_a_changed_file_is_refused(self):
        self.commit({'power/powerd.c': 'p2\n', 'input/relay.py': 'v2\n'})
        self.write({'power': (self.inputs('power'), {'power/build/ft-powerd': b'p2-mac'})})
        (self.dir / 'files/power/build/ft-powerd').write_bytes(b'p2-truncated')
        self.refused("isn't what prebuild made")

    def test_a_path_outside_the_build_folder_is_refused(self):
        self.commit({'power/powerd.c': 'p2\n', 'input/relay.py': 'v2\n'})
        self.write({'power': (self.inputs('power'), {'power/build/../../input/relay.py': b'evil'})})
        self.refused("isn't in power/build/")

    def test_no_manifest_is_refused(self):
        self.commit({'power/powerd.c': 'p2\n', 'input/relay.py': 'v2\n'})
        self.refused('no manifest.json')

    def test_prebuild_then_install(self):
        """prebuild in a fake image, then --prebuilt with what it wrote: the round trip."""
        self.commit({'power/powerd.c': 'p2\n', 'input/relay.py': 'v2\n'})
        home = Path(self.tmp.name) / 'mac-home'
        ran = []

        def fake_build_in_image(eng, image, home_, comp):
            ran.append((image, comp))
            out = home_ / '.cache/frametop-fast/src' / comp / 'build/ft-powerd'
            out.parent.mkdir(parents=True, exist_ok=True)
            out.write_bytes(b'p2-image')
            out.chmod(0o755)

        with mock.patch.object(fi, 'engine', lambda: 'docker'), \
                mock.patch.object(fi, 'image_info', lambda eng, image: (self.base, 'clean', 'arm64')), \
                mock.patch.object(fi, 'stage_checkout', lambda rev, box, stage=None: None), \
                mock.patch.object(fi, 'build_in_image', fake_build_in_image), \
                mock.patch.object(fi, 'PREBUILD_HOME', home):
            self.assertEqual(fi.prebuild('HEAD', 'localhost/frametop:0.1-test', str(self.dir)), 0)
            with mock.patch.object(fi, 'image_info', lambda eng, image: (self.base, 'changed', 'arm64')), \
                    self.assertRaisesRegex(fi.Refused, 'clean commit'):
                fi.prebuild('HEAD', 'localhost/frametop:dirty', str(self.dir))
            with mock.patch.object(fi, 'image_info', lambda eng, image: (self.base, 'clean', 'amd64')), \
                    self.assertRaisesRegex(fi.Refused, 'arm64'):
                fi.prebuild('HEAD', 'localhost/frametop:x86', str(self.dir))
        self.assertEqual(ran, [('localhost/frametop:0.1-test', 'power')])
        manifest = json.loads((self.dir / 'manifest.json').read_text())
        self.assertEqual(manifest['base'], self.base)
        self.assertEqual(sorted(manifest['components']), ['power'])
        self.assertEqual(self.install(prebuilt=str(self.dir)), 0)
        self.assertEqual(self.builds, [])
        self.assertEqual((self.tree / 'power/build/ft-powerd').read_bytes(), b'p2-image')

    def test_prebuild_wont_empty_a_folder_of_other_files(self):
        self.dir.mkdir()
        (self.dir / 'notes.txt').write_text('mine')
        with mock.patch.object(fi, 'engine', lambda: 'docker'), \
                mock.patch.object(fi, 'image_info', lambda eng, image: (self.base, 'clean', 'arm64')), \
                self.assertRaisesRegex(fi.Refused, 'other files'):
            fi.prebuild('HEAD', 'localhost/frametop:0.1-test', str(self.dir))
        self.assertEqual((self.dir / 'notes.txt').read_text(), 'mine')


class Arguments(unittest.TestCase):
    def test_commands_and_flags(self):
        calls = []
        with mock.patch.object(fi, 'locked', lambda fn, *a: calls.append((fn.__name__, a)) or 0), \
                mock.patch.object(fi, 'status', lambda: calls.append(('status', ())) or 0), \
                mock.patch.object(fi, 'prebuild', lambda *a: calls.append(('prebuild', a)) or 0), \
                mock.patch('sys.stderr'):
            self.assertEqual(fi.main([]), 0)
            self.assertEqual(fi.main(['abc123', '--dry-run']), 0)
            self.assertEqual(fi.main(['undo', '--worn-ok']), 0)
            self.assertEqual(fi.main(['status']), 0)
            self.assertEqual(fi.main(['done', '--all']), 0)
            self.assertEqual(fi.main(['done', 'a.service']), 0)
            self.assertEqual(fi.main(['--prebuilt=/tmp/p', '--dry-run']), 0)
            self.assertEqual(fi.main(['prebuild', 'abc123', '--image=localhost/frametop:x']), 0)
            self.assertEqual(fi.main(['prebuild', '--image=img', '--out=/tmp/o']), 0)
            for bad in (['undo', '--dry-run'], ['status', '--partial'], ['done'], ['done', 'x', '--all'],
                        ['a', 'b'], ['--force'], ['--prebuilt='], ['--image=x'], ['status', '--prebuilt=/p'],
                        ['undo', '--prebuilt=/p'], ['prebuild'], ['prebuild', '--prebuilt=/p'],
                        ['prebuild', '--image=x', '--dry-run'], ['prebuild', 'a', 'b', '--image=x']):
                self.assertEqual(fi.main(bad), 2, bad)
        self.assertEqual(calls[0], ('install', ('HEAD', False, True, False, False, None)))
        self.assertEqual(calls[1], ('install', ('abc123', True, True, False, False, None)))
        self.assertEqual(calls[2], ('undo', (True, True)))
        self.assertEqual(calls[4], ('done', ([], True)))
        self.assertEqual(calls[6], ('install', ('HEAD', True, True, False, False, '/tmp/p')))
        self.assertEqual(calls[7], ('prebuild', ('abc123', 'localhost/frametop:x', None)))
        self.assertEqual(calls[8], ('prebuild', ('HEAD', 'img', '/tmp/o')))


if __name__ == '__main__':
    unittest.main()
