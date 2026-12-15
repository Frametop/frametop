#!/usr/bin/env bash
# Frametop's one-line installer. In a terminal on the Steam Frame (Konsole in the desktop, or
# over SSH):
#
#   curl -fsSL https://frametop.github.io/frametop/get.sh | bash
#
# It asks which version to install, clones the repo into ~/frametop (or updates the clone
# that's there), and runs its install.sh. Run it again to update, or to switch versions.
# The clone has that one branch, and fetches older files' contents only when they're needed
# (a switch fetches the new branch; for all of them: git remote set-branches origin '*').
# Its third and fourth choices, or --release, install a release instead: Frametop built, in one file. It downloads the
# release's Frametop.zip from GitHub (about 1.1 GB: the newest stable release, or with
# --experimental the newest of any), unpacks it in ~/.cache/frametop/release, and runs its
# install-release.sh, which checks this SteamOS build against the releases' SteamOS table and
# installs without building anything (pack/README.md, Releases). The same zip installs with
# FrameDrop from a PC, or unpacked by hand on the headset.
# A network that drops, stalls or changes while it downloads is waited for (up to 10 minutes; or
# FRAMETOP_NET_WAIT seconds), and the download goes on from where it stopped.
# Options (piped, they go after "bash -s --"):
#   --stable        the main branch: tested releases (the default for a new install)
#   --experimental  the experimental branch: the newest features, less tested
#   --branch NAME   another branch, such as a fix to test before it's released
#   --dir DIR       where the repo goes (default ~/frametop; for --release, where the
#                   releases go, default ~/.local/share/frametop/releases)
#   --clone-only    get or update the repo (or unpack the release), but don't run install.sh
#   --release       install a release from GitHub instead of cloning the repo
#   --version V     with --release: that release (tag vV), not the newest
#   --zip FILE|URL  with --release: this Frametop.zip instead of GitHub's newest (a URL needs
#                   the release's SHA256SUMS beside it, as GitHub's releases have)
#   --any-steamos   with --release: install even on a SteamOS build the release breaks on
#   --yes, --no-voice, --no-hands, --no-npu, --no-hand-recorder, --hand-recorder, --no-gaze,
#   --no-eye-tracker,
#   --no-eye-recorder, --no-keyboard, --no-together, --together, --no-bluetooth, --bluetooth,
#   --no-camera, --no-framespace-demo, --framespace-demo
#                   passed to install.sh (--yes also answers this script's questions: the version
#                   already there, or stable)
set -euo pipefail

usage() {
  cat <<'EOF'
usage: get.sh [--stable | --experimental | --branch NAME] [--dir DIR] [--clone-only] [--yes]
              [--no-voice] [--no-hands] [--no-npu] [--no-gaze] [--no-eye-tracker] [--no-keyboard]
              [--no-together | --together] [--no-bluetooth | --bluetooth] [--no-camera]
              [--no-framespace-demo | --framespace-demo]
       get.sh --release [--stable | --experimental | --version V | --zip FILE|URL]
              [--any-steamos] [--dir DIR] [--clone-only] [--yes] [--no-voice] [--no-hands] [--no-npu]
              [--no-hand-recorder | --hand-recorder] [--no-gaze] [--no-eye-tracker] [--no-eye-recorder]
              [--no-keyboard] [--no-together | --together] [--no-bluetooth | --bluetooth]
              [--no-camera] [--no-framespace-demo | --framespace-demo]
piped: curl -fsSL https://frametop.github.io/frametop/get.sh | bash -s -- [options]
EOF
}

# Frametop lives in the Frametop organization's repo: the branches clone from it, and its CI
# runners (Depot, which need an organization) build the releases. It moved there from
# DeeJanuz/frametop on 2026-10-09; GitHub redirects clones made from the old name.
SLUG=${FRAMETOP_REPO:-Frametop/frametop}  # FRAMETOP_REPO: another repo's releases, such as a fork's

# Downloads that live through a network that drops, stalls or changes: scripts/net.sh's lines, which
# say how (this script has no repo around it to source them from; scripts/tests/test_net.py
# compares the two).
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

# net_text URL [CURL OPTION...]: what a small URL answers, on stdout.
net_text() {
  local tmp rc=0
  tmp=$(mktemp) || return
  net_fetch "$tmp" "$@" -sS && cat "$tmp" || rc=$?
  rm -f "$tmp"
  return "$rc"
}

