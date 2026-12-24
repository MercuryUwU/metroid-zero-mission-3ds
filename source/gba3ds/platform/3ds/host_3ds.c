// SPDX-License-Identifier: GPL-3.0-or-later
// Nintendo 3DS host for the Metroid native ports (kalasyan's metroid-zm-recomp
// and metroid-fs-recomp): ROM and saves on the SD card, picture through
// citro2d, sound through NDSP; map, items and Save / Load on the touch screen.
//
// Threads: the game runs on core 0. The software PPU splits its scanlines
// between core 0 and, on a New 3DS, core 2.
#include <3ds.h>
#include <citro2d.h>
#include <dirent.h>
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "port.h"
#include "port_assets.h"
#include "host_3ds.h"
#include "game_info.h"

#ifndef G3_DIR
#error "G3_DIR (folder under sdmc:/3ds/) must be set by the build"
#endif
#define BASE_DIR "sdmc:/3ds/" G3_DIR "/"

u32 __stacksize__ = 256 * 1024;
u32 __ctru_linear_heap_size = 8 * 1024 * 1024;

#define TEX_W 512
#define TEX_H 256
#define MAP_PX (PORT_MAP_SIZE * 8)
#define TOP_W 400
#define TOP_H 240
#define REFRESH_HZ 59.831
#define FRAME_TICKS ((u64)(SYSCLOCK_ARM11 / REFRESH_HZ))
// 266 x 160 enlarged 1.5 times fills the 400 x 240 screen.
#define WIDE_WIDTH 266

static bool sNew3ds;
static bool sQuit;
static u64 sFrames;

// ---- log --------------------------------------------------------------------

static FILE* sLog;

void Host3ds_LogV(const char* fmt, va_list ap)
{
    if (!sLog)
        return;
    vfprintf(sLog, fmt, ap);
    fputc('\n', sLog);
    fflush(sLog);
}

// ---- picture ----------------------------------------------------------------

static C3D_RenderTarget *sTop, *sBottom;
static C3D_Tex sTex, sMapTex;
static u32* sUpload;
static C2D_TextBuf sText;
static u64 sLastPresent;
static s64 sDebt;         // how far behind the screen the game is, in ticks
static bool sSkipRender;  // this frame's picture is not drawn
static bool sPanelDirty = true;

// Screen sizes. Wide shows more of the room; Full stretches the GBA picture.
static const struct {
    const char* name;
    int width;    // of the rendered picture
    float sx, sy; // enlargement on the top screen
} kViews[] = {
    { "Wide", WIDE_WIDTH, 1.5f, 1.5f },
    { "Full", GBA_SCREEN_WIDTH, (float)TOP_W / GBA_SCREEN_WIDTH, 1.5f },
    { "Original", GBA_SCREEN_WIDTH, 1.5f, 1.5f },
    { "Small", GBA_SCREEN_WIDTH, 1.0f, 1.0f },
};
#define VIEW_COUNT ((int)(sizeof(kViews) / sizeof(kViews[0])))
#define VIEW_FILE BASE_DIR "screen.txt"
static int sView;
static bool sViewChanged;

static bool VideoInit(void)
{
    gfxInitDefault();
    gfxSet3D(false);
    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE) || !C2D_Init(4096))
        return false;
    C2D_Prepare();
    sTop = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    sBottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    sText = C2D_TextBufNew(1024);
    sUpload = linearAlloc(TEX_W * TEX_H * sizeof(u32));
    if (!sTop || !sBottom || !sText || !sUpload || !C3D_TexInitVRAM(&sTex, TEX_W, TEX_H, GPU_RGBA8))
        return false;
    if (!C3D_TexInit(&sMapTex, MAP_PX, MAP_PX, GPU_RGBA5551))
        return false;
    memset(sMapTex.data, 0, sMapTex.size);
    C3D_TexSetFilter(&sMapTex, GPU_NEAREST, GPU_NEAREST);
    memset(sUpload, 0, TEX_W * TEX_H * sizeof(u32));
    C3D_TexSetFilter(&sTex, GPU_LINEAR, GPU_LINEAR);
    C3D_TexSetWrap(&sTex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    return true;
}

static void VideoExit(void)
{
    if (sText)
        C2D_TextBufDelete(sText);
    C2D_Fini();
    C3D_Fini();
    gfxExit();
}

static void Label(const char* s, float x, float y, float scale, u32 color, bool center)
{
    C2D_Text t;
    C2D_TextParse(&t, sText, s);
    C2D_TextOptimize(&t);
    if (center) {
        float w, h;
        C2D_TextGetDimensions(&t, scale, scale, &w, &h);
        x -= w / 2;
        y -= h / 2;
    }
    C2D_DrawText(&t, C2D_WithColor, x + 1, y + 1, 0.5f, scale, scale, C2D_Color32(0, 0, 0, 150));
    C2D_DrawText(&t, C2D_WithColor, x, y, 0.6f, scale, scale, color);
}

// ---- touch panel: Map, Items, Save --------------------------------------------

typedef struct Rect {
    int x, y, w, h;
} Rect;

static const Rect kView = { 208, 3, 106, 26 };
static const Rect kSave = { 8, 34, 149, 94 };
static const Rect kLoad = { 163, 34, 149, 94 };
static const Rect kSlots[3] = { { 8, 136, 98, 58 }, { 111, 136, 98, 58 }, { 214, 136, 98, 58 } };
static const Rect kTabs[3] = { { 0, 204, 106, 36 }, { 107, 204, 106, 36 }, { 214, 204, 106, 36 } };
static const Rect kMap = { 0, 24, 320, 142 };

enum { TAB_MAP, TAB_ITEMS, TAB_SAVE, TAB_COUNT };
static const char* const kTabNames[TAB_COUNT] = { "Map", "Items", "Save" };
static int sTab = TAB_MAP;
static bool sMapWhole; // the whole area instead of the rooms around Samus

