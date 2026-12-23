# Names that differ between the four games. Read by the other scripts; DOW_TITLE is "dow" (default), "winter", "crusade" or "soulstorm".
# SET is the folder of translated code. Dawn of War and Winter Assault share their libraries, so they share a set.
case "${DOW_TITLE:-dow}" in
  dow) NAME="Dawn of War"; PROGRAM=W40k.exe; FOLDER="Dawn of War Gold"; SET=gold; PROGRAMS="W40k.exe W40kWA.exe"; PACKAGE=io.github.sausagerolls.dawnofwar; ICON=dow; STEAM=4570 ;;
  winter) NAME="Winter Assault"; PROGRAM=W40kWA.exe; FOLDER="Dawn of War Gold"; SET=gold; PROGRAMS="W40k.exe W40kWA.exe"; PACKAGE=io.github.sausagerolls.dawnofwar.winter; ICON=winter; STEAM=9310 ;;
  crusade) NAME="Dark Crusade"; PROGRAM=darkcrusade.exe; FOLDER="Dawn of War Dark Crusade"; SET=crusade; PROGRAMS=$PROGRAM; PACKAGE=io.github.sausagerolls.dawnofwar.crusade; ICON=crusade; STEAM=4580 ;;
  soulstorm) NAME="Soulstorm"; PROGRAM=Soulstorm.exe; FOLDER="Dawn of War Soulstorm"; SET=soulstorm; PROGRAMS=$PROGRAM; PACKAGE=io.github.sausagerolls.dawnofwar.soulstorm; ICON=soulstorm; STEAM=9450 ;;
  *) echo "ERROR: DOW_TITLE must be dow, winter, crusade or soulstorm" >&2; exit 2 ;;
esac
MODULE=$(echo "$PROGRAM" | tr 'A-Z.' 'a-z_')
