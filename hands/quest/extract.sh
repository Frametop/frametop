#!/usr/bin/env bash
# Takes Meta's hand model off the user's own Quest 3 and turns on the Quest engine (research, README.md): the
# Frametop Installer's "Quest 3 hand model" page runs it in its service, with its password helper answering sudo.
#   hands/quest/extract.sh [--export PATH]
# 1. usb-access.sh on: the user's adb can reach a Quest while it's plugged in (sudo)
# 2. extract.py, in the release's container: waits for the Quest, pulls the two files, builds and checks the model;
#    when the Frame is the device on its USB-C port, usb-access.sh host makes it the host, and it tries once more
# 3. HANDS_ENGINE=quest; ft-npud serves the Quest backbone if it's installed (npu/install.sh install --quest, sudo)
# 4. restarts hand tracking and waits for ft-hands to say it loaded the model
# usb-access.sh off takes the udev rule out at the end, however it ends. Each step prints a `quest: {json}` line
# (extract.py's): the installer's progress page reads them.
# --export PATH reads the files out of a Quest 3 firmware export instead (a .zip or folder of the Quest's hand
# tracking runtime folder; fwexport.py): no Quest, no udev rule and no USB, so steps 1 and 2's retry are skipped.
#
# The Frametop Installer carries its own copy of this script, extract.py and fwexport.py, for releases whose own
# extract.sh doesn't take --export yet: it runs that copy with FRAMETOP_RELEASE set to the installed release, and
# everything else (the container, build.py, convert.py, ft_conf, npu/install.sh) is the release's.
set -uo pipefail
here=$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")" && pwd)
root=${FRAMETOP_RELEASE:-$(cd "$here/../.." && pwd)}
[ -f "$root/scripts/_env.sh" ] || { echo "extract.sh: no Frametop in $root" >&2; exit 2; }
. "$root/scripts/_env.sh"
q() { printf %q "$1"; }
usb=$root/hands/quest/usb-access.sh
# extract.py needs numpy: a release runs it with its image's venv. A source install (FRAME_RELEASE=0) has none, so
# it takes the first Python with numpy its own builds made (input-settings/quest_engine.py's SOURCE_PYTHONS):
# NPU hand tracking's CPython, then Voice's venv, then the eye tracker's. Their numpy gives the same bytes.
py=/opt/frametop/venv/bin/python3
if [ "$FRAME_RELEASE" = 0 ]; then
  py=
  for p in npu/build/tree/python/bin/python3 voice/build/venv/bin/python3 gaze/tracker/build/venv/bin/python3; do
    [ -x "$root/$p" ] && { py=$root/$p; break; }
  done
fi
npu_unit=/etc/systemd/system/ft-npud.service   # hands/handsnpu.py's UNIT
check_s=${QUEST_CHECK_S:-90}
say() { python3 -c 'import json, sys; print("quest: " + json.dumps(dict(zip(sys.argv[1::2], sys.argv[2::2]))), flush=True)' "$@"; }
fail() { say error "$1"; exit "${2:-1}"; }
[ -n "$py" ] || fail "this Frametop has no Python with numpy for the model build. On a source install, npu/build.sh builds one (or install the prebuilt release: get.sh --release)"
as_root() { frame_sudo "/usr/bin/bash $(q "$usb") $*"; }
# extract.py beside this script, with the release's own modules after it (build, convert, umeframe, ft_conf)
extract_py() { "$root/scripts/in-box" env "PYTHONPATH=$root/hands/quest:$root/conf" "$py" "$here/extract.py" "$@"; }

from_quest() {   # steps 1 and 2
  say step access say "Letting Frametop reach the Quest 3 over USB"
  as_root on "$(id -u)" || fail "sudo didn't run usb-access.sh, so Frametop can't reach the Quest"
  trap 'as_root off >/dev/null 2>&1 || echo "warning: the udev rule $(q /etc/udev/rules.d/70-frametop-quest.rules) is still there: uninstall.sh takes it out" >&2' EXIT
  local try rc
  for try in 1 2; do
    extract_py
    rc=$?
    [ "$rc" = 4 ] && [ "$try" = 1 ] || break
    say step host say "Making the Frame the USB host"
    as_root host || fail "the Frame stayed the USB device. Plug the cable into the Quest the other way round, or try another cable"
  done
  [ "$rc" = 0 ] || exit "$rc"   # (extract.py said why)
}

from_export() {   # step 2 from PATH, with no Quest
  local path=$1
  [ -n "$path" ] || fail "--export needs the path of a firmware export"
  case $path in /*) ;; *) path=$PWD/$path ;; esac
  [ -e "$path" ] || fail "$path is not there"
  extract_py --export "$path" || exit   # (extract.py said why)
}

case ${1:-} in
  "") from_quest ;;
  --export) from_export "${2:-}" ;;
  *) echo "usage: $0 [--export PATH]" >&2; exit 2 ;;
esac

say step engine say "Turning on the Quest engine"
python3 -c 'import sys; sys.path.insert(0, sys.argv[1]); import ft_conf; ft_conf.set_value("HANDS_ENGINE", "quest")' \
  "$root/conf" || fail "couldn't set HANDS_ENGINE=quest in ~/.config/frametop.conf"
if [ -e "$npu_unit" ]; then
  folder=$(python3 -c 'import sys; sys.path.insert(0, sys.argv[1]); import ft_conf; print(ft_conf.read().get("HANDS_QUEST", ""))' "$root/conf")
  "$root/npu/install.sh" install --quest ${folder:+"$folder"} ||
    echo "warning: ft-npud still serves Frametop's landmark model: the Quest model runs on the CPU" >&2
fi

say step check say "Checking that hand tracking loads it"
if ! systemctl --user is-active -q frametop-hands.service; then
  echo "Hand tracking isn't running: it uses the Quest model when it starts."
  exit 0
fi
since=$(date +%s)
systemctl --user restart frametop-hands.service || fail "couldn't restart hand tracking (frametop-hands)"
for _ in $(seq "$check_s"); do
  log=$(journalctl --user -u frametop-hands.service --since "@$since" -o cat --no-pager 2>/dev/null)
  if line=$(grep -m1 '^Quest hand model:' <<<"$log"); then echo "$line"; exit 0; fi
  if line=$(grep -m1 'Quest hand model not used' <<<"$log"); then fail "${line#ft-hands: }"; fi
  sleep 1
done
fail "hand tracking didn't say it loaded the Quest model within $check_s s (journalctl --user -u frametop-hands)"
