#!/bin/sh
# Links and signs the iPhone and iPad app from parts compiled by scripts/compile.sh ios.
# usage: BUNDLE_ID=... IDENTITY=... PROFILE=... scripts/link-ios.sh <work folder>
#   CLOUD (optional)  an iCloud container the profile allows, for syncing saved games
#   BUNDLE_ID  an app identifier the profile allows    IDENTITY  your signing certificate    PROFILE  your .mobileprovision file
#   DOW_GAME   your game folder, to look it up in its Steam library
#   DOW_SKIP_INTRO=1 (optional)  go straight to the menu
#   DOW_TITLE (optional)  dow, winter, crusade or soulstorm
set -eu
[ $# -eq 1 ] || { sed -n '2,8p' "$0"; exit 2; }
root=$(cd "$(dirname "$0")/.." && pwd); work=$(cd "$1" && pwd); out=$work/runtime-ios; sdk=$(xcrun --sdk iphoneos --show-sdk-path); . "$root/scripts/title.sh"; cd "$root/recomp"; mkdir -p "$out"
cc="clang -target arm64-apple-ios17.0 -isysroot $sdk"
for f in runtime/*.c runtime/device.m runtime/font_apple.m gfx/*.c ios/*.m; do
  def=; [ "$f" = runtime/main.c ] && def=-Dmain=dow_main
  o="$out/rt_$(basename "${f%.*}").o"; [ "$o" -nt "$f" ] && [ -z "$(find runtime gfx -name '*.h' -newer "$o")" ] || $cc $def -O1 -g -w -fobjc-arc -Iruntime -Igfx -c "$f" -o "$o"
done
for f in cloud/*.cpp cloud/*.mm; do
  o="$out/rt_$(basename "${f%.*}").o"; [ "$o" -nt "$f" ] && [ -z "$(find cloud -name '*.h' -newer "$o")" ] || $cc -std=c++20 -O1 -g -w -fobjc-arc -Icloud -c "$f" -o "$o"
done
[ -n "${COMPILE_ONLY:-}" ] && exit 0
list="$work/$SET/ios/$MODULE.txt"; : > "$list"
for d in "$work/$SET"/ios/gen/*/; do case $d in *_exe/) [ "$(basename "$d")" = "$MODULE" ] || continue ;; esac; for o in "$d"*.o; do echo "$o" >> "$list"; done; done
stage=$(mktemp -d); app="$stage/$NAME.app"; mkdir -p "$app"      # signing needs a disk that keeps extended attributes out of the way
owned="$work/$SET/owned_$MODULE.c"; ids=; [ -z "${DOW_GAME:-}" ] || ids=$("$root/scripts/owned.sh" "$DOW_GAME"); echo "const unsigned owned_apps[]={$(for i in $ids; do printf '%s,' "$i"; done)0};" > "$owned"
$cc "$owned" -Wl,-filelist,"$list" "$work/$SET/ios/gen/modules_$MODULE.o" "$out"/rt_*.o -lc++ -framework UIKit -framework Metal -framework QuartzCore -framework AudioToolbox -framework AVFAudio -framework Foundation -framework CoreText -framework CoreGraphics -o "$app/DOW"
sed -e "s/BUNDLE_ID/$BUNDLE_ID/" -e "s/GAMENAME/$NAME/g" -e "s|PROGRAM|$PROGRAM|" ios/Info.plist > "$app/Info.plist"; cp "$PROFILE" "$app/embedded.mobileprovision"
[ "${DOW_SKIP_INTRO:-0}" = 0 ] || plutil -insert DOWSkipIntro -bool YES "$app/Info.plist"
"$root/scripts/icon-ios.sh" "$root/assets/icons/$ICON.png" "$app"
security cms -D -i "$PROFILE" > "$stage/p.plist" 2>/dev/null; plutil -extract Entitlements xml1 -o "$stage/e.plist" "$stage/p.plist"; team=$(plutil -extract TeamIdentifier.0 raw "$stage/p.plist")
plutil -replace application-identifier -string "$team.$BUNDLE_ID" "$stage/e.plist"; plutil -remove keychain-access-groups "$stage/e.plist" 2>/dev/null || true
for k in icloud-container-identifiers icloud-services ubiquity-container-identifiers icloud-container-environment icloud-container-development-container-identifiers ubiquity-kvstore-identifier; do
  /usr/libexec/PlistBuddy -c "Delete :com.apple.developer.$k" "$stage/e.plist" 2>/dev/null || true
done
if [ -n "${CLOUD:-}" ]; then
  /usr/libexec/PlistBuddy -c "Add :com.apple.developer.icloud-container-identifiers array" -c "Add :com.apple.developer.icloud-container-identifiers:0 string $CLOUD" -c "Add :com.apple.developer.ubiquity-container-identifiers array" -c "Add :com.apple.developer.ubiquity-container-identifiers:0 string $CLOUD" \
    -c "Add :com.apple.developer.icloud-services array" -c "Add :com.apple.developer.icloud-services:0 string CloudDocuments" "$stage/e.plist"
  /usr/libexec/PlistBuddy -c "Add :DOWCloudContainer string $CLOUD" -c "Add :NSUbiquitousContainers dict" -c "Add :NSUbiquitousContainers:$CLOUD dict" -c "Add :NSUbiquitousContainers:$CLOUD:NSUbiquitousContainerIsDocumentScopePublic bool true" \
    -c "Add :NSUbiquitousContainers:$CLOUD:NSUbiquitousContainerName string Dawn of War Saves" -c "Add :NSUbiquitousContainers:$CLOUD:NSUbiquitousContainerSupportedFolderLevels string Any" "$app/Info.plist"
fi
xattr -cr "$app"; codesign -f -s "$IDENTITY" --entitlements "$stage/e.plist" --generate-entitlement-der "$app"; echo "Built $app"
