#!/usr/bin/env bash
# Install everything on the Steam Frame: the build container, Frametop (multi-screen
# desktop, input relay, universal 3D mouse, settings app), and optionally voice dictation,
# hand tracking, gaze mode, our own eye tracker for it, Frametop Together, the Bluetooth fixes, and
# camera recording (with the Arcturus camera module). Run it on the headset in a terminal, from this repo. It's safe to re-run, for example after `git pull`.
# (It also works from a PC over SSH; see "Developing from a PC" in the README.)
# In a release (pack/install-release.sh), the programs come built from its image: this installs the
# distrobox the release brings, makes the release's container from its image, and builds nothing.
# It asks every question first, then your password once if a part you picked needs it (each
# question that needs it says so), and then installs without asking anything else.
#
# Usage: ./install.sh [--yes] [--no-voice] [--no-hands] [--no-npu]
#                    [--no-hand-recorder | --hand-recorder] [--no-gaze]
#                    [--no-eye-tracker] [--no-eye-recorder] [--no-keyboard]
#                    [--no-together | --together] [--no-bluetooth | --bluetooth] [--no-camera]
#                    [--no-framespace-demo | --framespace-demo]
#   --yes           don't ask; installs voice dictation, gaze mode and the Eye Recorder, and hand
#                   tracking, NPU hand tracking, our eye tracker and (on a headset with the
#                   Arcturus camera module) camera recording if sudo can run without a password
#                   prompt; skips the Bluetooth fixes, the SteamVR restart, Frametop Together
#                   and FrameSpace's demo apps unless they're installed already, and the Hand
#                   Recorder unless it's installed already or --hand-recorder adds it
#   --no-voice      don't offer voice dictation (Frametop Voice: it downloads about 870 MB)
#   --no-hands      don't offer hand tracking or NPU hand tracking (the Hand Recorder is its own
#                   choice: it doesn't need hand tracking)
#   --no-npu        don't offer NPU hand tracking (ft-npud: hand tracking's model on the NPU)
#   --no-hand-recorder  don't offer the Hand Recorder (a release's; a clone builds it with
#                   hands/rec/install.sh)
#   --hand-recorder add the Hand Recorder without asking (with --yes: if it needs no password, or
#                   sudo can run without a password prompt)
#   --no-gaze       don't offer gaze mode (or our eye tracker and the Eye Recorder, which need it)
#   --no-eye-tracker  don't offer our own eye tracker (or the Eye Recorder, which needs it)
#   --no-eye-recorder  don't offer the Eye Recorder (a release's; a clone builds it with
#                   gaze/rec/install.sh)
#   --no-keyboard   don't install Frametop's keyboard (Full Keyboard): for a Full Keyboard you
#                   install and start yourself. Without it, a Full Keyboard of its own
#                   (framekeyboard-autostart.service) makes the install ask which to use
#   --no-together   don't offer Frametop Together (a room shared with other Steam Frames)
#   --together      install Frametop Together without asking (it stays off until you turn it on)
#   --no-bluetooth  don't offer the Bluetooth fixes
#   --bluetooth     install the Bluetooth fixes without asking (with --yes: if sudo can run
#                   without a password prompt)
#   --no-camera     don't offer camera recording (ft-camrec: the Arcturus camera module's two
#                   colour cameras at full size, without its camera app)
#   --no-framespace-demo  don't offer FrameSpace's demo apps
#   --framespace-demo  install FrameSpace's demo apps (Blocks, Dicer, FishSlop AR) from its newest
#                   release without asking (scripts/framespace-demo.py)
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
. "$root/scripts/_env.sh"

assume_yes=0 bluetooth=1 camera=1 eye_tracker=1 eye_recorder=1 gaze=1 hands=1 hand_recorder=1 keyboard=1 npu=1 together=1 voice=1 fsdemo=1
for arg in "$@"; do
  case $arg in
    --yes) assume_yes=1 ;;
    --no-bluetooth) bluetooth=0 ;;
    --bluetooth) bluetooth=2 ;;
    --no-camera) camera=0 ;;
    --no-gaze) gaze=0 eye_tracker=0 eye_recorder=0 ;;
    --no-eye-tracker) eye_tracker=0 eye_recorder=0 ;;
    --no-eye-recorder) eye_recorder=0 ;;
    --no-voice) voice=0 ;;
    --no-hands) hands=0 npu=0 ;;
    --no-npu) npu=0 ;;
    --no-hand-recorder) hand_recorder=0 ;;
    --hand-recorder) hand_recorder=2 ;;
    --no-keyboard) keyboard=0 ;;
    --no-together) together=0 ;;
    --together) together=2 ;;
    --no-framespace-demo) fsdemo=0 ;;
    --framespace-demo) fsdemo=2 ;;
    -h|--help) sed -n '2,47p' "$0"; exit 0 ;;
    *) echo "unknown option: $arg" >&2; exit 2 ;;
  esac
done

# Only the questions read from the terminal (or whatever stdin is); the build steps get
# no input, so they can't swallow typed-ahead or piped answers.
exec 3<&0 </dev/null

