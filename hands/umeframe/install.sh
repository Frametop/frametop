#!/usr/bin/env bash
# UmeFrame's hands in Frametop (hands/umeframe/README.md): builds ft-umehands, routes UmeFrame's Frame-local
# hand traffic through it and starts its user service. UmeFrame's tracker keeps sending hands to port 27870
# and listening for head poses on 27871 (handtracking.conf). Its SteamVR driver moves to 27875 and sends its
# head poses to 27876 (driver.txt), and ft-umehands relays between them. The driver reads its ports when
# SteamVR starts: until then it gets the hands straight from the tracker.
# Run it again after a Frametop update (the unit names this tree's build) and after an UmeFrame update (its
# installer writes driver.txt again).
# Usage: hands/umeframe/install.sh [install]   needs UmeFrame installed; restart SteamVR after it
#        hands/umeframe/install.sh uninstall   stops and removes the service, puts UmeFrame's ports back
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
. "$root/scripts/_env.sh"
. "$root/scripts/install-lib.sh"
unit=frametop-umehands.service

# What both steps' Frame-side scripts start with: UmeFrame's driver.txt ("key = value" lines), and
# set_key KEY VALUE, which fails when the file says so already.
frame_lib() {
  cat <<'EOF'
set -euo pipefail
drv=$HOME/.config/frame-hand-tracking/driver.txt
set_key() {
  grep -qE "^[[:space:]]*$1[[:space:]]*=[[:space:]]*$2[[:space:]]*$" "$drv" && return 1
  if grep -qE "^[[:space:]]*$1[[:space:]]*=" "$drv"; then
    sed -i -E "s/^[[:space:]]*$1[[:space:]]*=.*/$1 = $2/" "$drv"
  else
    printf '%s = %s\n' "$1" "$2" >>"$drv"
  fi
}
EOF
}

case ${1:-install} in
  install)
    { frame_lib; echo '[ -f "$drv" ] || { echo "ft-umehands: no UmeFrame driver.txt at $drv (install UmeFrame first)" >&2; exit 1; }'; } |
      on_frame_script
    "$root/hands/umeframe/build.sh"
    # The driver's ports, and Frametop leaving UmeFrame's hand-view overlays (fht.handview.left/right, drawn
    # on the hands) out of its pointer and hand input. Without that each hand counts as touching a SteamVR
    # panel, its own ghost hand: no hand ray, and the touch laser aims into the ghost hand.
    moved=$({ frame_lib; cat <<'EOF'
moved=0
set_key port 27875 && moved=1
set_key head_pose_port 27876 || true
if python3 - "$1/conf" <<'PY'
import sys
sys.path.insert(0, sys.argv[1])
import ft_conf
items = ft_conf.items(ft_conf.read().get("POINTER_IGNORE", ""))
if "fht.handview.*" in items:
    sys.exit(1)
ft_conf.set_value("POINTER_IGNORE", ",".join(items + ["fht.handview.*"]))
PY
then
  echo "ft-umehands: POINTER_IGNORE has fht.handview.* now" >&2
  systemctl --user try-restart frametop-pointer.service || true
fi
((moved)) && echo moved
exit 0
EOF
    } | on_frame_script "$FRAME_REPO")
    install_unit "$root/hands/umeframe/$unit"
    on_frame "$(enable_units $unit); systemctl --user restart $unit
sleep 1; echo \"$unit: \$(systemctl --user is-active $unit)\"; journalctl --user -u $unit --no-pager -o cat -n 3"
    [ -z "$moved" ] || echo "ft-umehands: UmeFrame's driver ports moved. Restart SteamVR to route its hands through ft-umehands." ;;
  uninstall)
    on_frame "systemctl --user disable --now $unit 2>/dev/null; rm -f $FT_UNIT_DIR/$unit; systemctl --user daemon-reload; echo removed"
    { frame_lib; cat <<'EOF'
[ -f "$drv" ] || exit 0
moved=0
set_key port 27870 && moved=1
set_key head_pose_port 27871 || true
((moved)) && echo "ft-umehands: UmeFrame's ports are back in driver.txt. Restart SteamVR so its driver listens there again."
exit 0
EOF
    } | on_frame_script ;;
  *) echo "usage: $0 [install|uninstall]" >&2; exit 2 ;;
esac
