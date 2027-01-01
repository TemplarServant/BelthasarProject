// fight_figures.c - a fight's figures as a list (fight_figures.h): the recorder, the order of the ROM's OAM, each
// combatant's turn in it, the bracket and the hand.
#include <stdio.h>
#include <stdlib.h>
#include "rom_tables.h"
#include "battle_ram.h"
#include "romview.h"
#include "objslot.h"
#include "move.h"
int hostPicH(void);                 // field_worldloop.h: the lines of the picture shown (CAMH, or a taller one's)
#include "battle_draw.h"
#include "fight_figures.h"
#include "battle_pieces_cmp.h"   // (the pieces check: the classes and the VRAM image it reads)
#include "fight_list.h"
#include "fight_figures_priv.h"

// The enemy idle animation is clocked in battle.c: the $A4 group scheduler (three advances every five frames) and the
// idle-tick cursor walk battleIdleWalk (C1/333D-34A6: one group per dispatch, the dwell timer $9694 decremented per
// visit, cursor $969C, the published pose $9907). The render reads the published pose (h->idlePub / the seed's $9907).
// Measurements: battle_facing_engine.md (ADDENDUM-DWELL-RATE).
#define CT_BATTLE_IDLE_DWELL_F 10   /* no reader: the mean of the group scheduler's 13/7 visit gaps */