step() { printf '\n\033[1m== %s\033[0m\n' "$*"; }
ask() {  # ask "question" default(y|n)
  [ "$assume_yes" = 1 ] && [ "$2" = y ] && return 0
  [ "$assume_yes" = 1 ] && return 1
  local hint answer
  hint=$([ "$2" = y ] && echo "Y/n" || echo "y/N")
  read -r -p "$1 [$hint] " answer <&3 || answer=
  answer=${answer:-$2}
  [[ $answer =~ ^[Yy] ]]
}
# Can sudo run here without a password prompt (SUDO_ASKPASS, the repo's .env, a recent sudo)?
# See frame_sudo in scripts/_env.sh.
sudo_quiet() {
  { [ "$FRAME_LOCAL" = 1 ] && [ -n "${SUDO_ASKPASS:-}" ]; } && return 0
  grep -q '^steamos_root_pwd=.' "$REPO_ROOT/.env" 2>/dev/null && return 0
  on_frame 'sudo -n true' 2>/dev/null
}
# A release never builds (FRAME_RELEASE, scripts/_env.sh): its programs come in its image.
build() { [ "$FRAME_RELEASE" = 1 ] || "$@"; }
# A part this install skips (or fails to install) can still have units from another Frametop
# folder: the release before, or a clone. They'd go on running that folder's programs, and fail
# once install-release.sh removes it two releases on. They're stopped and removed, and
# the message says how to install the part for this folder.
# drop_other_folder WHAT COMMAND UNIT...
drop_other_folder() {
  local what=$1 how=$2 found
  shift 2
  found=$(on_frame "for u in $*; do f=~/.config/systemd/user/\$u; [ -f \$f ] && ! grep -qF -- $(printf %q "$FRAME_REPO/") \$f && echo \$u; done") || found=
  [ -n "$found" ] || return 0
  on_frame "systemctl --user disable --now $(echo $found) 2>/dev/null; for u in $(echo $found); do rm -f ~/.config/systemd/user/\$u; done; systemctl --user daemon-reload" || true
  echo "$what from another Frametop folder: stopped and removed, so it doesn't run a release that goes later. Install it for this one with: $how"
}
# Does hand tracking's camera broker have its file capabilities? A release brings ft-camd built,
# so a reinstall of the same release doesn't set them again; a clone's build clears them.
camd_has_caps() {
  on_frame "getcap $(printf %q "$FRAME_REPO/hands/build/ft-camd") 2>/dev/null | grep -q cap_sys_ptrace"
}
# The same for camera recording's grabber (camrec/install.sh sets them).
camgrab_has_caps() {
  on_frame "getcap $(printf %q "$FRAME_REPO/camrec/build/ft-camgrab") 2>/dev/null | grep -q cap_sys_ptrace"
}
eyegrab_enabled() { on_frame 'systemctl is-enabled -q frametop-eyegrab.service 2>/dev/null'; }
# Does this user have a password sudo can take? SteamOS starts without one (passwd -S: P has one,
# NP none, L locked). Unknown counts as yes, and sudo says if it isn't.
password_set() {
  local s
  s=$(passwd -S "$(id -un)" 2>/dev/null | awk '{ print $2 }') || s=
  [ "$s" != NP ] && [ "$s" != L ]
}

# sudo_once: ask for the password once, after every question, for all the parts that need it,
# so nothing waits for you later and you can take the headset off. sudo keeps it (its timestamp,
# for this terminal's session) while a keep-alive refreshes it every FRAMETOP_SUDO_REFRESH
# seconds; end_sudo, from the EXIT trap or before the SteamVR restart, ends the keep-alive and has
# sudo forget it. The installers still run their own sudo (frame_sudo in scripts/_env.sh), which
# then doesn't ask, so each one also works on its own. Only on the Frame, with a terminal and
# without SUDO_ASKPASS: FrameDrop's window answers sudo itself (framedrop/installer), and from a
# PC each sudo has its own ssh -t.
# While it's kept, any program of yours in this terminal's session can use sudo without a
# password: the installers and build scripts here (the container's builds run in podman's own
# session, so they can't).
keepalive='' sudo_used=0
sudo_once() {
  if [ "$FRAME_LOCAL" = 0 ]; then
    [ "$assume_yes" = 1 ] || echo "From a PC each one asks for it over SSH, unless it's in the repo's .env (README)."
    return 0
  fi
  [ -z "${SUDO_ASKPASS:-}" ] || return 0
  { : </dev/tty; } 2>/dev/null || return 0
  sudo_used=1   # from here end_sudo has sudo forget it, also if a signal comes before the keep-alive
  if sudo -n -v 2>/dev/null; then
    :   # sudo has it already, or this user needs none (NOPASSWD)
  elif [ "$assume_yes" = 1 ]; then
    return 0   # --yes asks nothing here (frame_sudo still asks if sudo needs it at a step)
  elif ! password_set; then
    echo "Your user has no password, so sudo can't run. Set one in a terminal with passwd, then run this again to add them."
    ask "Go on without them now?" y || { echo "Nothing was installed. Set a password with passwd, then run this again."; exit 1; }
    drop_sudo_parts "your user has no password (passwd sets one)"
    return 0
  else
    echo "It's asked once, now. sudo keeps it until the install ends, then forgets it."
    if ! sudo -v -p "Your password (sudo): "; then
      ask "sudo didn't take the password. Go on without them?" y ||
        { echo "Nothing was installed. Run this again with the right password (passwd changes it)."; exit 1; }
      drop_sudo_parts "sudo didn't take the password"
      return 0
    fi
  fi
  local parent=$$ every=${FRAMETOP_SUDO_REFRESH:-30}
  ( while sleep "$every"; do kill -0 "$parent" 2>/dev/null && sudo -n -v 2>/dev/null || exit 0; done ) \
    </dev/null >/dev/null 2>&1 &
  keepalive=$!
  sudo -n true 2>/dev/null ||
    echo "This sudo doesn't keep a password between commands (timestamp_timeout 0), so each part asks for it again."
}
# end_sudo: stop the keep-alive (frozen first, so it starts no sudo while its children go) and have
# sudo forget the password. Safe to run twice.
end_sudo() {
  [ "$sudo_used" = 1 ] || return 0
  if [ -n "$keepalive" ]; then
    kill -STOP "$keepalive" 2>/dev/null || true
    pkill -P "$keepalive" 2>/dev/null || true
    kill -KILL "$keepalive" 2>/dev/null || true
    keepalive=
  fi
  sudo -k 2>/dev/null || true
  sudo_used=0
}
# Does hand tracking need sudo? A release whose ft-camd has its capabilities already doesn't.
hands_need_sudo() { [ "$FRAME_RELEASE" = 0 ] || ! camd_has_caps; }
# The same for camera recording and ft-camgrab.
camera_needs_sudo() { [ "$FRAME_RELEASE" = 0 ] || ! camgrab_has_caps; }
# drop_sudo_parts WHY: skip every picked part that needs sudo, saying why at its step.
drop_sudo_parts() {
  local why=$1
  if [ "$do_hands" = 1 ] && hands_need_sudo; then
    do_hands=0 hands_skip="skipped: $why. Install it later with: hands/run.sh install"
  fi
  if [ "$do_npu" = 1 ]; then
    do_npu=0 npu_skip="skipped: $why. Install it later with: npu/install.sh"
  fi
  if [ "$rec_hands" != 0 ] && ! camd_has_caps; then   # hand tracking was going to set them
    rec_hands=0 rec_hands_skip="$recorder: skipped: $why. Add it later with: hands/rec/install.sh"
  fi
  if [ "$do_tracker" = 1 ]; then
    do_tracker=0 tracker_ours=0
    tracker_skip="skipped: $why, so gaze mode uses SteamVR's eye tracker. Install ours later with: gaze/tracker/install.sh"
  fi
  if [ "$do_bt" = 1 ]; then
    do_bt=0 bt_skip="skipped: $why. Install later with: setup/bluetooth/install.sh install"
  fi
  if [ "$do_camera" = 1 ] && camera_needs_sudo; then
    do_camera=0 camera_skip="skipped: $why. Install it later with: $camera_later"
  fi
}
# If a step fails, set -e stops here with the steps before it done and the rest still from the
# install before: run the same command again, which does every step again. A signal (Ctrl-C, a
# closed terminal, FrameDrop stopping it) would end bash without the EXIT trap, so each one
# exits instead, and the trap says so too.
# interrupted-install trap: begin
# It also ends the sudo keep-alive and has sudo forget the password (end_sudo, above).
trap 'rc=$?
! declare -F end_sudo >/dev/null || end_sudo
[ "$rc" = 0 ] || echo "install.sh stopped before it finished (exit $rc). Run the same command again to finish the install." >&2' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
trap 'exit 129' HUP
# interrupted-install trap: end

