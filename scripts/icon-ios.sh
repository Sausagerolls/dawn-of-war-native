#!/bin/sh
# Adds an app icon to an iOS app. usage: scripts/icon-ios.sh <1024 x 1024 png> <app>
set -eu
tmp=$(mktemp -d); set_=$tmp/Icons.xcassets/AppIcon.appiconset; mkdir -p "$set_"
sips -s format jpeg -s formatOptions 100 "$1" --out "$tmp/i.jpg" >/dev/null; sips -s format png "$tmp/i.jpg" --out "$set_/icon.png" >/dev/null   # an app icon may not have transparency
echo '{"info":{"author":"xcode","version":1}}' > "$tmp/Icons.xcassets/Contents.json"
echo '{"images":[{"filename":"icon.png","idiom":"universal","platform":"ios","size":"1024x1024"}],"info":{"author":"xcode","version":1}}' > "$set_/Contents.json"
xcrun actool "$tmp/Icons.xcassets" --compile "$2" --platform iphoneos --minimum-deployment-target 17.0 --app-icon AppIcon --target-device iphone --target-device ipad --output-partial-info-plist "$tmp/part.plist" >"$tmp/log" 2>&1 || { cat "$tmp/log" >&2; exit 1; }
/usr/libexec/PlistBuddy -c "Merge '$tmp/part.plist'" "$2/Info.plist"; rm -rf "$tmp"
