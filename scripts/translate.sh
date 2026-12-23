#!/bin/sh
# Translates your own copy of a game to C. Unchanged parts are left alone, so repeating it is cheap.
# usage: DOW_TITLE=dow|winter|crusade|soulstorm scripts/translate.sh <your game folder> <work folder outside the repository>
set -eu
[ $# -eq 2 ] || { sed -n '3p' "$0"; exit 2; }
root=$(cd "$(dirname "$0")/.." && pwd); . "$root/scripts/title.sh"; game=$1; mkdir -p "$2"; work=$(cd "$2" && pwd)
case "$work/" in "$root/"*) echo "Choose a work folder outside the repository: it will hold code derived from your game." >&2; exit 2;; esac
export CARGO_TARGET_DIR="$work/cargo-target"
(cd "$root/recomp" && cargo build --release --quiet)
# shellcheck disable=SC2086
"$CARGO_TARGET_DIR/release/recomp" "$game" "$work/$SET" $PROGRAMS