if [ "$FRAME_RELEASE" = 1 ]; then
  echo "Installing Frametop $(sed -n 's/^VERSION=//p' "$root/.frametop-release") on this Steam Frame from $FRAME_REPO"
elif [ "$FRAME_LOCAL" = 1 ]; then
  echo "Installing on this Steam Frame from $FRAME_REPO"
else
  echo "Installing on $FRAME_HOST over SSH (repo copy at $FRAME_REPO)"
  "$root/scripts/sync.sh" >/dev/null
fi
if [ "$FRAME_LOCAL" = 0 ] || [ -n "${SSH_CONNECTION:-}" ]; then
  echo "Over SSH: if the connection drops, run this again (it keeps what it downloaded). Services"
  echo "that need SteamVR start with it if it isn't running now."
fi

# Every question comes here, before any step runs, and then the password, once (sudo_once): the
# rest of the install asks nothing, so you can take the headset off while it runs. The questions
# for parts that need your password (sudo) say so. do_PART=1 installs it; PART_skip is what its
# step says instead.
[ "$assume_yes" = 1 ] || step "What to install (every question comes now; the rest runs without asking)"

# keyboard choice: begin
# Frametop's keyboard is its own copy of Full Keyboard (keyboard/FRAMETOP.md), hosted by Frametop.
# When it starts it asks every other framekeyboard to quit, so a Full Keyboard someone runs themselves (its own
# install, or one from Nix, with framekeyboard-autostart.service; GitHub #80) only stays with
# --no-keyboard, or a no here. Yes is the default, as before. Asked with the other questions;
# step 7 builds and installs it, or leaves it out.
if [ "$keyboard" = 1 ] && on_frame 'systemctl --user is-enabled --quiet framekeyboard-autostart.service' 2>/dev/null &&
   ! ask "Full Keyboard is also installed on its own (framekeyboard-autostart.service). Use Frametop's copy of it instead? No keeps yours as it is, but Frametop's screens can't open it for text fields." y; then
  keyboard=0
fi
# keyboard choice: end

do_voice=0 voice_skip="skipped. Install later with: voice/run.sh install"
if [ "$voice" = 0 ]; then
  voice_skip="skipped (--no-voice). Install later with: voice/run.sh install"
elif ask "Install voice dictation? A Right Ctrl tap or holding the left d-pad down starts it; it downloads about 870 MB of speech models." y; then
  do_voice=1
fi

# Hand tracking needs sudo once per build of ft-camd, its camera broker (file capabilities to
# borrow XRService's camera buffers).
do_hands=0 hands_skip="skipped. Install later with: hands/run.sh install"
if [ "$hands" = 0 ]; then
  hands_skip="skipped (--no-hands). Install later with: hands/run.sh install"
elif [ "$assume_yes" = 1 ] && ! sudo_quiet; then
  hands_skip="skipped: it needs your password (sudo), and --yes doesn't ask. Install it later with: hands/run.sh install"
elif ask "Install hand tracking? Poke, pinch and grab the screens with your hands. It runs while the Frametop desktop does (change that on the Hands page of Frametop Settings). Needs your password (sudo): its camera broker gets file capabilities." y; then
  do_hands=1
fi

