// draw_list.c -- see draw_list.h.
#include "draw_list.h"
#include "move.h"          // CtFieldOamTag (the check's)
#include "field_vm.h"
#include "field_ram.h"
#include "battle_ram.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static CtFieldDrawList s_list;
const CtFieldDrawList* CtFieldDraws(void) { return &s_list; }

// ---- CT_DRAWLISTCHECK: the OAM mirror rebuilt from the list, every pass ----
// The mirror before the pass, each object's pieces as they stood at its copy, and the list say what the pass leaves in
// $0700-$091F. The pieces are taken at the copy and not at the end: a class-0 object below the picture's bottom also writes
// the Y of the next record (C0/B7DD's loop takes five), which may be an object's already copied. disasm/notes/object_list_above_oam.md.
enum { MIRROR = 0x220, HIGH_TABLE = 0x200, PIECES = 128,
       BANK_7F = 0x10000, RECORD = 0x4BC0 };               // ($7F:4BC0 + $1700,X: an object's records, 8 bytes a piece)
static struct {
  int on, mark[3];                                         // (the entries the pass before used, run by run)
  uint8_t before[MIRROR], piece[PIECES][4], high[PIECES / 4];
  long passes, objects, refused, entries, late, badPass, badTag;
} s_chk = { -1 };
// The three runs: their entries (C0/B28F-B2A3) and the word that says where the last pass stopped in each.
static const struct { int lo, hi, mark; } RUN[3] = { { 28, 104, FR_OAM_MAIN_END_MARK }, { 104, 128, FR_OAM_GROUP_B_END_MARK },
                                                     { 4, 28, FR_OAM_GROUP_C_END_MARK } };

static int recordOf(const uint8_t* r, int obj) { return r[FV_OBJ_TEMPLATE_OFFSET + obj * 2] | (r[FV_OBJ_TEMPLATE_OFFSET + 1 + obj * 2] << 8); }
static void pieceOf(const uint8_t* r, int obj, int k, uint8_t out[4]) {
  static const uint8_t AT[4] = { 0, 1, 6, 7 };             // X, Y, tile, attribute (C0/B36E-B380)
  for (int b = 0; b < 4; b++) out[b] = r[BANK_7F + ((RECORD + recordOf(r, obj) + k * 8 + AT[b]) & 0xFFFF)];
}
static void checkReport(void) {
  printf("drawlist: %ld passes, %ld objects, %ld refused, %ld entries (%ld changed after their copy): the mirror differs on %ld, "
         "an owner on %ld\n", s_chk.passes, s_chk.objects, s_chk.refused, s_chk.entries, s_chk.late, s_chk.badPass, s_chk.badTag);
}
static int checkOn(void) {
  if (s_chk.on < 0) { const char* v = getenv("CT_DRAWLISTCHECK"); s_chk.on = v && *v && *v != '0'; if (s_chk.on) atexit(checkReport); }
  return s_chk.on;
}
static void checkPlaced(const uint8_t* r, const CtFieldDraw* d) {
  static const int HIGH[6] = { 0x14F00, 0x14F01, 0x14B40, 0x14B41, 0x14F80, 0x14F81 };   // (a group of four's high byte: + X)
  for (int k = 0; k < d->count && d->first + k < PIECES; k++) {
    pieceOf(r, d->obj, k, s_chk.piece[d->first + k]);
    if (!(k & 3)) s_chk.high[(d->first + k) >> 2] = r[HIGH[k >> 2] + d->obj * 2];
  }
}
static void checkBegin(const uint8_t* r) {
  memcpy(s_chk.before, r + BR_OAM_MIRROR, MIRROR);
  for (int g = 0; g < 3; g++) s_chk.mark[g] = ((r[RUN[g].mark] | (r[RUN[g].mark + 1] << 8)) - BR_OAM_MIRROR) / 4;
}
static void checkEnd(const uint8_t* r) {
  uint8_t want[MIRROR]; int end[3] = { RUN[0].lo, RUN[1].lo, RUN[2].lo }, tagBad = 0;
  memcpy(want, s_chk.before, sizeof want);
  for (int i = 0; i < s_list.n; i++) {
    const CtFieldDraw* d = &s_list.e[i];
    s_chk.objects++; s_chk.refused += !d->count; s_chk.entries += d->count;
    for (int g = 0; g < 3; g++) if (d->count && d->first >= RUN[g].lo && d->first < RUN[g].hi) end[g] = d->first + d->count;
    for (int k = 0; k < d->count && d->first + k < PIECES; k++) {
      const int e = d->first + k; uint8_t now[4]; int obj = -1, frame = -1, piece = -1;
      memcpy(want + e * 4, s_chk.piece[e], 4);
      if (!(k & 3)) want[HIGH_TABLE + (e >> 2)] = s_chk.high[e >> 2];
      pieceOf(r, d->obj, k, now); s_chk.late += memcmp(now, s_chk.piece[e], 4) != 0;
      tagBad |= !CtFieldOamTag(e, &obj, &frame, &piece) || obj != d->obj || frame != d->frame || piece != k;
    }
  }
  // (used by the pass before and not by this one: Y = E0, C0/B2C4-B306)
  for (int g = 0; g < 3; g++) for (int e = end[g]; e < RUN[g].hi && e < s_chk.mark[g]; e++) want[e * 4 + 1] = 0xE0;
  s_chk.passes++; s_chk.badTag += tagBad;
  s_chk.badPass += memcmp(want, r + BR_OAM_MIRROR, sizeof want) != 0;
}

void CtDrawListBegin(const uint8_t* r) { s_list.n = 0; if (checkOn()) checkBegin(r); }
void CtDrawListPlaced(const uint8_t* r, int obj, int frame, int main, int count) {
  if (s_list.n >= CT_FIELD_DRAWS) return;
  CtFieldDraw* d = &s_list.e[s_list.n++];
  *d = (CtFieldDraw){ (int16_t)obj, (uint8_t)frame, (uint8_t)((main - BR_OAM_MIRROR) >> 2), (uint8_t)count };
  if (checkOn()) checkPlaced(r, d);
}
void CtDrawListRefused(int obj) {
  if (s_list.n < CT_FIELD_DRAWS) s_list.e[s_list.n++] = (CtFieldDraw){ (int16_t)obj, 0xFF, 0, 0 };
}
void CtDrawListEnd(const uint8_t* r) { if (checkOn()) checkEnd(r); }
