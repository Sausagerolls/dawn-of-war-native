#!/bin/bash
# Checks tools, then builds and installs a Dawn of War game from your own copy. Dawn of War Launcher runs this script; it works the
# same from a terminal.
#
# It works on one game at a time: DOW_TITLE=dow (default), winter, crusade or soulstorm.
#
#   dow.sh doctor  mac|ios             what a build needs, one per line: STATE|id|name|detail|fix (fix: auto, settings or a web address)
#   dow.sh fix     <id>                install one missing item
#   dow.sh files                       check your game folder; same format as doctor
#   dow.sh list                        the game files a device needs
#   dow.sh devices ios                 connected devices: id|name
#   dow.sh teams                       Apple teams that can sign on this Mac: id|name
#   dow.sh build   mac|ios
#   dow.sh install mac <folder>        make a self-contained app with your game files inside
#   dow.sh install ios <device>
#   dow.sh export  ios <folder>        save the built app as an .ipa, without your game files
#   dow.sh copy    ios <device>        copy your game files to the device; files already there are skipped
#   dow.sh log     ios <device>        print the last log from the device
#
# Settings:
#   DOW_TITLE      dow, winter, crusade or soulstorm
#   DOW_GAME       the folder of that game. Dawn of War and Winter Assault share one
#   DOW_WORK       folder for builds and tools    (default: ~/Dawn of War Launcher)
#   DOW_TEAM_ID, DOW_BUNDLE_ID    Apple team and app id; each game needs its own id   (ios)
#   DOW_DEVICE     iPhone or iPad to register with Apple      (ios)
#   DOW_ICLOUD_CONTAINER   iCloud.<id>: sync saved games (ios, mac; needs a paid developer account)
#   DOW_FILMS=0    leave the films out
#   DOW_RENEWAL=0  do not give Renewal a copy after installing; by default it gets one if it is installed   (ios)
#   DOW_SKIP_INTRO=1   go straight to the menu: no logos, no opening film. The campaign films still play
set -uo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; SOURCE="$(cd "${HERE}/.." && pwd)"
WORK="${DOW_WORK:-${HOME}/Dawn of War Launcher}"; TOOLS="${WORK}/tools"; BUILD="${WORK}/build"; GAME="${DOW_GAME:-}"; GAME="${GAME%/}"
export DOW_GAME="${GAME}"; export DOW_TITLE="${DOW_TITLE:-dow}"; . "${HERE}/title.sh"
CORES="$(sysctl -n hw.logicalcpu)"; export JOBS="${DOW_JOBS:-$(( CORES * 5 / 8 > 0 ? CORES * 5 / 8 : 1 ))}"

[[ -x "${TOOLS}/cargo/bin/cargo" ]] && export CARGO_HOME="${TOOLS}/cargo" RUSTUP_HOME="${TOOLS}/rustup"
export PATH="${TOOLS}/cargo/bin:${HOME}/.cargo/bin:/opt/homebrew/bin:/usr/local/bin:${PATH}" COPYFILE_DISABLE=1

die() { echo "ERROR: $*" >&2; exit 1; }
step() { echo "==> $*"; }
sum() { shasum -a 256 "$1" 2>/dev/null | cut -d' ' -f1; }

