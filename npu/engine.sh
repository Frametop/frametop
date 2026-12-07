#!/usr/bin/env bash
# What follows "npu/install.sh install" to keep ft-npud serving the model of the hand tracking
# engine in use: "--quest" and the Quest model's folder, one a line, when HANDS_ENGINE=quest in
# ~/.config/frametop.conf and that folder has hands/quest/convert.py's quest_backbone.npz; else
# nothing (Frametop's landmark model). A plain install puts the landmark model back, so install.sh,
# updating ft-npud, would otherwise move a Quest user's backbone to the CPU. Runs on the Frame
# (on_frame): the folder is the Frame user's. When the Quest engine is set but its backbone can't
# be found, it says why on stderr. FRAMETOP_CONF names another config, for tests.
set -u
conf=${FRAMETOP_CONF:-$HOME/.config/frametop.conf}

# KEY's last value in the config, without a comment, spaces or quotes round it
value() {
  sed -n "s/^$1=\([^#]*\).*/\1/p" "$conf" 2>/dev/null | tail -1 |
    sed -e 's/[[:space:]]*$//' -e "s/^[\"']//" -e "s/[\"']\$//"
}

[ "$(value HANDS_ENGINE)" = quest ] || exit 0
dir=$(value HANDS_QUEST)
dir=${dir:-'~/.local/share/frametop-research/quest3'}   # input-settings/quest_engine.py's DEFAULT_FOLDER
case $dir in '~') dir=$HOME ;; '~/'*) dir=$HOME/${dir#\~/} ;; esac
keep="ft-npud serves Frametop's model, and the Quest model's backbone runs on the CPU"
if [[ $dir != /* ]]; then
  echo "HANDS_ENGINE=quest, but HANDS_QUEST ($dir) isn't a full path: $keep" >&2
elif [ ! -f "$dir/quest_backbone.npz" ]; then
  echo "HANDS_ENGINE=quest, but $dir has no quest_backbone.npz (pick the Quest model again on Frametop Settings' Hands page): $keep" >&2
else
  printf '%s\n' --quest "$dir"
fi
