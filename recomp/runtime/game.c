#include "game.h"
#include <string.h>
#include <strings.h>
static const Game games[] = {
  {"w40k.exe", "Dawn of War", 4570, 0xb645c0, 0xb365ec, 0x8c3890, 0x8c38d0, 0x8c3040, 0xb3129c, 0xfc},
  {"w40kwa.exe", "Winter Assault", 9310, 0xb645c0, 0xb365ec, 0x8c3c20, 0x8c3c60, 0x8c33d0, 0xb3129c, 0xfc},
  {"darkcrusade.exe", "Dark Crusade", 4580, 0xa15488, 0x9ea444, 0x7a4270, 0x7a42b0, 0x7a38c0, 0x997454, 0xe0},
  {"soulstorm.exe", "Soulstorm", 9450, 0xc40818, 0xc41408, 0x85cef0, 0x85cf30, 0x85c540, 0xc3c794, 0xe0},
};
const Game *game = games;
int game_choose(const char *path) {
  const char *name = strrchr(path, '/'); name = name ? name + 1 : path;
  for (unsigned i = 0; i < sizeof games / sizeof *games; i++) if (!strcasecmp(name, games[i].program)) { game = &games[i]; return 1; }
  return 0;
}
