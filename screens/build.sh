#!/usr/bin/env bash
# Build ft-screens in the dev container on the Frame (screens/build/ft-screens), and
# ft-handtest, which tries the hand cutouts (handcut.cpp) on a test panel of its own, and
# ft-handview, which draws the hands when Room View is off (handview.cpp), and
# ft-spotpanel, frunner's search panel (frunner/ft-spotpanel.cpp; ft-frunner runs it), and
# ft-avatars, which draws avatar bodies (avatar/view, posed by avatar/pose; avatar/room for the
# people of a shared room): it is built here
# because it wears the hands ft-handview draws (handskin.cpp, handcut.cpp) and shows its mirror
# the way ft-handview shows them (vroutput.cpp).
# compositor.c is the wlroots side (C; wlroots headers aren't C++), vr.cpp the OpenVR side,
# remote.c the remote screens (their streams are ft-stream's, stream/build.sh), share.c the
# screens shared with a Together room (their encoders are ft-sharepanel's, together/build.sh),
# child.c how both run their programs.
# gsforward.cpp is the X side of the gamescope apps (gsforward.h), on xcb (wlroots-devel brings it);
# gslink.cpp runs it on a thread of its own; gamecores.cpp turns a Steam game's core dumps off there (gamecores.h).
# vrgsapps.cpp is the gamescope apps' panels, on OpenVR (vrpanel.h: what it shares with vr.cpp).
# vrpcstream.cpp gives them and Steam's windows back while a PC streams through Steam (pcstream.h).
# vrsteamwin.cpp is Steam's own windows as panels (steamwin.h; STEAM_DASH_PANEL, a Display Settings switch), and
# vrsteamfollow.cpp its popups, placed with them (steamplace.h), its menu glued to its page (steamglue.h), vrsteamhit.cpp
# Steam's own (empty) overlays shrunk to nothing (steamshrink.h); vrkbspot.cpp where Full Keyboard opens; steamcdp.cpp sends the laser on
# them to their pages in Steam's CEF, on a thread of its own (X's pointer doesn't reach them).
# vrtiles.cpp is the dashboard tiles' glue (the anchor, the grid's places, the focus, the memory, the tiles commands),
# vrtilecentre.cpp the centre display's glow (centreglow.h). vrlayoutgrab.cpp is Move All Windows (layoutgrab.h).
# vrrecentre.cpp is the quick reset (recentre.h), vrarrangedfrom.cpp where the screens were last arranged from (arrangedfrom.h). vrdeskedge.cpp: a desktop screen's edge sets its resolution.
# vrsizelock.cpp is a panel's size lock (Lock Size in its bar's menu), vrgamefloat.cpp its Float in World (gamefloat.h), vrshortcuts.cpp its Keyboard Shortcuts. vrcurveradius.cpp keeps a panel's curve radius set by hand, vrviewpin.cpp an app panel's Keep in View (viewpin.h). vrholdturn.cpp turns a panel a controller holds, with its grip (holdturn.h).
# vrbandroom.cpp keeps a panel's resize band and its bar off the panels near it (bandclear.h); vrresizeboth.cpp: a grab between two panels resizes both.
# vrmouselock.cpp is the 3D mouse locked to one window (mouselock.h).
# vrcarry.cpp is carry and carry-all (the carry toggle and its keys); vrcommand.cpp is ft_vr_command, the control
# socket's commands (vrcmd.h), and their panel, readout and visibility groups.
# vr.cpp needs OpenVR's IVRIPCResourceManagerClient (ImportDmabuf), which the header
# shipped with SteamVR on the Frame predates, so the build uses the public header from
# Valve's openvr repo (pinned in scripts/openvr.sh).
# label.cpp draws the panels' labels with stb_truetype (public domain, one header, pinned and
# checked in scripts/stb.sh);
# ft-handview --snapshot writes PNGs with stb_image_write (the same).
# ft-handview's hand models are compiled in once: tools/hand-asset.py makes build/handasset.cpp from
# screens/assets/hands each build (handasset.h, which declares it, is in the tree);
# a person's own are read at run time (handmodels.cpp, with avatar/modelfile.cpp's reader);
# its robot hand is built in code (handrobot.cpp); its camera hands (handcamera.h) read the
# tracking cameras' calibration with ft-hands' own reader (hands/track/calib.cpp, jsoncpp).
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
"$root/scripts/sync.sh" >/dev/null
exec "$root/scripts/frame.sh" -C screens 'set -e; mkdir -p build/include
. ../scripts/openvr.sh
. ../scripts/stb.sh
stb_fetch build/include stb_truetype.h stb_image_write.h
. ../scripts/objs.sh   # obj: only what changed is compiled, several at once
cc="gcc -std=c11 -O2 -Wall -Wno-unused-parameter $(pkg-config --cflags wlroots-0.20 wayland-server xkbcommon libdrm pixman-1)"
obj $cc -c -o build/compositor.o compositor.c
obj $cc -c -o build/remote.o remote.c
obj $cc -c -o build/apppanels.o apppanels.c
obj $cc -c -o build/share.o share.c
obj $cc -c -o build/child.o child.c
cxx="g++ -std=c++17 -O2 -Wall -Wno-missing-field-initializers -Ibuild/include $(pkg-config --cflags egl glesv2 gbm libdrm)"
obj $cxx -c -o build/vr.o vr.cpp
obj $cxx -c -o build/vrgsapps.o vrgsapps.cpp
obj $cxx -c -o build/vrpcstream.o vrpcstream.cpp
obj $cxx -c -o build/vrtiles.o vrtiles.cpp
obj $cxx -c -o build/vrcarry.o vrcarry.cpp
obj $cxx -c -o build/vrmouselock.o vrmouselock.cpp
obj $cxx -c -o build/vrcommand.o vrcommand.cpp
obj $cxx -c -o build/vrtilecentre.o vrtilecentre.cpp
obj $cxx -c -o build/vrbarmenu.o vrbarmenu.cpp
obj $cxx -c -o build/vrappscale.o vrappscale.cpp
obj $cxx -c -o build/vrbarhold.o vrbarhold.cpp
obj $cxx -c -o build/vrholdturn.o vrholdturn.cpp
obj $cxx -c -o build/vrhandscroll.o vrhandscroll.cpp
obj $cxx -c -o build/vrturn.o vrturn.cpp
obj $cxx -c -o build/vrlayoutgrab.o vrlayoutgrab.cpp
obj $cxx -c -o build/vrrecentre.o vrrecentre.cpp
obj $cxx -c -o build/vrarrangedfrom.o vrarrangedfrom.cpp
obj $cxx -c -o build/vrbarside.o vrbarside.cpp
obj $cxx -c -o build/vrdeskedge.o vrdeskedge.cpp
obj $cxx -c -o build/vrsizelock.o vrsizelock.cpp
obj $cxx -c -o build/vrgamefloat.o vrgamefloat.cpp
obj $cxx -c -o build/vrshortcuts.o vrshortcuts.cpp
obj $cxx -c -o build/vrviewpin.o vrviewpin.cpp
obj $cxx -c -o build/vrbandroom.o vrbandroom.cpp
obj $cxx -c -o build/vrresizeboth.o vrresizeboth.cpp
obj $cxx -c -o build/vrcurveradius.o vrcurveradius.cpp
obj $cxx -c -o build/vrresetask.o vrresetask.cpp
obj $cxx -c -o build/vrvoice.o vrvoice.cpp
obj $cxx -c -o build/vrnotice.o vrnotice.cpp
obj $cxx -c -o build/vrgamepad.o vrgamepad.cpp
obj $cxx -c -o build/vrsteampad.o vrsteampad.cpp
obj $cxx -c -o build/vrquick.o vrquick.cpp
obj $cxx -c -o build/vrgazemode.o vrgazemode.cpp
obj $cxx -c -o build/vrstats.o vrstats.cpp
obj $cxx -c -o build/vrsteamwin.o vrsteamwin.cpp
obj $cxx -c -o build/vrsteamfollow.o vrsteamfollow.cpp
obj $cxx -c -o build/vrsteamhit.o vrsteamhit.cpp
obj $cxx -c -o build/vrkbspot.o vrkbspot.cpp
obj $cxx -c -o build/label.o label.cpp
obj $cxx -c -o build/overlaytex.o overlaytex.cpp
obj $cxx -c -o build/handcut.o handcut.cpp
obj $cxx -c -o build/handrender.o handrender.cpp
obj $cxx -c -o build/rendernode.o rendernode.cpp
obj $cxx -c -o build/handinput.o handinput.cpp
obj $cxx -c -o build/palmmenu.o palmmenu.cpp
obj $cxx -c -o build/grabthat.o grabthat.cpp
obj $cxx -c -o build/steampanels.o steampanels.cpp
obj $cxx $(pkg-config --cflags xcb xcb-xtest xcb-icccm) -c -o build/gsforward.o gsforward.cpp
obj $cxx -pthread -c -o build/gslink.o gslink.cpp
obj $cxx -c -o build/gamecores.o gamecores.cpp
obj $cxx -pthread -c -o build/steamcdp.o steamcdp.cpp
obj $cxx -c -o build/handtest.o handtest.cpp
obj $cxx -c -o build/handmesh.o handmesh.cpp
obj $cxx -c -o build/handskin.o handskin.cpp
obj $cxx -c -o build/handmodels.o handmodels.cpp
obj $cxx -c -o build/modelfile.o ../avatar/modelfile.cpp
python3 -I tools/hand-asset.py --cpp build/handasset.cpp.new >/dev/null   # (kept when the same, so its object is too)
cmp -s build/handasset.cpp.new build/handasset.cpp || mv build/handasset.cpp.new build/handasset.cpp
obj $cxx -I. -c -o build/handasset.o build/handasset.cpp
obj $cxx -c -o build/handrobot.o handrobot.cpp
obj $cxx -c -o build/vroutput.o vroutput.cpp
obj $cxx -c -o build/calib.o ../hands/track/calib.cpp
obj $cxx $(pkg-config --cflags jsoncpp) -c -o build/handview.o handview.cpp
obj $cxx -c -o build/handsolidgpu.o handsolidgpu.cpp
obj $cxx -c -o build/handbackinggpu.o handbackinggpu.cpp
obj $cxx -c -o build/bodyfile.o ../avatar/bodyfile.cpp
obj $cxx -c -o build/bodypose.o ../avatar/pose/bodypose.cpp
avatars=""
for f in bodymesh handfit demo bodygpu windowview mirrorview belowview sheet stage canvas picture live main; do
  obj $cxx -Wextra -I. -c -o build/avatars-$f.o ../avatar/view/$f.cpp
  avatars="$avatars build/avatars-$f.o"