# NPU hand tracking (npu/README.md): ft-npud, a root service, runs hand tracking's model on the
# headset's NPU, so ft-hands needs far less CPU and tracks at a steadier rate. ft-hands uses it by
# itself while it runs, and its CPU models when it doesn't. Recommended, so yes is the default;
# one that's installed is renewed (also with --yes, if sudo needs no prompt), as its tree is this
# release's. A clone builds it first (npu/build.sh: about 40 MB of downloads).
do_npu=0 npu_skip="skipped. Install it later with: npu/install.sh"
npu_installed=0
on_frame 'systemctl is-enabled -q ft-npud.service 2>/dev/null' && npu_installed=1
if [ "$npu" = 0 ]; then
  npu_skip="skipped (--no-npu). Install it later with: npu/install.sh"
  [ "$hands" = 1 ] || npu_skip="skipped (--no-hands). Install it later with: npu/install.sh"
elif [ "$do_hands" = 0 ]; then
  npu_skip="skipped: it needs hand tracking. Install both later with: hands/run.sh install, then npu/install.sh"
elif [ "$assume_yes" = 1 ] && ! sudo_quiet; then
  npu_skip="skipped: it needs your password (sudo), and --yes doesn't ask. Install it later with: npu/install.sh"
elif [ "$npu_installed" = 1 ] && ask "Update NPU hand tracking (ft-npud) to this version's? Needs your password (sudo): it's a system service." y; then
  do_npu=1
elif [ "$npu_installed" = 0 ] && ask "Install NPU hand tracking? Recommended: hand tracking's model runs on the headset's NPU, so it needs less of the CPU, which VR needs. Needs your password (sudo): it's a system service." y; then
  do_npu=1
fi

# The Hand Recorder (hands/rec): an optional part of its own. Hand tracking doesn't bring it, and it
# doesn't need hand tracking. A release brings it built, so it's only ft-camd's capabilities and the
# menu entry. Nothing adds it unless picked: its question says no by default, and --yes adds it
# only with --hand-recorder. One already in the menu is asked about (--yes keeps it), since its
# entry points into the folder it was installed from, which goes two releases on; that question
# says yes by default only when it needs no password (hand tracking sets the capabilities, or this
# release's ft-camd has them), so pressing Enter never asks for a password you didn't pick. A clone
# builds it with hands/rec/install.sh (a few minutes), so it isn't offered here.
# rec_hands: 1 add it, 2 renew it. rec_drop=1: you said no to keeping it, so its entry goes.
recorder="the Hand Recorder (records your hands for Frametop's open hand dataset)"
rec_hands=0 rec_hands_skip= rec_drop=0
if [ "$FRAME_RELEASE" = 1 ]; then
  rec_hands_skip="$recorder: skipped. Add it later with: hands/rec/install.sh"
  rec_sudo=1 rec_default=n rec_needs=" Needs your password (sudo): hand tracking's camera broker gets file capabilities."
  if [ "$do_hands" = 1 ] || camd_has_caps; then
    rec_sudo=0 rec_default=y rec_needs=
  fi
  rec_yes_skip="$recorder: skipped: it needs your password (sudo), and --yes doesn't ask. Add it later with: hands/rec/install.sh"
  if [ "$hand_recorder" = 0 ]; then
    rec_hands_skip="$recorder: skipped (--no-hand-recorder). Add it later with: hands/rec/install.sh"
  elif [ "$assume_yes" = 1 ] && [ "$rec_sudo" = 1 ] && ! sudo_quiet; then
    rec_hands_skip=$rec_yes_skip
  elif on_frame '[ -e ~/.local/share/applications/frametop-handrec.desktop ]'; then
    if [ "$assume_yes" = 1 ] || [ "$hand_recorder" = 2 ] ||
       ask "Keep the Hand Recorder, updated to this version? It's in the app menu from an earlier install; no takes it out of the menu (your recordings stay).$rec_needs" $rec_default; then
      rec_hands=2
    else
      rec_drop=1 rec_hands_skip="$recorder: taken out of the app menu. Add it again with: hands/rec/install.sh"
    fi
  elif [ "$hand_recorder" = 2 ] || ask "Add the Hand Recorder to the app menu? It records your hands for Frametop's open hand dataset, which trains hand tracking; nothing leaves the headset until you press Upload. It doesn't need hand tracking.$rec_needs" n; then
    rec_hands=1
  fi
fi

do_gaze=0
if [ "$gaze" = 1 ] && ask "Install gaze mode? The pointer goes where you look; you turn it on and calibrate it in Frametop Settings, on the Eye tracking page." y; then
  do_gaze=1
fi

# Ours is gaze mode's default once it's installed (GAZE_TRACKER=auto). Without it, gaze mode
# uses SteamVR's eye tracker. Configs made before GAZE_TRACKER=auto say steam, which keeps
# SteamVR's: tracker_ours=1 changes that once ours is in.
do_tracker=0 tracker_ours=0
tracker_skip="skipped: gaze mode uses SteamVR's eye tracker. Install ours later with: gaze/tracker/install.sh"
if [ "$do_gaze" = 0 ]; then
  tracker_skip="skipped: gaze mode isn't installed. Install it later with: gaze/tracker/install.sh"
elif [ "$eye_tracker" = 0 ]; then
  tracker_skip="skipped. Install it later with: gaze/tracker/install.sh"
elif [ "$assume_yes" = 1 ] && ! sudo_quiet; then
  tracker_skip="skipped: it needs your password (sudo), and --yes doesn't ask. Install it later with: gaze/tracker/install.sh"
elif ask "Install our own eye tracker for gaze mode? It's more accurate than SteamVR's$([ "$FRAME_RELEASE" = 1 ] || echo ", and downloads about 165 MB (numpy, OpenCV)"). Needs your password (sudo): its frame grabber is a small system service." y; then
  do_tracker=1
  tracker=$(on_frame "sed -n 's/^GAZE_TRACKER=\([a-z]*\).*/\1/p' ~/.config/frametop.conf 2>/dev/null | tail -1") || tracker=
  if [ "$tracker" = steam ] &&
     ask "Your settings pick SteamVR's eye tracker (GAZE_TRACKER=steam, the old default). Use ours instead, once it's installed?" y; then
    tracker_ours=1
  fi
fi

