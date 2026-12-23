#!/bin/sh
# Compiles translated code. usage: DOW_TITLE=... scripts/compile.sh mac|ios|sim <work folder>   (sim: the iPhone and iPad simulator, for testing)
set -eu
[ $# -eq 2 ] || { sed -n '2p' "$0"; exit 2; }
root=$(cd "$(dirname "$0")/.." && pwd); . "$root/scripts/title.sh"; cd "$2/$SET"; export RT="$root/recomp/runtime" OUT="$1"
case $1 in mac) export TARGET="" ;; ios) export TARGET="-target arm64-apple-ios17.0 -isysroot $(xcrun --sdk iphoneos --show-sdk-path)" ;; sim) export TARGET="-target arm64-apple-ios17.0-simulator -isysroot $(xcrun --sdk iphonesimulator --show-sdk-path)" ;; *) echo "mac, ios or sim" >&2; exit 2 ;; esac
for d in gen/*/; do mkdir -p "$OUT/$d"; done
# Each part depends on its source and x86.h. The machine combiner pass is switched off: it takes many minutes on very long blocks.
find gen -name '*.c' ! -name '._*' | sort | xargs -P "${JOBS:-5}" -I{} sh -c '
  o=$OUT/${1%.c}.o
  [ "$o" -nt "$1" ] && [ "$o" -nt "$RT/x86.h" ] || { clang $TARGET -O$(grep -q "pmulhw(" "$1" && echo 2 || echo 1) -w -mllvm -aarch64-enable-mcr=false -I"$RT" -I"$(dirname "$1")" -c "$1" -o "$o.tmp" && mv "$o.tmp" "$o" && echo "compiled $1"; }' _ {}
echo "Compiled $NAME for $1"