enum { ACTION_NONE, ACTION_SAVE, ACTION_LOAD };
static int sSlot;
static bool sSlotUsed[3];
static int sAction;
static char sMessage[64];
static u64 sMessageUntil;

static void StatePath(char* out, size_t size, int slot)
{
    snprintf(out, size, BASE_DIR "state%d.bin", slot + 1);
}

static void Message(const char* text)
{
    snprintf(sMessage, sizeof(sMessage), "%s", text);
    sMessageUntil = sFrames + 150;
    sPanelDirty = true;
}

static u32 Shade(u32 rgb, float f)
{
    int c[3] = { (int)((rgb >> 16 & 255) * f), (int)((rgb >> 8 & 255) * f), (int)((rgb & 255) * f) };
    for (int i = 0; i < 3; i++)
        c[i] = c[i] > 255 ? 255 : c[i];
    return C2D_Color32((u8)c[0], (u8)c[1], (u8)c[2], 255);
}

static void Button(const Rect* r, u32 rgb, const char* text, float scale)
{
    const u32 hi = Shade(rgb, 1.12f), lo = Shade(rgb, 0.8f);
    C2D_DrawRectangle(r->x, r->y + 1, 0.2f, r->w, r->h - 2, hi, hi, lo, lo);
    C2D_DrawRectSolid(r->x + 1, r->y, 0.3f, r->w - 2, 1, Shade(rgb, 1.4f));
    C2D_DrawRectSolid(r->x + 1, r->y + r->h - 2, 0.3f, r->w - 2, 2, Shade(rgb, 0.55f));
    Label(text, r->x + r->w / 2.0f, r->y + r->h / 2.0f, scale, C2D_Color32(255, 255, 255, 255), true);
}

#define WHITE C2D_Color32(255, 255, 255, 255)
#define YELLOW C2D_Color32(255, 212, 50, 255)
#define DIM C2D_Color32(150, 156, 184, 255)
#define OFF C2D_Color32(92, 98, 124, 255)

// What the panel shows of the game; the panel is drawn again when it changes.
typedef struct Shown {
    bool inGame, blink;
    int area, x, y, energy, ammo[3], maxAmmo[3], maxEnergy, clock;
    u32 items, active;
    int goals;
    HostGoal goal[HOST_GOAL_MAX];
} Shown;
static Shown sShown;
static int sOutOfGame = 1000; // frames since the game was last in a room

// The map as last seen: the pause screen reuses the game's own copy.
static struct {
    u16 cells[PORT_MAP_SIZE * PORT_MAP_SIZE];
    const u8* tiles;
    const u16* palettes;
    unsigned tileCount, paletteCount;
    int area, x0, y0, x1, y1;
    bool valid, redraw;
} sMap = { .area = -1 };

static void MapUpdate(const struct PortGameStatus* s)
{
    if (!s->map || (s->area == sMap.area && sFrames % 8 != 0))
        return;
    if (sMap.valid && s->area == sMap.area && memcmp(sMap.cells, s->map, sizeof(sMap.cells)) == 0)
        return;
    memcpy(sMap.cells, s->map, sizeof(sMap.cells));
    sMap.tiles = s->mapTiles;
    sMap.tileCount = s->mapTileCount;
    sMap.palettes = s->mapPalettes;
    sMap.paletteCount = s->mapPaletteCount;
    sMap.area = s->area;
    sMap.x0 = s->mapMinX > 0 ? s->mapMinX - 1 : 0;
    sMap.y0 = s->mapMinY > 0 ? s->mapMinY - 1 : 0;
    sMap.x1 = s->mapMaxX + 2 < PORT_MAP_SIZE ? s->mapMaxX + 2 : PORT_MAP_SIZE;
    sMap.y1 = s->mapMaxY + 2 < PORT_MAP_SIZE ? s->mapMaxY + 2 : PORT_MAP_SIZE;
    sMap.valid = sMap.redraw = sPanelDirty = true;
}

// A map cell is 8 x 8 pixels, exactly one tile of the GPU's texture layout.
static void MapTexture(void)
{
    u16* out = sMapTex.data;

    sMap.redraw = false;
    for (int c = 0; c < PORT_MAP_SIZE * PORT_MAP_SIZE; c++, out += 64) {
        const u16 e = sMap.cells[c];
        const unsigned tile = e & 0x3FF, pal = (unsigned)(e >> 12) < sMap.paletteCount ? e >> 12 : 0;
        if (tile >= sMap.tileCount) {
            memset(out, 0, 128);
            continue;
        }
        const u8* gfx = sMap.tiles + tile * 32;
        for (int i = 0; i < 64; i++) {
            int x = (i & 1) | (i >> 1 & 2) | (i >> 2 & 4), y = (i >> 1 & 1) | (i >> 2 & 2) | (i >> 3 & 4);
            if (e & 0x400)
                x = 7 - x;
            if (e & 0x800)
                y = 7 - y;
            const int index = gfx[y * 4 + x / 2] >> (x & 1 ? 4 : 0) & 15;
            const u16 rgb = sMap.palettes[pal * 16 + index];
            out[i] = index ? (u16)((rgb & 31) << 11 | (rgb >> 5 & 31) << 6 | (rgb >> 10 & 31) << 1 | 1) : 0;
        }
    }
    C3D_TexFlush(&sMapTex);
}