# With pipefail, "grep -q" at the end of a pipe can fail a check that succeeded: it stops reading and the writer dies.
# --- your game files ---------------------------------------------------------
report() { # id, name, detail when present, fix, then the test command
    local id="$1" name="$2" detail="$3" fix="$4"; shift 4
    if "$@" >/dev/null 2>&1; then echo "OK|${id}|${name}|${detail}|"; else echo "MISSING|${id}|${name}|Not found|${fix}"; fi
}
# The path of a file in the game folder, whatever its capitals. The releases do not agree on them.
in_game() { [[ -n "${GAME}" ]] && find "${GAME}" -maxdepth 1 -iname "$1" ! -name '._*' 2>/dev/null | head -1 | grep .; }
# The Steam programs ask the Steam client whether the player owns the game. There is none on these devices, so the Steam library that
# the folder lies in has to show it instead: see owned.sh.
needs_steam() { LC_ALL=C grep -qa 'SteamAPI_RestartAppIfNecessary' "$1"; }
files() {
    local exe; exe="$(in_game "${PROGRAM}")"
    if [[ -z "${exe}" ]]; then echo "MISSING|game|${NAME}|Not found|"
    elif needs_steam "${exe}" && "${HERE}/owned.sh" "${GAME}" | grep -x "${STEAM}" >/dev/null; then echo "OK|game|${NAME}|In your Steam library|"
    elif needs_steam "${exe}"; then echo "MISSING|game|${NAME}|Not installed by Steam in this library. Choose the folder inside your Steam library|"
    else echo "OK|game|${NAME}|DRM-free version|"; fi
    if game_list 2>/dev/null | grep -iE '^W40k/W40kData[.]sga$' >/dev/null; then echo "OK|data|Game data|$(game_size)|"; else echo "MISSING|data|Game data|Not found|"; fi
}
game_size() { ( cd "${GAME}" && game_list | tr '\n' '\0' | xargs -0 stat -f %z ) | awk '{s += $1} END {printf "%.1f GB", s / 1e9}'; }
need_game() { [[ -n "${GAME}" ]] || die "Choose your game folder first"; local bad; bad="$(files | awk -F'|' '$1 == "MISSING" {printf "%s%s (%s)", s, $3, $4; s = ", "}')"; [[ -z "${bad}" ]] || die "Your game folder is not complete: ${bad}"; }
# What a device needs, as paths inside the game folder. The game's libraries are included because their data is read from them.
# Left out: setup tools, crash reports, other programs, and for Dawn of War itself the files of Winter Assault.
game_list() {
    ( cd "${GAME}" && find . -type f ! -name '._*' ! -name .DS_Store ! -iname '*.exe' ! -iname '*.log' ! -iname '*.pdf' | sed 's|^\./||'
      cd "${GAME}" && find . -maxdepth 1 -iname "${PROGRAM}" ! -name '._*' | sed 's|^\./||' ) |
        grep -viE '^(BugReport|directx9c|VCRedist|xfire|readme_files|Logfiles|ScreenShots|Playback|Profiles|Stats|Patch)/|^(BugSplat|BugSplatRc|dbghelp|symsrv|steam|steam_api|mfc71|mfc80|patch|netconfig)[.]dll$|[.](vdf|bak|url|html?)$' |
        { if [[ "${DOW_TITLE}" == dow ]]; then grep -viE '^WXP(/|[.]module$|Mod[.]dll$)'; else cat; fi; } |
        { if [[ "${DOW_FILMS:-1}" == 0 ]]; then grep -viE '/movies/.*[.](avi|wav)$'; else cat; fi; } | sort -u
}

# --- doctor and fix ----------------------------------------------------------
have_signing() { [[ -n "${DOW_TEAM_ID:-}" && -n "${DOW_BUNDLE_ID:-}" ]]; }
have_cargo() { cargo --version; }
doctor() {
    if [[ "$1" == ios ]]; then
        report xcode "Xcode with the iOS SDK" "$(xcodebuild -version 2>/dev/null | head -1)" "https://apps.apple.com/app/xcode/id497799835" xcrun --sdk iphoneos --show-sdk-path
    else report clt "Apple command line tools" "Installed" auto xcrun --find clang; fi
    report rust "Rust" "$(cargo --version 2>/dev/null | awk '{print $2}')" auto have_cargo
    case "$1" in
        ios) report team "Apple team and app ID" "${DOW_TEAM_ID:-}" settings have_signing ;;
    esac
}
fetch() { curl -fsSL --retry 3 -o "$2" "$1" || die "Download failed: $1"; }
fix() {
    mkdir -p "${TOOLS}/dl" || die "Cannot write to ${WORK}"
    case "$1" in
        clt) xcode-select --install; echo "NOTE: Finish the installer window that opened, then press Check Again." ;;
        rust) step "Downloading Rust (rustup)"; fetch https://sh.rustup.rs "${TOOLS}/dl/rustup.sh"
            CARGO_HOME="${TOOLS}/cargo" RUSTUP_HOME="${TOOLS}/rustup" RUSTUP_INIT_SKIP_PATH_CHECK=yes sh "${TOOLS}/dl/rustup.sh" -y --no-modify-path --profile minimal || die "Rust could not be installed" ;;
        *) die "'$1' cannot be installed automatically" ;;
    esac
    step "Done"
}

