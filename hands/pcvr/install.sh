#!/usr/bin/env bash
# Install or remove the opt-in frametop-handspcvr.service user unit.
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
# shellcheck source=../../scripts/_env.sh
. "$root/scripts/_env.sh"
# shellcheck source=../../scripts/install-lib.sh
. "$root/scripts/install-lib.sh"
frame="$root/scripts/frame.sh"
unit=frametop-handspcvr.service

case "${1:-install}" in
  install)
    "$root/scripts/sync.sh" >/dev/null
    install_unit "$root/hands/pcvr/$unit"
    "$frame" --host "set -e; pkill -x ft-handspcvr || true
$(enable_units $unit)
$(start_with_steamvr $unit)"
    ;;
  uninstall)
    "$frame" --host "systemctl --user disable --now $unit 2>/dev/null; rm -f ~/.config/systemd/user/$unit; systemctl --user daemon-reload; echo removed"
    ;;
  *)
    echo "Usage: $0 [install|uninstall]" >&2
    exit 2
    ;;
esac