# The Eye Recorder (gaze/rec), as the Hand Recorder: a release brings it built, so it's only the
# menu entry, which needs our eye tracker's frame grabber. An entry from the release before
# points into that release's folder: it's renewed without asking. A clone builds it with
# gaze/rec/install.sh (a few minutes), so it isn't offered here. rec_eyes: 1 add it, 2 renew it.
eye_rec="the Eye Recorder (records your eyes for Frametop's eye tracking dataset)"
rec_eyes=0 rec_eyes_skip=
if [ "$FRAME_RELEASE" = 1 ]; then
  rec_eyes_skip="$eye_rec: skipped. Add it later with: gaze/rec/install.sh"
  if [ "$eye_recorder" = 0 ]; then
    :
  elif on_frame '[ -e ~/.local/share/applications/frametop-eyerec.desktop ]'; then
    rec_eyes=2
  elif [ "$do_tracker" = 0 ] && ! eyegrab_enabled; then
    rec_eyes_skip="$eye_rec: skipped: it needs our eye tracker. Install both later with: gaze/tracker/install.sh, then gaze/rec/install.sh"
  elif ask "Add the Eye Recorder to the app menu? It records your eyes for Frametop's eye tracking dataset, which trains our eye tracker; nothing leaves the headset until you press Upload, and uploads are encrypted." y; then
    rec_eyes=1
  fi
fi

# Frametop Together (together/README.md): installed, it is off until its switch in Frametop
# Settings turns it on. An install that has it already keeps it, also with --yes.
do_together=0 together_skip="skipped. Install later with: together/run.sh install"
together_default=n
on_frame '[ -f ~/.config/systemd/user/frametop-together.service ]' && together_default=y
if [ "$together" = 0 ]; then
  together_skip="skipped (--no-together). Install later with: together/run.sh install"
elif [ "$together" = 2 ] || ask "Install Frametop Together? See each other, talk, and share screens with up to three other Steam Frames. It needs Tailscale on this headset, and stays off until you turn it on in Frametop Settings." $together_default; then
  do_together=1
fi

# FrameSpace's demo apps (scripts/framespace-demo.py): its newest release's demo pack, Blocks,
# Dicer and FishSlop AR in the shared space, each in the menu and FRunner. No password; uninstalling
# Frametop leaves it (its own uninstall.sh does that). An install that has a pack keeps it up to date.
do_fsdemo=0 fsdemo_skip="skipped. Install later with: scripts/framespace-demo.py install"
fsdemo_default=n
on_frame '[ -f "${XDG_DATA_HOME:-$HOME/.local/share}/framespace/menu-entries" ]' && fsdemo_default=y
if [ "$fsdemo" = 0 ]; then
  fsdemo_skip="skipped (--no-framespace-demo). Install later with: scripts/framespace-demo.py install"
elif [ "$fsdemo" = 2 ] || ask "Install FrameSpace's demo apps? Blocks, Dicer and FishSlop AR, apps in a 3D space shared with your screens, from FrameSpace's newest release (about 60 MB download). Experimental; open them from the menu or FRunner." $fsdemo_default; then
  do_fsdemo=1
fi

do_bt=0 bt_skip="skipped. Install later with: setup/bluetooth/install.sh install"
if [ "$bluetooth" = 2 ] && [ "$assume_yes" = 1 ] && ! sudo_quiet; then
  bt_skip="skipped: they need your password (sudo), and --yes doesn't ask. Install later with: setup/bluetooth/install.sh install"
elif [ "$bluetooth" = 2 ] || { [ "$bluetooth" = 1 ] && ask "Install the Bluetooth fixes? They let LE mice and keyboards like the Swiftpoint Z3 reconnect. Needs your password (sudo): they're system files and a system service." n; }; then
  do_bt=1
fi

# Camera recording (camrec/README.md): ft-camrec records the Arcturus camera module's two colour
# cameras at full size from SteamVR's own stream, so it's only offered on a headset that has the
# module. It needs sudo once per build of ft-camgrab, its grabber (file capabilities to borrow
# XRService's camera buffers, as hand tracking's camera broker has).
camera_later="camrec/install.sh"
[ "$FRAME_RELEASE" = 1 ] || camera_later="camrec/build.sh && camrec/install.sh"
do_camera=0 camera_skip="skipped. Install it later with: $camera_later"
if [ "$camera" = 0 ]; then
  camera_skip="skipped (--no-camera). Install it later with: $camera_later"
elif ! "$root/camrec/install.sh" module; then
  camera_skip="skipped: this headset has no Arcturus camera module. With one, install it with: $camera_later"
elif [ "$assume_yes" = 1 ] && camera_needs_sudo && ! sudo_quiet; then
  camera_skip="skipped: it needs your password (sudo), and --yes doesn't ask. Install it later with: $camera_later"
elif ask "Install camera recording? This headset has the Arcturus camera module: Start/Stop Camera Recording in the Frametop menu records both colour cameras at full size (2464x2464 each, 60 a second) to Videos/Frametop, without the camera app. It sets SteamVR's colour cameras to full size, so Room View shows them that way too. Needs your password (sudo): its grabber gets file capabilities." y; then
  do_camera=1
fi

do_restart=0
if ask "Restart SteamVR when the install finishes? It has to restart once, to load the 3D mouse driver; that closes everything open in VR, this terminal too if it's in a VR desktop." n; then
  do_restart=1
fi

# The picked parts that need sudo, then the password, once.
sudo_parts=()
if [ "$do_hands" = 1 ] && hands_need_sudo; then
  sudo_parts+=("hand tracking: file capabilities for its camera broker (setcap)")
fi
if [ "$do_npu" = 1 ]; then
  sudo_parts+=("NPU hand tracking: ft-npud, a system service (/etc/systemd/system, /home/.steamos/offload/var/lib/ft-npud)")