done
for f in room/people room/client room/room room/sentbody room/pretend room/roompicture abstract/abstract; do   # the people of a shared room
  obj $cxx -Wextra -I. -c -o build/avatars-${f/\//-}.o ../avatar/$f.cpp
  avatars="$avatars build/avatars-${f/\//-}.o"
done
for f in micear ownface; do   # the face of the avatar you wear: its mouth from the microphone
  obj $cxx -Wextra $(pkg-config --cflags libpulse-simple) -c -o build/avatars-$f.o ../avatar/face/$f.cpp
  avatars="$avatars build/avatars-$f.o"
done
objs_done
vrlibs="$(pkg-config --libs egl glesv2 gbm) $OPENVR_LIBS"
g++ -o build/ft-screens build/compositor.o build/remote.o build/apppanels.o build/share.o build/child.o build/vr.o build/vrgsapps.o build/vrpcstream.o build/vrtiles.o build/vrcarry.o build/vrmouselock.o build/vrcommand.o build/vrtilecentre.o build/vrbarmenu.o build/vrappscale.o build/vrbarhold.o build/vrholdturn.o build/vrhandscroll.o build/vrturn.o build/vrlayoutgrab.o build/vrrecentre.o build/vrarrangedfrom.o build/vrbarside.o build/vrdeskedge.o build/vrsizelock.o build/vrgamefloat.o build/vrshortcuts.o build/vrviewpin.o build/vrbandroom.o build/vrresizeboth.o build/vrcurveradius.o build/vrresetask.o build/vrvoice.o build/vrnotice.o build/vrgamepad.o build/vrsteampad.o build/vrquick.o build/vrgazemode.o build/vrstats.o build/vrsteamwin.o build/vrsteamfollow.o build/vrsteamhit.o build/vrkbspot.o build/label.o build/overlaytex.o build/handcut.o build/handrender.o build/rendernode.o build/handinput.o build/palmmenu.o build/grabthat.o build/steampanels.o build/gsforward.o build/gslink.o build/gamecores.o build/steamcdp.o \
  $(pkg-config --libs wlroots-0.20 wayland-server xkbcommon pixman-1 xcb xcb-xtest xcb-icccm) $vrlibs -pthread
g++ -o build/ft-handtest build/handtest.o build/handcut.o build/handrender.o build/rendernode.o $vrlibs
g++ -o build/ft-handview build/handview.o build/label.o build/overlaytex.o build/handsolidgpu.o build/handbackinggpu.o build/vroutput.o build/handmesh.o build/handskin.o build/handmodels.o build/modelfile.o build/handasset.o build/handrobot.o build/handcut.o build/handrender.o build/rendernode.o build/calib.o $vrlibs $(pkg-config --libs jsoncpp)
$cxx -o build/ft-spotpanel ../frunner/ft-spotpanel.cpp $(pkg-config --libs gbm libdrm) $OPENVR_LIBS -lpthread
g++ -o build/ft-avatars $avatars build/bodypose.o build/bodyfile.o build/modelfile.o build/handskin.o build/handmodels.o build/handasset.o build/handmesh.o build/handcut.o build/handrender.o build/rendernode.o build/vroutput.o $vrlibs $(pkg-config --libs libpulse-simple) -lpthread
strip --strip-unneeded build/ft-screens build/ft-handtest build/ft-handview build/ft-spotpanel build/ft-avatars
echo "built build/ft-screens build/ft-handtest build/ft-handview build/ft-spotpanel build/ft-avatars"'
