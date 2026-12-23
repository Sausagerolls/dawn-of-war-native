// The four games this project converts. They share an engine, but each has its own build of it.
#pragma once
typedef struct {
  const char *program, *saves;         // the program's file name in lower case; folder for saved games in the cloud
  unsigned steam;                      // its number on Steam
  // Addresses used by the touch controls, see touch.c: the variables that hold the running battle and the mouse cursor, and the
  // functions behind the script commands Camera_SetTarget, Camera_SetOrbit and Camera_SetDistance.
  unsigned battle, cursor, set_target, set_orbit, set_distance;
  unsigned player_root, player_field;   // the way to the selected units
} Game;
extern const Game *game;
int game_choose(const char *path);     // by the program's file name; 0 if it is none of the four