fi
if [ "$rec_hands" != 0 ] && [ "$do_hands" = 0 ] && ! camd_has_caps; then
  sudo_parts+=("the Hand Recorder: file capabilities for hand tracking's camera broker (setcap)")
fi
if [ "$do_tracker" = 1 ]; then
  sudo_parts+=("our eye tracker: its frame grabber, a system service (/etc/frametop, /etc/systemd/system)")
fi
if [ "$do_bt" = 1 ]; then
  sudo_parts+=("the Bluetooth fixes: system files and a system service (/etc/steamframe, /etc/systemd/system)")
fi
if [ "$do_camera" = 1 ] && camera_needs_sudo; then
  sudo_parts+=("camera recording: file capabilities for its grabber (setcap)")
fi
if [ "${#sudo_parts[@]}" -gt 0 ]; then
  if [ "$assume_yes" = 0 ]; then
    echo
    echo "These need your password (sudo):"
    printf '  - %s\n' "${sudo_parts[@]}"
  fi
  sudo_once
fi

step "1/15 distrobox (container tool, installed in your home folder)"
if on_frame 'test -x ~/.local/bin/distrobox'; then
  echo "already installed: $(on_frame '~/.local/bin/distrobox version | head -1')"
elif [ "$FRAME_RELEASE" = 1 ]; then
  # The release's image brings the distrobox it was tested with (pack/Containerfile).
  on_frame 'cd pack/build/distrobox && ./install --prefix ~/.local'
else
  on_frame 'set -e; . scripts/net.sh; mkdir -p ~/dev/src
# A tested release, so upstream changes cannot break new installs: 1.8.2.5, by its commit (the
# one pack/Containerfile fetches).
if [ ! -d ~/dev/src/distrobox ]; then
  d=~/dev/src/distrobox.part.$$
  git init -q $d
  net_retry git -C $d fetch -q --depth 1 https://github.com/89luca89/distrobox.git 40c3cd724faa434aeb0a23e28776665b92de68bd
  git -C $d checkout -q FETCH_HEAD
  mv $d ~/dev/src/distrobox
fi
cd ~/dev/src/distrobox && ./install --prefix ~/.local'
fi

if [ "$FRAME_RELEASE" = 1 ]; then
  step "2/15 Frametop's container (from this release's image)"
  "$root/pack/release-box.sh"
else
  step "2/15 build container (Fedora 44 'dev', about 1-2 GB the first time)"
  "$root/setup/dev-container.sh"
fi

step "3/15 input relay (keeps Bluetooth mice working in SteamVR, device roles, button maps)"
"$root/desktops.sh" relay install

step "4/15 3D mouse: SteamVR driver"
build "$root/pointer/driver/build.sh"
"$root/pointer/driver/install.sh" install

step "5/15 3D mouse: pointer helper service, and the dashboard patch that lets it move SteamVR's windows"
build "$root/pointer/helper/build.sh"
"$root/pointer/helper/run.sh" install
"$root/pointer/dashpatch/run.sh" install

step "6/15 power service (turns the displays off while the headset isn't used, even on a stand)"
build "$root/power/build.sh"
"$root/power/run.sh" install

step "7/15 multi-screen desktop (ft-screens), its keyboard (Full Keyboard), Frametop Settings, and the Tour"
build "$root/screens/build.sh"
build "$root/remote/build.sh"   # remote access: its programs' pointer
build "$root/layout/countdown/build.sh"  # visible three-second reset countdown
build "$root/stream/build.sh"  # ft-stream: remote displays (Frametop Settings > Remote displays)
# keyboard build: begin
if [ "$keyboard" = 1 ]; then
  build "$root/keyboard/build.sh"  # Frametop's keyboard: Full Keyboard's newest release, by TaiKeid (keyboard/FRAMETOP.md)
  build "$root/keyboard/glass/build.sh"  # the glass over it that lasers type on
fi
# keyboard build: end
"$root/desktops.sh" install >/dev/null
"$root/settings/install.sh"  # Frametop Settings (and the older settings apps' entries removed)
"$root/display-settings/install.sh"
"$root/tour/install.sh"
"$root/menu/install.sh"  # the Frametop menu: one entry for these in Launch a program
# keyboard install: begin
if [ "$keyboard" = 1 ]; then
  "$root/keyboard/run.sh" install
else
  kb_later="keyboard/run.sh install"
  [ "$FRAME_RELEASE" = 1 ] || kb_later="keyboard/build.sh && $kb_later"
  echo "Frametop's keyboard: skipped. A Full Keyboard of your own stays as it is. Install Frametop's later with: $kb_later"
  # One from an install before would stop yours whenever SteamVR starts. If it's the one running
  # now (it stopped yours), removing it stops it too, so yours starts again.
  if on_frame '[ -f ~/.config/systemd/user/frametop-keyboard.service ]'; then
    kb_was_on=0
    on_frame 'systemctl --user is-active --quiet frametop-keyboard.service' && kb_was_on=1
    "$root/keyboard/run.sh" uninstall >/dev/null
    echo "Frametop's keyboard service from an install before: removed"
    if [ "$kb_was_on" = 1 ] && on_frame 'systemctl --user is-enabled --quiet framekeyboard-autostart.service && systemctl --user is-active --quiet steamvr.service && systemctl --user start framekeyboard-autostart.service' 2>/dev/null; then
      echo "your Full Keyboard (framekeyboard-autostart.service): started again"
    fi
  fi
fi
# keyboard install: end
on_frame "sed -i 's/^POINTER=0/POINTER=1/' ~/.config/frametop.conf; grep -q '^POINTER=' ~/.config/frametop.conf || echo 'POINTER=1' >> ~/.config/frametop.conf"
echo "the launcher's Desktop entry now opens the multi-screen desktop; 3D mouse on (POINTER=1 in ~/.config/frametop.conf)"
"$root/scripts/conf-migrate.sh"

