// field_wide_rooms.c - see field_wide_rooms.h.
#include "field_wide_rooms.h"
#include "field_ram.h"
#include <stdlib.h>
#include <string.h>

// One rectangle of a room, in 8-px cells: a room is one or more. `with`: the rooms the SNES shows together with it, as bits.
typedef struct { uint8_t x0, y0, x1, y1, room; uint16_t with; } RoomPiece;
typedef struct { uint16_t loc, first; uint8_t n, emptyX, emptyY; } RoomMap;   // emptyX, emptyY: a 16-px cell with nothing in it

// Written by tools/wide_rooms.py from the maps (`write`; the check `wide-rooms-table-is-the-maps` derives it again): rules in
// the tool, no byte of the map here. Not by hand.
// [wide_rooms.py
static const RoomPiece kPieces[] = {
  // 003
  {7,11,25,27, 0, 0x1}, {7,42,27,66, 1, 0x2}, {3,82,27,105, 2, 0x4},
  // 015 026 04F 078
  {0,0,14,26, 0, 0x1}, {106,1,127,23, 1, 0x2}, {41,5,85,69, 2, 0xC}, {85,59,111,111, 3, 0xC}, {15,63,41,111, 3, 0xC},
  {41,71,85,111, 3, 0xC},
  // 01C 05A 15B
  {0,0,96,30, 0, 0x1}, {0,30,96,62, 1, 0x2}, {0,62,96,94, 2, 0x4}, {0,94,96,126, 3, 0x8}, {0,126,96,128, 4, 0x10},
  // 01D
  {1,3,31,25, 0, 0x1}, {1,31,29,55, 1, 0x3},
  // 02F
  {14,10,76,41, 0, 0x1}, {92,12,123,70, 1, 0x2}, {14,54,46,113, 2, 0x4}, {63,84,126,115, 3, 0x8},
  // 042
  {3,31,59,63, 0, 0x1}, {35,65,61,125, 1, 0x2},
  // 044
  {87,3,109,25, 0, 0xF}, {111,7,121,29, 1, 0xB}, {67,11,83,33, 2, 0xD}, {83,27,112,65, 3, 0xF},
  {82,31,125,63, 3, 0xF}, {67,35,82,63, 3, 0xF}, {67,65,95,103, 4, 0x10},
  // 047
  {15,4,59,35, 0, 0x1}, {75,4,119,35, 1, 0x2}, {1,52,12,67, 2, 0xC}, {15,52,59,83, 3, 0xC}, {75,52,119,83, 4, 0x10},
  {15,98,71,113, 5, 0x20}, {87,98,105,117, 6, 0x40}, {120,100,128,124, 7, 0xC0},
  // 048
  {71,2,95,25, 0, 0x5}, {111,2,127,23, 1, 0x2}, {17,6,71,39, 2, 0x5}, {71,26,93,39, 2, 0x5}, {17,52,51,85, 3, 0xC},
  {69,52,103,85, 4, 0x14}, {120,52,128,66, 5, 0x30},
  // 049
  {83,27,112,65, 0, 0x1}, {82,31,125,63, 0, 0x1}, {67,35,82,63, 0, 0x1}, {67,65,95,103, 1, 0x6},
  {69,105,91,125, 2, 0x6},
  // 054 17B 1D0
  {13,4,81,57, 0, 0x1}, {0,62,12,76, 1, 0x2},
  // 06D 12E
  {17,11,73,35, 0, 0x1}, {91,11,127,49, 1, 0x2}, {17,47,75,91, 2, 0x4}, {97,63,119,87, 3, 0x8},
  {17,101,37,123, 4, 0x10}, {55,103,75,123, 5, 0x20}, {90,108,128,128, 6, 0x40},
  // 06E 12F
  {116,0,128,48, 0, 0x9}, {17,1,29,21, 1, 0x12}, {53,1,65,21, 2, 0x24}, {85,1,113,55, 3, 0xC9},
  {13,23,33,57, 4, 0x12}, {51,23,67,53, 5, 0x24}, {95,57,107,75, 6, 0x2C8}, {109,57,121,75, 7, 0x2C8},
  {21,69,83,123, 8, 0x700}, {91,77,125,123, 9, 0x3C0}, {0,80,18,124, 10, 0x500}, {8,124,10,128, 10, 0x500},
  {0,124,6,128, 11, 0x800}, {12,124,18,128, 12, 0x1000},
  // 082
  {41,1,119,73, 0, 0x3}, {41,75,119,93, 1, 0x3}, {106,117,126,126, 2, 0x4},
  // 0AB
  {65,54,77,87, 0, 0x1}, {87,84,127,125, 1, 0x2},
  // 0C3
  {10,2,60,33, 0, 0x1}, {74,2,112,34, 1, 0x2}, {0,42,66,74, 2, 0x4}, {77,46,118,71, 3, 0x8}, {96,84,128,128, 4, 0x10},
  {10,88,86,126, 5, 0x20},
  // 0C4
  {0,0,64,60, 0, 0x1}, {0,74,64,124, 1, 0x2},
  // 0CB
  {99,2,123,49, 0, 0x1}, {124,62,126,64, 1, 0x3},
  // 0CE
  {106,1,127,23, 0, 0x1}, {41,5,85,69, 1, 0x6}, {85,59,111,111, 2, 0x6}, {15,63,41,111, 2, 0x6},
  {41,71,85,111, 2, 0x6},
  // 0D7
  {33,2,63,91, 0, 0x1}, {31,93,35,96, 1, 0x2}, {37,93,41,96, 2, 0x4},
  // 0DE
  {98,64,127,87, 0, 0x1}, {98,98,128,123, 1, 0x3},
  // 0EB
  {80,0,126,100, 0, 0x1}, {66,68,82,114, 1, 0x2}, {82,104,90,114, 1, 0x2},
  // 0FB
  {4,2,60,93, 0, 0x1}, {3,50,61,66, 0, 0x1}, {0,88,4,96, 1, 0x2}, {60,88,64,96, 2, 0x5},
  // 100
  {4,0,96,96, 0, 0x1}, {4,98,32,124, 1, 0x2},
  // 10C
  {0,2,52,88, 0, 0x1}, {10,52,94,96, 0, 0x1}, {52,2,94,32, 1, 0x6}, {52,34,96,44, 2, 0x7}, {2,88,8,94, 3, 0x8},
  // 10D
  {0,2,52,88, 0, 0x1}, {10,52,94,96, 0, 0x1}, {52,2,94,32, 1, 0x2},
  // 114
  {0,0,33,38, 0, 0x1}, {35,0,61,30, 1, 0x2},
  // 11D
  {2,34,32,126, 0, 0x1}, {32,64,96,96, 1, 0x6}, {60,96,70,99, 1, 0x6}, {32,96,60,126, 2, 0x6}, {70,96,96,126, 2, 0x6},
  {60,99,70,122, 2, 0x6},
  // 129 12C
  {85,1,113,55, 0, 0x1}, {95,57,107,75, 1, 0x2}, {109,57,121,75, 2, 0x4},
  // 13C
  {93,30,128,125, 0, 0x1}, {63,32,93,75, 0, 0x1}, {32,64,63,92, 0, 0x1}, {1,96,93,128, 1, 0x2},
  // 141
  {93,30,128,125, 0, 0x1}, {63,32,93,75, 0, 0x1}, {32,64,63,92, 0, 0x1}, {33,34,63,63, 1, 0x2},
  // 182
  {0,0,96,128, 0, 0x1}, {96,0,128,56, 0, 0x1}, {96,116,128,128, 0, 0x1}, {96,60,128,113, 1, 0x2},
  // 196
  {17,12,47,35, 0, 0x1}, {62,12,93,35, 1, 0x2}, {17,52,47,75, 2, 0x4}, {63,52,93,75, 3, 0x8}, {63,93,93,117, 4, 0x10},
  {17,94,48,117, 5, 0x20},
  // 197
  {5,36,35,63, 0, 0x5}, {61,36,91,63, 1, 0x6}, {1,64,95,114, 2, 0xF}, {3,114,37,125, 2, 0xF}, {59,114,93,125, 2, 0xF},
  {45,114,51,125, 3, 0xC},
  // 19C
  {0,0,8,6, 0, 0x1}, {56,1,64,6, 1, 0x2}, {8,2,56,59, 2, 0x4}, {5,18,63,43, 2, 0x4},
  // 1A9
  {0,0,33,38, 0, 0x1}, {38,34,58,60, 1, 0x2},
  // 1D4 1E0 1E6 1E7 1E8 1E9
  {5,5,29,27, 0, 0x1}, {3,39,31,61, 1, 0x2}, {7,71,27,97, 2, 0x4}, {0,122,14,128, 3, 0x8},
  // 1E2 1E3 1E4 1E5
  {67,2,93,29, 0, 0xB}, {99,2,125,29, 1, 0x3}, {7,6,25,25, 2, 0x4}, {39,6,57,25, 3, 0x9}, {3,36,29,59, 4, 0x34},
  {35,36,61,59, 5, 0x139}, {75,36,85,59, 6, 0x141}, {107,36,117,59, 7, 0x182}, {64,64,128,96, 8, 0x5E0},
  {5,68,25,89, 9, 0x230}, {39,68,59,89, 10, 0x530},
};
static const RoomMap kMaps[] = {
  { 0x003, 0, 3, 5, 58 }, { 0x015, 3, 6, 9, 18 }, { 0x026, 3, 6, 9, 18 }, { 0x04F, 3, 6, 9, 18 },
  { 0x078, 3, 6, 9, 18 }, { 0x01C, 9, 5, 24, 29 }, { 0x05A, 9, 5, 24, 29 }, { 0x15B, 9, 5, 24, 29 },
  { 0x01D, 14, 2, 10, 29 }, { 0x02F, 16, 4, 34, 30 }, { 0x042, 20, 2, 53, 54 }, { 0x044, 22, 7, 53, 54 },
  { 0x047, 29, 8, 31, 23 }, { 0x048, 37, 7, 55, 19 }, { 0x049, 44, 5, 53, 54 }, { 0x054, 49, 2, 17, 35 },
  { 0x17B, 49, 2, 17, 35 }, { 0x1D0, 49, 2, 17, 35 }, { 0x06D, 51, 7, 43, 47 }, { 0x12E, 51, 7, 43, 47 },
  { 0x06E, 58, 14, 20, 5 }, { 0x12F, 58, 14, 20, 5 }, { 0x082, 72, 3, 23, 54 }, { 0x0AB, 75, 2, 47, 30 },
  { 0x0C3, 77, 6, 7, 22 }, { 0x0C4, 83, 2, 27, 32 }, { 0x0CB, 85, 2, 13, 27 }, { 0x0CE, 87, 5, 9, 18 },
  { 0x0D7, 92, 3, 2, 45 }, { 0x0DE, 95, 2, 28, 30 }, { 0x0EB, 97, 3, 59, 19 }, { 0x0FB, 100, 4, 4, 45 },
  { 0x100, 104, 2, 53, 50 }, { 0x10C, 106, 5, 22, 4 }, { 0x10D, 111, 3, 22, 4 }, { 0x114, 114, 2, 6, 25 },
  { 0x11D, 116, 6, 31, 29 }, { 0x129, 122, 3, 20, 5 }, { 0x12C, 122, 3, 20, 5 }, { 0x13C, 125, 4, 32, 45 },
  { 0x141, 129, 4, 32, 45 }, { 0x182, 133, 4, 33, 39 }, { 0x196, 137, 6, 27, 41 }, { 0x197, 143, 6, 23, 30 },
  { 0x19C, 149, 4, 5, 28 }, { 0x1A9, 153, 2, 6, 25 }, { 0x1D4, 155, 4, 23, 8 }, { 0x1E0, 155, 4, 23, 8 },
  { 0x1E6, 155, 4, 23, 8 }, { 0x1E7, 155, 4, 23, 8 }, { 0x1E8, 155, 4, 23, 8 }, { 0x1E9, 155, 4, 23, 8 },
  { 0x1E2, 159, 11, 47, 18 }, { 0x1E3, 159, 11, 47, 18 }, { 0x1E4, 159, 11, 47, 18 }, { 0x1E5, 159, 11, 47, 18 },
};
// wide_rooms.py]

