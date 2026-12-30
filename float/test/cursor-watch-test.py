#!/usr/bin/env python3
"""What frametop-float.js reports of KWin's cursor while the mouse is locked (cursor-watch.js, run by node; issue
149). Skipped without node.

  float/test/cursor-watch-test.py
"""
import os
import shutil
import subprocess
import sys

node = shutil.which("node")
if not node:
    print("no node here")
    sys.exit(77)
sys.exit(subprocess.run([node, os.path.join(os.path.dirname(os.path.realpath(__file__)), "cursor-watch.js")]).returncode)
