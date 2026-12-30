#!/usr/bin/env bash
# Build ft-remote-input.so (remote-input.c) in the dev container; krdpserver and xfreerdp load it there.
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
"$root/scripts/sync.sh" >/dev/null
exec "$root/scripts/frame.sh" -C remote 'set -e; mkdir -p build
gcc -std=gnu11 -O2 -Wall -Wextra -fvisibility=hidden -shared -fPIC -o build/ft-remote-input.so remote-input.c
strip --strip-unneeded build/ft-remote-input.so
echo "built build/ft-remote-input.so"'
