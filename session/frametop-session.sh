#!/bin/bash
# Runs on the Frame host (not in the container). Starts a Plasma desktop with several
# screens, each its own SteamVR panel. Modeled on /usr/bin/steamos-nested-desktop, which
# does the same with one screen in gamescope.
#
# Backends (BACKEND in ~/.config/frametop.conf):
#   screens    (default) ft-screens (screens), our own compositor: KWin opens a
#              window per screen, ft-screens gives each its size (from the layout, see
#              layout) and shows it as its own panel. Any resolution and shape.
#   gamescope  gamescope in PerWindow mode: every screen one size, at most 1920x1080
#              worth of pixels, panels owned by the SteamVR dashboard.
#
# Settings come from ~/.config/frametop.conf (see frametop.conf.example) and, for the
# screens backend, ~/.config/frametop-layout.json (Frametop Settings writes both).
# FT_BACKEND, FT_SCREENS, FT_WIDTH, FT_HEIGHT, and FT_PHYS_WIDTH override them.
#
# FT_STREAMS_ONLY=1 (Remote Displays' Stream without the desktop, desktops.sh streams) starts
# ft-screens alone, with no KWin or Plasma: the remote displays stream as panels, and the
# desktop's screens aren't there. Screens backend only.
#
# With HANDS_MODE=always, Quick Access without the desktop (session/quickaccess.sh) runs while no
# session does; a session with the screens backend stops it before its ft-screens starts, and
# handsmode's "desktop down" starts it again as the session ends.
set -eu

here=$(dirname "$(readlink -f "$0")")
# Started from the VR launcher, the desktop inherits the Steam client's environment. Apps in
# it should see the system as a normal login does, so drop the client's runtime: its
# LD_LIBRARY_PATH put Steam's own libraries ahead of the system's (Steam's libavcodec has no
# H.264 decoder, so VLC couldn't play most videos), and its overlay and launch settings are
# meant for games. SteamOS's own defaults (/usr/share/deckard/mesavars.sh) stay. The
# gamescope session also puts QT_IM_MODULE=xim and GTK_IM_MODULE=xim in the systemd user
# environment, and with those, Qt and GTK apps never tell KWin a text field has focus, so
# Frametop's keyboard (input/ft-textinput) never opens for them.
for var in $(compgen -e); do
  case $var in
    LD_LIBRARY_PATH | LD_PRELOAD | STEAM_* | Steam* | SRT_* | PRESSURE_VESSEL_* | MANGOHUD_* | \
      ENABLE_VK_LAYER_VALVE_steam_overlay_* | STEAMVIDEOTOKEN | QT_IM_MODULE | GTK_IM_MODULE | \
      XMODIFIERS | AT_SPI_BUS_ADDRESS) unset "$var" ;;
  esac
done
# The gamescope login is an X11 session (XDG_SESSION_TYPE=x11), and startplasma-wayland runs
# Plasma's env scripts before KWin says wayland: SteamOS's /etc/xdg/plasma-workspace/env/ibus.sh
# then put QT_IM_MODULE, GTK_IM_MODULE and XMODIFIERS back as ibus, past the loop above, and no
# desktop app's text field opened the keyboard (user, 2026-11-21). This desktop is Wayland.
export XDG_SESSION_TYPE=wayland

# Not during a VR game (user, 2026-12-08: Frametop during a game "just kills performance and it's not
# reliable"): the VR launcher's Desktop, Open Frametop, the settings' Restart desktop and desktops.sh
# start all end here. A desktop a game's pause closed comes back as the game ends
# (input/game_pause.py); any other is started again by hand. Asked with the Steam client's runtime
# gone (above), since ft-pause is Python.
if "$here/../input/ft-pause" game >/dev/null 2>&1; then
  echo "frametop-session: a VR game is running, so Frametop doesn't start during it: start it once the game ends" >&2
  exit 1
fi

conf=$HOME/.config/frametop.conf
BACKEND=screens SCREENS=2 WIDTH=1920 HEIGHT=1080 PHYS_WIDTH=1.6 REMOTE=0 FLOAT_SLOTS=16 FLOAT_MARGIN=300
NOTIFY_FORWARD=auto FIREFOX_TITLEBAR=kwin DESKTOP_CURSOR=0
STEAM_PIN_LOCK=0
# The file is shell, sourced, but only when every line is in its grammar (docs/config.md). A line
# outside it (a value with a space or $(...) in it, "KEY = value") is one bash runs as a command:
# with set -e that stopped the desktop here (exit 127), or ran whatever it named. Then
# only its valid settings load, quoted by conf/ft_conf.py, and nothing in the file runs.
# Exit 3 is bad lines; a check that couldn't run (no python3, a Python error) sources the file as before.
if [ -f "$conf" ]; then
  checked=0
  python3 "$here/../conf/ft_conf.py" check "$conf" || checked=$?
  if [ "$checked" = 3 ]; then
    echo "frametop: $conf has lines outside its grammar (above, left out); loading the rest" >&2
    eval "$(python3 "$here/../conf/ft_conf.py" shell "$conf")"
  else
    [ "$checked" = 0 ] || echo "frametop: couldn't check $conf (exit $checked); sourcing it" >&2
    # shellcheck disable=SC1090
    . "$conf"
  fi