static void ShownUpdate(void)
{
    const struct PortGameStatus* s = Port_ExtrasStatus();
    Shown n;

    MapUpdate(s);
    // Room changes and short scenes keep the last picture.
    if (s->area >= 0)
        sOutOfGame = 0;
    else if (sOutOfGame < 1000)
        sOutOfGame++;
    if (s->area < 0 && sOutOfGame < 30)
        return;

    memset(&n, 0, sizeof(n)); // compared as bytes below
    n.inGame = s->area >= 0;
    if (!n.inGame)
        sTab = TAB_MAP; // every game opens on the map
    if (n.inGame) {
        n.area = s->area;
        n.x = s->mapX;
        n.y = s->mapY;
        n.energy = s->energy;
        n.maxEnergy = s->maxEnergy;
        n.ammo[0] = s->missiles, n.maxAmmo[0] = s->maxMissiles;
#ifdef G3_HAS_SUPER_AMMO
        n.ammo[1] = s->superMissiles, n.maxAmmo[1] = s->maxSuperMissiles;
#endif
        n.ammo[2] = s->powerBombs, n.maxAmmo[2] = s->maxPowerBombs;
        n.items = s->items;
        n.active = s->itemsActive;
        // The game's clock, the blinking and the goals only matter on their tab.
        if (sTab != TAB_SAVE)
            n.clock = s->hours * 3600 + s->minutes * 60 + s->seconds;
        if (sTab == TAB_MAP) {
            n.blink = sFrames / 24 % 2;
            n.goals = Host3ds_Goals(s->area, n.goal);
        }
    }
    if (memcmp(&n, &sShown, sizeof(n)) != 0) {
        sShown = n;
        sPanelDirty = true;
    }
}

static void Box(float x, float y, float w, float h, float t, u32 c)
{
    C2D_DrawRectSolid(x, y, 0.4f, w, t, c);
    C2D_DrawRectSolid(x, y + h - t, 0.4f, w, t, c);
    C2D_DrawRectSolid(x, y, 0.4f, t, h, c);
    C2D_DrawRectSolid(x + w - t, y, 0.4f, t, h, c);
}

static float Clamp(float v, float lo, float hi)
{
    return v > hi ? hi : v < lo ? lo : v;
}

// One axis of the map: which part of [lo, hi) cells is seen, centred on `at`.
static void MapAxis(int lo, int hi, int at, int size, float cell, float* first, float* count)
{
    *count = Clamp(size / cell, 0, hi - lo);
    *first = Clamp(at + 0.5f - *count / 2, lo, hi - *count);
}

static void DrawMapTab(void)
{
    float vx, vy, vw, vh, cell = 16;
    const Shown* s = &sShown;

    C2D_DrawRectSolid(kMap.x, kMap.y, 0.2f, kMap.w, kMap.h, C2D_Color32(6, 8, 22, 255));
    if (!sMap.valid || sMap.area != s->area) {
        Label("No map here", 160, kMap.y + kMap.h / 2, 0.6f, DIM, true);
    } else {
        if (sMapWhole) {
            const float fx = (float)kMap.w / (sMap.x1 - sMap.x0), fy = (float)kMap.h / (sMap.y1 - sMap.y0);
            cell = Clamp(fx < fy ? fx : fy, 4, 16);
        }
        MapAxis(sMap.x0, sMap.x1, s->x, kMap.w, cell, &vx, &vw);
        MapAxis(sMap.y0, sMap.y1, s->y, kMap.h, cell, &vy, &vh);
        const float ox = (int)(kMap.x + (kMap.w - vw * cell) / 2), oy = (int)(kMap.y + (kMap.h - vh * cell) / 2);
        const float n = PORT_MAP_SIZE, k = cell / 8;
        const Tex3DS_SubTexture sub = { (u16)(vw * 8 + 0.5f), (u16)(vh * 8 + 0.5f), vx / n,
                                        1 - vy / n, (vx + vw) / n, 1 - (vy + vh) / n };
        const C2D_Image img = { &sMapTex, &sub };

        // Uneven steps would drop lines of the tiles without the filter.
        C3D_TexSetFilter(&sMapTex, cell == 16 ? GPU_NEAREST : GPU_LINEAR, cell == 16 ? GPU_NEAREST : GPU_LINEAR);
        C2D_DrawImageAt(img, ox, oy, 0.3f, NULL, k, k);

        for (int i = 0; i < s->goals; i++) {
            if (s->goal[i].x < 0)
                continue;
            // A goal outside the picture sits at its edge.
            const float gx = Clamp(s->goal[i].x, vx, vx + vw - 1), gy = Clamp(s->goal[i].y, vy, vy + vh - 1);
            const float x = ox + (gx - vx) * cell, y = oy + (gy - vy) * cell;
            Box(x - 2, y - 2, cell + 4, cell + 4, 2, s->blink ? YELLOW : C2D_Color32(230, 110, 20, 255));
            C2D_DrawRectSolid(x + cell / 2 - 2, y + cell / 2 - 2, 0.4f, 4, 4, YELLOW);
        }
        if (s->x >= vx - 0.5f && s->x < vx + vw && s->y >= vy - 0.5f && s->y < vy + vh) {
            const float x = ox + (s->x - vx) * cell, y = oy + (s->y - vy) * cell;
            if (s->blink)
                C2D_DrawRectSolid(x + 1, y + 1, 0.45f, cell - 2, cell - 2, C2D_Color32(255, 70, 110, 255));
            Box(x - 1, y - 1, cell + 2, cell + 2, cell > 10 ? 2 : 1, WHITE);
        }
    }

    // Goals: every place once.
    char line[96] = "";
    for (int i = 0; i < s->goals; i++) {
        if (strstr(line, s->goal[i].place))
            continue;
        const size_t used = strlen(line);
        snprintf(line + used, sizeof(line) - used, "%s%s", used ? ", " : "Go to: ", s->goal[i].place);
    }
    Label(line[0] ? line : "No goal marked yet", 8, 168, 0.48f, line[0] ? YELLOW : OFF, false);
    Label(sMapWhole ? "Tap: closer" : "Tap: whole map", 268, 176, 0.42f, DIM, true);

    snprintf(line, sizeof(line), "Energy %02d", s->energy % 100);
    Label(line, 8, 185, 0.46f, WHITE, false);
    const int tanks = s->maxEnergy / 100;
    for (int i = 0; i < tanks && i < 20; i++)
        C2D_DrawRectSolid(80 + i % 10 * 8, tanks > 10 ? 186 + i / 10 * 8 : 190, 0.4f, 6, 6,
                          i < s->energy / 100 ? C2D_Color32(255, 110, 190, 255) : OFF);
    static const char* const kAmmo[3] = { "M", "S", "P" };
    line[0] = 0;
    for (int i = 0; i < 3; i++) {
        const size_t used = strlen(line);
        if (s->maxAmmo[i] > 0)
            snprintf(line + used, sizeof(line) - used, "%s%s %d", used ? "   " : "", kAmmo[i], s->ammo[i]);
    }
    Label(line, 172, 185, 0.46f, WHITE, false);
}

