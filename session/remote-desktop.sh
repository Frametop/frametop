#!/bin/bash
# Runs on the Frame host. Internal capture server for remote access: KRdp's
# krdpserver (from the dev container) talks to the nested KWin directly
# (--plasma, no desktop portal) and serves it over RDP on 127.0.0.1 only.
# Nothing outside the Frame can reach it. vnc-bridge.sh connects to it and
# re-serves the desktop over VNC. Started by frametop-session.sh when REMOTE=1.
#
# krdp serves the primary screen alone (remote/krdp_start.py). The whole workspace, its
# default, holds every floating window's spare output too, thousands of pixels away: with two
# windows floating, or the spares still on as the desktop starts, that is more than its H.264
# encoder takes (9437184 pixels), and the viewer got a black or frozen picture.
#
# krdp's screen and its place are fixed when it starts, so what it runs with is in
# $runtime/remote-view, and vnc-bridge.sh ends krdpserver when the layout no longer matches:
# this starts it again on the new one.
set -eu
here=$(dirname "$(readlink -f "$0")")
# 3: protection off. Anything else, an error included, counts as on.
pin=0; python3 -c 'import sys; sys.path.insert(0, sys.argv[1]); import ft_pinlock; sys.exit(3 if not ft_pinlock.enabled() else 0)' "$here/../conf" || pin=$?
if [ "$pin" -ne 3 ]; then
  echo 'Remote capture is unavailable with Steam PIN protection enabled' >&2
  exit 3
fi

runtime=${1:?usage: remote-desktop.sh <nested XDG_RUNTIME_DIR>}
# 3389 is taken by SteamOS's own xrdp (a separate X11 session, not the VR desktop).
port=${RDP_PORT:-3390}
creds=$HOME/.config/frametop-remote

mkdir -p -m 0700 "$creds"
# The password between krdp and vnc-bridge.sh (both on this host), new at every start: krdp
# takes it only on its command line, which other local users can read while it runs.
(umask 077; head -c 24 /dev/urandom | base64 | tr -d '/+=' | cut -c1-20 > "$creds/password")
if [ ! -s "$creds/cert.pem" ]; then
  (umask 077; openssl req -x509 -newkey rsa:2048 -nodes -days 3650 -subj "/CN=$(hostname)" \
    -keyout "$creds/key.pem" -out "$creds/cert.pem" 2>/dev/null)
fi

# Wait for the nested KWin to come up.
for _ in $(seq 60); do
  [ -S "$runtime/wayland-0" ] && break
  sleep 1
done

# "name x y width height scale" of the primary screen, once Plasma is up.
view() { "$here/../layout/ft-layout" remote-view 2>/dev/null | grep -xE '[^ ]+( -?[0-9]+){5}'; }

# The desktop's D-Bus, from its Plasma shell (as session/window-drag.sh finds it). krdp asks
# the KWin on its D-Bus for a way to send input, and the one on the login session's isn't
# Frametop's: with that one the picture shows and no key or click arrives.
desktop_bus() {
  local pid env
  for pid in $(pgrep -u "$(id -u)" -x plasmashell); do
    env=$( (tr '\0' '\n' < "/proc/$pid/environ") 2>/dev/null) || continue
    grep -qx "XDG_CONFIG_HOME=$HOME/.config/frametop" <<<"$env" || continue
    sed -n 's/^DBUS_SESSION_BUS_ADDRESS=//p' <<<"$env"
    return 0
  done
}

# podman needs the real runtime dir. The nested one is passed only to krdpserver.
export XDG_RUNTIME_DIR=/run/user/$(id -u)
ran=$runtime/remote-view
rm -f "$ran"
short=0  # runs in a row that ended at once
while [ -S "$runtime/wayland-0" ]; do
  v= bus=
  for _ in $(seq 90); do
    v=$(view) || v=
    bus=$(desktop_bus) || bus=
    [ -n "$v" ] && [ -n "$bus" ] && break
    sleep 1
  done
  if [ -z "$v" ] || [ -z "$bus" ]; then
    echo "couldn't read the desktop's screens or its D-Bus, not starting remote capture" >&2
    exit 1
  fi
  read -r name x y w h scale <<< "$v"
  [ $((w * h)) -le 9437184 ] ||
    echo "$name is ${w}x$h: more pixels than krdp's encoder takes (9437184), so viewers will see a black screen" >&2
  echo "serving $name (${w}x$h at $x,$y, scale $scale/1000)"
  printf '%s\n' "$v" > "$ran"
  started=$SECONDS
  "$here/../scripts/in-box" env XDG_RUNTIME_DIR="$runtime" WAYLAND_DISPLAY=wayland-0 QT_QPA_PLATFORM=wayland \
    DBUS_SESSION_BUS_ADDRESS="$bus" \
    "$here/../remote/krdp_start.py" "$name" "$x" "$y" "$scale" "$port" "$creds" || true
  rm -f "$ran"
  if [ $((SECONDS - started)) -ge 10 ]; then short=0; else short=$((short + 1)); fi
  if [ "$short" -ge 5 ]; then
    echo "krdpserver keeps ending at once, giving up" >&2
    exit 1
  fi
  sleep 1
done
