#!/usr/bin/env bash
# Install, start, stop, or inspect hand tracking on the Frame: ft-camd (the camera broker) and
# ft-hands (the tracker), user services that stop with SteamVR. HANDS_MODE in frametop.conf says
# when they start (hands/handsmode.py: with the Frametop desktop, with SteamVR, or off, the
# default); ft-handsctl on|off (on the Frame) or hands/run.sh start|stop do it by hand.
# install also puts the camera watcher in place and starts it (hands/ft-camwatch: it says when
# SteamVR leaves the upper cameras off or out of step, and resyncs them while the headset is off).
# Usage: hands/run.sh install|uninstall    # install applies HANDS_MODE
#        hands/run.sh caps      # give ft-camd its capabilities again (a rebuild clears them)
#        hands/run.sh uncaps    # take them back, unless the Hand Recorder or the services use them
#        hands/run.sh start|stop|restart|status|log [lines]
# install and caps need the password (sudo setcap, once per build of ft-camd), and so do
# uninstall and uncaps when they take the capabilities back. It's asked in the terminal, on the
# Frame or from a PC (frame_sudo in scripts/_env.sh, which also takes it from the repo's .env).
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
. "$root/scripts/_env.sh"
. "$root/scripts/install-lib.sh"
frame="$root/scripts/frame.sh"
units="frametop-camd.service frametop-hands.service frametop-handview.service frametop-quickaccess.service"
# ft-handview (the hands drawn with Room View off) is screens/' build (screens/build.sh, which
# the desktop's install runs); its unit sits there too. Quick Access without the desktop (the palm
# menu while the desktop is closed, HANDS_MODE=always) is ft-screens too, run by session/quickaccess.sh.
# Not one of $units: it runs whether hand tracking does or not, and outlives SteamVR.
watch_unit=frametop-camwatch.service
# The desk keyboard (desk/): systemd starts and stops it with ft-hands (the unit's WantedBy and PartOf), so it isn't
# one of $units either.
desk_unit=frametop-deskkeys.service
unit_dir() {
  case $1 in
    frametop-handview.service) echo screens ;;
    frametop-quickaccess.service) echo session ;;
    frametop-deskkeys.service) echo desk ;;
    *) echo hands ;;
  esac
}
# pidfd_getfd on XRService (ptrace_scope=1), system-wide tracepoints, and their root-only
# format files. ft-camd drops them all once it has set up.
caps=cap_sys_ptrace,cap_perfmon,cap_dac_read_search+ep
# Installed, two things use ft-camd's capabilities: the Hand Recorder (hands/rec/install.sh: its
# menu entry) and the services. ft-cutouts uses them too, but installs nothing.
handrec_entry='~/.local/share/applications/frametop-handrec.desktop'
camd_unit='~/.config/systemd/user/frametop-camd.service'

sudo_run() { frame_sudo "$1"; }

set_caps() {  # only when missing: a rebuild clears them, a reinstall doesn't
  local bin
  bin=$(printf %q "$FRAME_REPO/hands/build/ft-camd")
  if on_frame "getcap $bin | grep -q cap_sys_ptrace"; then
    echo "ft-camd has its capabilities"
    return
  fi
  # setcap follows symlinks: a link there would hand the capabilities to whatever it points at.
  sudo_run "if [ -L $bin ] || [ ! -f $bin ]; then echo 'ft-camd is not a plain file:' $bin >&2; exit 1; fi
setcap $caps $bin && getcap $bin"
}

# A left-over binary shouldn't keep its read-any-file powers, but while the Hand Recorder or
# the services are installed, they still need them. Best effort: without the password it warns.
drop_caps() {
  local bin who
  bin=$(printf %q "$FRAME_REPO/hands/build/ft-camd")
  who=$(on_frame "if ! { [ -x $bin ] && getcap $bin | grep -q cap_sys_ptrace; }; then echo none
elif [ -e $handrec_entry ]; then echo recorder
elif [ -e $camd_unit ]; then echo services
else echo nobody; fi") || who=none
  case $who in
    recorder) echo "kept ft-camd's capabilities: the Hand Recorder uses them" ;;
    services) echo "kept ft-camd's capabilities: hand tracking's services use them (hands/run.sh uninstall)" ;;
    nobody) sudo_run "setcap -r $bin" || echo "warning: couldn't drop ft-camd's capabilities (no password?)" >&2 ;;
  esac
}

states="for u in $units; do echo \"\$u: \$(systemctl --user is-active \$u)\"; done"

case ${1:-status} in
  install)
    # A release brings them built (pack/Containerfile), and never builds (FRAME_RELEASE).
    [ "$FRAME_RELEASE" = 1 ] || { "$root/hands/build.sh"; "$root/desk/build.sh"; }
    set_caps
    for u in $units $watch_unit $desk_unit; do
      install_unit "$root/$(unit_dir $u)/$u"
    done
    # Started as HANDS_MODE says (off: not at all; Frametop Settings, Hands), or by hand
    # with ft-handsctl on|off (linked into ~/.local/bin).
    # Smoother hands mode (60 fps, hands/handsrate.py) is on by default: turned on once, from
    # SteamVR's next start, and left as the Hands page sets it after that.
    # Hand input (pinches, the ray, touch, the palm menu: hands/handsinput.py) comes on too,
    # unless it was switched off on the Hands page.
    "$frame" --host "set -e; $(enable_units $watch_unit $desk_unit); systemctl --user restart $watch_unit
python3 $(printf %q "$FRAME_REPO/hands/handsmode.py") apply
python3 $(printf %q "$FRAME_REPO/hands/handsrate.py") default || echo 'Smoother hands mode: not turned on (above): turn it on in the Hands page of Frametop Settings'
python3 $(printf %q "$FRAME_REPO/hands/handsinput.py") default || echo 'hand input: not turned on (above): turn it on in the Hands page of Frametop Settings'
mkdir -p ~/.local/bin && ln -sfn $(printf %q "$FRAME_REPO/hands/ft-handsctl") ~/.local/bin/ft-handsctl
$states; python3 $(printf %q "$FRAME_REPO/hands/handsmode.py") status" ;;
  caps)  # then what HANDS_MODE wants starts, if it couldn't without them
    set_caps
    on_frame "python3 $(printf %q "$FRAME_REPO/hands/handsmode.py") apply" ;;
  uncaps) drop_caps ;;
  uninstall)
    "$frame" --host "systemctl --user disable --now $units $watch_unit $desk_unit 2>/dev/null
for u in $units $watch_unit $desk_unit; do rm -f ~/.config/systemd/user/\$u; done; systemctl --user daemon-reload
[ -L ~/.local/bin/ft-handsctl ] && rm -f ~/.local/bin/ft-handsctl; echo removed"
    drop_caps ;;  # once the units are gone, so they don't count as a user
  start|stop|restart) "$frame" --host "systemctl --user $1 $units; $states" ;;
  status) "$frame" --host "$states; journalctl --user -u frametop-hands.service --no-pager -o cat -n 4" || true ;;
  log) "$frame" --host "journalctl --user -u frametop-camd.service -u frametop-hands.service --no-pager -o short -n ${2:-30}" ;;
  *) echo "usage: $0 install|uninstall|caps|uncaps|start|stop|restart|status|log [lines]" >&2; exit 2 ;;
esac
