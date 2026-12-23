#!/bin/sh
# Builds "Dawn of War Launcher.app", which carries this project's source and no game files. usage: scripts/build-launcher.sh <output folder>
set -eu
[ $# -eq 1 ] || { sed -n '2p' "$0"; exit 2; }
root=$(cd "$(dirname "$0")/.." && pwd); mkdir -p "$1"; out=$(cd "$1" && pwd); tmp=$(mktemp -d); app="$tmp/Dawn of War Launcher.app"; res="$app/Contents/Resources"; build="${LAUNCHER_BUILD:-$tmp/build}"
swift build --package-path "$root/launcher" --scratch-path "$build" -c release
mkdir -p "$app/Contents/MacOS" "$res/source"; cp "$build/release/DawnOfWarLauncher" "$app/Contents/MacOS/"
(cd "$root" && COPYFILE_DISABLE=1 tar -cf - --exclude target --exclude '._*' --exclude .DS_Store recomp scripts assets README.md $(ls LICENSE* 2>/dev/null)) | tar -xf - -C "$res/source"
"$root/scripts/icon-mac.sh" "$root/assets/icons/launcher.png" "$res/AppIcon.icns"
cat > "$app/Contents/Info.plist" <<'P'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleName</key><string>Dawn of War Launcher</string><key>CFBundleDisplayName</key><string>Dawn of War Launcher</string><key>CFBundleIdentifier</key><string>io.github.sausagerolls.dawnofwar.launcher</string><key>CFBundleExecutable</key><string>DawnOfWarLauncher</string><key>CFBundleIconFile</key><string>AppIcon</string>
<key>CFBundlePackageType</key><string>APPL</string><key>CFBundleVersion</key><string>0.1</string><key>CFBundleShortVersionString</key><string>0.1</string><key>LSMinimumSystemVersion</key><string>14.0</string><key>NSHighResolutionCapable</key><true/>
<key>NSRemovableVolumesUsageDescription</key><string>To read your game files from this drive.</string><key>NSDesktopFolderUsageDescription</key><string>To read your game files from this folder.</string><key>NSDocumentsFolderUsageDescription</key><string>To read your game files from this folder.</string><key>NSDownloadsFolderUsageDescription</key><string>To read your game files from this folder.</string>
</dict></plist>
P
xattr -cr "$app"; codesign --force --deep --sign - "$app"; rm -rf "$out/Dawn of War Launcher.app"; ditto "$app" "$out/Dawn of War Launcher.app"; rm -rf "$tmp"; echo "Built $out/Dawn of War Launcher.app"
