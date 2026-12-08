# Experimental UmeFrame hand-tracking backend (ft-hands-ume), built into build/.
# Linked against the container's sherpa_onnx libonnxruntime.so (v1.28.2, already in the
# Frametop image) and OpenVR's libopenvr_api.so (fetched/linked via scripts/openvr.sh).
# Only the MIT-licensed ONNX Runtime C API header is fetched once into build/ort/include
# from Microsoft's pinned NuGet package (verified by sha256).
ORT_VER    = 1.23.1
ORT_SHA256 = e04551ecddfd42e1922c8cb916f5faf2c229ae5edfe2fe883cc1193c52e16a28
ORT_URL    = https://api.nuget.org/v3-flatcontainer/microsoft.ml.onnxruntime/$(ORT_VER)/microsoft.ml.onnxruntime.$(ORT_VER).nupkg

SHERPA_ORT := $(firstword $(wildcard /opt/frametop/venv/lib/python*/site-packages/sherpa_onnx/lib/libonnxruntime.so))
ifneq ($(SHERPA_ORT),)
  ORT_LIBDIR  := $(patsubst %/,%,$(dir $(SHERPA_ORT)))
  ORT_LDFLAGS := -L$(ORT_LIBDIR) -lonnxruntime -Wl,-rpath,$(ORT_LIBDIR)
  ORT_DEP     := build/ort/include/onnxruntime_c_api.h
else
  ORT_LIBDIR  := build/ort/lib
  ORT_LDFLAGS := -Lbuild/ort/lib -lonnxruntime -Wl,-rpath,\$$ORIGIN/ort/lib
  ORT_DEP     := build/ort/include/onnxruntime_c_api.h build/ort/lib/libonnxruntime.so
endif

OPENVR_LIB   ?= /opt/steamvr/bin/linuxarm64
OPENVR_RPATH := /opt/steamvr/bin/linuxarm64:$(OPENVR_LIB)

CXXFLAGS ?= -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-psabi
CXXFLAGS += -std=c++17 -I. -Ibuild/include -Ibuild/ort/include

UME_CORE = common/config.cpp common/json.cpp common/udp.cpp gestures/gestures.cpp \
           output/hand_processor.cpp output/packet.cpp \
           daemon/head_feed.cpp \
           backends/ort_session.cpp \
           backends/mediapipe/mp_hands.cpp backends/mediapipe/hand_fusion.cpp \
           backends/mediapipe/meta_det.cpp backends/mediapipe/mediapipe_backend.cpp \
           backends/umetrack/ume_geometry.cpp backends/umetrack/microgestures.cpp \
           backends/umetrack/crop_encoder.cpp backends/umetrack/umetrack_backend.cpp \
           bridge.cpp vr_games.cpp

DRIVER_SRC = driver/driver_fht.cpp common/config.cpp common/udp.cpp \
             output/packet.cpp output/steamvr_skeleton.cpp

FT_SHARED = ../track/calib.cpp ../track/calibfile.cpp ../track/park.cpp ../track/pidfile.cpp ../track/npuserver.cpp

HDR = $(wildcard *.h fht/*.h common/*.h gestures/*.h output/*.h daemon/*.h backends/*.h backends/mediapipe/*.h backends/umetrack/*.h) \
      ../camd/fhring.h ../include/fh_hands.h ../include/fh_gestures.h ../include/fh_calib.h \
      ../track/calib.h ../track/calibfile.h ../track/cpus.h ../track/park.h ../track/pidfile.h ../track/npuserver.h \
      ../../conf/ft_conf.h ../../conf/vrscene.h

all: build/ft-hands-ume build/driver_fht.so

build/include/openvr.h build/include/openvr_driver.h: ../../scripts/openvr.sh
	@bash -c '. ../../scripts/openvr.sh'

build/ort/include/onnxruntime_c_api.h build/ort/lib/libonnxruntime.so:
	@mkdir -p build/ort/include build/ort/lib
	curl -fsSL -o build/ort/ort.nupkg "$(ORT_URL)"
	echo "$(ORT_SHA256)  build/ort/ort.nupkg" | sha256sum -c --quiet
	python3 -c 'import os, zipfile; z = zipfile.ZipFile("build/ort/ort.nupkg"); \
	  [open("build/ort/include/" + os.path.basename(n), "wb").write(z.read(n)) for n in z.namelist() if n.startswith("build/native/include/") and not n.endswith("/")]; \
	  open("build/ort/lib/libonnxruntime.so", "wb").write(z.read("runtimes/linux-arm64/native/libonnxruntime.so"))'
	ln -sf libonnxruntime.so build/ort/lib/libonnxruntime.so.1
	rm -f build/ort/ort.nupkg

build/ft-hands-ume: main.cpp $(UME_CORE) $(FT_SHARED) $(HDR) build/include/openvr.h $(ORT_DEP)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -o $@ main.cpp $(UME_CORE) $(FT_SHARED) \
	  $(ORT_LDFLAGS) -L$(OPENVR_LIB) -lopenvr_api -Wl,-rpath,$(OPENVR_RPATH) -ljsoncpp -lpthread
	strip --strip-unneeded $@

build/driver_fht.so: $(DRIVER_SRC) $(HDR) build/include/openvr_driver.h
	@mkdir -p build
	$(CXX) -std=c++17 -O2 -ffunction-sections -fdata-sections -fPIC -shared -fvisibility=hidden \
	  -fno-math-errno -Wall -Wextra -Wno-unused-parameter -Wno-psabi \
	  -I. -Ibuild/include \
	  -static-libstdc++ -static-libgcc -Wl,--exclude-libs,ALL,--gc-sections \
	  -o $@ $(DRIVER_SRC) -lpthread
	strip --strip-unneeded $@

clean:
	rm -f build/ft-hands-ume build/driver_fht.so

.PHONY: all clean
