# Sourced by the scripts that download on the headset: downloads that live through a network that
# drops, stalls or changes (another Wi-Fi network, a new address, the headset waking up).
#
#   net_fetch FILE URL [CURL OPTION...]   download URL to FILE, resuming what FILE has already
#   net_retry COMMAND...                  run a command that downloads by itself (git, dnf, pip)
#
# A connection whose network went away isn't told: it waits for bytes that never come, for many
# minutes. So one that stalls for 20 seconds is dropped, and once the server answers again a new
# one goes on from where FILE stopped. The wait ends after NET_WAIT seconds without one more byte
# (FRAMETOP_NET_WAIT, default 10 minutes; 0 tries once), and at once for what waiting can't mend
# (no such file, a full disk). FILE stays then, so the next run resumes it.
# The same for Python: scripts/netretry.py. get.sh, which runs from a pipe with no repo around it,
# has its own copy of the lines between the markers (scripts/tests/test_net.py compares them).

# net.sh: begin
NET_WAIT=${FRAMETOP_NET_WAIT:-600}
# git drops a stalled connection too, when asked
export GIT_HTTP_LOW_SPEED_LIMIT=${GIT_HTTP_LOW_SPEED_LIMIT:-1000} GIT_HTTP_LOW_SPEED_TIME=${GIT_HTTP_LOW_SPEED_TIME:-60}

net_size() { if [ -f "$1" ]; then wc -c <"$1" | tr -d ' '; else echo 0; fi; }

# net_spent BEGAN: the seconds since BEGAN, at most 60: no try takes longer without a byte, so more
# is the headset asleep or its clock being set, which isn't time spent waiting for the network.
net_spent() { local s=$((SECONDS - $1)); if [ "$s" -lt 0 ]; then s=0; elif [ "$s" -gt 60 ]; then s=60; fi; echo "$s"; }

# net_wait URL SECONDS: until URL's server answers anything at all, for at most SECONDS.
# NET_WAITED is how long it took.
net_wait() {
  local began
  NET_WAITED=0
  while :; do
    began=$SECONDS
    sleep 3
    if curl -sI --proto '=https' --connect-timeout 10 --max-time 20 -o /dev/null "$1"; then
      NET_WAITED=$((NET_WAITED + $(net_spent "$began")))
      return 0
    fi
    NET_WAITED=$((NET_WAITED + $(net_spent "$began")))
    [ "$NET_WAITED" -lt "$2" ] || return 1
  done
}

net_fetch() {
  local file=$1 url=$2 rc code size last began waited=0 said=0 whole=0
  shift 2
  last=$(net_size "$file")
  while :; do
    began=$SECONDS rc=0
    code=$(curl -fL --proto '=https' --connect-timeout 15 --speed-limit 1000 --speed-time 20 \
      -C - -w '%{http_code}' "$@" -o "$file" "$url") || rc=$?
    case $rc in
      0) return 0 ;;
      22) case $code in 408|425|429|5??) ;; *) return 22 ;; esac ;;  # 404 and the like stay so
      33) [ "$whole" = 0 ] || return 33  # this server can't resume: from the start, once
          whole=1 last=0; rm -f "$file"; continue ;;
      # no address, no connection, a stall, a break, or (60) a Wi-Fi sign-in page in the way
      5|6|7|16|18|28|35|52|55|56|60|92|95|96) ;;
      *) return "$rc" ;;
    esac
    size=$(net_size "$file")
    if [ "$size" -gt "$last" ]; then waited=0 said=0 last=$size; else waited=$((waited + $(net_spent "$began"))); fi
    if [ "$waited" -lt "$NET_WAIT" ]; then
      [ "$said" = 1 ] || echo "The network dropped. Waiting for it to come back: the download then goes on by itself." >&2
      if net_wait "$url" $((NET_WAIT - waited)); then
        waited=$((waited + NET_WAITED))
        [ "$said" = 1 ] || echo "Connected again." >&2
        said=1
        continue
      fi
    fi
    [ "$NET_WAIT" = 0 ] || echo "No connection for $((NET_WAIT / 60)) minutes: giving up. What was downloaded is kept." >&2
    return "$rc"
  done
}

net_retry() {
  local try rc
  for try in 1 2 3 4; do
    rc=0
    "$@" || rc=$?
    case $rc in 0|129|130|143) return "$rc" ;; esac
    [ "$try" = 4 ] && break
    echo "That didn't work (exit $rc). Trying again once the network answers ($try of 3)." >&2
    net_wait https://github.com "$NET_WAIT" || break
  done
  return "$rc"
}
# net.sh: end