enum { ROOMS_MAX = 16, CELLS = 128,
       ROOM_LINES_SEEN = 8,  // px of a second room that stay in the SNES's own view, the bottom lines alone drawn
       ROOM_ENTERED = 64 };   // px of a second room in the view: a script's camera goes over to it (tools/wide_rooms.py ENTERED)
static uint8_t g_away[CELLS * CELLS];
static int g_awayOn;

int fieldRoomsAwayAt(int x, int y) {
  return g_awayOn && x >= 0 && y >= 0 && x < CELLS * 8 && y < CELLS * 8 && g_away[y / 8 * CELLS + x / 8];
}

static int least(int a, int b) { return a < b ? a : b; }
static int most(int a, int b) { return a > b ? a : b; }

// The rooms to draw: the one the SNES's view (256 x 211 from line camy + 1) holds most of, any other it holds enough of, and
// what goes with them. None in it (a script's camera out in the empty cells): all. For the bottom lines alone (`how`) the
// view is the SNES's, so what it shows of another room stays but for a border of a few pixels.
static unsigned roomsShown(const RoomPiece* p, int n, int camx, int camy, int how) {
  struct { int x0, y0, x1, y1, deep; unsigned with; } room[ROOMS_MAX];
  for (int r = 0; r < ROOMS_MAX; r++) { room[r].x0 = room[r].y0 = CELLS; room[r].x1 = room[r].y1 = room[r].deep = 0; room[r].with = 0; }
  int deepest = 0;
  for (int k = 0; k < n; k++) {
    const int r = p[k].room;
    room[r].x0 = least(room[r].x0, p[k].x0); room[r].y0 = least(room[r].y0, p[k].y0);
    room[r].x1 = most(room[r].x1, p[k].x1); room[r].y1 = most(room[r].y1, p[k].y1); room[r].with = p[k].with;
    const int w = least(p[k].x1 * 8, camx + 256) - most(p[k].x0 * 8, camx);
    const int h = least(p[k].y1 * 8, camy + 1 + 211) - most(p[k].y0 * 8, camy + 1);
    room[r].deep = most(room[r].deep, least(w, h)); deepest = most(deepest, room[r].deep);
  }
  unsigned on = 0;
  for (int r = 0; deepest && r < ROOMS_MAX; r++) {
    const int size = least(room[r].x1 - room[r].x0, room[r].y1 - room[r].y0) * 8;
    const int enough = how == ROOMS_LINES ? ROOM_LINES_SEEN : least(least(ROOM_ENTERED, size), deepest);
    if (room[r].with && room[r].deep >= enough) on |= room[r].with;
  }
  return on ? on : ~0u;
}