// ---- Battle sprite z-order (disasm/notes/battle_sprite_zorder.md) ----
// CF/E83F-E8B2 sorts the present render objects by screen Y every frame ($1D23+cmb; an $A5C1/$A5CD combatant gets a
// second entry keyed FE, always frontmost); the compose CF/E8B4 walks the list front-first, lower OAM index in front.
int g_bDrawOnly = -1;      // -1 = draw everyone; else only this combatant (the sorted walk's filter)
// The painter records, a backend draws (frame.h CtFramePieces; battle_pieces.c; battle_oam_build.md sec. 6): every
// blitter below opens one piece per OAM entry (bpBegin) with the sixteen colours it chose, puts its colour indexes in it
// where it used to plot (bpPix, screen coordinates), and the priority pass's picture compares become SNAP / STAMP
// marks. The piece takes the OBJ priority, palette and owner set around the blitter, as plot() read them.
// (the next piece's OBJ priority (-1: none), palette (-1: not a sprite's) and owner; whether the list carries priorities; the
//  list whose owners are counted, NULL: nobody's)
int g_recPrio = -1, g_recPal = -1, g_recOwn = CT_MOT_FIXED, g_recPriorities;
CtFightFigures* g_recOwners;
static CtFramePiece* g_bRecCur;                     // the piece being recorded (NULL: none)
// (the pieces check's bookkeeping, battle_pieces_cmp.h: what drew each piece -- the game reads none of it)
int g_bPieceCls;
static uint8_t g_bPieceClsOf[CT_FRAME_PIECES_MAX];
const uint8_t* CtBattlePieceClasses(void) { return g_bPieceClsOf; }
// ...and whose piece it is, in the words of the list the builder records (fight_list.h): the walk's combatant, which of its
// runs of the class (an effect object's matrix row, an afterimage's copy), and the place in the run -- the ROM loop's own
// count, so a cell the painter leaves out keeps its number.
int g_bRunSlot, g_bRunAt;                    // (the next piece's; bpEnd puts the place back to 0)
static CtFightKey g_bPieceKeyOf[CT_FRAME_PIECES_MAX];
const CtFightKey* CtBattlePieceKeys(void) { return g_bPieceKeyOf; }
static CtFramePiece* bpNew(CtFramePieces* fp, int kind) {
  if (!fp) return NULL;
  if (fp->n >= CT_FRAME_PIECES_MAX) {
    static int warned; if (!warned) { warned = 1; fprintf(stderr, "battle pieces: list full (%d)\n", CT_FRAME_PIECES_MAX); }
    return NULL; }
  g_bPieceClsOf[fp->n] = (uint8_t)g_bPieceCls;
  g_bPieceKeyOf[fp->n] = (CtFightKey){ (int8_t)g_bDrawOnly, (uint8_t)g_bRunSlot, (uint8_t)g_bRunAt };
  CtFramePiece* p = &fp->e[fp->n++];
  memset(p, 0, sizeof *p);
  p->kind = (uint8_t)kind; p->sheet = -1;
  return p;
}
// The last piece's art: a combatant's sheet is the field's (a member's E4:F000 record, an enemy's E4:F600), and so are the
// frames of its assembly table E4:2300 -- a pose of the fight is a frame of the field's sheet, its cell a unit.
void bpFigure(CtFramePieces* fp, int sheet, int frame, int unit) {
  if (!fp || fp->n < 1) return;
  CtFramePiece* p = &fp->e[fp->n - 1];
  p->sheet = (int16_t)sheet; p->frame = (uint8_t)frame; p->unit = (uint8_t)unit;
}
// An entry's Y is one byte (`$0701,X`) and the PPU's lines wrap at 256: a piece whose sum passes the top of the picture
// (the bracket's C1/112E, the hand's C1/19D4, the shadow's CF/EAA5, a number's C1/5C16) stands at Y = F1-FF and shows its
// last rows on the first lines. The piece is placed there once, whatever the blitter's sum: its pixels move with it.
// In a picture taller than the 224 lines (a mod) a sum below 0 stays above it and one from 0 up below it, where the fighter is.
static int g_bRecDy;                                // (the blitter's y - the piece's)
CtFigurePlace g_bAt;      // the next piece's, from a blitter that cuts them itself
void bpBegin(CtFramePieces* fp, int x, int y, int size, int order, int hf, int vf, const uint16_t* palw) {
  CtFramePiece* p = g_bRecCur = bpNew(fp, CT_PIECE_OBJ);
  if (!p) return;
  { const int raw = y & 0xFF, at = raw >= CAMH && (y < 0 || (raw > 256 - size && hostPicH() <= CAMH)) ? raw - 256 : raw;
    p->placed = 1; p->atX = (int16_t)x; p->atY = (int16_t)(y < 0 ? y : at);
    if (g_bAt.on) { p->atX = g_bAt.x; if (g_bAt.y < 0) p->atY = g_bAt.y; }
    if (p->atX >= 384) p->atX -= 512;                 // (a word that is the entry's own 9 bits)
    g_bAt.on = 0;
    g_bRecDy = y - at; y = at; }
  p->x = (int16_t)x; p->y = (int16_t)y; p->size = (uint8_t)size; p->order = (uint8_t)order;
  p->hflip = (uint8_t)(hf != 0); p->vflip = (uint8_t)(vf != 0);
  p->prio = (int8_t)g_recPrio; p->pal = (int8_t)g_recPal; p->owner = g_recOwn;
  for (int v = 0; v < 16; v++) {                      // BGR555 -> RGB888, as the blitters handed plot() their colours
    const uint16_t w = palw[v];
    p->rgb[v][0] = (uint8_t)(((w & 31) << 3) | ((w & 31) >> 2));
    p->rgb[v][1] = (uint8_t)((((w >> 5) & 31) << 3) | (((w >> 5) & 31) >> 2));
    p->rgb[v][2] = (uint8_t)((((w >> 10) & 31) << 3) | (((w >> 10) & 31) >> 2));
  }
}
void bpPix(int x, int y, int v) {             // colour index v (not 0) at screen (x, y)
  CtFramePiece* p = g_bRecCur;
  if (!p) return;
  const int rx = x - p->x, ry = y - g_bRecDy - p->y;
  if (rx >= 0 && rx < p->size && ry >= 0 && ry < p->size) p->px[ry][rx] = (uint8_t)v;
}
void bpEnd(void) { g_bRecCur = NULL; g_bRunAt = 0; }
static void bpMark(CtFramePieces* fp, int kind, int prio) {
  CtFramePiece* p = bpNew(fp, kind);
  if (p) p->prio = (int8_t)prio;
}
// Until the fight's first compose is on the screen (CF:EB60's first store of the mirror `$0700`) the OAM is the
// field's last upload, in the order C0/B2A5 walked the draw list as C0/0918 saved it to $7F:2000. g_bFieldOam = the
// live page ($7E, with the save at +$12000) while the picture's sprites are the field's, else NULL.
// battle_sprite_zorder.md, Host drawing notes.
static const uint8_t* g_bFieldOam;
static int battleFieldOamOrder(const uint8_t* live, const uint8_t* mem, int* out) {
  const uint8_t* sv = live + 0x12000 - 0x0920;               // the saved page: $0920..$1DFF at $7F:2000
  int cmbOf[64], grp[22], n = 0, seen = 0;
  for (int o = 0; o < 64; o++) cmbOf[o] = -1;
  for (int seat = 2; seat >= 0; seat--) {                    // `$0197/$0199/$019B`: the party's objects (C0/0871)
    int X = live[0x197 + seat * 2];
    if (!(X & 0x81) && X / 2 < 64) cmbOf[X / 2] = seat;
  }
  for (int slot = 0; slot < 8; slot++) {                     // `$01A3+slot`: the staging's back-map (C0/0557)
    int X = live[0x1A3 + slot];
    if (!(X & 0x81) && X / 2 < 64) cmbOf[X / 2] = 3 + slot;
  }
  for (int Y = 0x7E; Y >= 0; Y -= 2)                         // B2A5 LDY #007E ... B2C0 DEY / DEY / BPL
    for (int o = sv[0x0E00 + Y]; !(o & 0x80); o = sv[0x0E81 + o]) {   // B2A8 / B2B4 LDA $0E81,X
      if ((o & 1) || o / 2 >= 64 || ++seen > 64) return -1;  // (a malformed chain: the caller keeps the compose's sort)
      int cmb = cmbOf[o / 2];
      if (cmb < 0 || (mem && !mem[BR_PRESENT + cmb]) || n >= 22) continue;
      out[n] = cmb | 0x40; grp[n] = fieldPrioLayer(sv[0x0F80 + o]); n++;   // walked first = the group's lowest slot = front
    }
  for (int i = 1; i < n; i++) {                              // the group first: C (slot 4), the default (28), B (104)
    int ko = out[i], kg = grp[i], j = i - 1;
    for (; j >= 0 && grp[j] < kg; j--) { out[j + 1] = out[j]; grp[j + 1] = grp[j]; }
    out[j + 1] = ko; grp[j + 1] = kg;
  }
  return n;
}
// ...and the cells' OBJ priority in those pictures is the field's too: the fight's own (`$99B5 + cmb`, CC/E3F9's copy
// of `$A5E3`) reaches OAM only through the compose (CF/EB46). One priority a combatant: the pair's first byte
// (`$0C00,X`). battle_sprite_zorder.md, Host drawing notes.
static int battleCmbObjPrio(const uint8_t* mem, int cmb) {
  if (g_bFieldOam && cmb >= 0 && cmb < 11) {
    const uint8_t* live = g_bFieldOam; const uint8_t* sv = live + 0x12000 - 0x0920;   // the saved page ($7F:2000)
    int X = cmb < 3 ? live[0x197 + cmb * 2] : live[0x1A3 + (cmb - 3)];                  // as battleFieldOamOrder's map
    if (!(X & 0x81) && X / 2 < 64) {
      uint8_t p0 = sv[0x0C00 + X], p1 = sv[0x0C01 + X];
      CtAnimShownPrio(X / 2, &p0, &p1);                 // the pair its last template took, where one is on record
      return (p0 >> 4) & 3;                             // (THE BOOT KEEPS THE FIELD'S PRIORITY)
    }
  }
  return ((cmb < 11 ? mem[BR_OBJ_PRIORITY + cmb] : mem[BR_OBJ_PRIORITY_BASE]) >> 4) & 3;
}
// The list, front-first (index 0 = lowest OAM index = frontmost): CF/E83F's build and sort.
static int battleObjOrder(const uint8_t* mem, const CtBattleHost* h, int* out) {
  if (g_bFieldOam) { int nf = battleFieldOamOrder(g_bFieldOam, mem, out); if (nf > 0) return nf; }   // (THE FIELD'S OAM)
  int key[22], n = 0;
  for (int cmb = 0; cmb < 11; cmb++) {                       // FE83F: obj 0x0C..0x16, in object order
    if (mem && !((h && h->mvInited) ? h->presCmp[cmb] : mem[BR_PRESENT + cmb])) continue;   // FE845 LDA $96E9,Y / BEQ: not present
                                                             //   (as the compose read it)
    int y = (h && h->mvInited) ? BT_LIVEY(h, cmb) : (mem ? mem[BR_FOOT_Y + cmb] : 0);   // $1D17,obj = $1D23+cmb
    key[n] = y & 0xFF; out[n] = cmb | 0x40; n++;             // FE84A-FE854: the body entry
    int front = (h && h->mvInited) ? h->frontCmp[cmb] : (mem ? mem[BR_FRONT_ENTRY + cmb] : 0);   // $A5CD as the compose read it
    if (front) { key[n] = 0xFE; out[n] = cmb; n++; }         // FE855-FE869: the front entry
  }
  for (int i = 0; i + 1 < n; i++)
    for (int j = i; j + 1 < n; j++)                          // FE87B: selection sort, descending, ties keep
      if (key[i] < key[j + 1]) {                             //   the earlier (lower) object in front
        int tk = key[i]; key[i] = key[j + 1]; key[j + 1] = tk;
        int to = out[i]; out[i] = out[j + 1]; out[j + 1] = to;
      }
  return n;
}