static void DrawItemsTab(void)
{
    static const char* const kAmmo[3] = { "Missiles", "Super Missiles", "Power Bombs" };
    const Shown* s = &sShown;
    const int rows = (kHostItemCount + 1) / 2;
    const float step = 134.0f / rows;
    char line[48];
    int n = 1;

    snprintf(line, sizeof(line), "Energy  %d / %d", s->energy, s->maxEnergy);
    Label(line, 10, 27, 0.46f, WHITE, false);
    for (int i = 0; i < 3; i++) {
        if (s->maxAmmo[i] == 0)
            continue;
        snprintf(line, sizeof(line), "%s  %d / %d", kAmmo[i], s->ammo[i], s->maxAmmo[i]);
        Label(line, n % 2 ? 166 : 10, 27 + n / 2 * 17, 0.46f, WHITE, false);
        n++;
    }
    C2D_DrawRectSolid(8, 63, 0.3f, 304, 1, OFF);
    for (int i = 0; i < kHostItemCount; i++) {
        const float x = i % 2 ? 166 : 10, y = 67 + i / 2 * step;
        const bool have = s->items & kHostItems[i].bit, on = s->active & kHostItems[i].bit;
        C2D_DrawRectSolid(x, y + 4, 0.4f, 7, 7, on ? C2D_Color32(110, 230, 90, 255) : have ? DIM : C2D_Color32(48, 52, 74, 255));
        snprintf(line, sizeof(line), "%s%s", have ? kHostItems[i].name : "- - -", have && !on ? " (off)" : "");
        Label(line, x + 13, y, 0.44f, on ? WHITE : have ? DIM : OFF, false);
    }
}

static void DrawSaveTab(void)
{
    char line[32];

    snprintf(line, sizeof(line), "Screen: %s", kViews[sView].name);
    Button(&kView, 0x5A5E78, line, 0.44f);
    Button(&kSave, 0x55A83A, "Save", 0.8f);
    Button(&kLoad, 0x2F9DBD, "Load", 0.8f);
    for (int i = 0; i < 3; i++) {
        snprintf(line, sizeof(line), "Slot %d: %s", i + 1, sSlotUsed[i] ? "saved" : "empty");
        Button(&kSlots[i], i == sSlot ? 0xD0982C : 0x404458, line, 0.46f);
    }
}

// Before a game starts there is nothing to show but the Save tab.
static int TabShown(void)
{
    return sShown.inGame ? sTab : TAB_SAVE;
}

static void DrawPanel(void)
{
    const int tab = TabShown();
    const u32 a = Shade(G3_PANEL_COLOR, 1.0f), b = Shade(G3_PANEL_COLOR, 0.35f);
    char line[32];

    C2D_TargetClear(sBottom, a);
    C2D_SceneBegin(sBottom);
    C2D_DrawRectangle(0, 0, 0.1f, 320, 240, a, a, b, b);
    if (sMessage[0])
        Label(sMessage, 8, 4, 0.5f, WHITE, false);
    else
        Label(tab == TAB_SAVE ? G3_TITLE : Host3ds_AreaName(sShown.area), 8, 3, tab == TAB_SAVE ? 0.5f : 0.6f, YELLOW, false);
    if (tab != TAB_SAVE) {
        snprintf(line, sizeof(line), "%d:%02d:%02d", sShown.clock / 3600, sShown.clock / 60 % 60, sShown.clock % 60);
        Label(line, 286, 13, 0.48f, DIM, true);
    }
    if (tab == TAB_MAP)
        DrawMapTab();
    else if (tab == TAB_ITEMS)
        DrawItemsTab();
    else
        DrawSaveTab();
    for (int i = 0; i < TAB_COUNT; i++)
        Button(&kTabs[i], i == tab ? 0xD0982C : sShown.inGame ? 0x404458 : 0x262838, kTabNames[i], 0.62f);
}

static bool Inside(const Rect* r, const touchPosition* t)
{
    return t->px >= r->x && t->px < r->x + r->w && t->py >= r->y && t->py < r->y + r->h;
}

static void PanelInput(u32 down)
{
    touchPosition t;

    if (sMessage[0] && sFrames >= sMessageUntil) {
        sMessage[0] = 0;
        sPanelDirty = true;
    }
    if (!(down & KEY_TOUCH))
        return;
    hidTouchRead(&t);
    for (int i = 0; i < TAB_COUNT; i++) {
        if (!Inside(&kTabs[i], &t))
            continue;
        if (!sShown.inGame && i != TAB_SAVE)
            Message("Start a game to see this");
        else
            sTab = i;
        sPanelDirty = true;
        return;
    }
    if (TabShown() == TAB_MAP && Inside(&kMap, &t)) {
        sMapWhole = !sMapWhole;
        sPanelDirty = true;
    }
    if (TabShown() != TAB_SAVE)
        return;
    for (int i = 0; i < 3; i++) {
        if (Inside(&kSlots[i], &t)) {
            sSlot = i;
            sPanelDirty = true;
        }
    }
    if (Inside(&kView, &t)) {
        sView = (sView + 1) % VIEW_COUNT;
        sViewChanged = sPanelDirty = true;
    }
    if (Inside(&kSave, &t))
        sAction = ACTION_SAVE;
    else if (Inside(&kLoad, &t))
        sAction = ACTION_LOAD;
}

