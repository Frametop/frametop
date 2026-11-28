#!/usr/bin/env bash
# Build the camera lab tools in the dev container, into camrec/build/: camprobe (what SteamVR's
# camera buffers hold) and enctest (can the encoder take both eyes). They run on the host, so
# they're linked statically.
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
"$root/scripts/sync.sh" >/dev/null
exec "$root/scripts/frame.sh" -C camrec "mkdir -p build \
    && \${CC:-cc} -O2 -g -Wall -Wextra -static -o build/camprobe lab/camprobe.c ../hands/camd/tp.c \
    && \${CXX:-c++} -O2 -g -Wall -Wextra -std=c++17 -static -o build/enctest lab/enctest.cpp ../together/media/irisenc.cpp \
    && echo built build/camprobe build/enctest"
