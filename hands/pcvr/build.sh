#!/usr/bin/env bash
# Build ft-handspcvr on the Frame, in the dev container (it also runs there).
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
"$root/scripts/sync.sh" >/dev/null
exec "$root/scripts/frame.sh" -C hands/pcvr 'set -e; mkdir -p ../build
. ../../scripts/openvr.sh
g++ -std=c++17 -O2 -Wall -Wextra -Wno-unused-parameter $OPENVR_CFLAGS \
  -o ../build/ft-handspcvr ft-handspcvr.cpp $OPENVR_LIBS -lpthread
strip --strip-unneeded ../build/ft-handspcvr
echo "built ../build/ft-handspcvr"'