// The colours a flashing combatant is drawn with. A script's op 69 (h->fxScriptFlashMask) puts its attribute on
// OBJ palette 4 and its colours in that CGRAM row (D1:4D90[k]), so the row is read from the uploaded CGRAM. The other
// gate (the flash the port raises itself when no script was parsed, and the crit's second slash) takes the row op 69
// writes for its operand 0: C1/5E32-5E3E `LDA $D14D90,X / STA $2382,Y` for colours 1-12, then C1/5E40-5E4E six 0xFF
// bytes for colours 13-15 (colour 0 is transparent).
const uint16_t* battleFlashPalFor(const CtBattleHost* h, int idx) {
  static uint16_t row4[16];
  if (!h || idx < 0 || idx >= 11 || !(h->fxScriptFlashMask & (1 << idx))) {
    long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
    row4[0] = 0;
    for (int k = 1; k < 16; k++)
      row4[k] = k <= 12 ? (uint16_t)(CtRomByte(rom, 0x400000L, ROM_FLASH_COLOURS + 2 * (k - 1)) |
                                     (CtRomByte(rom, 0x400000L, ROM_FLASH_COLOURS + 2 * (k - 1) + 1) << 8)) : 0xFFFF;
    return row4;
  }
  for (int k = 0; k < 16; k++) row4[k] = (uint16_t)(h->fxCgram[(128 + 64 + k) * 2] | (h->fxCgram[(128 + 64 + k) * 2 + 1] << 8));
  return row4;
}