fi
backend=${FT_BACKEND:-$BACKEND}
screens=${FT_SCREENS:-$SCREENS}
width=${FT_WIDTH:-$WIDTH}
height=${FT_HEIGHT:-$HEIGHT}
phys_width=${FT_PHYS_WIDTH:-$PHYS_WIDTH}
remote=${FT_REMOTE:-$REMOTE}
streams_only=${FT_STREAMS_ONLY:-0}
notify_forward=${FT_NOTIFY_FORWARD:-$NOTIFY_FORWARD}
export FT_STEAM_PIN_LOCK=${FT_STEAM_PIN_LOCK:-$STEAM_PIN_LOCK}
if [ "$FT_STEAM_PIN_LOCK" != 0 ]; then
  # Do not stop apps on lock. Independent capture/notification channels are
  # unavailable in protected mode rather than pretending hidden panels secure them.
  remote=0
  notify_forward=off
  if [ "$backend" != screens ]; then
    echo 'Steam PIN protection requires the screens backend' >&2
    exit 1
  fi
  if [ "${1:-}" != --inner ]; then
    XDG_RUNTIME_DIR=/run/user/$(id -u) DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/$(id -u)/bus \
      systemctl --user start frametop-pin-lock.service || exit 1
  fi
fi
# Floating windows (screens backend): KWin gets this many spare outputs after the screens,
# and ft-floatd floats a window on each (docs/floating-windows.md). Changing it takes a
# desktop restart.
float_slots=${FT_FLOAT_SLOTS:-$FLOAT_SLOTS}
[[ $float_slots =~ ^[0-9]+$ ]] || float_slots=16
[ "$float_slots" -le 16 ] || float_slots=16
[ "$backend" = screens ] || float_slots=0
[ "$streams_only" = 1 ] && float_slots=0  # no KWin, so no floating windows
if [ "$backend" = gamescope ] && [ $((width * height)) -gt $((1920 * 1080)) ]; then
  # gamescope's VR backend aborts above 1920x1080 worth of pixels (its upload buffer;
  # see docs/design.md). Shrink a bigger size to fit, keeping its shape.
  read -r width height < <(awk -v w="$width" -v h="$height" 'BEGIN { k = sqrt(1920 * 1080 / (w * h));
    printf "%d %d\n", int(w * k / 8) * 8, int(h * k / 8) * 8 }')
  echo "frametop: resolution too big for gamescope's VR mode; using ${width}x${height}" >&2
fi

