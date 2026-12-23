#!/bin/sh
# Builds the runtime and links it with code compiled by scripts/compile.sh. usage: DOW_TITLE=... DOW_GAME=<your game folder> scripts/link-mac.sh <work folder>
set -eu
[ $# -eq 1 ] || { sed -n '2p' "$0"; exit 2; }
root=$(cd "$(dirname "$0")/.." && pwd); . "$root/scripts/title.sh"; work=$(cd "$1" && pwd); rt="$work/runtime-mac"; mkdir -p "$rt"; cd "$root/recomp"
stale() { [ ! "$1" -nt "$2" ] || [ -n "$(find runtime gfx cloud -name '*.h' -newer "$1")" ]; }
pids=
for f in runtime/*.c runtime/*.m gfx/*.c; do o="$rt/$(basename "${f%.*}").o"; if stale "$o" "$f"; then clang -O1 -g -w -fobjc-arc -Iruntime -Igfx -c "$f" -o "$o" & pids="$pids $!"; fi; done
for f in cloud/*.cpp cloud/*.mm; do o="$rt/$(basename "${f%.*}").o"; if stale "$o" "$f"; then clang -std=c++20 -O1 -g -w -fobjc-arc -Icloud -c "$f" -o "$o" & pids="$pids $!"; fi; done
for p in $pids; do wait "$p"; done
[ -z "${COMPILE_ONLY:-}" ] || exit 0
list="$work/$SET/mac/$MODULE.txt"; : > "$list"
# Every library of the set, but only the program asked for.
for d in "$work/$SET"/mac/gen/*/; do case $d in *_exe/) [ "$(basename "$d")" = "$MODULE" ] || continue ;; esac; for o in "$d"*.o; do echo "$o" >> "$list"; done; done
owned="$work/$SET/owned_$MODULE.c"; ids=; [ -z "${DOW_GAME:-}" ] || ids=$("$root/scripts/owned.sh" "$DOW_GAME"); echo "const unsigned owned_apps[]={$(for i in $ids; do printf '%s,' "$i"; done)0};" > "$owned"
clang -O1 "$owned" -Wl,-filelist,"$list" "$work/$SET/mac/gen/modules_$MODULE.o" "$rt"/*.o -lc++ -framework Cocoa -framework Metal -framework QuartzCore -framework AudioToolbox -framework CoreText -framework CoreGraphics -Wl,-stack_size,0x10000000 -o "$work/$SET/$MODULE-native"
echo "Built $work/$SET/$MODULE-native"
