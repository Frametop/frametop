#!/usr/bin/env python3
"""extract.py [--out DIR] [--wait S] [--export PATH]: takes Meta's hand model off the user's own Quest 3, plugged
into the Frame by USB with USB debugging on (or out of a firmware export of one, --export: fwexport.py), and builds the files ft-hands' Quest engine loads (HANDS_ENGINE=quest) in DIR
(~/.local/share/frametop-research/quest3 by default, or frametop.conf's HANDS_QUEST).

Research only (hands/quest/README.md). extract.sh runs it in the release image, after it lets the user's adb
reach the Quest (usb-access.sh). Each step prints one line, `quest: {json}`, for the Frametop Installer:

  {"step": KEY, "n": N, "of": STEPS, "say": TEXT}   a step starts
  {"wait": KEY, "say": TEXT}                       waiting on the user (plug in, allow USB debugging)
  {"need": "usb-host"}                             the Frame took the device's end of the cable (exit 4)
  {"done": DIR, "quest": MODEL, "build": BUILD}    the model is in DIR (exit 0)
  {"error": TEXT}                                  it stopped (exit 1; 3: firmware it wasn't checked with; 5: no Quest)

With --export the "read" step takes the same two files from a full firmware ZIP or a hand tracking runtime
export (ZIP or folder). No Quest or adb is needed. The steps after that are the same.

Only two files leave the Quest: the hand pose model (DPEV32MG.ptez) and the generic hand (defaultProfile.msgpack),
both checked by sha256 against the Quest 3 firmware Frametop was checked on. UmeFrame's decoders (umeframe.py)
and build.py turn them into ONNX files, checked by sha256 too, and convert.py splits those for the NPU. Every
file in between (the pulled firmware files, the decoders, adb's key) lives in one private folder next to DIR,
deleted at the end however it ends, and adb's server (on a port of its own) is stopped.

  scripts/in-box /opt/frametop/venv/bin/python3 hands/quest/extract.py
"""
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.realpath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(HERE)), 'conf'))
sys.path.insert(0, HERE)
# Load the bundled reader before build and convert put the older release first on sys.path.
import fwexport  # noqa: E402
import build  # noqa: E402
import convert  # noqa: E402
import umeframe  # noqa: E402

DEFAULT_OUT = '~/.local/share/frametop-research/quest3'   # ft-hands' (main.cpp) and Frametop Settings'
RUNTIME = '/odm/etc/handtracking/runtime'
# file -> (where it is on the Quest, sha256 on the firmware it was checked with)
INPUTS = {
    'DPEV32MG.ptez': (f'{RUNTIME}/dpe/DPEV32MG.ptez',
                      'd4333db07519c3b953fa3b531bd3d19cb58abc65fd28f639162b62950579ab3a'),
    'defaultProfile.msgpack': (f'{RUNTIME}/common/defaultProfile.msgpack',
                               '10282731f703669daa10040612a9d48a8cb133c17050da0c1aabbc41dc287ea8'),
}
# build.py's output from those inputs (the same bytes on x86 and the Frame's arm64)
OUTPUTS = {
    'fwdpe_1view.onnx': '760080274843ba95971bf0742c2701f45aa293f608f67549e6290f9a49a85251',
    'fwdpe_1view_int8.onnx': 'f2dbb42c46f7827818c10cd0d52ffed34eabfb1ce26c9a73af692ffc4a820ea2',
    'fwdpe_2view.onnx': '79d7cc0a587021a58d2bcf56404a8cbd4f4b5c22c511f5705774ec5f77f1f729',
    'fwdpe_2view_int8.onnx': '16dc2017d75aff2dd002072f14865b3d9b4e0746efb81bb81ffa06563726f556',
    'fwdpe_scale.onnx': 'ded5eaeca7bfbb2922e7f338bdeecc8a2c552392529e6696ba6c41d6e484ce49',
    'fwdpe_scale_int8.onnx': '3f31bd8e7557b9d16a54bd89c066dbc34cec8edf1b6b0685286bdb8649ea9482',
    'hand_model.json': '397de4a5493ed1d469adbbad6ae1f01bd20dd2b02210a1a8915dd87fc928e8e4',
}
# convert.py's split, written after the files it comes from (Frametop Settings' split_current reads the times)
SPLIT = ('quest_backbone.npz', 'quest_backbone.id', 'fwdpe_1view_head.onnx', 'fwdpe_2view_head.onnx',
         'fwdpe_scale_head.onnx')
ADB_PORT = '5041'      # a server of its own, so stopping it leaves any other adb alone
NO_DEVICE_ROLE_S = 20  # s with no Quest before checking whether the Frame took the device's end
BUILD_STEPS = (('fetch', "Downloading UmeFrame's decoders"), ('build', 'Building the model files'),
               ('split', 'Splitting the model for the NPU'), ('install', 'Putting the model in place'))