if [ "${1:-}" != --inner ]; then
  # One instance at a time. The launcher can be clicked twice.
  if pgrep -f '[v]r-overlay-key frametop ' >/dev/null || pgrep -x ft-screens >/dev/null; then
    echo "Frametop is already running" >&2
    exit 0
  fi
  # ft-layout reads this file to know the desktop's screens aren't coming (layout/ft_layout.py
  # streams_only). Nothing runs now, so one that's there is left from a session that was killed.
  streams_marker=$XDG_RUNTIME_DIR/frametop-streams-only
  rm -f "$streams_marker"
  if [ "$streams_only" = 1 ]; then
    if [ "$backend" != screens ]; then
      echo "frametop: streaming without the desktop needs the screens backend (BACKEND=screens)" >&2
      exit 1
    fi
    # Gone again however the script ends before stop_screens takes over (below).
    trap 'rm -f "$streams_marker"' EXIT
    : > "$streams_marker"
  fi
  # A SteamOS update could move either of the files sourced here. The desktop still
  # starts without them (scripts/update-check.py reports it).
  if [ -r /usr/share/deckard/mesavars.sh ]; then
    set -a; . /usr/share/deckard/mesavars.sh; set +a
  else
    echo "frametop: no /usr/share/deckard/mesavars.sh, starting without SteamOS's Mesa settings" >&2
  fi
  # Flatpak apps (Chromium) publish their launcher entries under the Flatpak
  # exports dirs. SSH and launcher environments may lack XDG_DATA_DIRS, and then
  # Plasma can't find them and opens Discover instead.
  export XDG_DATA_DIRS=${XDG_DATA_DIRS:-/usr/local/share:/usr/share}
  if [ -r /etc/profile.d/flatpak.sh ]; then
    set +u; . /etc/profile.d/flatpak.sh; set -u
  else
    echo "frametop: no /etc/profile.d/flatpak.sh, so Flatpak apps may open Discover instead" >&2
  fi
  # Arrange the screens once they're up: in the profile this desktop starts with (FT_PROFILE,
  # from a profile's launcher entry, or the default profile), which also opens its apps, or
  # else in the saved layout (skipped when auto-arrange is off). docs/profiles.md.
  # The log starts fresh here; ft-screens appends its later ft-layout runs to it.
  # Layout/profile state can initialize behind the independent security gate.
  setsid "$here/../layout/ft-layout" start --wait 90 > "$XDG_RUNTIME_DIR/frametop-layout.log" 2>&1 < /dev/null &

  if [ "$backend" = gamescope ]; then
    export ENABLE_GAMESCOPE_WSI=1 GAMESCOPE_MANGOAPP_SOCKET_DISABLE=1
    exec gamescope --backend openvr --virtual-connector-strategy PerWindow \
      -W "$width" -H "$height" -w "$width" -h "$height" \
      --vr-overlay-key frametop --vr-overlay-default-name frametop \
      --vr-overlay-physical-width "$phys_width" \
      --vr-overlay-show-immediately --vr-overlay-enable-click-stabilization \
      --vr-overlay-enable-control-bar --vr-overlay-enable-control-bar-keyboard \
      --expose-wayland \
      --cursor-hotspot 5,3 --cursor /usr/share/steamos/steamos-cursor.png \
      -- "$0" --inner
  fi

  # ft-screens runs in Frametop's container (it's built against Fedora's wlroots); KWin and
  # Plasma stay on the host and connect to its socket. in-box starts the container in a scope
  # of its own, not this desktop's, or stopping the desktop would stop the container.
  # Its log is kept across desktop starts and reboots, and rotated by size (screens/logfile.h);
  # what comes out before ft-screens opens it (the container starting) is appended there too.
  socket=ft-screens-0
  screens_log=$HOME/.local/state/frametop/screens.log
  mkdir -p "${screens_log%/*}"
  read -ra screen_args <<< "$("$here/../layout/ft-layout" screen-args)"
  export FT_SCREEN_COUNT=$(( ${#screen_args[@]} / 2 )) FT_FLOAT_SLOTS=$float_slots
  # Quick Access without the desktop (session/quickaccess.sh, HANDS_MODE=always) has ft-screens'
  # control socket and the palm's overlays: it goes first, and this ft-screens has them instead.
  # "handsmode down" (stop_screens) starts it again as the session ends.
  XDG_RUNTIME_DIR=/run/user/$(id -u) DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/$(id -u)/bus \
    systemctl --user stop frametop-quickaccess.service 2>/dev/null || true
  "$here/../scripts/in-box" "$here/../screens/build/ft-screens" --log "$screens_log" --socket "$socket" \
    "${screen_args[@]}" --spares "$float_slots" >> "$screens_log" 2>&1 < /dev/null &
  screens_pid=$!  # in-box, which waits for ft-screens in the container
  # With HANDS_MODE=frametop, hand tracking and the hand view run while this desktop does
  # (hands/handsmode.py; it does nothing for the other modes).
  handsmode() { python3 "$here/../hands/handsmode.py" desktop "$1" 2>&1 || true; }
  stop_screens() { pkill -x ft-screens 2>/dev/null || true; handsmode down; rm -f "$streams_marker"; }
  trap stop_screens EXIT
  for _ in $(seq 100); do [ -S "$XDG_RUNTIME_DIR/$socket" ] && break; sleep 0.2; done
  [ -S "$XDG_RUNTIME_DIR/$socket" ] || { echo "ft-screens didn't start (see $screens_log)" >&2; exit 1; }
  handsmode up
  # Paused for a VR game, the relay stops that hand tracking again. In the background:
  # an input relay that doesn't answer mustn't hold up the desktop.
  "$here/../input/ft-pause" enforce >/dev/null 2>&1 &
  if [ "$streams_only" = 1 ]; then
    # Streams only: no KWin or Plasma. The session lasts while its own ft-screens does (it ends
    # with SteamVR), or until its unit stops (stop_screens ends ft-screens then).
    echo "frametop: streaming the remote displays without the desktop"
    while kill -0 "$screens_pid" 2>/dev/null; do sleep 2; done
    exit
  fi
  WAYLAND_DISPLAY=$XDG_RUNTIME_DIR/$socket "$0" --inner
  exit
fi

# Inside the host compositor (ft-screens or gamescope) from here on. The desktop isn't a
# gamescope client with ft-screens, so the gamescope session's Vulkan layer stays off, and
# the gamescope session's portal config isn't Plasma's (the desktop's own is set below).
[ "$backend" = gamescope ] || unset ENABLE_GAMESCOPE_WSI
unset XDG_DESKTOP_PORTAL_DIR
[ "$backend" = gamescope ] || screens=${FT_SCREEN_COUNT:-$screens}

host_runtime=$XDG_RUNTIME_DIR
runtime=$host_runtime/frametop

cleanup() {
  [ -n "${watch_pid:-}" ] && kill "$watch_pid" 2>/dev/null || true  # the logout watcher below
  "$here/remote-ctl.sh" stop
  fusermount3 -u -z "$runtime/doc" 2>/dev/null || true
  umount --recursive "$runtime" 2>/dev/null || true
  rm -rf "$runtime"
}
trap cleanup EXIT
cleanup
mkdir -m 0700 "$runtime" "$runtime/pulse" "$runtime/bin"
ln -s "$host_runtime/pulse/native" "$runtime/pulse/native"
ln -s "$host_runtime"/pipewire* "$runtime/"

# The file picker gives Flatpak apps paths in our document portal, $runtime/doc/ID/NAME.
# Sandboxes only see the portal at /run/flatpak/doc, and their /run/user/UID is a
# private folder ($runtime/.flatpak/APP/xdg-run). So a saved download or an upload
# lands in an empty folder the app creates in there and never leaves the sandbox.
# Link that path to the portal in each app's folder. xdg-desktop-portal after 1.22.1
# returns /run/flatpak/doc paths itself (upstream commit 69ba5e1). Apps installed
# while the desktop runs get the link at the next start.
sandbox_runtime=/run/user/$(id -u)
if [[ $runtime == "$sandbox_runtime"/* ]]; then
  while read -r app; do
    app_doc=$runtime/.flatpak/$app/xdg-run/${runtime#"$sandbox_runtime"/}/doc
    (umask 077; mkdir -p "$(dirname "$app_doc")" && ln -sfn /run/flatpak/doc "$app_doc") || true
  done < <(flatpak list --app --columns=application 2>/dev/null)
fi

# plasma-session starts KWin through kwin_wayland_wrapper. Shadow it to add our outputs.
# With ft-screens the size is only the starting one: ft-screens sets each screen's own.
# Our input method tells the input relay when a text field has focus, for SteamVR's
# keyboard (input/ft-textinput).
textinput=$(readlink -f "$here/../input/ft-textinput")
cat > "$runtime/bin/kwin_wayland_wrapper" <<EOF
#!/bin/sh
exec /usr/bin/kwin_wayland_wrapper --width $width --height $height --output-count $((screens + float_slots)) \\
  --no-lockscreen --inputmethod $textinput "\$@"
EOF
chmod +x "$runtime/bin/kwin_wayland_wrapper"
# systemctl --user, systemd-run --user and podman (so distrobox too) in a terminal here: the
# user's systemd and containers are on the real runtime folder and bus, with the user's own
# config, not this desktop's (session/ft-userbus, DEE-327 and issue 98).
for tool in systemctl systemd-run podman; do ln -s "$here/ft-userbus" "$runtime/bin/$tool"; done
export PATH=$runtime/bin:$PATH

# Keep the host compositor's Wayland socket reachable after moving XDG_RUNTIME_DIR.
case ${WAYLAND_DISPLAY:-gamescope-0} in
  /*) ;;
  *) export WAYLAND_DISPLAY=$host_runtime/${WAYLAND_DISPLAY:-gamescope-0} ;;
esac
export XDG_RUNTIME_DIR=$runtime

# Separate Plasma/KWin config and state, so this session and the built-in
# desktop never overwrite each other's screen layout or panels.
export XDG_CONFIG_HOME=$HOME/.config/frametop
export XDG_STATE_HOME=$HOME/.local/state/frametop
mkdir -p "$XDG_CONFIG_HOME" "$XDG_STATE_HOME"
# OpenXR and OpenVR programs started here still find SteamVR, which they look up under the
# config folder (session/vr-links.sh, issue 78).
"$here/vr-links.sh" "$XDG_CONFIG_HOME" || true

# Title bar buttons for apps that draw their own (session/ft-gtksettings): Firefox and
# Chromium read GTK's button layout from the Settings portal here, where nothing on SteamOS
# fills it in, and showed Close alone. ft-gtksettings serves KWin's button order as a
# Settings portal backend. xdg-desktop-portal 1.18 reads backends from one folder, and with
# XDG_DESKTOP_PORTAL_DIR set, portals.conf from that folder alone. So this desktop gets its
# own: the system's backends plus ours, and KDE's portals.conf asking KDE's backend first
# for settings, then ours. D-Bus starts ours on the desktop's bus (the folder added to
# XDG_DATA_DIRS has its service file).
portals=$runtime/portals services=$runtime/share/dbus-1/services
mkdir -p "$portals" "$services"
ln -sf /usr/share/xdg-desktop-portal/portals/*.portal "$portals/" 2>/dev/null || true
cat > "$portals/frametop.portal" <<EOF
[portal]
DBusName=org.freedesktop.impl.portal.desktop.frametop
Interfaces=org.freedesktop.impl.portal.Settings;
EOF
cat > "$services/org.freedesktop.impl.portal.desktop.frametop.service" <<EOF
[D-BUS Service]
Name=org.freedesktop.impl.portal.desktop.frametop
Exec=/bin/sh -c 'exec "$here/ft-gtksettings" > /tmp/frametop-gtksettings.log 2>&1'
EOF
# A kde-portals.conf of the user's own (xdg-desktop-portal's user folder, which it skips with
# XDG_DESKTOP_PORTAL_DIR set) is the base instead of the system's: this desktop's, then the usual one.
write_portals() {
  local f
  for f in "$XDG_CONFIG_HOME/xdg-desktop-portal/kde-portals.conf" \
           "$HOME/.config/xdg-desktop-portal/kde-portals.conf" /usr/share/xdg-desktop-portal/kde-portals.conf; do
    [ -f "$f" ] && [ -r "$f" ] || continue
    # GLib accepts indentation and spaces around '='. A second Settings entry would win.
    grep -q '^[[:space:]]*\[preferred\][[:space:]]*$' "$f" || continue
    sed '/^[[:space:]]*org\.freedesktop\.impl\.portal\.Settings[[:space:]]*=/d
         /^[[:space:]]*\[preferred\][[:space:]]*$/a org.freedesktop.impl.portal.Settings=kde;frametop;' "$f"
    return
  done
  printf '[preferred]\ndefault=kde\norg.freedesktop.impl.portal.Settings=kde;frametop;\n'
}
write_portals > "$portals/kde-portals.conf"
export XDG_DESKTOP_PORTAL_DIR=$portals
export XDG_DATA_DIRS=$runtime/share:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}
# Firefox (and other Gecko browsers) draw their own title bar by default, without Frametop's
# float button. FIREFOX_TITLEBAR=kwin (the default) gives them KWin's instead: with
# MOZ_GTK_TITLEBAR_DECORATION=none, Firefox's automatic title bar setting picks the system one,
# here only, and nothing changes in its profile, so outside this desktop it keeps its own.
# Firefox can't draw its own then, whatever its Customize Toolbar says; FIREFOX_TITLEBAR=firefox
# leaves it that choice (its own title bar by default).
[ "$FIREFOX_TITLEBAR" = firefox ] || export MOZ_GTK_TITLEBAR_DECORATION=${MOZ_GTK_TITLEBAR_DECORATION:-none}

# The cursor: the Steam client's XCURSOR_THEME=steam comes along in the environment, and
# KWin and the apps take it over this desktop's own setting. SteamOS had no theme of that
# name, so they fell back to Breeze; SteamOS 0.4 has one (holo-cursors: Steam's arrow, the
# rest Breeze Light). The theme and the size are this desktop's own (System Settings,
# Breeze and 24 unless changed there). The gamescope session's XCURSOR_SIZE is 256, for
# its own cursor: Breeze's SVG cursors draw at that size, times the screen's scale.
cursor_theme=$(kreadconfig6 --file kcminputrc --group Mouse --key cursorTheme)
cursor_size=$(kreadconfig6 --file kcminputrc --group Mouse --key cursorSize)
export XCURSOR_THEME=${cursor_theme:-breeze_cursors} XCURSOR_SIZE=${cursor_size:-24}
# KWin hands its cursor to the compositor it runs in to draw, and ft-screens doesn't draw it:
# the 3D mouse's dot and the lasers show where you point. Input that reaches KWin another
# way moves a cursor nobody sees: Deskflow's, which comes through libei (issue 76), or a
# remote desktop's. DESKTOP_CURSOR=1 has KWin draw its cursor into the screens' pictures
# itself, so it shows wherever it is, under the 3D mouse's dot too.
[ "$DESKTOP_CURSOR" != 1 ] || export KWIN_FORCE_SW_CURSOR=1

# Remote desktop over VNC: session/remote-desktop.sh captures the desktop with
# krdp on 127.0.0.1, and session/vnc-bridge.sh re-serves its primary screen over VNC. krdpserver runs from the container, so KWin can't
# match it to an installed app. KWin's permission check for screencast and fake
# input is turned off for this nested session only, and so is the check on KWin's
# D-Bus screenshot interface, which scripts use to see the screens without the headset.
# The marker lets remote-ctl.sh (and Frametop Settings' Remote access page) start and stop it later in
# this session; a desktop started without it can't capture.
if [ "$remote" = 1 ]; then
  export KWIN_WAYLAND_NO_PERMISSION_CHECKS=1 KWIN_SCREENSHOT_NO_PERMISSION_CHECKS=1
  touch "$runtime/remote-capable"
  # Paused for a VR game, the resume starts it instead.
  if "$here/../input/ft-pause" defer-remote >/dev/null 2>&1; then
    echo "remote desktop: Frametop is paused, it starts with the resume"
  else
    "$here/remote-ctl.sh" start
  fi
fi

# AT-SPI: start the registry inside Plasma's autostart, after KWin has published the
# nested displays. Starting it before startplasma could bind to the host's X display.
# This config belongs only to Frametop; the host desktop's autostart is unchanged.
autostart=$XDG_CONFIG_HOME/autostart/frametop-atspi.desktop
mkdir -p "$(dirname "$autostart")"
cat > "$autostart" <<EOF
[Desktop Entry]
Type=Application
Name=Frametop accessibility
Exec="$here/ft-atspi"
X-KDE-autostart-phase=2
OnlyShowIn=KDE;
NoDisplay=true
EOF

# ft-plasmawatch notes when Plasma's shell or KWin stops answering (the desktop freezes
# people reported), with what their threads were doing, and starts a shell stuck past a
# minute again (session/plasmawatch.py). Debug reports include its log.
autostart=$XDG_CONFIG_HOME/autostart/frametop-plasmawatch.desktop
cat > "$autostart" <<EOF
[Desktop Entry]
Type=Application
Name=Frametop desktop watch
Exec=sh -c 'exec "$here/ft-plasmawatch" >> /tmp/frametop-plasmawatch.log 2>&1'
X-KDE-autostart-phase=2
OnlyShowIn=KDE;
NoDisplay=true
EOF

# ft-floatd (floating windows) runs inside the Plasma session, on its D-Bus: started from
# the session's autostart, which only this desktop reads (XDG_CONFIG_HOME above).
autostart=$XDG_CONFIG_HOME/autostart/frametop-floatd.desktop
if [ "$float_slots" -gt 0 ]; then
  mkdir -p "$(dirname "$autostart")"
  cat > "$autostart" <<EOF
[Desktop Entry]
Type=Application
Name=Frametop floating windows
Exec=sh -c 'exec "$here/../float/ft-floatd" --screens $screens --slots $float_slots > /tmp/frametop-floatd.log 2>&1'
X-KDE-autostart-phase=2
NoDisplay=true
EOF
else
  rm -f "$autostart"
fi

# ft-dashroute: with DASHBOARD_APPS=frametop, apps from the SteamVR dashboard's Launch a program
# list float in this desktop instead of opening as SteamVR windows (float/ft-dashroute). It runs
# whenever windows can float and reads the setting as it goes.
autostart=$XDG_CONFIG_HOME/autostart/frametop-dashroute.desktop
if [ "$float_slots" -gt 0 ]; then
  cat > "$autostart" <<EOF
[Desktop Entry]
Type=Application
Name=Frametop dashboard apps
Exec=sh -c 'exec /usr/bin/python3 -I "$here/../float/ft-dashroute" > /tmp/frametop-dashroute.log 2>&1'
X-KDE-autostart-phase=2
NoDisplay=true
EOF
else
  rm -f "$autostart"
fi

# ft-notifyfwd shows this desktop's notifications in the Steam session (in VR, with a VR
# notification server there), with their buttons, through the user bus's notification
# server; Plasma's own popups stay off while it does. NOTIFY_FORWARD: auto (only when that
# server isn't SteamOS's steam_notif_daemon) | on | off.
autostart=$XDG_CONFIG_HOME/autostart/frametop-notifyfwd.desktop
case $notify_forward in
  auto | on)
    mkdir -p "$(dirname "$autostart")"
    cat > "$autostart" <<EOF
[Desktop Entry]
Type=Application
Name=Frametop notifications in VR
Exec=sh -c 'exec "$here/ft-notifyfwd" $notify_forward > /tmp/frametop-notifyfwd.log 2>&1'
X-KDE-autostart-phase=2
NoDisplay=true
EOF
    ;;
  *) rm -f "$autostart" ;;
esac

# Frunner (frunner/ft-frunner, Meta+Space): the search for apps and remote displays, up
# exactly while this desktop is. ft-screens gives it the typing while it's open (screens backend).
rm -f "$XDG_CONFIG_HOME/autostart/frametop-spotwatch.desktop"  # its name before 2026-10-20
autostart=$XDG_CONFIG_HOME/autostart/frametop-frunner.desktop
if [ "$backend" = screens ]; then
  mkdir -p "$(dirname "$autostart")"
  cat > "$autostart" <<EOF
[Desktop Entry]
Type=Application
Name=Frametop frunner
Exec=sh -c 'exec "$here/../frunner/ft-frunner" > /tmp/frametop-frunner.log 2>&1'
X-KDE-autostart-phase=2
NoDisplay=true
EOF
else
  rm -f "$autostart"
fi

# Frametop Tour (tour/ft-tour): opens when this desktop starts until it's been closed, skipped,
# or finished once (~/.local/state/frametop/tour.json; tour/ft-tour --reset shows it again).
autostart=$XDG_CONFIG_HOME/autostart/frametop-tour.desktop
if [ "$backend" = screens ]; then
  mkdir -p "$(dirname "$autostart")"
  cat > "$autostart" <<EOF
[Desktop Entry]
Type=Application
Name=Frametop Tour
Exec=sh -c 'exec "$here/../tour/ft-tour" --first-run > /tmp/frametop-tour.log 2>&1'
X-KDE-autostart-phase=2
NoDisplay=true
EOF
else
  rm -f "$autostart"
fi

# Launch as Standalone in every app's right-click menu (float/ft_apps.py): copies of the
# apps' desktop files with that action, first in XDG_DATA_DIRS, so only this desktop sees
# them. Written now, before Plasma reads them; ft-floatd keeps them up to date.
if [ "$float_slots" -gt 0 ]; then
  python3 "$here/../float/ft_apps.py" >/dev/null 2>&1 || true
  export XDG_DATA_DIRS=$HOME/.local/share/frametop/apps:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}
fi

# With floating windows, the session's windows get Frametop's own decoration: Breeze's look
# plus a float button left of Close (decoration/, a QML decoration KWin's Aurorae engine
# loads; docs/floating-windows.md). It's copied, not linked: KPackage doesn't list linked
# packages. Desktop Mode keeps its own kwinrc, so it keeps Breeze.
deco=kwin4_decoration_qml_frametop
deco_dir=${XDG_DATA_HOME:-$HOME/.local/share}/kwin/decorations/$deco
kwinrc=$XDG_CONFIG_HOME/kwinrc
if [ "$float_slots" -gt 0 ]; then
  rm -rf "$deco_dir" "$deco_dir"_try*  # (decoration/apply.sh's copies)
  mkdir -p "$(dirname "$deco_dir")"
  cp -r "$here/../decoration" "$deco_dir"
  rm -f "$deco_dir/apply.sh"
  kwriteconfig6 --file "$kwinrc" --group org.kde.kdecoration2 --key library org.kde.kwin.aurorae
  kwriteconfig6 --file "$kwinrc" --group org.kde.kdecoration2 --key theme "$deco"
elif [ "$(kreadconfig6 --file "$kwinrc" --group org.kde.kdecoration2 --key theme)" = "$deco" ]; then
  kwriteconfig6 --file "$kwinrc" --group org.kde.kdecoration2 --key library --delete
  kwriteconfig6 --file "$kwinrc" --group org.kde.kdecoration2 --key theme --delete
fi

# No edge barrier between screens: KWin holds a pointer moving to another screen at the
# old one's edge until it has pushed past the barrier, but each screen here is a panel of
# its own, and the pointer jumps between them. A click on the desktop right after one on a
# floating window landed on that window again (past its width, or 200 px off).
kwriteconfig6 --file "$kwinrc" --group EdgeBarrier --key EdgeBarrier 0
kwriteconfig6 --file "$kwinrc" --group EdgeBarrier --key CornerBarrier false

# Window drag: KWin's modifier+button bindings follow WINDOW_DRAG_* (Super+left moves a window
# from anywhere in it, Super+right resizes it, by default), as ft-screens does on floating
# windows and PC window panels. A bad setting leaves KWin's own.
"$here/window-drag.sh" "$kwinrc" || true

# KWin draws through zink on the headset's GPU, which vrcompositor needs, so the blur and
# background contrast behind panels and menus and the window animations cost frames for
# little. They're off by default in this desktop. Each is written once, before KWin first
# reads it, and only if this desktop's config doesn't have it yet; the marker keeps it
# from coming back, since System Settings deletes a setting put back to KDE's default.
# docs/reference.md says how to turn them on again.
default() {  # file group key value
  [ -n "$(kreadconfig6 --file "$1" --group "$2" --key "$3")" ] || kwriteconfig6 --file "$1" --group "$2" --key "$3" "$4"
}
frametoprc=$XDG_CONFIG_HOME/frametoprc
if [ "$(kreadconfig6 --file "$frametoprc" --group Defaults --key effects)" != 1 ]; then
  default "$kwinrc" Plugins blurEnabled false
  default "$kwinrc" Plugins contrastEnabled false
  default "$XDG_CONFIG_HOME/kdeglobals" KDE AnimationDurationFactor 0
  kwriteconfig6 --file "$frametoprc" --group Defaults --key effects 1
fi

# System autostart entries this desktop doesn't need, hidden for it alone by a copy with
# Hidden=true in its own autostart folder, once and unless there's a file of that name
# already. Discover's update notifier starts Discover itself to check for updates (about
# 600 MB and a share of a core, with Flatpak's helper and AppStream behind it); updates
# come with SteamOS and from Discover in the stock desktop. IBus can't reach the
# desktop's apps: KWin's input method is ft-textinput, and the session drops the
# variables that point apps at IBus or XIM. Steam is already running (the desktop starts
# from it), so its entry's `steam -silent` only reaches that client as a command line it
# runs; SteamOS 0.4 adds -vrdisable -deckard to it, meant for Desktop Mode's own Steam.
# Deleting the copy brings an entry back. The marker is the last list done, so an entry
# added later is hidden once on desktops that did the first list, and none comes back.
case $(kreadconfig6 --file "$frametoprc" --group Defaults --key autostart) in
  2) hide= ;;
  1) hide=steam ;;
  *) hide="org.kde.discover.notifier ibus steam" ;;
esac
if [ -n "$hide" ]; then
  for entry in $hide; do
    src=/etc/xdg/autostart/$entry.desktop dst=$XDG_CONFIG_HOME/autostart/$entry.desktop
    [ -r "$src" ] && [ ! -e "$dst" ] || continue
    mkdir -p "$(dirname "$dst")"
    sed '/^\[Desktop Entry\]$/a Hidden=true' "$src" > "$dst"
  done
  kwriteconfig6 --file "$frametoprc" --group Defaults --key autostart 2
fi

# KDE's file indexer (Baloo) is off in this desktop by default: it reads every file in the home
# folder, on the cores SteamVR shares (2026-12-09: a million files in a 559 MB index, 8% of a
# core for an hour). Written once, so file search switched back on in System Settings stays on.
if [ "$(kreadconfig6 --file "$frametoprc" --group Defaults --key indexer)" != 1 ]; then
  default "$XDG_CONFIG_HOME/baloofilerc" "Basic Settings" Indexing-Enabled false
  kwriteconfig6 --file "$frametoprc" --group Defaults --key indexer 1
fi

# Profiles reopen apps (docs/profiles.md), so Plasma's own session restore stays off here;
# with both, apps would open twice.
kwriteconfig6 --file "$XDG_CONFIG_HOME/ksmserverrc" --group General --key loginMode emptySession

# Plasma keeps a panel on a screen number, and never moves one whose screen this desktop
# doesn't have, like a spare output or a screen a smaller layout dropped. Put such a panel
# back on the first (primary) screen before Plasma reads the file (session/fix-panels.py).
python3 "$here/fix-panels.py" --screens "$screens" || true

# Plasma's logout (Leave) ends its session manager and then KWin, and this script ends with
# them. KWin 6.2.5 can crash on the way out (SIGSEGV in its libei backend's teardown, with
# a Deskflow client connected, which sends its input through libei), and its wrapper then
# starts a fresh KWin with no Plasma: a black screen that never ends. So watch for the
# session manager leaving while KWin stays, and end KWin's wrapper, which ends startplasma
# and this script with it. The watcher looks for the session manager only until Plasma has
# started it, then waitpid sleeps until it exits: looking every 3 seconds for the whole
# session cost about 1% of a core. The wrapper is matched from the start of its command
# line, since pgrep -f alone also matches a shell whose command names it.
ours() { [ "$(tr '\0' '\n' < "/proc/$1/environ" 2>/dev/null | sed -n 's/^XDG_RUNTIME_DIR=//p')" = "$XDG_RUNTIME_DIR" ]; }
ours_pid() {
  local p
  for p in $(pgrep "$@"); do ours "$p" && { echo "$p"; return 0; }; done
  return 1
}
logout_watch() {
  local ksm= p
  for _ in $(seq 40); do ksm=$(ours_pid -x ksmserver) && break; sleep 3; done
  [ -n "$ksm" ] || return 0  # no Plasma after 2 minutes: nothing to watch
  if command -v waitpid > /dev/null; then
    waitpid "$ksm" 2>/dev/null || true
  else
    while [ -e "/proc/$ksm" ]; do sleep 3; done
  fi
  sleep 9
  for p in $(pgrep -f '^/usr/bin/kwin_wayland_wrapper( |$)'); do
    ours "$p" && { echo "frametop: Plasma logged out but KWin stayed; ending it" >&2; kill "$p" 2>/dev/null || true; }
  done
}
logout_watch &
watch_pid=$!

dbus-run-session startplasma-wayland
