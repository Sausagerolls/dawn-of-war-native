// The Steam functions that the games call. There is no Steam client on these devices. The converter reads the player's Steam library
// instead and builds the app with the numbers of the Dawn of War games that Steam installed there for its owner (scripts/owned.sh).
// A game on that list starts, offline. Any other finds no Steam, and its own start-up code then stops it.
#include "host.h"
#include "game.h"
#include <stdio.h>
#define F(n) static u32 n(Cpu *c)
extern const unsigned owned_apps[];   // ends with 0
static int owned(unsigned app) { for (const unsigned *a = owned_apps; *a; a++) if (*a == app) return 1; return 0; }
static u32 object(u32 *made, const char *const *methods, int n) {
  if (*made) return *made;
  u32 o = guest_alloc(4 + 4 * n, 0), v[16]; for (int i = 0; i < n; i++) v[i] = host_import(methods[i]);
  u32 table = o + 4; memcpy(PTR(o), &table, 4); memcpy(PTR(table), v, 4 * n); return *made = o;
}
F(zero) { return 0; }
F(restart) { if (A(0) != game->steam) fprintf(stderr, "unexpected Steam number %u\n", A(0)); return 0; }
F(init) { int ok = owned(game->steam); fprintf(stderr, ok ? "in the owner's Steam library: starting offline\n" : "not found in a Steam library when this app was built\n"); return ok; }
F(subscribed) { return owned(game->steam); }
F(subscribed_app) { return owned(A(0)); }
F(language) { static u32 s; return s ? s : (s = guest_str("english")); }
F(no_id) { u32 p = A(0); W32(c, p, 0); W32(c, p + 4, 0); return p; }
F(apps) { static u32 o; static const char *const m[] = {"steam:subscribed", "steam:no", "steam:no", "steam:no", "steam:language", "steam:language", "steam:subscribed_app", "steam:subscribed_app"}; return owned(game->steam) ? object(&o, m, 8) : 0; }
F(user) { static u32 o; static const char *const m[] = {"steam:no", "steam:no", "steam:no_id"}; return owned(game->steam) ? object(&o, m, 3) : 0; }   // not signed in
const Host steam_imports[] = {
  {"SteamAPI_Init", 0, init}, {"SteamAPI_RestartAppIfNecessary", 0, restart}, {"SteamAPI_Shutdown", 0, zero}, {"SteamAPI_RunCallbacks", 0, zero}, {"SteamAPI_RegisterCallback", 0, zero}, {"SteamAPI_UnregisterCallback", 0, zero},
  {"SteamAPI_RegisterCallResult", 0, zero}, {"SteamAPI_UnregisterCallResult", 0, zero}, {"SteamApps", 0, apps}, {"SteamUser", 0, user}, {"SteamMatchmaking", 0, zero}, {"SteamClient", 0, zero}, {"SteamFriends", 0, zero}, {"SteamUtils", 0, zero},
  {"steam:no", 0, zero}, {"steam:subscribed", 0, subscribed}, {"steam:subscribed_app", 4, subscribed_app}, {"steam:language", 0, language}, {"steam:no_id", 4, no_id}, {0}};