// Writes through a temporary file, so a crash never leaves half a file.
static bool WriteFile(const char* path, const void* data, size_t size)
{
    char tmp[128];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE* f = fopen(tmp, "wb");
    if (!f)
        return false;
    bool ok = fwrite(data, 1, size, f) == size;
    if (fclose(f) != 0)
        ok = false;
    if (ok) {
        // The SD card's rename does not replace an existing file.
        remove(path);
        ok = rename(tmp, path) == 0;
    }
    return ok;
}

static void ViewLoad(void)
{
    char name[16] = "";
    FILE* f = fopen(VIEW_FILE, "r");

    if (f) {
        if (fscanf(f, "%15s", name) != 1)
            name[0] = 0;
        fclose(f);
    }
    for (int i = 0; i < VIEW_COUNT; i++) {
        if (strcasecmp(name, kViews[i].name) == 0)
            sView = i;
    }
    Port_WideSetWidth(kViews[sView].width);
}

// Between two frames, so a picture never changes width half way.
static void ViewApply(void)
{
    if (!sViewChanged)
        return;
    sViewChanged = false;
    Port_WideSetWidth(kViews[sView].width);
    WriteFile(VIEW_FILE, kViews[sView].name, strlen(kViews[sView].name));
    Port_Log("screen: %s", kViews[sView].name);
}

void Port_HostFrameBoundary(void)
{
    const int action = sAction;
    const size_t size = Port_StateSize();
    char path[128], text[64];

    if (action == ACTION_NONE)
        return;
    sAction = ACTION_NONE;
    StatePath(path, sizeof(path), sSlot);

    if (action == ACTION_LOAD && !sSlotUsed[sSlot]) {
        snprintf(text, sizeof(text), "Slot %d is empty", sSlot + 1);
        Message(text);
        return;
    }
    u8* buf = malloc(size);
    if (!buf) {
        Message("Not enough memory");
        return;
    }
    if (action == ACTION_SAVE) {
        Port_StateSave(buf);
        const bool ok = WriteFile(path, buf, size);
        if (ok)
            sSlotUsed[sSlot] = true;
        snprintf(text, sizeof(text), ok ? "Saved to slot %d" : "Could not write slot %d", sSlot + 1);
    } else {
        FILE* f = fopen(path, "rb");
        size_t got = f ? fread(buf, 1, size, f) : 0;
        if (f)
            fclose(f);
        const PortStateResult r = Port_StateLoad(buf, got);
        if (r == PORT_STATE_OK)
            snprintf(text, sizeof(text), "Loaded slot %d", sSlot + 1);
        else if (r == PORT_STATE_OTHER_BUILD)
            snprintf(text, sizeof(text), "Slot %d is from another version", sSlot + 1);
        else
            snprintf(text, sizeof(text), "Slot %d could not be read", sSlot + 1);
    }
    free(buf);
    Port_Log("state: %s", text);
    Message(text);
    sLastPresent = svcGetSystemTick(); // the SD card's time is not lag
    sDebt = 0;
}

// ---- PPU on two cores ---------------------------------------------------------

static Thread sWorker;
static LightEvent sWorkerGo, sWorkerDone;
static volatile bool sWorkerQuit;
static void (*sLineFunc)(void*, int);
static void* sLineArg;
static int sLineCount;
static volatile int sNextLine;
static u64 sPpuTicks;

static void RenderChunks(void)
{
    for (;;) {
        const int first = __atomic_fetch_add(&sNextLine, 8, __ATOMIC_RELAXED);
        if (first >= sLineCount)
            return;
        for (int l = first; l < first + 8 && l < sLineCount; l++)
            sLineFunc(sLineArg, l);
    }
}

static void WorkerMain(void* arg)
{
    (void)arg;
    for (;;) {
        LightEvent_Wait(&sWorkerGo);
        if (sWorkerQuit)
            return;
        __dmb();
        RenderChunks();
        __dmb();
        LightEvent_Signal(&sWorkerDone);
    }
}

// Called by the PPU (port/ppu/src/mode1.c) for the lines of one frame.
void Port_PpuParallel(void (*func)(void*, int), void* arg, int lines)
{
    const u64 t0 = svcGetSystemTick();

    sLineFunc = func;
    sLineArg = arg;
    sLineCount = lines;
    sNextLine = 0;
    __dmb();
    if (sWorker)
        LightEvent_Signal(&sWorkerGo);
    RenderChunks();
    if (sWorker)
        LightEvent_Wait(&sWorkerDone);
    __dmb();
    sPpuTicks += svcGetSystemTick() - t0;
}

bool Port_PpuSkipFrame(void)
{
    return sSkipRender;
}

static void WorkerInit(void)
{
    s32 prio = 0x30;

    if (!sNew3ds)
        return;
    LightEvent_Init(&sWorkerGo, RESET_ONESHOT);
    LightEvent_Init(&sWorkerDone, RESET_ONESHOT);
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    sWorker = threadCreate(WorkerMain, NULL, 32 * 1024, prio, 2, false);
    Port_Log("ppu: %s", sWorker ? "two cores" : "one core (no thread on core 2)");
}

