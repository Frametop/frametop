#!/usr/bin/env bash
# Root's part of taking the hand model off a Quest 3 (extract.sh runs it with sudo; research, README.md).
#   usb-access.sh on UID   a udev rule makes a Quest (USB vendor 2833, Meta's) the user's while it's plugged in,
#                          so the user's adb, in the release's container, can reach it
#   usb-access.sh off      takes the rule out again (extract.sh does, however it ends; uninstall.sh does too)
#   usb-access.sh host     makes the Frame the USB host on a USB-C port where it's the device with something
#                          plugged in (two headsets on one cable: either can end up the device)
set -euo pipefail
rule=/etc/udev/rules.d/70-frametop-quest.rules   # uninstall.sh's quest_rule
vendor=2833
retrigger() {
  udevadm control --reload
  udevadm trigger --subsystem-match=usb --attr-match=idVendor=$vendor --action="$1" || true
}
case ${1:-} in
  on)
    uid=${2:-}
    [[ $uid =~ ^[0-9]+$ ]] && [ "$uid" -ge 1000 ] || { echo "usage: $0 on UID (a user's, 1000 or more)" >&2; exit 2; }
    mkdir -p "$(dirname "$rule")"
    printf '%s\n' "# Frametop (hands/quest/usb-access.sh): a Quest is user $uid's while extract.sh takes its hand model off it" \
      "SUBSYSTEM==\"usb\", ATTR{idVendor}==\"$vendor\", OWNER=\"$uid\", MODE=\"0600\"" >"$rule.new"
    mv -f "$rule.new" "$rule"
    retrigger add ;;
  off)
    rm -f "$rule" "$rule.new"
    retrigger change ;;
  host)
    swapped=0
    for port in /sys/class/typec/port*; do
      case ${port##*/} in *-*) continue ;; esac   # port0-partner, port0-cable...: not a port
      [ -d "$port-partner" ] && grep -q '\[device\]' "$port/data_role" 2>/dev/null || continue
      if echo host >"$port/data_role" 2>/dev/null; then
        echo "usb-access: ${port##*/} is the USB host now"
        swapped=1
      fi
    done
    [ "$swapped" = 1 ] || { echo "usb-access: couldn't make the Frame the USB host" >&2; exit 1; } ;;
  *) echo "usage: $0 on UID | off | host" >&2; exit 2 ;;
esac
