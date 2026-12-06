#!/usr/bin/env bash
# npu/quest/tree.sh TREE MODEL_DIR: makes TREE-quest, ft-npud's tree (npu/build.sh's build/tree) serving the Quest
# hand model's image backbone in place of the H-net. npu/install.sh install --quest runs it, as the user, before
# root.sh installs the result like any other tree.
# MODEL_DIR holds quest_backbone.npz, which hands/quest/convert.py writes from the wearer's own Quest's model:
# nothing of Meta's ships with Frametop, so this copies it in from there (0600; root.sh keeps it root's alone).
# The unit then runs quest/quest_serve.py on it; everything else in the tree is the same.
set -euo pipefail
fail() { echo "ft-npud: $*" >&2; exit 1; }
[ $# = 2 ] || { echo "usage: tree.sh TREE MODEL_DIR" >&2; exit 2; }
src=${1%/} model=$2
dst=$src-quest
npz=$model/quest_backbone.npz
[ -f "$npz" ] || fail "no $npz: hands/quest/convert.py writes it from your Quest's model files"
[ -f "$src/quest/quest_serve.py" ] && [ -f "$src/ft-npud.service" ] || fail "$src is not a tree with the Quest server (npu/build.sh)"
rm -rf "$dst.new"
cp -a "$src" "$dst.new"
install -m 0600 "$npz" "$dst.new/graphs/quest_backbone.npz"
unit=$dst.new/ft-npud.service
sed -i -e 's#/var/lib/ft-npud/app/npud/hnet_serve.py#/var/lib/ft-npud/quest/quest_serve.py#' \
    -e 's#--graph /var/lib/ft-npud/graphs/landmarks.npz#--graph /var/lib/ft-npud/graphs/quest_backbone.npz#' "$unit"
# exactly the one ExecStart, now the Quest server's on the Quest graph
[ "$(grep -c '^ExecStart=.*/var/lib/ft-npud/quest/quest_serve.py' "$unit")" = 1 ] &&
    [ "$(grep -c -- '--graph /var/lib/ft-npud/graphs/quest_backbone.npz' "$unit")" = 1 ] &&
    ! grep -q 'hnet_serve.py\|--graph /var/lib/ft-npud/graphs/landmarks.npz' "$unit" ||
    fail "the unit's ExecStart isn't the one this expects: $unit"
rm -rf "$dst"
mv "$dst.new" "$dst"
echo "$dst: ft-npud serving the Quest backbone from $npz"
