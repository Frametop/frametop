#!/usr/bin/env bash
# Start, stop, or inspect the multi-screen Plasma desktop in VR on the Frame.
# Usage: desktops.sh start [screens] | stop | restart | status | log [lines]
#        desktops.sh streams     # stream the connected remote displays without the desktop
#                                # (ft-screens alone, no KWin or Plasma); stop ends it
#        desktops.sh install     # make the VR launcher's "Desktop" entry start Frametop, and add
#                                # "Native Desktop" for the stock SteamOS desktop
#        desktops.sh uninstall   # give the launcher back the stock SteamOS desktop
#        desktops.sh screens N   # set the default screen count in ~/.config/frametop.conf
#        desktops.sh autostart on|off|status  # start the desktop whenever SteamVR starts (and so at boot)
#        desktops.sh remote on|off|info  # VNC access over the tailnet (applies on next start)
#        desktops.sh relay install|uninstall|status|log  # input relay service (see input/input-relay.py)
# start without a count uses the Frame's config. FT_WIDTH, FT_HEIGHT, FT_PHYS_WIDTH pass through.
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
. "$root/scripts/_env.sh"
. "$root/scripts/install-lib.sh"
frame="$root/scripts/frame.sh"
action=${1:-start}
screens=${2:-${FT_SCREENS:-}}
streams_only=
session=$FRAME_REPO/session
override=.local/share/applications/deckard-nested-desktop.desktop
native_copy=.local/share/applications/native-deckard-nested-desktop.desktop
stock=/usr/share/applications/deckard-nested-desktop.desktop
log=/tmp/frametop-session.log
session_src=$root/session  # templates are read here, on the PC when run from one
autostart_unit=frametop-autostart.service
# Bracketed first letter so pgrep/pkill never match the ssh shell running them.
match='[v]r-overlay-key frametop '
# Is either backend's desktop running? (gamescope, or ft-screens)
running="{ pgrep -f '$match' >/dev/null || pgrep -x ft-screens >/dev/null; }"

case $action in
  streams)
    # The session with FT_STREAMS_ONLY=1 (session/frametop-session.sh), in the same unit.
    streams_only=1 screens= ;&
  start)
    # In its own systemd unit, so it outlives this shell (SSH, the settings app's restart).
    "$root/scripts/sync.sh" >/dev/null
    "$frame" --host "$running && { echo 'already running'; exit 0; }
systemctl --user reset-failed frametop-desktop 2>/dev/null
systemd-run --user --collect --quiet --unit frametop-desktop ${streams_only:+--setenv=FT_STREAMS_ONLY=1} \
  ${screens:+--setenv=FT_SCREENS=$screens} ${FT_WIDTH:+--setenv=FT_WIDTH=$FT_WIDTH} ${FT_HEIGHT:+--setenv=FT_HEIGHT=$FT_HEIGHT} \
  ${FT_PHYS_WIDTH:+--setenv=FT_PHYS_WIDTH=$FT_PHYS_WIDTH} ${FT_BACKEND:+--setenv=FT_BACKEND=$FT_BACKEND} \
  bash -c 'exec $session/frametop-session.sh > $log 2>&1'
sleep 12; [ -n '$streams_only' ] || echo \"plasmashell processes: \$(pgrep -c plasmashell)\"
$running && echo 'started' || { echo 'failed:'; tail -20 $log; exit 1; }" ;;
  install)
    # Also "Native Desktop", a copy of SteamOS's entry for its own desktop. Optional, so a SteamOS
    # without the stock entry still installs. No X-Steam-Special, so Steam can only single out ours.
    "$root/scripts/sync.sh" >/dev/null
    "$frame" --host "set -e; mkdir -p ~/.local/share/applications
sed 's|@SESSION@|$session/frametop-session.sh|' $session/deckard-nested-desktop.desktop > ~/$override
if [ -r $stock ]; then
  sed -e 's/^Name=.*/Name=Native Desktop/' -e '/^Name\\[/d' -e '/^X-Steam-Special=/d' -e '/pick this out/d' \\
    $stock > ~/$native_copy.new && mv ~/$native_copy.new ~/$native_copy
else
  rm -f ~/$native_copy; echo 'no $stock: no Native Desktop entry' >&2