# --- Apple signing -----------------------------------------------------------
teams() {
    local dir pem; dir="$(mktemp -d)"
    security find-certificate -a -c "Apple Development" -p 2>/dev/null | awk -v d="${dir}" '/BEGIN/ {n++} {print > (d "/" n ".pem")}'
    for pem in "${dir}"/*.pem; do
        [[ -f "${pem}" ]] && openssl x509 -in "${pem}" -noout -checkend 0 >/dev/null 2>&1 && openssl x509 -in "${pem}" -noout -subject -nameopt multiline,utf8 2>/dev/null | awk -F' = ' '/organizationalUnitName/ {ou = $2} /organizationName/ {o = $2} END {if (ou) print ou "|" o}'
    done | sort -u; rm -rf "${dir}"
}
# Prints "profile file|certificate" for a profile on this Mac that allows the app id, the device and a certificate in the keychain.
find_profile() {
    local ids; ids="$(security find-identity -v -p codesigning 2>/dev/null | awk '{print $2}')"
    python3 -I - "${DOW_TEAM_ID}" "${DOW_BUNDLE_ID}" "${DOW_DEVICE:-}" "${ids}" "${DOW_ICLOUD_CONTAINER:-}" <<'PY'
import datetime, fnmatch, glob, hashlib, os, plistlib, subprocess, sys
team, app, device, ids, cloud = sys.argv[1:]; best = None
for folder in ("Library/Developer/Xcode/UserData/Provisioning Profiles", "Library/MobileDevice/Provisioning Profiles"):
    for f in glob.glob(os.path.join(os.path.expanduser("~"), folder, "*.mobileprovision")):
        try: p = plistlib.loads(subprocess.run(["security", "cms", "-D", "-i", f], capture_output=True).stdout)
        except Exception: continue
        e = p.get("Entitlements", {}); allowed = e.get("application-identifier", "")
        if team not in p.get("TeamIdentifier", []) or not e.get("get-task-allow") or not fnmatch.fnmatchcase(team + "." + app, allowed): continue
        if cloud and cloud not in e.get("com.apple.developer.ubiquity-container-identifiers", []): continue
        if "iOS" not in p.get("Platform", ["iOS"]) or p["ExpirationDate"] < datetime.datetime.now(datetime.timezone.utc).replace(tzinfo=None) + datetime.timedelta(hours=6): continue
        if device and device not in p.get("ProvisionedDevices", []): continue
        for c in p.get("DeveloperCertificates", []):
            s = hashlib.sha1(c).hexdigest().upper()
            if s in ids.split() and (best is None or ("*" not in allowed, p["ExpirationDate"]) > best[0]): best = (("*" not in allowed, p["ExpirationDate"]), f, s)
if best: print(best[1] + "|" + best[2])
PY
}
# Lets Xcode make a profile by building an empty app with the same id. This registers the app id and the device with the user's Apple account.
make_profile() {
    local dir="${BUILD}/signing" dest="generic/platform=iOS"; [[ -n "${DOW_DEVICE:-}" ]] && dest="id=${DOW_DEVICE}"
    rm -rf "${dir}"; mkdir -p "${dir}/Empty.xcodeproj"; echo 'int main(void) { return 0; }' > "${dir}/main.c"
    # Xcode registers an iCloud container only for entitlements named in the project.
    { echo '<?xml version="1.0" encoding="UTF-8"?><!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd"><plist version="1.0"><dict>'
      [[ -z "${DOW_ICLOUD_CONTAINER:-}" ]] || echo "<key>com.apple.developer.icloud-container-identifiers</key><array><string>${DOW_ICLOUD_CONTAINER}</string></array><key>com.apple.developer.ubiquity-container-identifiers</key><array><string>${DOW_ICLOUD_CONTAINER}</string></array><key>com.apple.developer.icloud-services</key><array><string>CloudDocuments</string></array>"
      echo '</dict></plist>'; } > "${dir}/app.entitlements"
    cat > "${dir}/Empty.xcodeproj/project.pbxproj" <<P
// !\$*UTF8*\$!
{ archiveVersion = 1; classes = {}; objectVersion = 56; rootObject = A0; objects = {
A0 = {isa = PBXProject; buildConfigurationList = A1; compatibilityVersion = "Xcode 14.0"; mainGroup = A2; productRefGroup = A2; projectDirPath = ""; projectRoot = ""; targets = (A3); };
A1 = {isa = XCConfigurationList; buildConfigurations = (A4); defaultConfigurationName = Release; };
A2 = {isa = PBXGroup; children = (A5, A6); sourceTree = "<group>"; };
A3 = {isa = PBXNativeTarget; buildConfigurationList = A7; buildPhases = (A8); buildRules = (); dependencies = (); name = Empty; productName = Empty; productReference = A6; productType = "com.apple.product-type.application"; };
A4 = {isa = XCBuildConfiguration; name = Release; buildSettings = {SDKROOT = iphoneos; }; };
A5 = {isa = PBXFileReference; lastKnownFileType = sourcecode.c.c; path = main.c; sourceTree = "<group>"; };
A6 = {isa = PBXFileReference; explicitFileType = wrapper.application; path = Empty.app; sourceTree = BUILT_PRODUCTS_DIR; };
A7 = {isa = XCConfigurationList; buildConfigurations = (A9); defaultConfigurationName = Release; };
A8 = {isa = PBXSourcesBuildPhase; files = (AA); };
A9 = {isa = XCBuildConfiguration; name = Release; buildSettings = {CODE_SIGN_ENTITLEMENTS = app.entitlements; CODE_SIGN_STYLE = Automatic; DEVELOPMENT_TEAM = "${DOW_TEAM_ID}"; GENERATE_INFOPLIST_FILE = YES; IPHONEOS_DEPLOYMENT_TARGET = 17.0; PRODUCT_BUNDLE_IDENTIFIER = "${DOW_BUNDLE_ID}"; PRODUCT_NAME = Empty; TARGETED_DEVICE_FAMILY = "1,2"; }; };
AA = {isa = PBXBuildFile; fileRef = A5; };
}; }
P
    xcodebuild -project "${dir}/Empty.xcodeproj" -target Empty -configuration Release -allowProvisioningUpdates -allowProvisioningDeviceRegistration SYMROOT="${dir}/out" OBJROOT="${dir}/obj" ${DOW_TEST_SIGNING:+CODE_SIGNING_ALLOWED=NO} build > "${dir}/log.txt" 2>&1 && return
    grep -E 'error:' "${dir}/log.txt" | sort -u >&2
    if [[ -n "${DOW_ICLOUD_CONTAINER:-}" ]] && grep 'error:' "${dir}/log.txt" | grep -qiE 'icloud|ubiquity'; then
        echo "NOTE: Apple did not allow iCloud for ${DOW_BUNDLE_ID}, so the app was built without save syncing. It needs a paid developer account."
        DOW_ICLOUD_CONTAINER=""; [[ -n "$(find_profile)" ]] || make_profile; return
    fi
    die "Apple did not provide a signing profile. Sign in to your Apple account in Xcode > Settings > Accounts, and check the team and app ID."
}

# --- build -------------------------------------------------------------------
build() {
    local missing pair; [[ "$1" =~ ^(mac|ios)$ ]] || die "Unknown target '$1'"; need_game
    missing="$(doctor "$1" | awk -F'|' '$1 == "MISSING" {printf "%s%s", s, $3; s = ", "}')"; [[ -z "${missing}" ]] || die "Install these first: ${missing}"; mkdir -p "${BUILD}" || die "Cannot write to ${WORK}"
    step "Translating your copy of the game"; "${HERE}/translate.sh" "${GAME}" "${BUILD}" || die "Translation failed"
    case "$1" in
        mac) step "Building for this Mac. The first build takes a while."; "${HERE}/compile.sh" mac "${BUILD}" && "${HERE}/link-mac.sh" "${BUILD}" || die "Build failed" ;;
        ios) step "Building for iPhone and iPad. The first build takes a while."; "${HERE}/compile.sh" ios "${BUILD}" || die "Build failed"
            pair="$(find_profile)"; [[ -n "${pair}" ]] || { step "Asking Apple for a signing profile"; make_profile; pair="$(find_profile)"; }; [[ -n "${pair}" ]] || die "No signing profile fits this app ID and device"
            step "Packing the app"; CLOUD="${DOW_ICLOUD_CONTAINER:-}" BUNDLE_ID="${DOW_BUNDLE_ID}" IDENTITY="${pair##*|}" PROFILE="${pair%|*}" "${HERE}/link-ios.sh" "${BUILD}" > "${BUILD}/${SET}/ios/${MODULE}-link.txt" 2>&1 || { tail -20 "${BUILD}/${SET}/ios/${MODULE}-link.txt"; die "Packing failed"; } ;;
    esac
    step "Build finished"; echo "NOTE: The app holds code made from your copy of the game. Keep it to yourself: do not share it."
}

# --- devices -----------------------------------------------------------------
devices() {
    local json; json="$(mktemp)"; xcrun devicectl list devices --json-output "${json}" >/dev/null 2>&1
    python3 -I - "${json}" <<'PY'
import json, sys
try: found = json.load(open(sys.argv[1]))["result"]["devices"]
except Exception: found = []
for d in found:
    h, c = d["hardwareProperties"], d["connectionProperties"]
    if h.get("platform") == "iOS" and c.get("pairingState") == "paired" and c.get("tunnelState") != "unavailable": print(f'{h["udid"]}|{d["deviceProperties"].get("name", "Device")} ({h.get("marketingName", h.get("deviceType", ""))})')
PY
    rm -f "${json}"
}

# --- install -----------------------------------------------------------------
install_mac() {
    local folder="$1" target="$1/${NAME}.app" stage="$1/.${NAME}.installing.app" id="${PACKAGE}" res from need free f; need_game; [[ -x "${BUILD}/${SET}/${MODULE}-native" ]] || die "Build for this Mac first"; mkdir -p "${folder}" || die "Cannot write to ${folder}"
    [[ ! -e "${target}" || "$(plutil -extract CFBundleIdentifier raw "${target}/Contents/Info.plist" 2>/dev/null)" == "${id}" ]] || die "${target} is a different app. Move it first."
    pgrep -qf "${target}/Contents/MacOS/" && die "Quit ${NAME} first"
    # Files that the installed app already has are cloned from it, which takes no space.
    from="${target}/Contents/Resources/GameData"; need="$(cd "${GAME}" && game_list | while IFS= read -r f; do [[ -f "${from}/$f" && "$(stat -f %z "${from}/$f")" == "$(stat -f %z "$f")" ]] || stat -f %z "$f"; done | awk '{s += $1} END {printf "%d", s / 1024 + 300000}')"
    free="$(df -k "${folder}" | awk 'END {print $4}')"; (( free > need )) || die "Not enough space in ${folder}: needs $(( need / 1024 )) MB, has $(( free / 1024 )) MB. Leaving out the films needs less."
    step "Preparing ${NAME}"; rm -rf "${stage}"; STAGE="${stage}"; trap 'rm -rf "${STAGE}"' EXIT; res="${stage}/Contents/Resources"; mkdir -p "${stage}/Contents/MacOS" "${res}/GameData"
    step "Copying your game files"
    game_list | while IFS= read -r f; do mkdir -p "$(dirname "${res}/GameData/$f")"; if [[ -f "${from}/$f" && "$(stat -f %z "${from}/$f")" == "$(stat -f %z "${GAME}/$f")" ]]; then cp -c "${from}/$f" "${res}/GameData/$f"; else cp "${GAME}/$f" "${res}/GameData/$f"; fi || exit 1; case "$f" in *.sga) echo "    $(basename "$f")" ;; esac; done || die "Could not copy your game files"
    # Each mod's folder "Data" is empty, but the games stop without it. The app must not add it later: that would break its signature.
    for f in "${res}/GameData"/*/; do case "$(basename "$f" | tr 'A-Z' 'a-z')" in engine|w40k|wxp|dxp2) [[ -d "${f}Data" ]] || mkdir "${f}Data" ;; esac; done
    cp "${BUILD}/${SET}/${MODULE}-native" "${stage}/Contents/MacOS/DOW" && sed -e "s/@NAME@/${NAME}/g" "${HERE}/play-mac.sh" > "${stage}/Contents/MacOS/play" && chmod +x "${stage}/Contents/MacOS/play" && "${HERE}/icon-mac.sh" "${SOURCE}/assets/icons/${ICON}.png" "${res}/AppIcon.icns" || die "Copy failed"
    cat > "${stage}/Contents/Info.plist" <<P
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleName</key><string>${NAME}</string><key>CFBundleDisplayName</key><string>${NAME}</string><key>CFBundleIdentifier</key><string>${id}</string><key>CFBundleExecutable</key><string>play</string><key>CFBundleIconFile</key><string>AppIcon</string>
<key>CFBundlePackageType</key><string>APPL</string><key>CFBundleVersion</key><string>0.1</string><key>CFBundleShortVersionString</key><string>0.1</string><key>LSMinimumSystemVersion</key><string>14.0</string><key>LSApplicationCategoryType</key><string>public.app-category.strategy-games</string><key>NSHighResolutionCapable</key><true/>
</dict></plist>
P
    [[ -z "${DOW_ICLOUD_CONTAINER:-}" ]] || plutil -insert DOWCloudContainer -string "${DOW_ICLOUD_CONTAINER}" "${stage}/Contents/Info.plist"
    [[ "${DOW_SKIP_INTRO:-0}" == 0 ]] || plutil -insert DOWSkipIntro -bool YES "${stage}/Contents/Info.plist"
    step "Signing ${NAME}"; xattr -cr "${stage}" 2>/dev/null; chmod -R u+rw,go+r "${stage}"; codesign --force --sign - "${stage}/Contents/MacOS/DOW" && codesign --force --sign - "${stage}" || die "Signing failed"
    rm -rf "${target}"; mv "${stage}" "${target}" || die "Could not install to ${target}"; touch "${target}"; step "Installed: ${target}"
}
# Renewal (github.com/Sausagerolls/renewal) keeps a copy of the app and installs it again before it expires.
renewal_add() {
    local tool="${HOME}/Library/Application Support/Renewal/renewal.py"
    [[ "${DOW_RENEWAL:-1}" == 1 ]] || return 0
    [[ -x "${tool}" ]] || { [[ -z "${DOW_RENEWAL:-}" ]] || echo "NOTE: Renewal is not installed, so it did not get a copy of this app."; return 0; }
    step "Giving Renewal a copy"; "${tool}" add "$1" || echo "NOTE: The app is installed, but Renewal did not get a copy. Its message is in the log."
}

