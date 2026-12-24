// SPDX-License-Identifier: GPL-3.0-or-later
// Metroid Fusion: names, and the target of the last navigation room briefing.
#include "types.h"
#include "globals.h"
#include "macros.h"
#include "navigation.h"
#include "data/event_data.h"
#include "constants/connection.h"
#include "game_info.h"

#define TARGET_INFO_COUNT 33

const HostItem kHostItems[] = {
    { PORT_ITEM_CHARGE_BEAM, "Charge Beam" },         { PORT_ITEM_MORPH_BALL, "Morph Ball" },
    { PORT_ITEM_WIDE_BEAM, "Wide Beam" },             { PORT_ITEM_BOMBS, "Bombs" },
    { PORT_ITEM_PLASMA_BEAM, "Plasma Beam" },         { PORT_ITEM_POWER_BOMBS, "Power Bombs" },
    { PORT_ITEM_WAVE_BEAM, "Wave Beam" },             { PORT_ITEM_HIGH_JUMP, "Hi-Jump" },
    { PORT_ITEM_ICE_BEAM, "Ice Beam" },               { PORT_ITEM_SPEED_BOOSTER, "Speed Booster" },
    { PORT_ITEM_MISSILES, "Missiles" },               { PORT_ITEM_SPACE_JUMP, "Space Jump" },
    { PORT_ITEM_SUPER_MISSILES, "Super Missiles" },   { PORT_ITEM_SCREW_ATTACK, "Screw Attack" },
    { PORT_ITEM_ICE_MISSILES, "Ice Missiles" },       { PORT_ITEM_VARIA_SUIT, "Varia Suit" },
    { PORT_ITEM_DIFFUSION_MISSILES, "Diffusion" },    { PORT_ITEM_GRAVITY_SUIT, "Gravity Suit" },
};
int gHostTestGoal;
const int kHostItemCount = ARRAY_SIZE(kHostItems);

const char* Host3ds_AreaName(int area)
{
    static const char* const names[] = { "Main Deck",      "Sector 1 (SRX)", "Sector 2 (TRO)", "Sector 3 (PYR)",
                                         "Sector 4 (AQA)", "Sector 5 (ARC)", "Sector 6 (NOC)" };
    return area >= 0 && area < (int)ARRAY_SIZE(names) ? names[area] : "";
}

static const char* PlaceName(int location)
{
    switch (location) {
        case NAV_TARGET_LOC_OPERATIONS_DECK: return "Operations Deck";
        case NAV_TARGET_LOC_DOCKING_BAYS: return "Docking Bays";
        case NAV_TARGET_LOC_HABITATION_DECK: return "Habitation Deck";
        case NAV_TARGET_LOC_REACTOR_SILO: return "Reactor Silo";
        case NAV_TARGET_LOC_RESTRICTED_LAB: return "Restricted Lab";
        default: return Host3ds_AreaName(sNavigationTargetLocationAreas[location]);
    }
}

// Same choice as NavigationConverstionFindTarget: the target itself in its
// own area, else the way out of the current one.
int Host3ds_Goals(int area, HostGoal goals[HOST_GOAL_MAX])
{
    int i, targetArea;
    const int conversation = gHostTestGoal ? gHostTestGoal : gPreviousNavigationConversation;
    const u8* at;

    for (i = 0; i < TARGET_INFO_COUNT; i++) {
        const struct NavigationTargetInfo* t = &sNavigationTargetInfo[i];
        if (t->conversation != conversation || t->location >= NAV_TARGET_LOC_END)
            continue;
        targetArea = sNavigationTargetLocationAreas[t->location];
        if (targetArea == area)
            at = &t->xPosition;
        else if (area == AREA_MAIN_DECK)
            at = &sNavigationAreaNavRoomPositions[targetArea * 2];
        else
            at = &sNavigationAreaElevatorPositions[area * 2];
        goals[0].place = PlaceName(t->location);
        goals[0].x = at[0] - 1;
        goals[0].y = at[1] - 1;
        return 1;
    }
    return 0;
}
