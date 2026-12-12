#!/usr/bin/env bash
# NPU hand tracking: installs ft-npud, the root service that runs the hand model on the headset's NPU
# (README.md), or takes it out. Hand tracking (ft-hands) uses it by itself once it runs, and the CPU
# models whenever it doesn't (HANDS_NPU, Frametop Settings' Hands page).
# Needs host sudo (frame_sudo in scripts/_env.sh asks for the password), on the Frame or from a PC.
#   npu/install.sh install    a clone builds the tree first (npu/build.sh); a release brings it built.
#                             Exit 3: installed, but ft-npud isn't serving yet (it starts again if it fails)
#   npu/install.sh install --quest [DIR]
#                             research: ft-npud serves the Quest hand model's backbone (yours, from your Quest's
#                             firmware: DIR/quest_backbone.npz, hands/quest/convert.py's, by default in
#                             ~/.local/share/frametop-research/quest3) instead of the landmark model, for
#                             ft-hands' HANDS_ENGINE=quest (npu/quest/tree.sh). Its landmark and palm models
#                             then run on the CPU. A plain install puts the landmark model back; install.sh,
#                             updating it, passes npu/engine.sh's arguments, so it keeps the engine in use.
#                             Exit 4: that backbone can't be served (tree.sh says why), before anything changed.
#   npu/install.sh uninstall
#   npu/install.sh status     what's installed, checked against its MANIFEST (no sudo)
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
. "$root/scripts/_env.sh"
root_sh=$FRAME_REPO/npu/root.sh
q() { printf %q "$1"; }

case ${1:-install} in
  install)
    tree=$FRAME_REPO/npu/build/tree model=
    if [ "${2:-}" = --quest ]; then
      [ $# -le 3 ] || { echo "usage: $0 install [--quest [DIR]]" >&2; exit 2; }
      model=${3:-'~/.local/share/frametop-research/quest3'}
      [[ $model = /* || $model = '~/'* ]] || { echo "ft-npud: DIR is a path on the Frame: absolute, or ~/..." >&2; exit 2; }
    elif [ $# -gt 1 ]; then
      echo "usage: $0 install [--quest [DIR]]" >&2; exit 2
    fi
    if [ "$FRAME_RELEASE" = 0 ]; then
      "$root/npu/build.sh"
    else
      [ -x "$root/npu/build/tree/python/bin/python3" ] || { echo "ft-npud: this release has no npu/build/tree" >&2; exit 1; }
    fi
    uid=$(on_frame 'id -u')
    if [ -n "$model" ]; then
      # a ~ at the start is the Frame user's home (the folder is on the Frame, even from a PC)
      case $model in '~/'*) m='"$HOME"/'$(q "${model#\~/}") ;; *) m=$(q "$model") ;; esac
      on_frame "/usr/bin/bash $(q "$FRAME_REPO/npu/quest/tree.sh") $(q "$tree") $m" || exit 4
      tree=$tree-quest
    fi
    frame_sudo "/usr/bin/bash $(q "$root_sh") install $(q "$tree") $uid" ;;
  uninstall)
    frame_sudo "/usr/bin/bash $(q "$root_sh") uninstall" ;;
  status)
    on_frame "/usr/bin/bash $(q "$root_sh") status" ;;
  *) echo "usage: $0 [install [--quest [DIR]]|uninstall|status]" >&2; exit 2 ;;
esac