STEPS = (('usb', 'Waiting for the Quest 3'), ('pull', 'Copying the hand model off the Quest 3'), *BUILD_STEPS)
EXPORT_STEPS = (('read', 'Reading the Quest 3 firmware'), *BUILD_STEPS)
EXPORT_MODEL = 'Quest 3 firmware export'   # the done line's "quest" for --export (no headset to ask)
EXIT_FIRMWARE, EXIT_HOST, EXIT_NO_QUEST = 3, 4, 5


class Stop(Exception):
    def __init__(self, text, code=1):
        super().__init__(text)
        self.code = code


def say(**what):
    print('quest: ' + json.dumps(what), flush=True)


def step(key, steps=STEPS):
    n = [k for k, _ in steps].index(key) + 1
    say(step=key, n=n, of=len(steps), say=steps[n - 1][1])


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


class Adb:
    """adb, with its keys and server private to one run: HOME (where adb keeps ~/.android) is a folder in
    the run's work folder, and the server listens on ADB_PORT. run(argv) -> (code, stdout text)."""

    def __init__(self, home, run=None):
        self.env = dict(os.environ, HOME=home, ANDROID_USER_HOME=os.path.join(home, '.android'),
                        ANDROID_ADB_SERVER_PORT=ADB_PORT)
        self._run = run or self._subprocess

    def _subprocess(self, argv, timeout):
        try:
            r = subprocess.run(['adb', *argv], env=self.env, capture_output=True, text=True, timeout=timeout)
        except FileNotFoundError:
            raise Stop("this Frametop's image has no adb (android-tools): install a newer Frametop") from None
        except subprocess.TimeoutExpired:
            return 124, ''
        return r.returncode, r.stdout + r.stderr

    def run(self, *argv, timeout=60):
        return self._run(list(argv), timeout)

    def devices(self):
        """[(serial, state)] from `adb devices`: state "device", "unauthorized", "no permissions", "offline"..."""
        code, out = self.run('devices', timeout=30)
        found = []
        for line in out.splitlines():
            # a device's line is SERIAL<tab>STATE; anything else (the header, the server starting, a warning
            # on stderr, which run's output carries too) isn't a device
            if '\t' not in line or line.startswith(('List of devices', '*')):
                continue
            serial, _, rest = line.partition('\t')
            if not serial.strip():
                continue
            state = 'no permissions' if 'no permissions' in rest else rest.split(' ')[0].strip()
            found.append((serial.strip(), state))
        return found

    def getprop(self, serial, key):
        code, out = self.run('-s', serial, 'shell', 'getprop', key, timeout=30)
        return out.strip() if code == 0 else ''

    def pull(self, serial, remote, local):
        code, out = self.run('-s', serial, 'pull', remote, local, timeout=300)
        if code != 0 or not os.path.isfile(local):
            last = (out.strip().splitlines() or ['adb failed'])[-1]
            raise Stop(f"couldn't copy {remote} off the Quest: {last}")

    def stop(self):
        self.run('kill-server', timeout=15)


def frame_is_device(typec='/sys/class/typec'):
    """Whether a USB-C port of the Frame has something plugged in and the Frame is the device on it (the Quest
    can't be reached that way: the Frame has to be the host)."""
    try:
        ports = [p for p in os.listdir(typec) if p.startswith('port') and '-' not in p]
    except OSError:
        return False
    for p in ports:
        if not os.path.isdir(os.path.join(typec, f'{p}-partner')):
            continue
        try:
            with open(os.path.join(typec, p, 'data_role')) as f:
                if '[device]' in f.read():
                    return True
        except OSError:
            continue
    return False


WAITS = {
    'none': 'Plug the Quest 3 into the Frame with a USB-C cable, and turn it on.',
    'unauthorized': 'Put the Quest 3 on and choose Allow in "Allow USB debugging?". Then take it off again.',
    'no permissions': "The Quest is plugged in, but Frametop can't reach it yet. Unplug it and plug it in again.",
    'offline': 'The Quest 3 is starting adb. Wait a moment.',
    'several': 'More than one Android device is plugged in. Unplug all but the Quest 3.',
}


def wait_for_quest(adb, timeout, clock=time.monotonic, sleep=time.sleep, device_role=frame_is_device):
    """The Quest's serial once adb can talk to it. Says what the user has to do while it waits."""
    start = clock()
    said = None
    while True:
        found = adb.devices()
        ready = [s for s, state in found if state == 'device']
        if len(found) > 1:
            why = 'several'
        elif ready:
            return ready[0]
        elif found:
            why = found[0][1] if found[0][1] in WAITS else 'offline'
        else:
            why = 'none'
            if clock() - start > NO_DEVICE_ROLE_S and device_role():
                say(need='usb-host')
                raise Stop('the Frame is the device on its USB-C port, so it cannot reach the Quest', EXIT_HOST)
        if why != said:
            say(wait=why, say=WAITS[why])
            said = why
        if clock() - start > timeout:
            raise Stop(f'no Quest 3 within {timeout:.0f} s: {WAITS[why]}', EXIT_NO_QUEST)
        sleep(1)


