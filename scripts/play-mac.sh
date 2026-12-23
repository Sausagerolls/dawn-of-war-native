#!/bin/bash
# Main program of the installed Mac app. scripts/dow.sh fills in the name between @. Your game files are inside the app; saves and logs are in your Library folder.
set -eu
contents="$(cd "$(dirname "$0")/.." && pwd)"; home="${HOME}/Library/Application Support/@NAME@"; logs="${HOME}/Library/Logs/@NAME@"; mkdir -p "${home}/Saves" "${logs}"
export DOW_SAVE_DIR="${home}/Saves"
[ "$(plutil -extract DOWSkipIntro raw "${contents}/Info.plist" 2>/dev/null)" != true ] || export DOW_SKIP_INTRO=1
case " $* " in *" -window "*) export DOW_SCREEN="window" ;; *) export DOW_SCREEN="${DOW_SCREEN:-full}" ;; esac
cd "${home}"; exec "${contents}/MacOS/DOW" "${contents}/Resources/GameData" > "${logs}/log.txt" 2>&1