// ---- Run-off's live CGRAM page (battle_flee.md 5.2; battle.c battleObjSlotMode5) ----
// FD/E5A4 writes the live page $7E2200 from the base page $7E2000 as (acc * c) >> 8 per 5-bit component (FD/E64F).
// battle.c keeps one factor per 16-word palette (h->palK: -1 = the base page, else the acc); the draws apply it.
static int battleFleePalK(const CtBattleHost* h, int cgramPal) {
  return (h && cgramPal >= 0 && cgramPal < 16) ? h->palK[cgramPal] : -1;
}
static int battleFleePalKind(const CtBattleHost* h, int cgramPal) {
  return (h && cgramPal >= 0 && cgramPal < 16) ? h->palKind[cgramPal] : 0;
}
// One 5-bit component through the live page: kind 0 = FD/E64F (acc * c) >> 8, kind 1 = FD/E8D7 c + (acc * (31 - c)) >> 8
// (the ROM's shifted forms reduce to these exactly: the masks drop only the bits the shift moved in).
static int battleFleePalC(int c, int k, int kind) { return kind == 1 ? c + ((k * (31 - c)) >> 8) : (k * c) >> 8; }
static uint16_t battleFleePalWord(uint16_t w, int k, int kind) {
  int r = w & 0x1F, g = (w >> 5) & 0x1F, b = (w >> 10) & 0x1F;
  int mask = (kind & CT_OBJSLOT_KIND_SUB) ? (kind & 7) : 7;        // a mode-5 sub-mode scales only its components
  if (mask & 1) r = battleFleePalC(r, k, kind);
  if (mask & 2) g = battleFleePalC(g, k, kind);
  if (mask & 4) b = battleFleePalC(b, k, kind);
  return (uint16_t)(r | (g << 5) | (b << 10));
}
// Combatant `cmb`'s OBJ palette ($993C,X: BT_OBJPAL) through the live page: `src` untouched while the page is the
// base one, else the scaled copy in `tmp`. An enemy's colours 13-15 are the OBJ page's, not E4/0000's record (which
// holds 1-12, CtBattleEnemyPalRom). battle_flee.md, Host drawing notes.
void battleEnemyPalTail(const CtBattleHost* h, int cmb, uint16_t* pal) {
  if (!h || cmb < 0 || cmb >= 11) return;
  const uint8_t* row = (const uint8_t*)h->fxCgram + (8 + ((BT_OBJPAL(h, cmb) >> 1) & 7)) * 32;
  for (int c = 13; c < 16; c++) pal[c] = (uint16_t)(row[c * 2] | (row[c * 2 + 1] << 8));
}
const uint16_t* battleFleeObjPal(const CtBattleHost* h, int cmb, const uint16_t* src, uint16_t* tmp) {
  if (!h || cmb < 0 || cmb >= 11) return src;
  int k = battleFleePalK(h, 8 + ((BT_OBJPAL(h, cmb) >> 1) & 7)), kind = battleFleePalKind(h, 8 + ((BT_OBJPAL(h, cmb) >> 1) & 7));
  if (k < 0) return src;
  for (int i = 0; i < 16; i++) tmp[i] = battleFleePalWord(src[i], k, kind);
  return tmp;
}
// The run-off's mosaic on the arena composite, before the sprites: program op 90 (CD/2EF7) keeps $BE9A, the $2106
// shadow, and HDMA channel 6 feeds it on the arena's lines (CtBattleLinesFill -> g_bMosSize / g_bMosSrc). `fb` is W
// wide with the view's column 0 at vx; `above` = the composite's line above the picture, or NULL. battle_flee.md.
uint8_t g_bMosSize[CAMH]; int16_t g_bMosSrc[CAMH]; int g_bMosOn;
// $A4AF,X: CF/EAF8 adds it to $1D23 for the combatant's CELLS (and only for them -- the status icon (CF/EE42) and
// the ground shadow (CF/EAA0) read $1D23 bare). Non-zero only while a mode-1 slide hops (battle.c battleAscHopTick).
// $A4A4, the X draw offset (CF/EAE3), signed: the orbit / shake / ellipse ops move the cells, never the shadow.
int battleHopX(const CtBattleHost* h, int cmb) {
  return (h && h->mvInited && cmb >= 0 && cmb < 11) ? (int)(int8_t)h->mem[BR_DRAW_OFFSET_X + cmb] : 0;
}
int battleHopY(const CtBattleHost* h, int cmb) {
  return (h && h->mvInited && cmb >= 0 && cmb < 11) ? h->ascHopY[cmb] : 0;
}

