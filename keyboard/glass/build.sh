#!/usr/bin/env bash
# Build ft-kbglass (the glass over Full Keyboard that lasers type on) in the dev container, or
# inside the release image (FRAME_IN_BOX=1). It runs on the SteamOS host, beside ft-kbhost, so as
# for the SteamVR driver the glibc symbols it needs are checked (the host has 2.39).
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
"$root/scripts/sync.sh" >/dev/null
exec "$root/scripts/frame.sh" -C keyboard/glass 'set -e
mkdir -p build
. ../../scripts/openvr.sh
g++ -std=c++17 -O2 -fno-math-errno -Wall -Wno-unused-parameter -static-libstdc++ -static-libgcc $OPENVR_CFLAGS \
  -o build/ft-kbglass ft-kbglass.cpp $OPENVR_LIBS
strip --strip-unneeded build/ft-kbglass
max=$(objdump -T build/ft-kbglass | grep -oE "GLIBC_[0-9.]+" | sort -uV | tail -1)
echo "built build/ft-kbglass, newest glibc symbol: $max"
[ "$(printf "%s\n" "$max" GLIBC_2.39 | sort -V | tail -1)" = GLIBC_2.39 ] || { echo "needs newer glibc than the host has" >&2; exit 1; }'