static void WorkerExit(void)
{
    if (!sWorker)
        return;
    sWorkerQuit = true;
    LightEvent_Signal(&sWorkerGo);
    threadJoin(sWorker, U64_MAX);
    threadFree(sWorker);
    sWorker = NULL;
}

// ---- sound --------------------------------------------------------------------

// About 50 ms wait in the DSP. The rate moves by half a percent to keep that
// margin, so a slow frame does not leave a gap.
#define AUDIO_BUFS 8
#define AUDIO_FRAMES 1024
#define AUDIO_TARGET 3
#define AUDIO_MAX 6

static bool sAudioOk;
static ndspWaveBuf sWave[AUDIO_BUFS];
static s16* sAudioMem;
static int sNextBuf, sLevelSum, sLevelCount;
static float sRateFactor = 1.0f;
static u32 sUnderruns;

static void AudioInit(void)
{
    float mix[12] = { 1.0f, 1.0f };
    const Result rc = ndspInit();

    if (R_FAILED(rc)) {
        Port_Log("sound: ndspInit failed (0x%08lx); dump the DSP firmware from Rosalina", (unsigned long)rc);
        Message("No sound: dump DSP firmware");
        return;
    }
    sAudioMem = linearAlloc(AUDIO_BUFS * AUDIO_FRAMES * 4);
    if (!sAudioMem) {
        ndspExit();
        return;
    }
    memset(sAudioMem, 0, AUDIO_BUFS * AUDIO_FRAMES * 4);
    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    ndspChnReset(0);
    ndspChnSetInterp(0, NDSP_INTERP_LINEAR);
    ndspChnSetFormat(0, NDSP_FORMAT_STEREO_PCM16);
    ndspChnSetRate(0, (float)(PORT_AUDIO_RATE * REFRESH_HZ / 59.7275));
    ndspChnSetMix(0, mix);
    for (int i = 0; i < AUDIO_BUFS; i++) {
        sWave[i].data_pcm16 = sAudioMem + i * AUDIO_FRAMES * 2;
        sWave[i].status = NDSP_WBUF_DONE;
    }
    sAudioOk = true;
}

static int AudioQueued(void)
{
    int n = 0;
    for (int i = 0; i < AUDIO_BUFS; i++)
        n += sWave[i].status == NDSP_WBUF_QUEUED || sWave[i].status == NDSP_WBUF_PLAYING;
    return n;
}

static void AudioAdd(const s16* samples, int frames)
{
    ndspWaveBuf* b = &sWave[sNextBuf];

    if (b->status == NDSP_WBUF_QUEUED || b->status == NDSP_WBUF_PLAYING)
        return;
    if (samples)
        memcpy(b->data_pcm16, samples, (size_t)frames * 4);
    else
        memset(b->data_pcm16, 0, (size_t)frames * 4);
    DSP_FlushDataCache(b->data_pcm16, (u32)frames * 4);
    b->nsamples = (u32)frames;
    ndspChnWaveBufAdd(0, b);
    sNextBuf = (sNextBuf + 1) % AUDIO_BUFS;
}

void Port_HostQueueAudio(const int16_t* samples, int frames)
{
    if (!sAudioOk || frames <= 0)
        return;
    if (frames > AUDIO_FRAMES)
        frames = AUDIO_FRAMES;
    int queued = AudioQueued();
    if (queued >= AUDIO_MAX)
        return;
    if (queued == 0) {
        sUnderruns++;
        for (; queued < AUDIO_TARGET - 1; queued++)
            AudioAdd(NULL, frames);
    }
    AudioAdd(samples, frames);

    sLevelSum += queued + 1;
    if (++sLevelCount == 30) {
        const float level = sLevelSum / 30.0f;
        const float f = level < AUDIO_TARGET - 0.5f ? 0.995f : level > AUDIO_TARGET + 0.5f ? 1.005f : 1.0f;
        if (f != sRateFactor) {
            sRateFactor = f;
            ndspChnSetRate(0, (float)(PORT_AUDIO_RATE * REFRESH_HZ / 59.7275) * f);
        }
        sLevelSum = sLevelCount = 0;
    }
}

// ---- frame --------------------------------------------------------------------

static u64 sWorkStart;
static struct {
    u64 work, workMax, ppu;
    u32 frames, skipped, late;
} sPerf;

static void PerfFrame(void)
{
    const u64 work = svcGetSystemTick() - sWorkStart;

    sPerf.work += work;
    if (work > sPerf.workMax)
        sPerf.workMax = work;
    sPerf.late += work > FRAME_TICKS;
    sPerf.skipped += sSkipRender;
    sPerf.ppu += sPpuTicks;
    sPpuTicks = 0;
    // One line per half minute, for the first ten minutes.
    if (++sPerf.frames == 1800) {
        const double ms = 1000.0 / SYSCLOCK_ARM11 / sPerf.frames;
        if (sFrames < 36000)
            Port_Log("perf: cpu %.2f ms per frame (picture %.2f), worst %.1f, late %lu, skipped %lu, sound gaps %lu",
                     sPerf.work * ms, sPerf.ppu * ms, sPerf.workMax * 1000.0 / SYSCLOCK_ARM11, (unsigned long)sPerf.late,
                     (unsigned long)sPerf.skipped, (unsigned long)sUnderruns);
        memset(&sPerf, 0, sizeof(sPerf));
    }
}

static int sShownView;

static void DrawTop(int width)
{
    const float shown = (float)width;
    const Tex3DS_SubTexture sub = { (u16)width, GBA_SCREEN_HEIGHT, 0.0f, 1.0f, shown / TEX_W,
                                    1.0f - (float)GBA_SCREEN_HEIGHT / TEX_H };
    const C2D_Image img = { &sTex, &sub };
    // A picture drawn before a change of size still has the old width.
    const int view = width == kViews[sView].width ? sView : sShownView;
    const float sx = kViews[view].sx, sy = kViews[view].sy;

    sShownView = view;

    C2D_TargetClear(sTop, C2D_Color32(0, 0, 0, 255));
    C2D_SceneBegin(sTop);
    C2D_DrawImageAt(img, (TOP_W - shown * sx) / 2, (TOP_H - GBA_SCREEN_HEIGHT * sy) / 2, 0.5f, NULL, sx, sy);
}

