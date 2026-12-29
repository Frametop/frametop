#!/usr/bin/env bash
# Build ft-krdp-pointer.so (krdp-pointer.c) in the dev container; krdpserver loads it there.
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
"$root/scripts/sync.sh" >/dev/null
exec "$root/scripts/frame.sh" -C remote 'set -e; mkdir -p build
gcc -std=gnu11 -O2 -Wall -Wextra -fvisibility=hidden -shared -fPIC -o build/ft-krdp-pointer.so krdp-pointer.c
strip --strip-unneeded build/ft-krdp-pointer.so
echo "built build/ft-krdp-pointer.so"'
