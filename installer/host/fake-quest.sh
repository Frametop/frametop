#!/usr/bin/env bash
# A test run's Quest 3 hand model (frametop-installer --dry-run): prints what hands/quest/extract.sh [--export PATH] prints,
# slowly, asks askpass once if it has one, and touches no Quest and no file.
# FAKE_RC: the exit status to end with (default 0); with it, the last line is an error.
set -u
say() { printf 'quest: {"%s": "%s", "say": "%s"}\n' "$1" "$2" "$3"; sleep "${FAKE_SLEEP:-1}"; }
askpass() {
  if [ -n "${SUDO_ASKPASS:-}" ]; then
    if "$SUDO_ASKPASS" >/dev/null; then echo "askpass answered (test run: the password isn't used)"
    else echo "askpass got no password"; fi
  fi
}
if [ "${1:-}" = --export ]; then   # (as extract.sh --export PATH: no Quest, no USB)
  say step read "Reading the Quest 3 firmware"
  echo "(test run: not reading ${2:-})"
else
  say step access "Letting Frametop reach the Quest 3 over USB"
  askpass
  say step usb "Waiting for the Quest 3"
  say wait none "Plug the Quest 3 into the Frame with a USB-C cable, and turn it on."
  say wait unauthorized 'Put the Quest 3 on and choose Allow in \"Allow USB debugging?\". Then take it off again.'
  say step pull "Copying the hand model off the Quest 3"
fi
say step fetch "Downloading UmeFrame's decoders"
say step build "Building the model files"
say step split "Splitting the model for the NPU"
say step install "Putting the model in place"
rc=${FAKE_RC:-0}
if [ "$rc" != 0 ]; then
  echo 'quest: {"error": "test run: it stopped here"}'
  exit "$rc"
fi
echo 'quest: {"done": "~/.local/share/frametop-research/quest3", "quest": "Quest 3", "build": "test"}'
say step engine "Turning on the Quest engine"
[ "${1:-}" = --export ] && askpass   # (ft-npud's sudo)
say step check "Checking that hand tracking loads it"
echo "Quest hand model: (test run)"
