// field_wide_crowd.c - see field_wide_crowd.h. The Steam release's margins are one still picture, so a crowd that moves in the
// room stood still past its edge. Its second picture is made here from the margins' own pixels: each head goes down a pixel or
// two inside its outline while the room's tile record it follows shows another picture than its resting one, and what it
// uncovers takes the pixel over it. docs/WIDESCREEN.md, "Scene adjustments".
#include "field_wide_crowd.h"
#include "field_ram.h"
#include "bank7f_ram.h"
#include <stdlib.h>
#include <string.h>

typedef struct { int8_t x, y; } CrowdPoint;
typedef struct {
  uint8_t record;           // the room's animated-tile record it follows (tileanim.h)
  uint8_t drop;             // how far it goes down, in pixels; 0: it stands, before the ones above it in the list
  uint8_t to;               // its first row past its end, where the rest of the picture stands still
  uint8_t points;
  CrowdPoint top[14];       // its outline from its left end to its right (a column over the crowd's: the crowd's own top)
} CrowdHead;
typedef struct {
  uint16_t loc;
  uint16_t x, y, w, h;      // where the crowd stands in the margins (the outlines count from here); its mirror image stands
  uint8_t nheads;           //  at the same place from the margins' right end
  const CrowdHead* heads;   // from the back to the front
} Crowd;

// Guardia's courtroom, the trial's public: those nearest the room's edge go on in the room, whose own part of them stands still.
static const CrowdHead kCourtroom[] = {
  { 0, 1, 96, 2, { { 7, 0 }, { 33, 0 } } },
  { 5, 1, 96, 2, { { 40, 0 }, { 56, 0 } } },
  { 6, 1, 45, 2, { { 67, 0 }, { 84, 0 } } },
  { 0, 1, 96, 9, { { 44, 40 }, { 46, 37 }, { 48, 35 }, { 52, 33 }, { 56, 32 }, { 61, 32 }, { 63, 34 }, { 65, 36 }, { 67, 38 } } },
  { 6, 2, 96, 14, { { 9, 47 }, { 10, 43 }, { 11, 40 }, { 12, 38 }, { 13, 36 }, { 15, 33 }, { 17, 31 }, { 20, 30 }, { 36, 30 }, { 38, 31 }, { 41, 33 },
                    { 43, 34 }, { 45, 37 }, { 47, 41 } } },
  { 0, 0, 96, 6, { { 63, 68 }, { 66, 62 }, { 70, 59 }, { 75, 57 }, { 80, 56 }, { 95, 56 } } },
  { 0, 2, 96, 14, { { 27, 79 }, { 28, 76 }, { 29, 74 }, { 31, 71 }, { 33, 69 }, { 36, 67 }, { 40, 64 }, { 46, 63 }, { 57, 63 }, { 59, 65 }, { 60, 68 },
                    { 65, 69 }, { 68, 72 }, { 69, 78 } } },
};
static const Crowd kCrowds[] = {
  { 0x01B, 0, 240, 96, 96, sizeof kCourtroom / sizeof kCourtroom[0], kCourtroom },
};

// The record's characters are not its first step's (the one it rests on).
static int recordMoved(const uint8_t* w, const uint16_t* vram, int k) {
  const uint8_t* r = w + FR_TILEANIM_REC + k * 5; const uint8_t* bank7f = w + B7_IMAGE(0);
  const uint8_t* rest = bank7f + B7_TILEANIM_STEPS + k * 0x20 + 0x10;
  const int to = r[2] | r[3] << 8, from = rest[0] | rest[1] << 8;
  if (to & 0x8000) return 0;
  for (int i = 0; i < 0x40; i++)
    if (vram[(to + i) & 0x7FFF] != (bank7f[(from + 2 * i) & 0xFFFF] | bank7f[(from + 2 * i + 1) & 0xFFFF] << 8)) return 1;
  return 0;
}
static int outlineAt(const CrowdHead* h, int x) {
  for (int k = 1; k < h->points; k++) {
    const CrowdPoint a = h->top[k - 1], b = h->top[k];
    if (x <= b.x) return a.y + (b.y - a.y) * (x - a.x) / (b.x - a.x);
  }
  return h->top[h->points - 1].y;
}

typedef struct { uint8_t index, cov; } CrowdPx;       // (a margin pixel: its colour's index is its first byte)
static CrowdPx g_still[2][96 * 96];

static void crowdDraw(const Crowd* c, int side, int moved, uint8_t* rgb, uint8_t* cov, int W) {
  static CrowdPx out[96 * 96];
  const CrowdPx* still = g_still[side]; const int w = c->w, h = c->h;
  memcpy(out, still, sizeof out);
  for (int k = 0; k < c->nheads; k++) {
    const CrowdHead* d = &c->heads[k]; const int drop = moved >> d->record & 1 ? d->drop : 0;
    for (int x = d->top[0].x; x <= d->top[d->points - 1].x; x++) {
      int t = outlineAt(d, x);
      while (t < d->to && still[t * w + x].cov != 2) t++;               // (the crowd is the margins' front layer)
      const CrowdPx over = t ? out[(t - 1) * w + x] : (CrowdPx){ 0, 0 };
      for (int y = t; y < d->to; y++) out[y * w + x] = y < t + drop ? over : still[(y - drop) * w + x];
    }
  }
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      const size_t q = (size_t)(c->y + y) * W + (side ? W - 1 - c->x - x : c->x + x);
      rgb[q * 3] = out[y * w + x].index; cov[q] = out[y * w + x].cov;
    }
}

void fieldWideCrowdStep(int loc, uint32_t bake, const uint8_t* w, const uint16_t* vram, int on, uint8_t* rgb, uint8_t* cov, int W, int H) {
  static uint32_t of; static int shown;
  const Crowd* c = NULL;
  for (size_t k = 0; k < sizeof kCrowds / sizeof kCrowds[0]; k++) if (kCrowds[k].loc == loc) c = &kCrowds[k];
  if (!c || c->x + c->w > W || c->y + c->h > H) return;
  if (of != bake) {
    of = bake; shown = 0;
    for (int side = 0; side < 2; side++)
      for (int y = 0; y < c->h; y++)
        for (int x = 0; x < c->w; x++) {
          const size_t q = (size_t)(c->y + y) * W + (side ? W - 1 - c->x - x : c->x + x);
          g_still[side][y * c->w + x] = (CrowdPx){ rgb[q * 3], cov[q] };
        }
  }
  int moved = 0;
  for (int k = 0; on && k < c->nheads; k++)
    if (c->heads[k].drop && recordMoved(w, vram, c->heads[k].record)) moved |= 1 << c->heads[k].record;
  if (moved == shown) return;
  shown = moved;
  for (int side = 0; side < 2; side++) crowdDraw(c, side, moved, rgb, cov, W);
}