# release_zip CHANNEL VERSION: the URL of a release's Frametop.zip on GitHub.
release_zip() {
  if [ -n "$2" ]; then
    echo "https://github.com/$SLUG/releases/download/v$2/Frametop.zip"
  elif [ "$1" = stable ]; then
    echo "https://github.com/$SLUG/releases/latest/download/Frametop.zip"  # newest non-prerelease
  else
    net_text "https://api.github.com/repos/$SLUG/releases?per_page=30" | python3 -c '
import json, sys
for r in json.load(sys.stdin):  # newest first
    for a in r.get("assets", []):
        if a.get("name") == "Frametop.zip" and not r.get("draft"):
            print(a["browser_download_url"])
            sys.exit(0)
sys.exit(1)'
  fi
}

# latest_url URL: where a releases/latest URL goes now.
latest_url() {
  local head rc try
  for try in 1 2 3 4; do
    rc=0
    head=$(curl -fsSI --proto '=https' --connect-timeout 15 --max-time 30 "$1") || rc=$?
    [ "$rc" = 22 ] && return 22
    if [ "$rc" = 0 ]; then
      printf '%s\n' "$head" | tr -d '\r' | sed -n 's/^[Ll]ocation: //p' | head -1
      return 0
    fi
    net_wait "$1" "$NET_WAIT" || break
  done
  return "$rc"
}

# check_sums SUMS_URL FILE: FILE has to match the Frametop.zip line of the release's
# SHA256SUMS (CI publishes one with every zip). A zip that doesn't is removed, so the next run
# downloads it again.
check_sums() {
  local sums want
  sums=$(net_text "$1") ||
    { echo "couldn't fetch the release's checksums ($1): run this again" >&2; return 1; }
  want=$(printf '%s\n' "$sums" | awk '$2 == "Frametop.zip" || $2 == "*Frametop.zip" { print $1; exit }')
  [[ $want =~ ^[0-9a-f]{64}$ ]] || { echo "the release's SHA256SUMS ($1) doesn't list Frametop.zip" >&2; return 1; }
  if [ "$(sha256sum "$2" | cut -d' ' -f1)" != "$want" ]; then
    rm -f "$2"
    echo "the download doesn't match the release's SHA256SUMS: run this again to download it again" >&2
    return 1
  fi
  echo "Checked Frametop.zip against the release's SHA256SUMS"
}

