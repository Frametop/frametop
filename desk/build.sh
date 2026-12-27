#!/usr/bin/env bash
# Build ft-deskkeys (the desk keyboard, desk/README.md) in the dev container on the Frame, or inside the release image
# (FRAME_IN_BOX=1): desk/build/ft-deskkeys. It runs in the container, as ft-handview does. ONNX Runtime's C headers are
# hands/'s (hands/Makefile fetches them, pinned); its library is opened at run time.
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
"$root/scripts/sync.sh" >/dev/null
exec "$root/scripts/frame.sh" -C desk 'set -e; mkdir -p build/include
. ../scripts/openvr.sh
. ../scripts/stb.sh
stb_fetch build/include stb_truetype.h stb_image_write.h
make -s -C ../hands build/ort/include/onnxruntime_c_api.h
. ../scripts/objs.sh
cxx="g++ -std=c++17 -O2 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Ibuild/include -I../hands/build/ort/include $(pkg-config --cflags gbm libdrm libpulse)"
own="autocorrect bar board fingers ft-deskkeys handle holds keyboard models picture places reader relay session slide sound touchpad touchreader"
for f in $own; do obj $cxx -c -o build/$f.o $f.cpp; done
obj $cxx -c -o build/ortrun.o ../hands/track/ortrun.cpp
for f in label overlaytex rendernode; do obj $cxx -c -o build/$f.o ../screens/$f.cpp; done
objs_done
g++ -o build/ft-deskkeys $(printf "build/%s.o " $own ortrun label overlaytex rendernode) $OPENVR_LIBS $(pkg-config --libs gbm libdrm libpulse) -ldl -lpthread
strip --strip-unneeded build/ft-deskkeys
echo "built build/ft-deskkeys"'
