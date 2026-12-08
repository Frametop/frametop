#!/usr/bin/env bash
# Build ft-hands-ume and driver_fht.so (UmeFrame experimental hand-tracking backend and optional
# SteamVR skeletal VR-game driver) in the Frametop container into hands/umeframe/build/.
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
"$root/scripts/sync.sh" >/dev/null
exec "$root/scripts/frame.sh" -C hands/umeframe 'make -s all && echo built build/ft-hands-ume build/driver_fht.so'
