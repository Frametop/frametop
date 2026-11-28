#!/usr/bin/env bash
# Install camera recording on a Frame with the Arcturus camera module: give ft-camgrab, the
# recorder's grabber, its file capabilities (asks for the password, once per build of it), add
# "Start/Stop Camera Recording" to the Frametop menu, and set SteamVR's colour cameras to their
# full size (camsize.py; it counts from SteamVR's next start). install.sh offers this on a headset
# that has the module. A release brings ft-camgrab built in its image (pack/Containerfile); a clone
# builds it first with camrec/build.sh.
#
#   camrec/install.sh [install]   # install or update
#   camrec/install.sh uninstall   # the menu entry goes, the cameras' size goes back to what it
#                                 # was, and ft-camgrab loses its capabilities (uninstall.sh does
#                                 # all three too). Recordings stay in ~/Videos/Frametop.
#   camrec/install.sh status
#   camrec/install.sh module      # exit 0 when this headset has the camera module
#
# ft-camgrab reads the camera buffers SteamVR's XRService already fills, as hand tracking's
# ft-camd does, and needs the same three capabilities for it: CAP_SYS_PTRACE (pidfd_getfd of
# XRService's buffers), CAP_PERFMON (the v4l2 tracepoint that says which buffer is new) and
# CAP_DAC_READ_SEARCH (the tracepoint's format files). It drops them all once it has set up,
# before it writes a file. A rebuild clears them.
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
. "$root/scripts/_env.sh"
. "$root/scripts/install-lib.sh"
caps='cap_sys_ptrace,cap_perfmon,cap_dac_read_search+ep'
bin=$(printf %q "$FRAME_REPO/camrec/build/ft-camgrab")
name=frametop-camrec.desktop
has_caps() { on_frame "getcap $bin 2>/dev/null | grep -q cap_sys_ptrace"; }
# The module's two colour sensors are arcimx616 on the camera I2C bus (0-0010 and 0-001a).
has_module() { on_frame 'grep -qs arcimx616 /sys/bus/i2c/devices/*/name'; }
camsize() { on_frame "python3 $(printf %q "$FRAME_REPO/camrec/camsize.py") $*"; }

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
    install_menu_entry "$root/camrec/ft-camrec.desktop" "$name"
    camsize on || echo "The colour cameras' full size isn't on (above). Turn it on with: camrec/ft-camrec fullsize on"
    has_module || echo "This headset shows no Arcturus camera module: recording needs one."
    echo
    echo "Installed. Pick \"Start/Stop Camera Recording\" in the Frametop menu, or run camrec/ft-camrec toggle"
    echo "(camrec/README.md). Recordings go to ~/Videos/Frametop."
    ;;
  uninstall)
    on_frame "rm -f $FT_APPS_DIR/$name"
    echo "Removed the menu entry."
    camsize off || echo "The colour cameras' size wasn't put back (above): camrec/ft-camrec fullsize off"
    if has_caps; then
      frame_sudo "setcap -r $bin" || { echo "warning: ft-camgrab keeps its capabilities (no password?)" >&2; exit 1; }
    fi
    echo "ft-camgrab has no capabilities"
    echo "Your recordings are still in ~/Videos/Frametop."
    ;;
  status)
    has_caps && echo "ft-camgrab has its capabilities" || echo "ft-camgrab has no capabilities (camrec/install.sh)"
    on_frame "[ -e $FT_APPS_DIR/$name ]" && echo "the menu entry is installed" || echo "no menu entry (camrec/install.sh)"
    camsize status || true
    has_module && echo "the Arcturus camera module is here" || echo "no Arcturus camera module on this headset"
    ;;
  module) has_module ;;
  *) echo "usage: $0 [install|uninstall|status|module]" >&2; exit 2 ;;
esac
