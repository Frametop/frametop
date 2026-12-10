#!/usr/bin/env python3
"""build_link.py OUT_DIR: the DSP kernel image of the int8 Quest backbone (kernel.c) as ft-npud's sealed link.

npu-hands' spikes/hmx/build_v30a_link.py builds it (framenpu's linked image and its checks), from a copy of its
kernel folder where kernel.c stands in for teacher_resident_probe.c: the loader, the admin job and the seal are the
installed image's. Needs ~/Desktop/Projects/npu-hands and its Hexagon clang. Opens no device.
"""
import json
import shutil
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
NPU_HANDS = Path.home() / 'Desktop/Projects/npu-hands'


def main(out):
    sys.path.insert(0, str(NPU_HANDS / 'spikes/hmx'))
    import build_v30a_link as B
    work = HERE.parents[1] / 'build/quest-int8-kernel'
    shutil.rmtree(work, ignore_errors=True)
    shutil.copytree(NPU_HANDS / 'spikes/hmx/k', work / 'k')
    shutil.copy(HERE / 'kernel.c', work / 'k/teacher_resident_probe.c')
    B.HERE = work
    record = B.build(out)
    record['max_crops'] = 4
    record['frametop_quest'] = {'kernel': 'int8'}
    (Path(out) / 'link.json').write_text(json.dumps(record, indent=2) + '\n')
    print(record['linked'], record['loader'])


if __name__ == '__main__':
    if len(sys.argv) != 2:
        raise SystemExit(__doc__.strip().splitlines()[0])
    main(sys.argv[1])
