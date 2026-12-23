# Dawn of War for Mac, iPhone and iPad

Converts your own copy of these games into native apps for Apple silicon Macs, iPhone and iPad:

- Warhammer 40,000: Dawn of War
- Winter Assault
- Dark Crusade
- Soulstorm

**Dawn of War Launcher** handles all four: tick the games you want, choose the folder of your copy, then press Build and Install.

**Status: early work.** All four games start, play skirmish battles, and save and load on a Mac. On an iPad mini all four start and play a battle at 60 frames per second. Whole campaigns and multiplayer are not tested, and no iPhone has been tried.

## How it works

`recomp` translates the game's program and its libraries from x86 to C, and Apple's compiler turns that into ARM64 code. `recomp/runtime` provides what the game expects from Windows: windows, files, sound, and Direct3D 9 on top of Metal.

## Your copy of the game

This project contains no game files and no code from the games. Keep the apps you build to yourself: they hold code made from your copy.

The Steam programs ask the Steam client whether you own the game, and there is no Steam client on iPhone and iPad. The converter reads your Steam library instead: it only builds a game that Steam itself has installed there for an owner. Choose the game's folder inside that library, not a copy of it. The games then run offline.

## On iPhone and iPad

Tap a unit to select it and tap the ground or an enemy to give an order. Drag with one finger to move the map, pinch to zoom, and hold and drag to select a group. The buttons at the top open the menu, find the next builder, go to your headquarters, and cancel.

A full copy of the games takes 1.9 GB (Dawn of War), 2.8 GB (Winter Assault), 4.4 GB (Dark Crusade) and 5.4 GB (Soulstorm) on the device. Leaving out the films needs less.

**Skip the intro videos** in the launcher makes a game go straight to its menu. The campaign films still play.

Saved games sync through iCloud between devices that use the same player name in the game. Turn on **Sync saved games with iCloud** in the launcher and install on each device with the same app ID. It needs a paid Apple developer account.

**Save an .ipa.** **More > Build and Save IPA…** builds the app and saves it as an `.ipa` file in a folder you choose, with no device connected. It is signed
for the devices registered with your Apple team and does not hold your game files, so copy those to the device as well.
Keep it to yourself: it holds code made from your copy of the game.

**Keep it from expiring.** An app you build yourself stops opening when its signing profile or certificate runs out, after a year with a
paid Apple developer account. Install [Renewal](https://github.com/Sausagerolls/renewal), a free tool for the Mac, and leave
**Keep it from expiring with Renewal** on. It gets a copy of the app and installs it again in time.
If its library is on a server, it also keeps your game files there, and can install both again.

## Related projects

- [Generals Launcher](https://github.com/Sausagerolls/generals-launcher): Command & Conquer Generals and Zero Hour on iPhone, iPad, Android and Mac
- [C&C 3 Native](https://github.com/Sausagerolls/cnc3-native): Command & Conquer 3 Tiberium Wars and Kane's Wrath on iPhone, iPad, Android and Mac
- [Red Alert 3 Native](https://github.com/Sausagerolls/red-alert-3-native): Red Alert 3 and Uprising on iPhone, iPad, Android and Mac
- [BFME2 Mobile](https://github.com/Sausagerolls/bfme2-mobile): The Battle for Middle-earth II and The Rise of the Witch-king on phones and tablets
- [Renewal](https://github.com/Sausagerolls/renewal): keeps the iPhone and iPad apps you built yourself from expiring

## Terminal

`scripts/dow.sh` does everything the launcher does. Run it without arguments for its commands.

`scripts/build-launcher.sh <folder>` builds the launcher.

## Licence

GPL v3, see [LICENSE](LICENSE). It covers this project's own code, not the games or anything made from them.