step "8/15 voice dictation (optional: speak, and it's typed where you type; nothing leaves the headset)"
voice_units="frametop-voice.service frametop-voice-whisper.service"
if [ "$do_voice" = 1 ]; then
  build "$root/voice/build.sh"
  if ! "$root/voice/run.sh" install; then
    echo "voice dictation: not installed (above). Try again later with: voice/run.sh install"
    drop_other_folder "voice dictation" "voice/run.sh install" $voice_units
  fi
else
  echo "$voice_skip"
  drop_other_folder "voice dictation" "voice/run.sh install" $voice_units
fi

# Installed, hand tracking runs with the Frametop desktop (HANDS_MODE=frametop), unless the
# settings already pick always.
step "9/15 hand tracking (optional, experimental: your hands work the screens; it uses a lot of the headset's CPU)"
hand_units="frametop-camd.service frametop-hands.service frametop-handview.service frametop-quickaccess.service"
hands_done=0
if [ "$do_hands" = 1 ]; then
  if "$root/hands/run.sh" install; then
    hands_done=1
    mode=$(on_frame "sed -n 's/^HANDS_MODE=\([a-z]*\).*/\1/p' ~/.config/frametop.conf | tail -1") || mode=
    if [ "$mode" = always ]; then
      echo "hand tracking runs whenever SteamVR does (HANDS_MODE=always, kept from your settings)"
    else
      if on_frame "python3 $(printf %q "$FRAME_REPO/hands/handsmode.py") set frametop" >/dev/null; then
        echo "hand tracking runs while the Frametop desktop does (HANDS_MODE=frametop)"
      else
        echo "hand tracking is installed, but HANDS_MODE didn't change: choose With Frametop on the Hands page"
      fi
    fi
  else
    echo "hand tracking: not installed (above). Try again later with: hands/run.sh install"
  fi
else
  echo "$hands_skip"
fi
# NPU hand tracking, once hand tracking is in (ft-hands finds ft-npud by itself)
if [ "$do_npu" = 1 ] && [ "$hands_done" = 1 ]; then
  npu_rc=0
  # The engine in use keeps its model on the NPU: the Quest model's backbone with HANDS_ENGINE=quest
  # (npu/engine.sh), where a plain install would put Frametop's back and the backbone on the CPU.
  npu_engine=()
  mapfile -t npu_engine < <(on_frame "/usr/bin/bash $(printf %q "$FRAME_REPO/npu/engine.sh")") || true
  "$root/npu/install.sh" install "${npu_engine[@]}" || npu_rc=$?
  if [ "$npu_rc" = 4 ]; then
    # a backbone the int8 server has no tuning for (the FP16 one that served it is gone): Frametop's model on the
    # NPU, rather than an older ft-npud left serving it
    echo "NPU hand tracking: ft-npud can't take the Quest model's backbone (above): installing it with Frametop's model instead, and the backbone runs on the CPU"
    npu_engine=() npu_rc=0
    "$root/npu/install.sh" install || npu_rc=$?
  fi
  if [ "$npu_rc" = 0 ] && [ "${npu_engine[0]:-}" = --quest ]; then
    echo "NPU hand tracking: on, with the Quest model's backbone (HANDS_ENGINE=quest; ft-npud)"
  elif [ "$npu_rc" = 0 ]; then
    echo "NPU hand tracking: on (ft-npud; Frametop Settings' Hands page says when hand tracking uses it)"
  elif [ "$npu_rc" = 3 ]; then
    echo "NPU hand tracking: installed, but ft-npud hasn't started yet; it keeps trying, and hand tracking uses the CPU until it does (journalctl -u ft-npud)"
  else
    echo "NPU hand tracking: not installed (above), so hand tracking uses the CPU. Try again later with: npu/install.sh"
  fi
elif [ "$do_npu" = 1 ]; then
  echo "NPU hand tracking: skipped: hand tracking didn't install. Install both later with: hands/run.sh install, then npu/install.sh"
else
  echo "NPU hand tracking: $npu_skip"
fi
if [ "$hands_done" = 0 ]; then
  drop_other_folder "hand tracking" "hands/run.sh install" $hand_units
  # its ft-handsctl link too, as hands/run.sh uninstall does
  on_frame "l=~/.local/bin/ft-handsctl; [ -e ~/.config/systemd/user/frametop-hands.service ] || [ ! -L \$l ] ||
case \$(readlink \$l) in $(printf %q "$FRAME_REPO")/*) ;; *) rm -f \$l ;; esac" || true
fi
if [ "$rec_hands" = 2 ]; then
  "$root/hands/rec/install.sh" install >/dev/null && echo "$recorder: updated" ||
    echo "$recorder: couldn't update it (above). Try again with: hands/rec/install.sh"
elif [ "$rec_hands" = 1 ]; then
  "$root/hands/rec/install.sh" install ||
    echo "$recorder: not installed (above). Try again later with: hands/rec/install.sh"
elif [ -n "$rec_hands_skip" ]; then
  echo "$rec_hands_skip"
  # A menu entry from another Frametop folder (the release before) would go on running that
  # folder's recorder, and fail once that folder goes. One you said no to goes wherever it points
  # (only the entry: ft-camd's capabilities stay until uninstall.sh, as taking them needs sudo).
  on_frame "f=~/.local/share/applications/frametop-handrec.desktop
[ -f \$f ] || exit 0
[ $rec_drop = 1 ] && { rm -f \$f; exit 0; }
! grep -qF -- $(printf %q "$FRAME_REPO/") \$f || exit 0
rm -f \$f; echo 'the Hand Recorder from another Frametop folder: its menu entry is removed'" || true
fi

step "10/15 gaze mode (optional, experimental: the pointer goes where you look)"
if [ "$do_gaze" = 1 ]; then
  "$root/gaze/run.sh" install
else
  echo "skipped. Install later with: gaze/run.sh install"
fi

step "11/15 our own eye tracker for gaze mode (recommended: more accurate than SteamVR's)"
if [ "$do_tracker" = 1 ]; then
  if "$root/gaze/tracker/install.sh" install; then
    if [ "$tracker_ours" = 1 ]; then
      on_frame "sed -i 's~^GAZE_TRACKER=steam\b.*~GAZE_TRACKER=auto          # gaze service: auto = our own eye tracker when installed, else SteamVR | own | steam~' ~/.config/frametop.conf"
    fi
    tracker=$(on_frame "sed -n 's/^GAZE_TRACKER=\([a-z]*\).*/\1/p' ~/.config/frametop.conf | tail -1")
    if [ "$tracker" = steam ]; then
      echo "installed; your settings keep SteamVR's eye tracker (pick Own tracker on the Eye tracking page to use ours)"
    else
      echo "gaze mode uses our eye tracker: calibrate it once, with Calibrate on the Eye tracking page"
    fi
  else
    echo "our eye tracker didn't install, so gaze mode uses SteamVR's. Try again with: gaze/tracker/install.sh"
  fi