fi
[ -f ~/.config/frametop.conf ] || cp $session/frametop.conf.example ~/.config/frametop.conf
echo \"installed ~/$override\"; grep ^Exec= ~/$override; echo; cat ~/.config/frametop.conf"
    # Start with SteamVR: always enabled, and it does nothing unless AUTOSTART=1 (session/autostart.sh).
    install_unit "$session_src/$autostart_unit"
    install_unit "$session_src/frametop-pin-lock.service"
    "$frame" --host "$(enable_units --quiet frametop-pin-lock.service)"
    "$frame" --host "$(enable_units --quiet $autostart_unit)" ;;
  uninstall)
    # Also what the session puts in place at each start: Launch as Standalone's app copies and
    # the title bar decoration (float/ft_apps.py, decoration/).
    "$frame" --host "rm -f ~/$override ~/$native_copy
systemctl --user disable $autostart_unit 2>/dev/null; rm -f ~/.config/systemd/user/$autostart_unit; systemctl --user daemon-reload
systemctl --user disable --now frametop-pin-lock.service 2>/dev/null; rm -f ~/.config/systemd/user/frametop-pin-lock.service; systemctl --user daemon-reload
rm -rf ~/.local/share/frametop/apps ~/.local/share/kwin/decorations/kwin4_decoration_qml_frametop
rmdir ~/.local/share/frametop 2>/dev/null; echo 'removed; the launcher uses the stock desktop again'" ;;
  screens)
    [[ ${2:-} =~ ^[1-9]$ ]] || { echo "usage: $0 screens N   (1-9)" >&2; exit 2; }
    "$frame" --host "set -e; f=~/.config/frametop.conf
[ -f \$f ] || cp $session/frametop.conf.example \$f
sed -i 's/^SCREENS=[0-9]*/SCREENS=$2/' \$f; grep ^SCREENS \$f" ;;
  autostart)
    # The same AUTOSTART key Display Settings' Start with SteamVR switch sets.
    case ${2:-status} in
      on|off)
        v=$([ "$2" = on ] && echo 1 || echo 0)
        "$frame" --host "set -e; f=~/.config/frametop.conf
[ -f \$f ] || cp $session/frametop.conf.example \$f
if grep -q '^AUTOSTART=' \$f; then sed -i 's/^AUTOSTART=[^ #]*/AUTOSTART=$v/' \$f; else echo 'AUTOSTART=$v' >> \$f; fi
grep ^AUTOSTART \$f
systemctl --user is-enabled --quiet $autostart_unit || echo 'frametop-autostart.service is not installed: run desktops.sh install'" ;;
      status)
        "$frame" --host "grep ^AUTOSTART ~/.config/frametop.conf 2>/dev/null || echo 'AUTOSTART not set (off)'
echo \"$autostart_unit: \$(systemctl --user is-enabled $autostart_unit 2>/dev/null || echo not installed)\"
journalctl --user -u $autostart_unit --no-pager -o cat -n 3" ;;
      *) echo "usage: $0 autostart on|off|status" >&2; exit 2 ;;
    esac ;;
  remote)
    case ${2:-info} in
      on|off)
        v=$([ "$2" = on ] && echo 1 || echo 0)
        "$frame" --host "set -e; f=~/.config/frametop.conf
[ -f \$f ] || cp $session/frametop.conf.example \$f
grep -q '^REMOTE=' \$f || echo 'REMOTE=0           # 1 = serve the desktop over VNC on the tailnet (port 5900)' >> \$f
sed -i 's/^REMOTE=[01]/REMOTE=$v/' \$f; grep ^REMOTE \$f; echo 'applies the next time the desktop starts'" ;;
      info)
        "$frame" --host "grep ^REMOTE ~/.config/frametop.conf 2>/dev/null || echo 'REMOTE not set'
ip=\$(ip -4 -o addr show tailscale0 | awk '{print \$4}' | cut -d/ -f1)
echo \"VNC: \$(hostname):5900 on the tailnet (\$ip)  password \$(cat ~/.config/frametop-remote/vnc-password 2>/dev/null || echo '(created on first start)')\"
if pgrep -f '[X]vnc :20 ' >/dev/null; then echo 'vnc: running'; else echo 'vnc: not running'; fi
if pgrep -f '[k]rdpserver --plasma' >/dev/null; then echo 'capture (krdp, 127.0.0.1 only): running'; else echo 'capture (krdp): not running'; fi" ;;
      *) echo "usage: $0 remote on|off|info" >&2; exit 2 ;;
    esac ;;
  relay)
    unit=frametop-input-relay.service
    case ${2:-status} in
      install)
        "$root/scripts/sync.sh" >/dev/null
        # A first install is enabled, not started: started under a running SteamVR it
        # would grab the mouse away from it. It comes up before SteamVR on the next start.
        # One already running is restarted onto the new unit: a SteamVR restart doesn't
        # restart it (steamvr.service only wants it), so an update would otherwise leave
        # the old relay running until a reboot, speaking an older protocol to the new
        # desktop and keyboard (a 2026-12-06 report: Full Keyboard never opened). Its fd
        # store keeps the virtual devices, so SteamVR keeps them, as with fast-install.
        # A failed one is started again when its fd store still holds them (SteamVR has
        # them, so nothing is grabbed; rolling back over a release whose relay failed, say),
        # and one systemd is starting again (auto-restart) is restarted now, as fast-install
        # restarts failed units. One that failed holding nothing is left for the next start.
        install_unit "$root/input/$unit"
        "$frame" --host "set -e
