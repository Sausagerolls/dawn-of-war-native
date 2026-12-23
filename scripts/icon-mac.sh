#!/bin/sh
# Makes a Mac icon file with the usual margin and round corners. usage: scripts/icon-mac.sh <1024 x 1024 png> <out.icns>
set -eu
tmp=$(mktemp -d); mkdir "$tmp/i.iconset"
cat > "$tmp/round.js" <<'J'
ObjC.import('AppKit'); function run(a) { const s = 1024, i = $.NSImage.alloc.initWithContentsOfFile(a[0]), r = $.NSBitmapImageRep.alloc.initWithBitmapDataPlanesPixelsWidePixelsHighBitsPerSampleSamplesPerPixelHasAlphaIsPlanarColorSpaceNameBytesPerRowBitsPerPixel(null, s, s, 8, 4, true, false, $.NSDeviceRGBColorSpace, 0, 0)
  $.NSGraphicsContext.saveGraphicsState; $.NSGraphicsContext.setCurrentContext($.NSGraphicsContext.graphicsContextWithBitmapImageRep(r)); const b = $.NSMakeRect(100, 100, 824, 824); $.NSBezierPath.bezierPathWithRoundedRectXRadiusYRadius(b, 185, 185).addClip; i.drawInRect(b); $.NSGraphicsContext.restoreGraphicsState
  r.representationUsingTypeProperties($.NSBitmapImageFileTypePNG, $({})).writeToFileAtomically(a[1], true) }
J
osascript -l JavaScript "$tmp/round.js" "$1" "$tmp/r.png" >/dev/null
for n in 16 32 128 256 512; do sips -z $n $n "$tmp/r.png" --out "$tmp/i.iconset/icon_${n}x$n.png" >/dev/null; m=$((n * 2)); sips -z $m $m "$tmp/r.png" --out "$tmp/i.iconset/icon_${n}x$n@2x.png" >/dev/null; done
iconutil -c icns "$tmp/i.iconset" -o "$2"; rm -rf "$tmp"