else
  echo "$tracker_skip"
fi
if [ "$rec_eyes" = 2 ]; then
  "$root/gaze/rec/install.sh" install >/dev/null && echo "$eye_rec: updated" ||
    echo "$eye_rec: couldn't update it (above). Try again with: gaze/rec/install.sh"
elif [ "$rec_eyes" = 1 ] && ! eyegrab_enabled; then
  echo "$eye_rec: skipped: it needs our eye tracker, which isn't installed. Install both later with: gaze/tracker/install.sh, then gaze/rec/install.sh"
elif [ "$rec_eyes" = 1 ]; then
  "$root/gaze/rec/install.sh" install ||
    echo "$eye_rec: not installed (above). Try again later with: gaze/rec/install.sh"
elif [ -n "$rec_eyes_skip" ]; then
  echo "$rec_eyes_skip"
fi

step "12/15 Frametop Together (optional, experimental: a room shared with other Steam Frames on your tailnet)"
together_units="frametop-together.service frametop-room-people.service frametop-room-panels.service frametop-room-voice.service frametop-room-away.service frametop-room-input.service frametop-room-points.service frametop-room-move.service frametop-room-gaze.service"
if [ "$do_together" = 1 ]; then
  if ! "$root/together/run.sh" install; then
    echo "Frametop Together: not installed (above). Try again later with: together/run.sh install"
    drop_other_folder "Frametop Together" "together/run.sh install" $together_units
  fi
else
  echo "$together_skip"
  drop_other_folder "Frametop Together" "together/run.sh install" $together_units
fi

step "13/15 Bluetooth fixes (optional; they let LE mice and keyboards like the Swiftpoint Z3 reconnect)"
if [ "$do_bt" = 1 ]; then
  "$root/setup/bluetooth/install.sh" install ||
    echo "Bluetooth fixes: not installed (above). Try again later with: setup/bluetooth/install.sh install"
else
  echo "$bt_skip"
fi

step "14/15 camera recording (optional, with the Arcturus camera module: both colour cameras at full size, without its app)"
if [ "$do_camera" = 1 ]; then
  build "$root/camrec/build.sh"
  "$root/camrec/install.sh" install ||
    echo "camera recording: not installed (above). Try again later with: camrec/install.sh"
else
  echo "$camera_skip"
  # A menu entry from another Frametop folder (the release before, or a clone) would go on
  # running that folder's recorder, and fail once that folder goes.
  on_frame "f=~/.local/share/applications/frametop-camrec.desktop
[ -f \$f ] && ! grep -qF -- $(printf %q "$FRAME_REPO/") \$f || exit 0
rm -f \$f; echo 'camera recording from another Frametop folder: its menu entry is removed'" || true
fi

step "15/15 FrameSpace demo apps (optional, experimental: Blocks, Dicer and FishSlop AR in a space shared with your screens)"
if [ "$do_fsdemo" = 1 ]; then
  if [ "$FRAME_LOCAL" = 1 ]; then "$root/scripts/framespace-demo.py" install
  else on_frame 'python3 -I scripts/framespace-demo.py install'; fi ||
    echo "FrameSpace demo apps: not installed (above). Try again later with: scripts/framespace-demo.py install"
else
  echo "$fsdemo_skip"
fi

# A release's install.sh is also how you go back to it (pack/README.md), so it makes its own
# folder "current": fast-install, get.sh and the next install-release.sh go by that link.
# install-release.sh sets it too, after this.
if [ "$FRAME_RELEASE" = 1 ] && [ "$FRAME_LOCAL" = 1 ]; then
  version=$(sed -n 's/^VERSION=//p' "$root/.frametop-release")
  here=$(cd "$root" && pwd -P)
  if [ -n "$version" ] && [ "${here##*/}" = "$version" ]; then
    ln -sfn "$version" "${here%/*}/current"
    echo "Frametop $version is the current release (${here%/*}/current)"
  fi
fi

step "Done"
cat <<'EOF'
SteamVR has to restart once, to load the 3D mouse driver and to start the input relay
before it. Restarting SteamVR closes everything open in VR, including this terminal if
it's in a VR desktop. Rebooting the headset works too.

Recommended: in Frametop Settings > Power, choose when the displays turn off
while the headset isn't used (for a stand or mount that covers its proximity sensor), and
turn on Stay awake while plugged in, so Steam doesn't put the headset to sleep while it
charges. The displays still turn off when you take the headset off.

If an install or update is ever interrupted, run the same command again: it finishes it.
EOF
if [ "$do_restart" = 1 ]; then
  echo "Restarting SteamVR, as you picked at the start."
  # sudo forgets the password first: the restart can close this terminal.
  end_sudo
  on_frame 'systemctl --user restart steamvr.service'
fi
