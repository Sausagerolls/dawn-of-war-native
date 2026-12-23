#!/bin/sh
# Reads the Steam library that a game folder lies in, and prints the numbers of the Dawn of War games that Steam has fully installed
# there for an owner. Prints nothing for a folder outside a Steam library. usage: scripts/owned.sh <game folder>
set -eu
[ $# -eq 1 ] || { sed -n '2,3p' "$0"; exit 2; }
apps="$(dirname "$1")/.."
for id in 4570 9310 4580 9450; do
  f="$apps/appmanifest_$id.acf"; [ -f "$f" ] || continue
  field() { tr -d '\r' < "$f" | sed -n "s/^[[:space:]]*\"$1\"[[:space:]]*\"\(.*\)\"[[:space:]]*$/\1/p" | head -1; }
  [ "$(field appid)" = "$id" ] && [ "$(field StateFlags)" = 4 ] || continue
  case "$(field LastOwner)" in ''|0|*[!0-9]*) continue ;; esac
  [ -d "$apps/common/$(field installdir)" ] || continue
  echo "$id"
done