# The game files too, so that Renewal can install both again if this Mac loses them. It does not take a file twice.
renewal_files() { # reads lines of: source, tab, path in the app's Documents folder
    local tool="${HOME}/Library/Application Support/Renewal/renewal.py"
    [[ "${DOW_RENEWAL:-1}" == 1 && -x "${tool}" ]] || { cat >/dev/null; return 0; }
    step "Giving Renewal your game files"; "${tool}" files "$1" --list || echo "NOTE: The game files are on the device, but Renewal did not get a copy. Its message is in the log."
}
# Packs a built app as an .ipa. It is signed for the devices in its profile, and replaces a file with the same name.
save_ipa() { # app, folder, name
    local tmp part="$2/.$3.ipa.part"; [[ -d "$2" ]] || die "The folder $2 does not exist"; step "Saving $3.ipa"
    tmp="$(mktemp -d)" && mkdir "${tmp}/Payload" && ditto --norsrc --noextattr "$1" "${tmp}/Payload/$(basename "$1")" &&
        ( cd "${tmp}" && ditto -c -k --norsrc --keepParent Payload app.ipa ) && cp "${tmp}/app.ipa" "${part}" && mv -f "${part}" "$2/$3.ipa" ||
        { rm -rf "${tmp}" "${part}"; die "Could not save $3.ipa. Check that the folder can be written to and has space."; }
    rm -rf "${tmp}"; step "Saved: $2/$3.ipa"
}
export_app() {
    local app; [[ "$1" == ios ]] || die "Only the iPhone and iPad app can be saved as an .ipa"
    app="$(sed -n 's/^Built //p' "${BUILD}/${SET}/ios/${MODULE}-link.txt" 2>/dev/null)"; [[ -d "${app}" ]] || die "Build for iPhone and iPad first"; save_ipa "${app}" "$2" "${NAME}"
}
install_app() {
    case "$1" in
        mac) install_mac "$2" ;;
        ios) local app; app="$(sed -n 's/^Built //p' "${BUILD}/${SET}/ios/${MODULE}-link.txt" 2>/dev/null)"; [[ -d "${app}" ]] || die "Build for iPhone and iPad first"; step "Installing ${NAME}"; xcrun devicectl device install app --device "$2" "${app}" || die "Install failed. Unlock the device and try again."; renewal_add "${app}" ;;
        *) die "Unknown target '$1'" ;;
    esac
}