$(enable_units $unit)
state=\$(systemctl --user show -p ActiveState --value $unit)
held=\$(systemctl --user show -p NFileDescriptorStore --value $unit)
case \$state in
  active|activating|reloading)
    systemctl --user restart $unit
    echo 'enabled, and restarted onto this version' ;;
  failed)
    if [ \"\${held:-0}\" -gt 0 ]; then
      systemctl --user reset-failed $unit
      systemctl --user restart $unit
      echo 'enabled, and started again onto this version (it had failed; SteamVR still has its devices)'
    else
      echo 'enabled; it had failed: starts before SteamVR on the next reboot or SteamVR restart'
    fi ;;
  *) echo 'enabled; starts before SteamVR on the next reboot or SteamVR restart' ;;
esac" ;;
      uninstall) "$frame" --host "systemctl --user disable --now $unit 2>/dev/null; systemctl --user clean --what=fdstore $unit 2>/dev/null; rm -f ~/.config/systemd/user/$unit; systemctl --user daemon-reload; echo removed" ;;
      status) "$frame" --host "systemctl --user is-enabled $unit 2>/dev/null; systemctl --user is-active $unit 2>/dev/null
echo \"fd store: \$(systemctl --user show -p NFileDescriptorStore --value $unit)\"
p=\$(pgrep -x vrserver | head -1); [ -n \"\$p\" ] && for e in \$(ls -l /proc/\$p/fd 2>/dev/null | grep -oE 'event[0-9]+( \\(deleted\\))?' | sort -u | tr ' ' '_'); do n=\${e%%_*}; echo \"vrserver has \$e: \$(cat /sys/class/input/\$n/device/name 2>/dev/null)\"; done; true" ;;
      log) "$frame" --host "journalctl --user -u $unit --no-pager -n ${3:-30}" ;;
      *) echo "usage: $0 relay install|uninstall|status|log" >&2; exit 2 ;;
    esac ;;
  stop)
    # ft-screens: ending it ends KWin and the session. gamescope can take a while to exit
    # on SIGTERM. Wait, then force it. First, programs started in the desktop move out of
    # its unit (session/keep-apps.sh), so background work in them outlives the restart.
    "$frame" --host "$running || { echo 'not running'; exit 0; }
$session/keep-apps.sh
systemctl --user stop frametop-desktop 2>/dev/null; pkill -x ft-screens; pkill -f '$match'
for i in \$(seq 20); do $running || { echo stopped; exit 0; }; sleep 0.5; done
pkill -KILL -x ft-screens
pkill -KILL -f '$match'; sleep 1
pkill -f '[m]ultidesk-session.sh --inner' 2>/dev/null; pkill -f '[k]rdpserver --plasma' 2>/dev/null
pkill -f '[X]vnc :20 ' 2>/dev/null; pkill -f '[x]freerdp /v:.*:3390' 2>/dev/null
$running && { echo 'still running'; exit 1; } || echo 'stopped (forced)'" ;;
  restart)
    # Not during a VR game: the start would refuse (frametop-session.sh), leaving no desktop at all.
    if "$frame" --host "'$FRAME_REPO/input/ft-pause' game" >/dev/null 2>&1; then
      echo "a VR game is running, so Frametop isn't restarted during it: restart it once the game ends" >&2
      exit 1
    fi
    "$0" stop; sleep 3; exec "$0" start ${screens:+"$screens"} ;;
  status) "$frame" --host "if $running; then pgrep -af '$match|[m]d-screens --socket' | cut -c1-120; else echo 'not running'; fi" ;;
  log) "$frame" --host "grep -vE '^\s*$' $log | tail -n ${2:-40}" ;;
  *) echo "usage: $0 start [screens] | streams | stop | restart | status | log [lines] | install | uninstall | screens N | autostart on|off|status | remote on|off|info | relay install|uninstall|status|log" >&2; exit 2 ;;
esac