bool Port_HostPresent(const uint32_t* abgr, int width, int height)
{
    PerfFrame();
    sFrames++;
    if (!aptMainLoop() || sQuit)
        return false;
    ViewApply();
    ShownUpdate();

    if (!sSkipRender) {
        // The PPU's 0xAABBGGRR is the byte-swapped order of a GPU RGBA8 texel.
        for (int y = 0; y < height; y++) {
            const u32* src = abgr + (size_t)y * width;
            u32* dst = sUpload + (size_t)y * TEX_W;
            for (int x = 0; x < width; x++)
                dst[x] = __builtin_bswap32(src[x]);
            dst[width] = dst[width - 1]; // for the filter at the edge
        }
        // One more row, for the same reason.
        memcpy(sUpload + (size_t)height * TEX_W, sUpload + (size_t)(height - 1) * TEX_W, TEX_W * sizeof(u32));
        GSPGPU_FlushDataCache(sUpload, (u32)(height + 1) * TEX_W * sizeof(u32));

        if (svcGetSystemTick() - sLastPresent < FRAME_TICKS)
            gspWaitForVBlank();
        C3D_FrameBegin(0);
        C3D_SyncDisplayTransfer(sUpload, GX_BUFFER_DIM(TEX_W, TEX_H), (u32*)sTex.data, GX_BUFFER_DIM(TEX_W, TEX_H),
                                GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(1) | GX_TRANSFER_RAW_COPY(0) |
                                    GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) |
                                    GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGBA8) |
                                    GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
        C2D_TextBufClear(sText);
        DrawTop(width);
        if (sPanelDirty) {
            sPanelDirty = false;
            if (sMap.redraw)
                MapTexture();
            DrawPanel();
        }
        C3D_FrameEnd(0);
    }

    // When the game falls a whole frame behind, the next picture is dropped
    // (never two in a row), so its speed and sound stay right.
    const u64 now = svcGetSystemTick();
    const bool skipped = sSkipRender;
    sDebt += (s64)(now - sLastPresent) - (s64)FRAME_TICKS;
    sLastPresent = now;
    if (sDebt < 0)
        sDebt = 0;
    if (sDebt > (s64)(6 * FRAME_TICKS))
        sDebt = (s64)(6 * FRAME_TICKS);
    sSkipRender = !skipped && sDebt > (s64)FRAME_TICKS;
    return true;
}

static u8 sSavePending[64 * 1024];
static size_t sSaveSize;
static int sSaveCountdown;

static void SaveFlush(void)
{
    if (sSaveSize == 0)
        return;
    if (!WriteFile(BASE_DIR G3_SAVE, sSavePending, sSaveSize)) {
        Port_Log("could not write " G3_SAVE);
        Message("Could not write the save file");
    }
    sSaveSize = 0;
}

void Port_HostWaitFrame(void)
{
    // The game writes its save over several frames: keep the last one.
    if (sSaveSize != 0 && --sSaveCountdown <= 0)
        SaveFlush();
    sWorkStart = svcGetSystemTick();
}

// ---- input --------------------------------------------------------------------

uint16_t Port_HostPollKeys(void)
{
    static const struct {
        u32 pad;
        u16 key;
    } map[] = {
        { KEY_A | KEY_X, PORT_KEY_A },
        { KEY_B | KEY_Y, PORT_KEY_B },
        { KEY_SELECT, PORT_KEY_SELECT },
        { KEY_START, PORT_KEY_START },
        { KEY_RIGHT, PORT_KEY_RIGHT },
        { KEY_LEFT, PORT_KEY_LEFT },
        { KEY_UP, PORT_KEY_UP },
        { KEY_DOWN, PORT_KEY_DOWN },
        { KEY_R | KEY_ZR, PORT_KEY_R },
        { KEY_L | KEY_ZL, PORT_KEY_L },
    };
    u16 keys = 0;

    hidScanInput();
    const u32 held = hidKeysHeld();
    PanelInput(hidKeysDown());
    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
        if (held & map[i].pad)
            keys |= map[i].key;
    }
    if ((keys & (PORT_KEY_LEFT | PORT_KEY_RIGHT)) == (PORT_KEY_LEFT | PORT_KEY_RIGHT))
        keys &= ~(PORT_KEY_LEFT | PORT_KEY_RIGHT);
    if ((keys & (PORT_KEY_UP | PORT_KEY_DOWN)) == (PORT_KEY_UP | PORT_KEY_DOWN))
        keys &= ~(PORT_KEY_UP | PORT_KEY_DOWN);
    return keys;
}

void Port_HostRumble(float low, float high, float pulse, int pulseMs)
{
    (void)low, (void)high, (void)pulse, (void)pulseMs; // no motor
}

// ---- files --------------------------------------------------------------------

// Full-screen text until START (false) or A (true: try again).
static bool MessageScreen(const char* title, const char* body, bool retry)
{
    while (aptMainLoop()) {
        hidScanInput();
        const u32 down = hidKeysDown();
        if (down & KEY_START)
            return false;
        if (retry && (down & KEY_A))
            return true;
        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
        C2D_TextBufClear(sText);
        C2D_TargetClear(sTop, Shade(G3_PANEL_COLOR, 0.6f));
        C2D_SceneBegin(sTop);
        Label(title, 16, 16, 0.75f, C2D_Color32(255, 212, 50, 255), false);
        Label(body, 16, 56, 0.52f, C2D_Color32(255, 255, 255, 255), false);
        C2D_TargetClear(sBottom, Shade(G3_PANEL_COLOR, 0.6f));
        C2D_SceneBegin(sBottom);
        Label(retry ? "A: try again     START: quit" : "START: quit", 16, 100, 0.6f,
              C2D_Color32(255, 255, 255, 255), false);
        C3D_FrameEnd(0);
    }
    return false;
}