# install_release CHANNEL VERSION ZIP DIR CLONE_ONLY ANY_STEAMOS -- INSTALL_ARGS...
install_release() {
  local channel=$1 version=$2 zip=$3 dir=$4 clone_only=$5 any=$6 cache=$HOME/.cache/frametop/release
  shift 7
  local args=("$@")
  [ -n "$dir" ] && args+=(--dir "$dir")
  [ "$clone_only" = 1 ] && args+=(--unpack-only)
  [ "$any" = 1 ] && args+=(--any-steamos)
  mkdir -p "$cache"
  local url= file loc key status=0
  case $zip in
    https://*|'')
      url=$zip
      if [ -z "$url" ]; then
        url=$(release_zip "$channel" "$version") ||
          { echo "couldn't find a Frametop release on GitHub (or GitHub can't be reached)" >&2; return 1; }
      fi
      # "latest" names a different file after each release: resume only the same release's.
      # Not knowing which would name the download anew, and delete the part that's here.
      if [[ $url == */releases/latest/download/* ]]; then
        loc=$(latest_url "$url") ||
          { echo "couldn't reach GitHub to find the newest release: run this again" >&2; return 1; }
        [[ $loc == https://github.com/* ]] && url=$loc
      fi
      key=$(printf %s "$url" | sha256sum | cut -c1-16)
      file=$cache/Frametop-$key.zip
      find "$cache" -maxdepth 1 -name 'Frametop-*.zip*' ! -name "Frametop-$key.zip*" -delete
      if [ ! -f "$file" ]; then
        echo "Downloading $url (about 1.1 GB; if it stops, run this again to resume)"
        net_fetch "$file.part" "$url" ||
          { echo "the download didn't finish: run this again to resume it" >&2; return 1; }
        mv "$file.part" "$file"
      fi
      check_sums "${url%/*}/SHA256SUMS" "$file" || return ;;
    *://*) echo "the zip has to come over https: $zip" >&2; return 1 ;;
    *) file=$zip; [ -f "$file" ] || { echo "no file $file" >&2; return 1; } ;;
  esac
  echo "Unpacking $file"
  rm -rf "$cache/unpacked"
  if ! unzip -q "$file" -d "$cache/unpacked"; then
    [ -n "$url" ] && rm -f "$file"
    echo "$file didn't unpack: run this again to download it again" >&2
    return 1
  fi
  "$cache/unpacked/Frametop/install-release.sh" "${args[@]}" || status=$?
  rm -rf "$cache/unpacked"
  if [ "$status" = 3 ] && [ -n "$url" ]; then
    rm -f "$file"  # damaged: the next run downloads it again
  fi
  [ "$status" = 0 ] || return "$status"
  # Loaded into podman and copied out: the download isn't needed any more.
  [ "$clone_only" = 1 ] || rm -rf "$cache"
}

# A new clone of one branch: only that branch's history, and its files' contents only as checked
# out (later ones arrive as they're needed). An older git that doesn't know --filter fails before
# making the folder, so that's tried again as a whole clone of the branch.
clone_repo() {  # clone_repo REPO BRANCH DIR
  git clone --single-branch --filter=blob:none --branch "$2" "$1" "$3" && return 0
  [ -e "$3" ] && return 1
  echo "Trying again without --filter, in case this git doesn't take it" >&2
  git clone --single-branch --branch "$2" "$1" "$3"
}

# has_branch REPO BRANCH: fails when REPO can't be reached. NO_BRANCH=1 when it can, and has none.
has_branch() {
  local rc=0
  NO_BRANCH=0
  git ls-remote --exit-code --heads "$1" "$2" >/dev/null || rc=$?
  [ "$rc" = 2 ] && { NO_BRANCH=1; return 0; }
  return "$rc"
}

# Fetch BRANCH by name: a clone of one branch (above) doesn't fetch the others, so switching to
# another needs it, and the clone's later updates get it too.
fetch_branch() {  # fetch_branch DIR BRANCH
  git -C "$1" fetch --quiet origin "+refs/heads/$2:refs/remotes/origin/$2"
}

# Everything happens in main, called on the last line, so a download cut short runs nothing.
main() {
  local repo=https://github.com/Frametop/frametop.git dir= branch= clone_only=0
  local yes=0 tty=0 current= def answer release=0 zip= want= any=0
  local pass=()
  while [ $# -gt 0 ]; do
    case $1 in
      --stable) branch=main ;;
      --experimental) branch=experimental ;;
      --branch) branch=${2:?--branch needs a branch name}; shift ;;
      --dir) dir=${2:?--dir needs a folder}; shift ;;
      --clone-only) clone_only=1 ;;
      --release) release=1 ;;
      --zip) zip=${2:?--zip needs a file or URL}; shift ;;
      --version) want=${2:?--version needs a version}; shift ;;
      --any-steamos) any=1 ;;
      --yes) yes=1; pass+=("$1") ;;
      --no-bluetooth|--bluetooth|--no-camera|--no-gaze|--no-eye-tracker|--no-voice|--no-hands|--no-npu|--no-keyboard|--no-together|--together|--no-framespace-demo|--framespace-demo) pass+=("$1") ;;
      --no-hand-recorder|--hand-recorder|--no-eye-recorder) pass+=("$1") ;;  # install.sh takes them; only a release offers the recorders
      -h|--help) usage; return 0 ;;
      *) echo "unknown option: $1" >&2; usage >&2; return 2 ;;
    esac
    shift
  done
  if [ "$release" = 0 ] && { [ -n "$zip" ] || [ -n "$want" ] || [ "$any" = 1 ]; }; then
    echo "--zip, --version, and --any-steamos go with --release" >&2
    return 2
  fi
  if [ "$release" = 1 ] && [ -n "$branch" ] && [ "$branch" != main ] && [ "$branch" != experimental ]; then
    echo "releases come from the stable or experimental list, not a branch" >&2
    return 2
  fi
  local dir_arg=$dir  # the menu's release choice puts releases in their own default place
  if [ -z "$dir" ] && [ "$release" = 0 ]; then
    dir=$HOME/frametop
  fi

  if ! { grep -qx 'ID=steamos' /etc/os-release && grep -qE '^VARIANT_ID="?vr"?$' /etc/os-release; } 2>/dev/null; then
    echo "Frametop installs on a Steam Frame (SteamOS, VR variant). Run this in a terminal on the headset." >&2
    return 1
  fi
  # Piped into bash, stdin is this script: the questions (here and install.sh's) read the terminal.
  { : </dev/tty; } 2>/dev/null && tty=1
  if [ "$tty" = 0 ] && [ "$yes" = 0 ]; then
    echo "This asks questions, and there's no terminal to ask in: run it in one, or add --yes." >&2
    return 1
  fi

  if [ "$release" = 0 ] && [ -e "$dir/.git" ]; then
    git -C "$dir" remote get-url origin 2>/dev/null | grep -qi 'frametop' ||
      { echo "$dir is a git repo, but not Frametop's. Pick another folder with --dir." >&2; return 1; }
    current=$(git -C "$dir" branch --show-current)
  elif [ "$release" = 0 ] && [ -e "$dir" ]; then
    echo "$dir is there and isn't Frametop's repo. Move it, or pick another folder with --dir." >&2
    return 1
  elif [ "$release" = 1 ] && [ -f "${dir:-$HOME/.local/share/frametop/releases}/current/.frametop-release" ]; then
    current=$(sed -n 's/^CHANNEL=//p' "${dir:-$HOME/.local/share/frametop/releases}/current/.frametop-release")
    [ "$current" = stable ] && current=main
  fi

  if [ -z "$branch" ] && { [ "$release" = 0 ] || { [ -z "$zip" ] && [ -z "$want" ]; }; }; then
    def=main
    [ "$current" = experimental ] && def=experimental
    if [ "$yes" = 1 ]; then
      branch=$def
    else
      echo "Which version of Frametop?"
      echo "  1) stable: the main branch, tested releases"
      echo "  2) experimental: the newest features, less tested"
      if [ "$release" = 0 ]; then
        echo "  3) stable release: built, nothing to compile (a 1.1 GB download)"
        echo "  4) experimental release: built, nothing to compile (a 1.1 GB download)"
      fi
      [ -n "$current" ] && echo "(installed now: $current)"
      read -r -p "Choose 1$([ "$release" = 0 ] && echo ", 2, 3, or 4" || echo " or 2") [$([ "$def" = main ] && echo 1 || echo 2)]: " \
        answer </dev/tty || answer=
      case ${answer:-$def} in
        1|main|s*) branch=main ;;
        2|experimental|e*) branch=experimental ;;
        3|4) [ "$release" = 0 ] || { echo "not 1 or 2: $answer" >&2; return 2; }
           release=1 dir=$dir_arg
           branch=$([ "$answer" = 3 ] && echo main || echo experimental) ;;
        *) echo "not one of the choices: $answer" >&2; return 2 ;;
      esac
    fi
  fi

  if [ "$release" = 1 ]; then
    install_release "$([ "$branch" = experimental ] && echo experimental || echo stable)" "$want" "$zip" "$dir" \
      "$clone_only" "$any" -- ${pass[@]+"${pass[@]}"}
    return
  fi

  # (2: GitHub answered, and has no such branch)
  local rc=0
  net_retry has_branch "$repo" "$branch" || rc=$?
  if [ "$rc" = 0 ] && [ "$NO_BRANCH" = 1 ]; then
    echo "Frametop has no branch called $branch." >&2
    return 1
  elif [ "$rc" != 0 ]; then
    echo "GitHub can't be reached: check the headset's internet connection, then run this again." >&2
    return 1
  fi

  if [ ! -e "$dir" ]; then
    echo "Cloning Frametop ($branch) into $dir"
    net_retry clone_repo "$repo" "$branch" "$dir"
  else
    if ! git -C "$dir" diff --quiet || ! git -C "$dir" diff --cached --quiet; then
      echo "$dir has changes of its own. Commit or stash them first (git -C $dir status)." >&2
      return 1
    fi
    echo "Updating $dir to the latest $branch"
    net_retry fetch_branch "$dir" "$branch"
    if [ "$current" != "$branch" ]; then
      if git -C "$dir" show-ref --verify --quiet "refs/heads/$branch"; then
        net_retry git -C "$dir" switch --quiet "$branch"
      else
        net_retry git -C "$dir" switch --quiet --track -c "$branch" "origin/$branch"
      fi
    fi
    git -C "$dir" merge-base --is-ancestor HEAD "origin/$branch" ||
      git -C "$dir" merge-base --is-ancestor "origin/$branch" HEAD ||
      { echo "$dir has commits of its own on $branch, so it can't just move to the latest. Update it by hand." >&2; return 1; }
    # (this clone fetches files' contents as they're needed, so the switch and the merge download too)
    net_retry git -C "$dir" merge --ff-only --quiet "origin/$branch" ||
      { echo "couldn't update $dir (above): run this again" >&2; return 1; }
  fi
  echo "Frametop $branch: $(git -C "$dir" log -1 --format='%h %s')"

  if [ "$clone_only" = 1 ]; then
    echo "Install with: cd $dir && ./install.sh"
    return 0
  fi
  cd "$dir"
  if [ "$tty" = 1 ]; then
    ./install.sh "${pass[@]}" </dev/tty
  else
    ./install.sh "${pass[@]}" </dev/null
  fi
}

# Sourced (the tests, scripts/tests/test_get.py): only the functions, nothing runs.
(return 0 2>/dev/null) && return 0
main "$@"
