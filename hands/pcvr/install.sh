#!/usr/bin/env bash
# Install or remove the opt-in frametop-handspcvr.service user unit.
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
# shellcheck source=../../scripts/_env.sh
. "$root/scripts/_env.sh"
# shellcheck source=../../scripts/install-lib.sh
. "$root/scripts/install-lib.sh"

case "${1:-install}" in
  install)
    install_unit "$root/hands/pcvr/frametop-handspcvr.service"
    frame_host "$(enable_units frametop-handspcvr.service)"
    frame_host "systemctl --user restart frametop-handspcvr.service"
    ;;
  uninstall)
    frame_host "systemctl --user disable --now frametop-handspcvr.service 2>/dev/null || true"
    frame_host "rm -f ~/.config/systemd/user/frametop-handspcvr.service && systemctl --user daemon-reload"
    ;;
  *)
    echo "Usage: $0 [install|uninstall]" >&2
    exit 2
    ;;
esac