# --- copy your game files ----------------------------------------------------
copy_data() {
    local device="$2" have want todo f; need_game; have="$(mktemp)"; want="$(mktemp)"; todo="$(mktemp)"; step "Comparing files"
    game_list | while IFS= read -r f; do echo "$(stat -f %z "${GAME}/$f") $f"; done | sort > "${want}"; [[ -s "${want}" ]] || die "Your game folder could not be read"
    xcrun devicectl device info files --device "${device}" --domain-type appDataContainer --domain-identifier "${DOW_BUNDLE_ID}" --subdirectory Documents --json-output "${have}.json" >/dev/null 2>&1
    python3 -I -c 'import json, sys
for f in json.load(open(sys.argv[1]))["result"]["files"]:
    if f["relativePath"].startswith("Game/"): print(f["metadata"].get("size"), f["relativePath"][5:])' "${have}.json" 2>/dev/null | sort > "${have}"; rm -f "${have}.json"
    comm -23 "${want}" "${have}" > "${todo}"
    send() { local try; for try in 1 2 3 4; do xcrun devicectl device copy to --device "${device}" --source "$1" --destination "Documents/$2" --domain-type appDataContainer --domain-identifier "${DOW_BUNDLE_ID}" >/dev/null && return; (( try < 4 )) && { echo "Connection lost, trying again"; sleep $(( try * 3 )); }; done; die "Could not copy $(basename "$1"). Keep the device unlocked and connected by cable, then try again; finished files are not copied twice."; }
    while read -r _ f; do step "Copying $(basename "$f")"; send "${GAME}/$f" "Game/$f" < /dev/null; done < "${todo}"
    rm -f "${have}" "${want}" "${todo}"; step "Game files copied"
    game_list | while IFS= read -r f; do printf '%s\t%s\n' "${GAME}/$f" "Game/$f"; done | renewal_files "${DOW_BUNDLE_ID}"
}
log() {
    local f; f="$(mktemp)"; rm -f "$f"; xcrun devicectl device copy from --device "$2" --domain-type appDataContainer --domain-identifier "${DOW_BUNDLE_ID}" --source Documents/log.txt --destination "$f" >/dev/null 2>&1 && cat "$f" || die "No log on the device"; rm -f "$f"
}

target() { [[ "${1:-}" =~ ^(mac|ios)$ ]] || die "mac or ios?"; }
case "${1:-}" in
    doctor)  target "${2:-}"; doctor "$2" ;;
    fix)     fix "${2:?which item?}" ;;
    files)   files ;;
    list)    need_game; game_list ;;
    devices) devices "${2:?ios?}" ;;
    teams)   teams ;;
    build)   target "${2:-}"; build "$2" ;;
    install) target "${2:-}"; install_app "$2" "${3:?device or folder?}" ;;
    export)  target "${2:-}"; export_app "$2" "${3:?folder?}" ;;
    copy)    target "${2:-}"; copy_data "$2" "${3:?device?}" ;;
    log)     target "${2:-}"; log "$2" "${3:?device?}" ;;
    *) awk 'NR > 1 && !/^#/ {exit} NR > 1 {sub(/^# ?/, ""); print}' "$0"; exit 1 ;;
esac
