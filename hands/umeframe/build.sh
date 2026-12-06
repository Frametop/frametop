#!/usr/bin/env bash
# Build ft-umehands into hands/build/ in the build container (hands/Makefile, `make umeframe`): the dev
# container of a clone, or a release's own (scripts/in-box). It runs on the host, linked statically. It
# isn't part of hands/build.sh, which also fetches models. The first build builds ncnn, whose headers
# the program needs (a few minutes); NCNN=DIR, an ncnn install already on the Frame, skips that.
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
. "$root/scripts/_env.sh"
"$root/scripts/sync.sh" >/dev/null
on_frame "scripts/in-box make -s -C hands ${NCNN:+NCNN=$(printf %q "$NCNN")} umeframe && echo 'built hands/build/ft-umehands'"
