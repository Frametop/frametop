#!/usr/bin/env bash
# Install, switch, or remove ft-npud-ume.service (Hexagon v75 HMX Stage 0-3 offload for
# UmeTrack "Leeroy's experimental" hand tracking). Keeps stock ft-npud untouched at
# /home/.steamos/offload/var/lib/ft-npud and uses systemd Conflicts= so only one NPU daemon
# touches /dev/cdsp at a time.
#
# Usage (on the Steam Frame, uses sudo):
#   npu/ume-npu.sh install [UMETRACK_HMX_NPZ]   # default: ~/.local/share/frametop/hands/umeframe/umetrack/umetrack_hmx.npz
#   npu/ume-npu.sh use-ume                      # enable & start ft-npud-ume (cleanly stops stock ft-npud)
#   npu/ume-npu.sh use-stock                    # enable & start stock ft-npud (cleanly stops ft-npud-ume)
#   npu/ume-npu.sh status
#   npu/ume-npu.sh uninstall                    # remove ft-npud-ume and restore stock ft-npud
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
STOCK_TREE=/home/.steamos/offload/var/lib/ft-npud
UME_TREE=/home/.steamos/offload/var/lib/ft-npud-ume
UME_MNT=/var/lib/ft-npud-ume
UNIT=/etc/systemd/system/ft-npud-ume.service
DEFAULT_NPZ="$HOME/.local/share/frametop/hands/umeframe/umetrack/umetrack_hmx.npz"

wait_serving() {
  local unit=$1 inv
  inv=$(systemctl show -P InvocationID "$unit") && [ -n "$inv" ] || return 1
  for _ in $(seq 60); do
    if [[ $(journalctl -q -o cat "_SYSTEMD_INVOCATION_ID=$inv" 2>/dev/null) == *'; serving /'* ]]; then
      return 0
    fi
    [ "$(systemctl show -P InvocationID "$unit")" = "$inv" ] && systemctl is-active -q "$unit" || return 1
    sleep 0.5
  done
  return 1
}

cmd=${1:-status}
case "$cmd" in
  install)
    npz=${2:-$DEFAULT_NPZ}
    [ -f "$npz" ] || { echo "ume-npu: missing $npz (run npu/app/probe/ume_plan.py pack first)" >&2; exit 1; }
    [ -d "$STOCK_TREE/python" ] && [ -d "$STOCK_TREE/app" ] || {
      echo "ume-npu: stock $STOCK_TREE not installed (run npu/install.sh first)" >&2; exit 1;
    }
    uid=$(id -u)
    tmp=$(mktemp -d)
    trap 'rm -rf "$tmp"' EXIT
    # Stage only our 3 small files as the user, then copy into root-owned tree via sudo.
    cp "$root/npu/app/probe/ume_plan.py" "$tmp/ume_plan.py"
    cp "$root/npu/app/npud/ume_serve.py" "$tmp/ume_serve.py"
    cp "$npz" "$tmp/umetrack_hmx.npz"
    sed "s/@UID@/$uid/g" "$root/npu/ft-npud-ume.service" > "$tmp/ft-npud-ume.service"

    sudo bash -euo pipefail -c '
      stock=$1 ume=$2 mnt=$3 tmp=$4 unit=$5
      stage="${ume}.new"
      rm -rf "$stage"
      mkdir -p "$stage/graphs"
      cp -a "$stock/python" "$stage/python"
      cp -a "$stock/app" "$stage/app"
      install -m 0644 -o root -g root "$tmp/ume_plan.py" "$stage/app/probe/ume_plan.py"
      install -m 0644 -o root -g root "$tmp/ume_serve.py" "$stage/app/npud/ume_serve.py"
      install -m 0644 -o root -g root "$tmp/umetrack_hmx.npz" "$stage/graphs/umetrack_hmx.npz"
      install -m 0644 -o root -g root "$tmp/ft-npud-ume.service" "$stage/ft-npud-ume.service"
      find "$stage" -depth -name __pycache__ -exec rm -rf {} +
      chown -R root:root "$stage"
      chmod -R u=rwX,go=rX "$stage"
      # Run trust.py preflight over the staged tree before swapping into place.
      /usr/bin/python3 -I -S -B "$stage/app/npud/trust.py" "$stage"
      rm -rf "${ume}.prev"
      if [ -d "$ume" ]; then mv "$ume" "${ume}.prev"; fi
      mv "$stage" "$ume"
      rm -rf "${ume}.prev"
      install -d -m 0755 -o root -g root "$mnt"
      install -m 0644 -o root -g root "$ume/ft-npud-ume.service" "$unit"
      systemctl daemon-reload
    ' _ "$STOCK_TREE" "$UME_TREE" "$UME_MNT" "$tmp" "$UNIT"
    echo "installed $UME_TREE and $UNIT (run '$0 use-ume' to activate)"
    ;;
  use-ume)
    [ -f "$UNIT" ] || { echo "ume-npu: $UNIT not installed (run '$0 install' first)" >&2; exit 1; }
    sudo systemctl disable --now ft-npud.service 2>/dev/null || true
    sudo systemctl enable --now ft-npud-ume.service
    wait_serving ft-npud-ume.service || { journalctl -u ft-npud-ume.service --no-pager -n 15 >&2; exit 1; }
    journalctl -u ft-npud-ume.service --no-pager -o cat -n 4
    ;;
  use-stock)
    sudo systemctl disable --now ft-npud-ume.service 2>/dev/null || true
    sudo systemctl enable --now ft-npud.service
    wait_serving ft-npud.service || { journalctl -u ft-npud.service --no-pager -n 15 >&2; exit 1; }
    journalctl -u ft-npud.service --no-pager -o cat -n 4
    ;;
  status)
    printf "ft-npud.service:     %s\n" "$(systemctl is-active ft-npud.service 2>/dev/null || true)"
    printf "ft-npud-ume.service: %s\n" "$(systemctl is-active ft-npud-ume.service 2>/dev/null || true)"
    ls -la /run/ft-npud/ 2>/dev/null || true
    ;;
  uninstall)
    sudo systemctl disable --now ft-npud-ume.service 2>/dev/null || true
    sudo rm -f "$UNIT"
    sudo rm -rf "$UME_TREE" "${UME_TREE}.new" "${UME_TREE}.prev" "$UME_MNT"
    sudo systemctl daemon-reload
    if [ -f /etc/systemd/system/ft-npud.service ]; then
      sudo systemctl enable --now ft-npud.service || true
    fi
    echo "removed ft-npud-ume"
    ;;
  *)
    echo "usage: $0 install [UMETRACK_HMX_NPZ] | use-ume | use-stock | status | uninstall" >&2
    exit 2
    ;;
esac