// ---- Combatant pass, in the ROM's OAM order (battleObjOrder = CF/E83F's Y sort) ----
// One walk over the sorted list, painted back-first; every per-combatant layer filters itself on BATTLE_ZSKIP.
// A combatant's hide flag `$9FF7,X` (the run-off program's CD/2A8B sets the eight enemy flags), read in a live fight
// only. battle_sprite_zorder.md, Host drawing notes.
static int battleHiddenObj(const uint8_t* mem, const CtBattleHost* h, int cmb) {
  static uint8_t hidPrev[11];
  if (!mem || !h || !h->mvInited || cmb < 0 || cmb >= 11) return 0;
  if (!mem[BR_HIDDEN + cmb]) { hidPrev[cmb] = 0; return 0; }
  if (!hidPrev[cmb] && getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battle-hidden f%d cmb=%d 9FF7=%02X\n", h->frames, cmb, mem[BR_HIDDEN + cmb]);
  hidPrev[cmb] = 1;
  return 1;
}
// The ground shadow, CF/EA8A: `LDA $A5CC,X / BEQ none / LDA $9FEB,X / BNE none` (X = combatant + 0x0C), then one
// large OAM entry at ($1D0C - 8, $1D23 - 4), name $02, attribute $A5E3 | $9F46. The script's `D0` sets the byte and
// `D1` clears it. battle_sprite_zorder.md, Host drawing notes.
static void battleShadowRender(CtFramePieces* fp, const uint8_t* mem, const CtBattleHost* h, int cmb) {
  if (!fp || !mem || !h || !h->mvInited || cmb < 0 || cmb >= 11 || !h->ascShadow[cmb]) return;
  if (mem[BR_HIDDEN + cmb]) return;                                         // CF/EA8F
  // The attribute's palette, `$A5E3 | $9F46`: 1 from the boot (CC/E37D), 5 while CD/1B8B's `EOR #08` holds bit 3.
  // Palette 1 is FF:9E0A's tail; another is read from the uploaded page. The attribute is the one the compose wrote
  // (h->shadowAttrShown), a frame behind `$9F46`. battle_sprite_zorder.md, Host drawing notes.
  const int sattr = h->shadowAttrShown;
  const int spal = (sattr >> 1) & 7;
  uint16_t palw[16];
  if (spal == 1) { if (!CtBattleObjPal1Tail(palw)) return; }
  else for (int i = 0; i < 16; i++) { int c = (128 + spal * 16 + i) * 2; palw[i] = (uint16_t)(h->fxCgram[c] | (h->fxCgram[c + 1] << 8)); }
  static uint8_t win[0x12][32];
  static const int name[4] = { 0x00, 0x01, 0x10, 0x11 };                 // VRAM $02 $03 $12 $13, rebased
  for (int q = 0; q < 4; q++) { const uint8_t* s = CtBattleShadowTile(q); if (!s) return; memcpy(win[name[q]], s, 32); }
  int ox = ((BT_LIVEX(h, cmb) & 0xFF) - 8) & 0xFF, oy = (BT_LIVEY(h, cmb) & 0xFF) - 4;   // CF/EA97-EAA5 (its sign: bpBegin)
  { int keep = g_recPal; g_recPal = spal;                       // its attribute's palette (1)
    int keepPr = g_recPrio; if (g_recPriorities) g_recPrio = (sattr >> 4) & 3;   // ...and priority
    battleBlitCell(fp, win, 0x12, 0, ox, oy, palw, 0, 0);
    g_recPal = keep; g_recPrio = keepPr; }
  // CT_BATTLE_ASCTRACE: the shadow's OAM (X,Y) on every frame it moves, comparable with the oracle's $0700 mirror entry
  if (getenv("CT_BATTLE_ASCTRACE")) {
    static int lastO[11] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
    if (lastO[cmb] != (ox << 8 | oy)) { lastO[cmb] = ox << 8 | oy;
      fprintf(stderr, "battleshadow f%d cmb%d oam=%02X %02X 02 %02X\n", h->frames, cmb, ox, oy & 0xFF, sattr & 0xFF); }
  }
}
// The OBJ palette a combatant's cells carry: CF/EB1E `$37 = $9930,X | $99A9,X` (X = cmb + $0C), whose palette field is
// $993C + cmb's -- the byte ops C9 / 69 / 6A rewrite -- as the compose read it (h->objPalShown); a seed render, the seed's.
static int battleCmbObjPal(const uint8_t* mem, const CtBattleHost* h, int cmb) {
  if (cmb < 0 || cmb >= 11) return -1;
  int a = (h && h->mvInited) ? h->objPalShown[cmb] : (mem ? mem[BR_OBJ_PALETTE + cmb] : 0);
  return (a >> 1) & 7;
}
// (the frames between, a mod: each combatant's pieces are an
//  object of it, keyed by the combatant and placed at its live foot, so they move between two frames as it does)
int CtFightFiguresOwner(CtFightFigures* to, int key, int x, int y) {
  if (!to || to->owners >= CT_MOT_MAXSPR) return CT_MOT_FIXED;
  to->owner[to->owners] = (CtFigureOwner){ key, x, y };
  return CT_MOT_SPR + to->owners++;
}
static int battleMotOwn(const CtBattleHost* h, int c) {
  int x = (h && h->mvInited && c >= 0 && c < 11) ? BT_LIVEX(h, c) : 0, y = (h && h->mvInited && c >= 0 && c < 11) ? BT_LIVEY(h, c) : 0;
  return CtFightFiguresOwner(g_recOwners, 0x30000 + c, x, y);
}
// A combatant's number inside the walk: its pixels carry its own attribute's priority (31 / 39: OBJ priority 3), not its
// combatant's cells'.
static void battleFxPopupEntry(CtFramePieces* fp, const CtBattleHost* h, int cmb) {
  if (g_recPriorities) bpMark(fp, CT_PIECE_SNAP, 0);
  const int keepPr = g_recPrio, keepPal = g_recPal, keepOwn = g_recOwn;
  if (g_recPriorities) g_recPrio = 3;
  battleFxPopupRender(fp, h, cmb);
  g_recPrio = keepPr; g_recPal = keepPal; g_recOwn = keepOwn;
  if (g_recPriorities) bpMark(fp, CT_PIECE_STAMP, 3);   // (the pixels it changed: priority 3)
}
// A combatant's ground shadow inside the walk: CF/EA8A is the last thing of a combatant's entry (CF/E906), behind
// its own combatant and in front of every entry after it, and its attribute carries the fight's OBJ priority (the
// foreground pass reads g_recPriorities). battle_sprite_zorder.md, Host drawing notes.
static void battleShadowEntry(CtFramePieces* fp, const uint8_t* mem, const CtBattleHost* h, int cmb) {
  if (!mem || !h || cmb < 0 || cmb >= 11 || !h->ascShadow[cmb]) return;
  if (g_recPriorities) bpMark(fp, CT_PIECE_SNAP, 0);
  const int keepOwn = g_recOwn;
  g_recOwn = battleMotOwn(h, cmb);
  battleShadowRender(fp, mem, h, cmb);
  g_recOwn = keepOwn;
  if (g_recPriorities) {
    const uint8_t pr = (uint8_t)(((mem[BR_OBJ_PRIORITY_BASE] | mem[BR_OAM_PALETTE_BITS]) >> 4) & 3);
    bpMark(fp, CT_PIECE_STAMP, pr);                   // (the pixels it changed)
  }
}
static void battleCombatantsRender(CtFramePieces* fp, const uint8_t* mem, const CtBattleHost* h) {
  g_bPieceCls = CT_BPCLS_NONE;                              // (the pieces check: what the pieces below are)
  int ord[22], n = battleObjOrder(mem, h, ord);
  int front = 0;                                        // combatants whose cells the FE entry draws
  for (int i = 0; i < n; i++) if (!(ord[i] & 0x40)) front |= 1 << ord[i];
  // CT_BATTLE_ZTRACE: the sorted list, printed whenever it changes -- `cmb(Y)` front-first, i.e. the
  // oracle's OAM block order read off its 4-sprite blocks (idx 4-7, 8-11, ... = list[0], [1]...).
  if (getenv("CT_BATTLE_ZTRACE")) {
    static char last[128]; char cur[128]; int p = 0;
    for (int i = 0; i < n && p < 100; i++) {
      int c = ord[i] & 0x1F;
      int y = (h && h->mvInited) ? (BT_LIVEY(h, c) & 0xFF) : (mem ? mem[BR_FOOT_Y + c] : 0);
      if (ord[i] & 0x40) p += snprintf(cur + p, sizeof cur - (size_t)p, "%s%d(%d)", i ? " " : "", c, y);
      else               p += snprintf(cur + p, sizeof cur - (size_t)p, "%s%d(front)", i ? " " : "", c);
    }
    if (strcmp(cur, last)) { snprintf(last, sizeof last, "%s", cur);
      fprintf(stderr, "zorder f%d: %s\n", h ? h->frames : -1, cur); }
  }
  g_bTrailMode = 2;                                   // (the copies: each entry's own pass, below)
  for (int i = n - 1; i >= 0; i--) {                  // back-to-front
    g_bDrawOnly = ord[i] & 0x1F;
    // CF/E909 -> CF/E92C, the afterimage's copies: after the shadow in OAM, so painted first (battleEnemyTrail's note),
    // in the combatant's own (Y-sorted) entry -- a front combatant's too, whose cells the FE entry drew at the list's
    // head (CF/E8C2 BMI -> CF/E906: the shadow and the copies) -- and not for a hidden combatant (CF/E9CB).
    if ((ord[i] & 0x40) && !battleHiddenObj(mem, h, g_bDrawOnly)) {
      const int keepPr = g_recPrio, keepPal = g_recPal, keepOwn = g_recOwn;
      g_recOwn = battleMotOwn(h, g_bDrawOnly);
      g_recPrio = (g_recPriorities && mem) ? battleCmbObjPrio(mem, g_bDrawOnly) : -1;
      g_recPal = battleCmbObjPal(mem, h, g_bDrawOnly);
      g_bTrailMode = 1; BPCLS_CALL(CT_BPCLS_TRAIL, battleEnemyGenRender(fp, mem, h)); BPCLS_CALL(CT_BPCLS_TRAIL, battleStanceRender(fp, mem, h)); g_bTrailMode = 2;
      g_recPrio = keepPr; g_recPal = keepPal; g_recOwn = keepOwn;
    }
    if (ord[i] & 0x40) BPCLS_CALL(CT_BPCLS_SHADOW, battleShadowEntry(fp, mem, h, g_bDrawOnly));   // CF/E906 JSR CF/EA8A: the entry's last OAM
                                                                             //   (the FE entry has none: FE904 BRA)
    if ((ord[i] & 0x40) && (front & (1 << g_bDrawOnly))) continue;   // FE8C2 BMI: its cells are the FE entry's
    const int pop =h && g_bDrawOnly < CT_BATTLE_FX_POOL && h->popups[g_bDrawOnly].active && !g_bNoPopups;
    // A hidden combatant (`$9FF7,X`, op 29) loses its cells only: of the entry's CF/EDB8, CF/EAC5 and CF/EDF7 only the
    // cells' CF/EAD7 `LDA $9FEB,X / BEQ / RTS` is gated; the shadow (CF/EA8F) and the afterimage (CF/E9CB) read it too.
    // battle_picture_lags.md.
    const int hidden = battleHiddenObj(mem, h, g_bDrawOnly);
    g_recOwn = battleMotOwn(h, g_bDrawOnly);
    g_recPrio = (g_recPriorities && mem)                // its cells' OBJ priority (below), for the screens' math
                  ? battleCmbObjPrio(mem, g_bDrawOnly) : -1;
    g_recPal = battleCmbObjPal(mem, h, g_bDrawOnly);  // its cells' palette (an effect object's own: battleFxDrawOam)
    BPCLS_CALL(CT_BPCLS_FX, battleFxObjRender(fp, h, g_bDrawOnly, 0x40));     // CF/EDF7: the effect objects drawn after it (behind)
    // (the pixels the CELLS change take the cells' priority below; an effect object's take its own attribute's, CF/EF66
    //  `($4503 & CF) | $AB5F`, in battleFxDrawOam. MEASURED on the rule's cartridge, playthrough leg 125 (Byte's fight,
    //  f750): the smoke cloud, OAM 12-23 attribute 30, in front of the floor's priority tiles; marked with its
    //  combatant's priority 2 the port's floor took the cloud's lower rows, 351 px.)
    if (g_recPriorities) bpMark(fp, CT_PIECE_SNAP, 0);
    if (!hidden) {
    BPCLS_CALL(CT_BPCLS_ENEMY, battleEnemyGenRender(fp, mem, h));                 // every staged enemy id (GATO too): the published pose, ROM cells
    BPCLS_CALL(CT_BPCLS_DISSOLVE, battleDissolveRender(fp, mem, h));                 // dying-enemy corpse (dither+pal4)
    BPCLS_CALL(CT_BPCLS_PC, battleStanceRender(fp, mem, h));                   // PC stance: the published pose $9907 at the live foot
    // An enemy's status icon: CF/EE2C runs for every combatant whose icon is armed, at its live foot ($1D0C/$1D23).
    if (g_bDrawOnly >= 3 && g_bDrawOnly <= 10 && h && h->mvInited)
      BPCLS_CALL(CT_BPCLS_ICON, battleStatusIconRender(fp, mem, h, g_bDrawOnly, BT_LIVEX(h, g_bDrawOnly), BT_LIVEY(h, g_bDrawOnly)));
    }
    // The cells' OBJ priority: CF/EB1E `$37 = $9930,X | $99A9,X` with X = cmb + $0C, i.e. $99B5 + cmb -- CC/E3F9's
    // default ($A5E3 for all eleven) or what the anim-script ops C1/7555 / C1/7595 set for the role. Painted back to
    // front, the pixels this combatant's cells changed are the ones they win (the lowest OAM index is in front).
    if (g_recPriorities && mem) {
      uint8_t pr = (uint8_t)battleCmbObjPrio(mem, g_bDrawOnly);
      bpMark(fp, CT_PIECE_STAMP, pr);
    }
    BPCLS_CALL(CT_BPCLS_FX, battleFxObjRender(fp, h, g_bDrawOnly, 0x80));     // CF/EDB8: the effect objects drawn before it (in front)
    g_bPieceCls = CT_BPCLS_POPUP;                     // (the pieces check: the number's class)
    if (pop) battleFxPopupEntry(fp, h, g_bDrawOnly);   // CF/EE9F: its number, the entry's first OAM (in front of its cells)
    g_bPieceCls = CT_BPCLS_NONE;
  }
  g_bDrawOnly = -1; g_bTrailMode = 0;
  g_recPal = -1;
  g_recPrio = -1;
  g_recOwn = CT_MOT_FIXED;
}

// The selection bracket (disasm/notes/battle_bracket.md): OAM entries 0-3 as the menu-sprite rebuild last wrote them
// (C1/1115 via C1/1153, battle.c CtBattleBracketBuild) -- the UI tiles 06/07/16/17 at the chooser's foot + CC:F604's
// offsets, in the uploaded CGRAM. A live battle draws the host's latch; the WRAM render host rebuilds from the seed.
static void battleBracketRender(CtFramePieces* fp, const uint8_t* mem, const CtBattleHost* h) {
  g_bPieceCls = CT_BPCLS_BRACKET;                              // (the pieces check: what the pieces below are)
  if (!fp || !mem || !h) return;
  CtBattleOamEntry e[4];
  int on;
  if (h->mvInited) {
    on = h->brkOnShown;
    for (int k = 0; k < 4; k++) { e[k].x = h->brkOamShown[k].x; e[k].y = h->brkOamShown[k].y;
                                  e[k].name = h->brkOamShown[k].name; e[k].attr = h->brkOamShown[k].attr; }
  } else on = CtBattleBracketBuild(h, mem, e);
  if (!on) return;
  // Entry 0 over 1 over 2 over 3: painted back to front, as the hand below, so the line limits' list (battleObjCellLimits)
  // sees entry 0 as OAM's first. MEASURED on the rule's cartridge, playthrough leg 63 f25199-f25200 (line 83: 36 slivers,
  // two over): entry 0 (the foot + (-12,-36)) loses its slivers there; the port, painting 0 first, dropped entry 3's (6 px).
  for (int k = 3; k >= 0; k--) {
    static uint8_t win[0x12][32];
    static const int sub[4] = { 0x00, 0x01, 0x10, 0x11 };
    int ok = 1;
    for (int q = 0; q < 4; q++) {
      const uint8_t* t = CtBattleUiObjTile(e[k].name + sub[q]);
      if (!t) { ok = 0; break; }
      memcpy(win[sub[q]], t, 32);
    }
    if (!ok) continue;                                   // a name outside the boot's upload: not derived, not drawn
    int pal = (e[k].attr >> 1) & 7;
    uint16_t palw[16];
    for (int i = 0; i < 16; i++) {
      int c = (128 + 16 * pal + i) * 2;
      palw[i] = (uint16_t)(h->fxCgram[c] | (h->fxCgram[c + 1] << 8));
    }
    g_recPal = pal;                                  // the entry's palette (the sprites' colour math)
    g_recPrio = h->mvInited ? (e[k].attr >> 4) & 3 : -1;   // ...and its priority (a live fight's screens)
    g_bRunAt = k;
    // (Y from F4: the foot is under 12, the sum below 0; F1-F3: a foot of FD-FF, below the picture)
    battleBlitCell(fp, win, 0x12, 0, e[k].x, e[k].y >= 0xF4 ? e[k].y - 256 : e[k].y, palw, (e[k].attr >> 6) & 1, (e[k].attr >> 7) & 1);
    g_recPal = -1; g_recPrio = -1;
  }
}

// Battle target cursor (disasm/notes/battle_multitarget_cursor.md): four OAM sprites (entries 0-3), tile 0x000, attr
// 0x32, built by C1/1979 and dispatched by C1/17DD while $9609 != 0. The picture is the entries as the menu pass last
// placed them and the next NMI shipped them (h->handOamShown / handVisShown), not the live $9609 / $95D5.
static void battleTargetCursorRender(CtFramePieces* fp, const uint8_t* mem, const CtBattleHost* h) {
  g_bPieceCls = CT_BPCLS_HAND;                              // (the pieces check: what the pieces below are)
  if (!fp || !mem || !h || !h->mvInited || !h->handVisShown) return;
  // The hand's attribute is 32 (C1/19D8 / C1/1AD2 `LDA #32 / STA $0703,X`): OBJ palette 1, colours 13-15 only (the
  // bracket's three), so its middle band pulses with CF/E5AA's $A4EF grey; they are read from the uploaded CGRAM.
  // The palette is the shipped attribute's (bits 1-3): CF/E6AA's per-pass `AND #F1 / ORA $9F46` turns it to palette 5
  // while `$9F46` bit 3 is set (battle.c, the bank-CF pass).
  if (getenv("CT_BATTLE_HANDTRACE"))     // each shown sprite's OAM x/y, the oracle's $0700+d*4 / $0701+d*4
    for (int d = 0; d < 4; d++)
      if ((h->handVisShown >> d) & 1)
        printf("battlehand: sprite%d cmb=%d oam=%02X,%02X grp=%02X a62d=%02X%02X%02X page=%d\n", d, h->handOamShown[d].cmb,
               h->handOamShown[d].x, h->handOamShown[d].y, mem[BR_TARGET_GROUP], mem[BR_TARGET_HIGHLIGHT], mem[BR_TARGET_HIGHLIGHT + 1], mem[BR_TARGET_HIGHLIGHT + 2],
               h->handPageShown == 0xFF ? -1 : h->handPageShown);
  // The entry's palette is its attribute's: 32 = OBJ palette 1, 3A = palette 5 (CF/E6AA); and its OBJ priority 3
  // (bits 4-5) goes through the screens' colour math like every battle sprite. battle_multitarget_cursor.md, Host
  // drawing notes.
  for (int d = 3; d >= 0; d--) {                            // entry 0 over 1 over 2 over 3 (the lower OAM index in front)
    if (!((h->handVisShown >> d) & 1)) continue;
    int attr = h->handOamShown[d].attr, pal = (attr >> 1) & 7;
    uint16_t palw[16];
    for (int i = 0; i < 16; i++)
      palw[i] = (uint16_t)(h->fxCgram[(128 + 16 * pal + i) * 2] | (h->fxCgram[(128 + 16 * pal + i) * 2 + 1] << 8));
    g_recPal = pal;
    g_recPrio = (attr >> 4) & 3;                        // (THE HAND UNDER THE MIST)
    int ax = h->handOamShown[d].x, ay = h->handOamShown[d].y > 256 - 16 ? h->handOamShown[d].y - 256 : h->handOamShown[d].y;
    g_bRunAt = d;
    bpBegin(fp, ax, ay, 16, CT_PIECE_QUADS, 0, 0, palw);
    for (int cy = 0; cy < 2; cy++)
      for (int cx = 0; cx < 2; cx++) {
        int ti = 0x000 + cx + 0x10 * cy;                   // tile 0x000 quad: 0x00,0x01,0x10,0x11
        const uint8_t* tt = CtBattleUiObjTile(ti);         // the boot's own upload (CC/E22E: FF:9CF0 / FF:9D30)
        if (!tt) continue;
        for (int yy = 0; yy < 8; yy++) {
          int p0 = tt[yy*2], p1 = tt[yy*2+1], p2 = tt[16+yy*2], p3 = tt[16+yy*2+1];
          for (int xx = 0; xx < 8; xx++) {
            int b = 7 - xx;
            int v = ((p0>>b)&1) | (((p1>>b)&1)<<1) | (((p2>>b)&1)<<2) | (((p3>>b)&1)<<3);
            if (v == 0) continue;                          // CGRAM index 0 = transparent
            bpPix(ax + cx*8 + xx, ay + cy*8 + yy, v);
          }
        }
      }
    bpEnd();
  }
  g_recPal = -1; g_recPrio = -1;
}

// The list. Its order is the ROM's own OAM order (CF/E83F: a descending sort by screen Y, members and enemies interleaved), then a
// program's cloud (CD/2BFC, OAM 4-19), the chooser's bracket ($9609 = 0) and the hand over a target ($9609 = 1).
void CtFightFiguresMake(CtFightFigures* to, const CtFightFiguresFrom* from) {
  to->pieces.n = 0; to->owners = 0; to->hasObjs = 0;
  g_recPrio = g_recPal = -1; g_recOwn = CT_MOT_FIXED;      // (the bracket and the hand leave theirs behind)
  g_bFieldOam = from->fieldOam; g_bNoPopups = from->noNumbers; g_recPriorities = from->priorities; g_recOwners = to;
  battleCombatantsRender(&to->pieces, from->cmbMem, from->cmbHost);
  to->under = to->pieces.n;
  g_recOwners = NULL;                                // (for the frames between the rest stands still on the screen)
  if (from->extras & CT_FIG_CLOUD) battleFxCloudRender(&to->pieces, from->host);
  if (from->extras & CT_FIG_BRACKET) battleBracketRender(&to->pieces, from->mem, from->host);
  if (from->extras & CT_FIG_HAND) battleTargetCursorRender(&to->pieces, from->mem, from->host);
  g_bFieldOam = NULL; g_bNoPopups = 0; g_recPriorities = 0;
}
