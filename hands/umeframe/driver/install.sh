#!/usr/bin/env bash
# Install, remove, or check the experimental UmeFrame skeletal hand-tracking SteamVR driver (fht)
# on the Steam Frame. Mirrors pointer/driver/install.sh.
#
# Usage (on the Steam Frame):
#   hands/umeframe/driver/install.sh install     # copy to ~/.local/share/frametop/fht and register
#   hands/umeframe/driver/install.sh uninstall   # unregister and delete
#   hands/umeframe/driver/install.sh status      # show install + vrpathreg state
#   hands/umeframe/driver/install.sh log [N]     # recent [fht] lines from vrserver.txt
#
# SteamVR loads external drivers only at startup: restart SteamVR once after install or uninstall.
# Once loaded, toggling VR-game hands in Frametop Input Settings takes effect live without restarting SteamVR.
set -euo pipefail
dir=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
ume=$(cd "$dir/.." && pwd)
dest="$HOME/.local/share/frametop/fht"
cfg_dir="$HOME/.config/frame-hand-tracking"
cfg="$cfg_dir/driver.txt"
reg=/opt/steamvr/bin/linuxarm64/vrpathreg

run_vrpathreg() {
  local noopen
  noopen=$(mktemp -d)
  # shellcheck disable=SC2064
  trap "rm -rf '$noopen'" RETURN
  printf '#!/bin/sh\nexit 0\n' > "$noopen/xdg-open"
  chmod +x "$noopen/xdg-open"
  PATH="$noopen:$PATH" XDG_CONFIG_HOME="$HOME/.config" LD_LIBRARY_PATH=/opt/steamvr/bin/linuxarm64 "$reg" "$@"
}

case ${1:-install} in
  install)
    so="$ume/build/driver_fht.so"
    [ -f "$so" ] || { echo "fht-driver: missing $so (build hands/umeframe first)" >&2; exit 1; }
    rm -rf "$dest.new"
    mkdir -p "$dest.new/bin/linuxarm64"
    cp -r "$dir/fht/." "$dest.new/"
    cp "$so" "$dest.new/bin/linuxarm64/driver_fht.so"
    if [ -d "$dest" ] && diff -r -q "$dest" "$dest.new" >/dev/null; then
      rm -rf "$dest.new"
      echo "fht driver unchanged"
    else
      rm -rf "$dest"
      mv "$dest.new" "$dest"
      echo "fht driver installed to $dest; restart SteamVR once to load it"
    fi
    if [ ! -f "$cfg" ]; then
      mkdir -p "$cfg_dir"
      cp "$dir/driver.example.txt" "$cfg"
      echo "wrote default driver config: $cfg"
    fi
    if [ -x "$reg" ]; then
      run_vrpathreg adddriver "$dest"
      run_vrpathreg show | grep -A6 -i 'external' || true
    else
      echo "fht-driver: $reg not found (skipped vrpathreg)" >&2
    fi
    ;;
  uninstall)
    if [ -x "$reg" ]; then
      run_vrpathreg removedriver "$dest" || true
    fi
    rm -rf "$dest" "$dest.new"
    echo "fht driver removed; restart SteamVR to unload it"
    ;;
  status)
    printf "binary: %s\n" "$([ -f "$dest/bin/linuxarm64/driver_fht.so" ] && echo installed || echo missing)"
    printf "config: %s\n" "$([ -f "$cfg" ] && echo "$cfg" || echo default)"
    if [ -x "$reg" ]; then
      run_vrpathreg show | grep -A6 -i 'external' || true
    fi
    ;;
  log)
    grep -iE '\[fht\]|driver_fht' "$HOME/.local/share/Steam/logs/vrserver.txt" 2>/dev/null | tail -n "${2:-30}" || true
    ;;
  *)
    echo "usage: $0 install | uninstall | status | log [N]" >&2
    exit 2
    ;;
esac