int fieldRoomsApply(const Field* f, const uint8_t* page, int camx, int camy, int how) {
  if (!f->sd) return 0;
  const RoomMap* m = NULL;
  if (how != ROOMS_ALL && page)
    for (size_t k = 0; k < sizeof kMaps / sizeof kMaps[0]; k++) if (kMaps[k].loc == f->loc) m = &kMaps[k];
  g_awayOn = 0;
  if (!m) return CtFieldSceneSetAway(f->sd, NULL, 0, 0, 0, 0);
  const RoomPiece* p = kPieces + m->first;
  const unsigned on = roomsShown(p, m->n, camx, camy, how);
  unsigned all = 0;
  for (int k = 0; k < m->n; k++) all |= 1u << p[k].room;
  if ((on & all) == all) return CtFieldSceneSetAway(f->sd, NULL, 0, 0, 0, 0);
  g_awayOn = 1;
  const int layers = 7 & ~((page[FR_LAYER_MAP_BUILT] | page[FR_LAYER_DETACHED]) & 6);   // (a background of its own goes on)
  const uint32_t key = 0x80000000u | (uint32_t)layers << 28 | (uint32_t)(m - kMaps) << 16 | (on & all);
  static uint32_t made;
  if (made != key) {
    memset(g_away, 0, sizeof g_away);
    for (int pass = 0; pass < 2; pass++)            // (a shown room's cells win: one may stand inside another's rectangle)
      for (int k = 0; k < m->n; k++) {
        if ((int)(on >> p[k].room & 1) != pass) continue;
        for (int y = p[k].y0; y < p[k].y1; y++) memset(g_away + y * CELLS + p[k].x0, !pass, p[k].x1 - p[k].x0);
      }
    made = key;
  }
  return CtFieldSceneSetAway(f->sd, g_away, key, layers, m->emptyX, m->emptyY);
}
