// SPDX-License-Identifier: GPL-3.0-or-later
// What the touch screen shows about the game: names and the current goal.
// Implemented per game (game_mzm.c, game_mf.c); no libc headers here, because
// the game's files are built without them.
#ifndef GAME_INFO_H
#define GAME_INFO_H

typedef struct HostItem {
    unsigned int bit; // PORT_ITEM_*
    const char* name;
} HostItem;

typedef struct HostGoal {
    const char* place;
    int x, y; // cell on the map of the current area, -1 when there is none
} HostGoal;

#define HOST_GOAL_MAX 8

extern const HostItem kHostItems[];
extern const int kHostItemCount;
const char* Host3ds_AreaName(int area);
// Testing: goals to show whatever the game says (warp.txt), 0 = none.
extern int gHostTestGoal;
// The places the game itself marks on its pause map. Only reads the game.
int Host3ds_Goals(int area, HostGoal goals[HOST_GOAL_MAX]);

#endif
