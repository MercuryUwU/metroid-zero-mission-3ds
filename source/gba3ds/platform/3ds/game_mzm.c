// SPDX-License-Identifier: GPL-3.0-or-later
// Metroid Zero Mission: names, and the targets given by the Chozo statues.
#include "types.h"
#include "globals.h"
#include "macros.h"
#include "menus/pause_screen_sub_menus.h"
#include "data/menus/pause_screen_sub_menus_data.h"
#include "constants/connection.h"
#include "constants/menus/pause_screen.h"
#include "game_info.h"

const HostItem kHostItems[] = {
    { PORT_ITEM_LONG_BEAM, "Long Beam" },       { PORT_ITEM_MORPH_BALL, "Morph Ball" },
    { PORT_ITEM_CHARGE_BEAM, "Charge Beam" },   { PORT_ITEM_HIGH_JUMP, "Hi-Jump" },
    { PORT_ITEM_ICE_BEAM, "Ice Beam" },         { PORT_ITEM_SPEED_BOOSTER, "Speed Booster" },
    { PORT_ITEM_WAVE_BEAM, "Wave Beam" },       { PORT_ITEM_SPACE_JUMP, "Space Jump" },
    { PORT_ITEM_PLASMA_BEAM, "Plasma Beam" },   { PORT_ITEM_SCREW_ATTACK, "Screw Attack" },
    { PORT_ITEM_BOMBS, "Bombs" },               { PORT_ITEM_VARIA_SUIT, "Varia Suit" },
    { PORT_ITEM_POWER_GRIP, "Power Grip" },     { PORT_ITEM_GRAVITY_SUIT, "Gravity Suit" },
};
int gHostTestGoal;
const int kHostItemCount = ARRAY_SIZE(kHostItems);

const char* Host3ds_AreaName(int area)
{
    static const char* const names[] = { "Brinstar", "Kraid", "Norfair", "Ridley", "Tourian", "Crateria", "Chozodia" };
    return area >= 0 && area < (int)ARRAY_SIZE(names) ? names[area] : "";
}

int Host3ds_Goals(int area, HostGoal goals[HOST_GOAL_MAX])
{
    int i, n = 0;

    for (i = 0; i < TARGET_COUNT && n < HOST_GOAL_MAX; i++) {
        const struct ChozoStatueTarget* t = &sChozoStatueTargets[i];
        // The boss flames are decoration, not a place to go.
        if (t->endIcon != TARGET_OAM_ID_TARGET || (!gHostTestGoal && (s8)ChozoStatueHintCheckTargetIsActivated(i) <= 0))
            continue;
        goals[n].place = Host3ds_AreaName(t->targetArea);
        goals[n].x = t->targetArea == area ? t->targetX : -1;
        goals[n].y = t->targetArea == area ? t->targetY : -1;
        n++;
    }
    return n;
}