def pull(adb, serial, dest):
    """Copies INPUTS off the Quest into dest and checks them. Returns (model, build)."""
    model = adb.getprop(serial, 'ro.product.model')
    build_id = adb.getprop(serial, 'ro.build.version.incremental')
    for name, (remote, _) in INPUTS.items():
        adb.pull(serial, remote, os.path.join(dest, name))
    check_inputs(dest, f"this {model or 'headset'}'s", f"firmware {build_id or '?'}")
    return model, build_id


def read_export(src, dest):
    """Takes INPUTS out of the firmware export SRC (fwexport.py) into dest and checks them."""
    try:
        fwexport.take(src, dest, {name: remote[len(RUNTIME) + 1:] for name, (remote, _) in INPUTS.items()})
    except fwexport.ExportError as e:
        raise Stop(str(e)) from None
    except OSError as e:
        raise Stop(f"couldn't read the firmware export: {e}") from None
    check_inputs(dest, "the export's", 'its firmware')


def check_inputs(dest, whose, which):
    for name, (_, want) in INPUTS.items():
        if sha256(os.path.join(dest, name)) != want:
            raise Stop(f"{whose} hand model ({name}, {which}) isn't the one Frametop was checked with, so it stops "
                       'here. A newer Frametop may know it.', EXIT_FIRMWARE)


def check_outputs(out):
    for name, want in OUTPUTS.items():
        if sha256(os.path.join(out, name)) != want:
            raise Stop(f"the built {name} isn't the file Frametop was checked with")


def install(out, dest):
    """Moves the built files into dest, the files the split comes from first: each file is replaced whole, and a
    folder that holds other files keeps them."""
    os.makedirs(dest, mode=0o700, exist_ok=True)
    for name in (*OUTPUTS, *SPLIT):
        os.replace(os.path.join(out, name), os.path.join(dest, name))


def out_folder(arg, read_conf=None):
    if arg:
        return os.path.expanduser(arg)
    conf = {}
    try:
        import ft_conf
        conf = (read_conf or ft_conf.read)()
    except (ImportError, OSError):
        pass
    return os.path.expanduser(conf.get('HANDS_QUEST') or DEFAULT_OUT)


def extract(dest, wait, adb_run=None, fetch=umeframe.fetch, build_fn=build.build, convert_fn=convert.convert,
            device_role=frame_is_device, export=None):
    """The whole run, from a Quest or (EXPORT, a path) a firmware export. Returns (model, build). Everything but
    dest's new files is gone when it returns or raises."""
    parent = os.path.dirname(os.path.abspath(dest))
    os.makedirs(parent, mode=0o700, exist_ok=True)
    work = tempfile.mkdtemp(prefix='.quest3-extract-', dir=parent)   # 0700, on dest's filesystem (the renames)
    adb = None
    try:
        home, firmware, out = (os.path.join(work, d) for d in ('adb', 'firmware', 'out'))
        for d in (home, firmware):
            os.mkdir(d, 0o700)
        steps = EXPORT_STEPS if export else STEPS
        if export:
            step('read', steps)
            read_export(export, firmware)
            model, build_id = EXPORT_MODEL, ''
        else:
            adb = Adb(home, adb_run)
            step('usb')
            serial = wait_for_quest(adb, wait, device_role=device_role)
            step('pull')
            model, build_id = pull(adb, serial, firmware)
            adb.stop()
            adb = None
        step('fetch', steps)
        try:
            tools = fetch(os.path.join(work, 'tools'))
        except umeframe.FetchError as e:
            raise Stop(str(e)) from None
        step('build', steps)
        build_fn(tools, firmware, out)
        check_outputs(out)
        step('split', steps)
        convert_fn(out)
        step('install', steps)
        install(out, dest)
        return model, build_id
    finally:
        if adb:
            adb.stop()
        shutil.rmtree(work, ignore_errors=True)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.strip().splitlines()[0])
    ap.add_argument('--out', help=f'the model folder (default: HANDS_QUEST, else {DEFAULT_OUT})')
    ap.add_argument('--wait', type=float, default=600, help='seconds to wait for the Quest (600)')
    ap.add_argument('--export', metavar='PATH',
                    help="a full Quest 3 firmware ZIP or a hand tracking runtime export (ZIP or folder) to read "
                         'instead of a Quest')
    args = ap.parse_args(argv)
    dest = out_folder(args.out)
    try:
        model, build_id = extract(dest, args.wait, export=args.export and os.path.abspath(args.export))
    except Stop as e:
        say(error=str(e))
        return e.code
    except Exception as e:   # noqa: BLE001  (a decoder or build failing on files it can't read: say so, exit 1)
        say(error=f'{type(e).__name__}: {e}')
        return 1
    say(done=dest, quest=model, build=build_id)
    return 0


if __name__ == '__main__':
    sys.exit(main())
