// mapwords.c - a pack's words on the overworld (mapwords.h). The game draws a name in the strip $7E:8621 and sends it to the sprites'
// characters; the picture's own copy of those gets the pack's, and the sprites that show them are moved so it is centred as the game's.
#include "mapwords.h"
#include "battle_ram.h"
#include "ct_owobj.h"
#include "host_text.h"
#include "menu_ram.h"
#include "rom_tables.h"
#include "wordpack.h"
#include "world_ram.h"
#include <string.h>

enum { ROW = 0x200, TILE = 32 };           // a row of the strip, and a character of it, in bytes
// Where a word stands: its first character and how many, as the sprites number them and in VRAM (C2/56CA-56F4; C2/69D9).
static const struct Place { int tile, cols; long vram; } PLACE[2] = { { 0x1E0, 12, 2 * 0x1E00 }, { 0x20, 16, 2 * 0x6200 } };
typedef struct Word { int id, pen; uint8_t strip[2 * ROW]; } Word;   // id 0: none (the game's "no name", C2/5663)
static Word s_made, s_shown[2];

static int sent(const Word* w, const struct Place* p, const uint8_t* vram) {   // it is what the picture's characters hold
  const size_t n = (size_t)p->cols * TILE;
  return w->id && !memcmp(w->strip, vram + p->vram, n) && !memcmp(w->strip + ROW, vram + p->vram + ROW, n);
}
static void strip(const uint8_t* mem) {    // the strip as the game has it, whose word it is, and where its pen stands
  const uint8_t* const s = mem + WR_TEXT_STRIP; const long table = ROM_PLACE_NAME_PTRS + 0xC00000L;
  int drawn = 0;
  for (int i = 0; i < 2 * ROW && !drawn; i++) drawn = s[i];
  if (!drawn || (mem[BR_MSG_TABLE_PTR] | mem[BR_MSG_TABLE_PTR + 1] << 8 | (long)mem[BR_MSG_TABLE_PTR + 2] << 16) != table ||
      (mem[BR_MSG_DEST_PTR] | mem[BR_MSG_DEST_PTR + 1] << 8) != WR_TEXT_STRIP) return;
  s_made.id = mem[BR_MSG_ID]; s_made.pen = mem[MR_VWF_PEN_X];
  memcpy(s_made.strip, s, sizeof s_made.strip);
}
void CtMapWords(CtFrameWorld* fr, const uint8_t* mem, const uint8_t* vram) {
  const int map = fr->kind == CT_WORLD_MAP; const struct Place* const p = &PLACE[map]; Word* const w = &s_shown[map];
  char line[CT_WORD_LINE]; uint16_t px[CT_TEXT_LINE_WORDS];
  if (!CtWordPackOn() || !mem || !vram || (fr->kind != CT_WORLD_LAND && !map)) return;
  // The name on the screen stays after the game has left the place, and while it writes the next one: it is known by its characters.
  strip(mem);
  if (sent(&s_made, p, vram)) *w = s_made;
  if (!sent(w, p, vram) || !CtWordEntry(CT_LIST_PLACES, w->id, mem, line, sizeof line)) return;
  CtFrameWorldObjs* const o = map ? &fr->m7.objs : &fr->objs;
  const int dx = (w->pen >> 1) - (ctTextWidth(g_font, line, (int)strlen(line)) >> 1);   // (C2/575C: half the pen to the left)
  CtTextLineChars(px, g_font, line, (int)strlen(line), 0, CtWordLetters(line));
  for (int c = 0; c < p->cols; c++) for (int r = 0; r < 16; r++) {                       // (its pen starts a character further on)
    const int col = c + 1; const uint16_t v = px[((col >> 4) * 0x20 + (r >> 3) * 0x10 + (col & 15)) * 8 + (r & 7)];
    uint8_t* const to = o->o.tilePx[p->tile + c + (r >> 3) * 0x10] + (r & 7) * 8;
    for (int x = 0; x < 8; x++) to[x] = (uint8_t)((v >> (7 - x) & 1) | (v >> (15 - x) & 1) << 1);
  }
  if (map) {
    for (int i = 0; i < 128; i++) if (o->o.e[i].tile >= p->tile && o->o.e[i].tile < p->tile + 0x20) o->o.e[i].x = (int16_t)(o->o.e[i].x + dx);
    return;
  }
  for (int f = 0; f < fr->figs.n; f++) {
    if (fr->figs.e[f].cls != OWOBJ_CLASS_NAMEBANNER) continue;
    for (int i = 0; i < 128; i++) if (o->fig[i] == f) o->o.e[i].x = (int16_t)(o->o.e[i].x + dx);
    for (int k = 0; k < o->pieceN; k++) if (o->piece[k].fig == f) o->piece[k].x = (int16_t)(o->piece[k].x + dx);
  }
}