void Host3ds_Fatal(const char* text)
{
    MessageScreen(G3_TITLE " stopped", text, false);
    exit(1);
}

static uint8_t* ReadAll(const char* path, size_t* size)
{
    FILE* f = fopen(path, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    const long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t* data = len > 0 && len <= 32 * 1024 * 1024 ? malloc((size_t)len) : NULL;
    if (data && fread(data, 1, (size_t)len, f) != (size_t)len) {
        free(data);
        data = NULL;
    }
    fclose(f);
    *size = data ? (size_t)len : 0;
    return data;
}

// Any .gba file in the game's folder; the first one that is the right game.
static uint8_t* FindRom(size_t* size, const char** why)
{
    uint8_t* found = NULL;
    DIR* d = opendir(BASE_DIR);
    struct dirent* e;

    while (d && !found && (e = readdir(d)) != NULL) {
        const char* dot = strrchr(e->d_name, '.');
        char path[400];
        if (!dot || strcasecmp(dot, ".gba") != 0 || e->d_name[0] == '.')
            continue;
        snprintf(path, sizeof(path), BASE_DIR "%s", e->d_name);
        found = ReadAll(path, size);
        if (!found) {
            *why = "The .gba file could not be read.";
            continue;
        }
        const PortRomStatus s = Port_CheckRom(found, *size);
        if (s != PORT_ROM_OK) {
            Port_Log("%s: %s", e->d_name, Port_RomStatusText(s));
            *why = Port_RomStatusText(s);
            free(found);
            found = NULL;
        }
    }
    if (d)
        closedir(d);
    return found;
}

uint8_t* Port_HostLoadRom(size_t* size, const char* error)
{
    for (;;) {
        const char* why = error ? error : "No .gba file was found.";
        uint8_t* rom = error ? NULL : FindRom(size, &why);
        char body[320];
        if (rom)
            return rom;
        error = NULL;
        snprintf(body, sizeof(body), "%s\n\nCopy your own USA ROM (.gba) to the SD card:\n\n/3ds/" G3_DIR "/", why);
        if (!MessageScreen(G3_TITLE, body, true))
            return NULL;
    }
}

void Port_HostRomAccepted(const uint8_t* rom, size_t size)
{
    (void)rom, (void)size;
}

void Port_HostLoadSave(uint8_t* data, size_t size)
{
    size_t got;
    uint8_t* f = ReadAll(BASE_DIR G3_SAVE, &got);

    if (!f) // a write cut off between its two last steps
        f = ReadAll(BASE_DIR G3_SAVE ".tmp", &got);
    if (!f)
        return;
    memcpy(data, f, got < size ? got : size);
    free(f);
}

void Port_HostWriteSave(const uint8_t* data, size_t size)
{
    if (size > sizeof(sSavePending))
        size = sizeof(sSavePending);
    memcpy(sSavePending, data, size);
    sSaveSize = size;
    sSaveCountdown = 20;
}

// ---- start and end --------------------------------------------------------------

static aptHookCookie sAptCookie;

static void OnApt(APT_HookType hook, void* arg)
{
    (void)arg;
    if (hook == APTHOOK_ONSUSPEND || hook == APTHOOK_ONSLEEP)
        SaveFlush();
    if (hook == APTHOOK_ONRESTORE || hook == APTHOOK_ONWAKEUP) {
        sPanelDirty = true;
        sLastPresent = svcGetSystemTick();
        sDebt = 0;
    }
}

bool Port_HostInit(const PortHostConfig* cfg)
{
    (void)cfg;
    mkdir("sdmc:/3ds", 0777);
    mkdir(BASE_DIR, 0777);
    sLog = fopen(BASE_DIR "log.txt", "w");
    if (!VideoInit())
        return false;
    APT_CheckNew3DS(&sNew3ds);
    osSetSpeedupEnable(true);
    Port_Log(G3_TITLE ", %s 3DS", sNew3ds ? "New" : "Old");
    aptHook(&sAptCookie, OnApt, NULL);
    for (int i = 0; i < 3; i++) {
        char path[128];
        struct stat st;
        StatePath(path, sizeof(path), i);
        sSlotUsed[i] = stat(path, &st) == 0;
    }
#ifdef G3_WARP_ENV
    { // testing: warp.txt holds the port's own room / scene list, then a goal number
        size_t n;
        uint8_t* t = ReadAll(BASE_DIR "warp.txt", &n);
        if (t) {
            char list[128] = "";
            memcpy(list, t, n < 127 ? n : 127);
            const char* goal = strchr(list, '\n');
            gHostTestGoal = goal ? atoi(goal + 1) : 0;
            list[strcspn(list, "\r\n")] = 0;
            setenv(G3_WARP_ENV, list, 1);
            free(t);
        }
    }
#endif
    AudioInit();
    WorkerInit();
    ViewLoad();
    sLastPresent = sWorkStart = svcGetSystemTick();
    return true;
}

void Port_HostShutdown(void)
{
    SaveFlush();
    WorkerExit();
    if (sAudioOk) {
        ndspChnReset(0);
        ndspExit();
    }
    aptUnhook(&sAptCookie);
    VideoExit();
    if (sLog)
        fclose(sLog);
    sLog = NULL;
}

int main(int argc, char** argv)
{
    return Port_Main(argc, argv);
}
