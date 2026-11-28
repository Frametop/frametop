#!/usr/bin/env bash
# Build the camera recorder's grabber in the dev container on the Frame, into camrec/build/:
# ft-camgrab (it runs on the host, so it's linked statically). --lab also builds the lab tools
# (camrec/lab: camprobe and enctest). A rebuilt ft-camgrab has lost its capabilities:
# camrec/install.sh sets them again.
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
lab=
[ "${1:-}" = --lab ] && lab=1
"$root/scripts/sync.sh" >/dev/null
cflags='-O2 -g -Wall -Wextra -Wno-unused-parameter'
cmd="mkdir -p build \
    && for f in ../hands/camd/tp.c ../hands/camd/xrcams.c grab/privs.c; do \
           \${CC:-cc} $cflags -c -o build/\$(basename \$f .c).o \$f || exit 1; done \
    && \${CXX:-c++} $cflags -std=c++17 -static -o build/ft-camgrab grab/main.cpp grab/source.cpp grab/eye.cpp \
           ../together/media/irisenc.cpp build/tp.o build/xrcams.o build/privs.o -lm"
[ -z "$lab" ] || cmd="$cmd \
    && \${CC:-cc} -O2 -g -Wall -Wextra -static -o build/camprobe lab/camprobe.c ../hands/camd/tp.c \
    && \${CXX:-c++} -O2 -g -Wall -Wextra -std=c++17 -static -o build/enctest lab/enctest.cpp ../together/media/irisenc.cpp"
exec "$root/scripts/frame.sh" -C camrec "$cmd && echo built \$(ls build/ft-camgrab build/camprobe build/enctest 2>/dev/null | tr '\n' ' ')"
