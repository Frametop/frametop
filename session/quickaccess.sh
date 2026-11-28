#!/usr/bin/env bash
# Quick Access without the desktop: the palm's Steam menu and Quick Access card while the Frametop
# desktop is closed. frametop-quickaccess.service runs it; with HANDS_MODE=always, SteamVR wants that
# unit and hands/handsmode.py starts it as a desktop ends ("desktop down"). It runs ft-screens alone
# (--quick-only: no KWin, no screens, no remote displays), named ft-quickaccess, so what asks whether the
# desktop runs (pgrep -x ft-screens) doesn't count it, and its card leaves out the tiles that need the
# desktop and offers Open Frametop instead (screens/palmtiles.h).
#   Both need ft-screens' control socket and overlays, so the desktop's session stops this unit before
# its own ft-screens starts (session/frametop-session.sh). One that's starting or ending (its unit,
# frametop-desktop, or its ft-screens still there) has this wait for it, and stop if it's still there.
# FT_QUICK_DRY=1 stops before starting ft-screens (tests), FT_QUICK_WAIT how long to wait (seconds).
set -u

here=$(dirname "$(readlink -f "$0")")
wait_s=${FT_QUICK_WAIT:-30}
[[ $wait_s =~ ^[0-9]+$ ]] || wait_s=30

desktop() {
  pgrep -x ft-screens >/dev/null && return 0
  case $(systemctl --user is-active frametop-desktop 2>/dev/null) in
    active | activating | deactivating | reloading) return 0 ;;
  esac
  return 1
}
steamvr() { pgrep -x vrserver >/dev/null && pgrep -x vrcompositor >/dev/null; }

# ft-screens is an overlay app: it needs SteamVR's server and compositor up (the unit starts as soon as
# SteamVR's does), and no desktop.
for _ in $(seq "$wait_s"); do
  steamvr && ! desktop && break
  sleep 1
done
if desktop; then
  echo "the Frametop desktop is running: its own ft-screens has Quick Access"
  exit 0
fi
if ! steamvr; then
  echo "SteamVR isn't running: no Quick Access without the desktop" >&2
  exit 1
fi
[ "${FT_QUICK_DRY:-0}" = 1 ] && { echo "would start Quick Access without the desktop"; exit 0; }

# Its log is the desktop's ft-screens' (rotated by size, screens/logfile.h), so one file says what the
# palm did, with the desktop or without.
screens_log=$HOME/.local/state/frametop/screens.log
mkdir -p "${screens_log%/*}"
echo "starting Quick Access without the desktop (ft-screens --quick-only)"
exec "$here/../scripts/in-box" "$here/../screens/build/ft-screens" --quick-only --log "$screens_log" \
  --socket ft-quickaccess-0 >> "$screens_log" 2>&1 < /dev/null
