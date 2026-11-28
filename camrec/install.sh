#!/usr/bin/env bash
# Give the camera recorder's grabber its file capabilities, once per build of it.
#
#   camrec/install.sh [install]   # sudo setcap on camrec/build/ft-camgrab, unless it has them
#   camrec/install.sh uninstall   # take them back (uninstall.sh does this too)
#   camrec/install.sh status
#
# ft-camgrab reads the camera buffers SteamVR's XRService already fills, as hand tracking's
# ft-camd does, and needs the same three capabilities for it: CAP_SYS_PTRACE (pidfd_getfd of
# XRService's buffers), CAP_PERFMON (the v4l2 tracepoint that says which buffer is new) and
# CAP_DAC_READ_SEARCH (the tracepoint's format files). It drops them all once it has set up,
# before it writes a file. A rebuild clears them.
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
. "$root/scripts/_env.sh"
caps='cap_sys_ptrace,cap_perfmon,cap_dac_read_search+ep'
bin=$(printf %q "$FRAME_REPO/camrec/build/ft-camgrab")
has_caps() { on_frame "getcap $bin 2>/dev/null | grep -q cap_sys_ptrace"; }

case ${1:-install} in
  install)
    on_frame "[ -x $bin ]" || { echo "camrec/build/ft-camgrab isn't built: camrec/build.sh" >&2; exit 1; }
    if has_caps; then
      echo "ft-camgrab has its capabilities"
    else
      # setcap follows symlinks: a link there would hand the capabilities to whatever it points at.
      frame_sudo "if [ -L $bin ] || [ ! -f $bin ]; then echo 'ft-camgrab is not a plain file:' $bin >&2; exit 1; fi
setcap $caps $bin && getcap $bin"
    fi
    echo "Record with: camrec/ft-camrec toggle (camrec/README.md)"
    ;;
  uninstall)
    if has_caps; then
      frame_sudo "setcap -r $bin" || { echo "warning: ft-camgrab keeps its capabilities (no password?)" >&2; exit 1; }
    fi
    echo "ft-camgrab has no capabilities"
    ;;
  status) has_caps && echo "ft-camgrab has its capabilities" || echo "ft-camgrab has no capabilities (camrec/install.sh)" ;;
  *) echo "usage: $0 [install|uninstall|status]" >&2; exit 2 ;;
esac
