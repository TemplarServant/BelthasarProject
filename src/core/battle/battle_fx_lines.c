// battle_fx_lines.c -- a fight's picture as registers a line: the HDMA tables walked once a picture (frame.h CtFrameFight),
// and how the shapes go on past the screen (a mod).
#include <stdlib.h>
#include <string.h>
#include "battle_ram.h"
#include "field_ram.h"
#include "battle_fxwide.h"
#include "battle_fxpic.h"
#include "battle_module.h"
#include "battle_fx_priv.h"

// ---- The battle effect layer: BG3 through the two windows, and colour math, per scanline ----
// Evaluated from the ROM's own HDMA tables (channels 0, 3-7: $C867 $C8EE $C91B $C948 $C975, h->fxWinTbl); fb row y
// takes transfers 0..y. `cov` = the arena composite's main-screen layer per pixel; gBattleFxRowModelled[] marks the
// lines whose sub screen is modelled. disasm/notes/battle_effect_orbit.md sec. 8.4, 9, 10.
typedef struct { const uint8_t* mem; uint16_t tbl; int unit; uint16_t ind, base; uint8_t rep; int doT, term; } BtHdmaCh;
uint8_t gBattleLineCutRam[BT_LINE_CUTS][0x10000];
const uint8_t* gBattleFxCutSnap[BT_LINE_CUTS];
int gBattleFxCutLine[BT_LINE_CUTS], gBattleFxCutN = 0;
// A preset is on the screen a frame after its install: D1/FE4C is the V-IRQ's, at the bottom of the picture
// (battleIrqFrame). battlePresetKeepOld saves the nine tables and the `$CA22` the install replaced;
// CtBattlePictureTables puts them in the picture's own copy of the page. battle_picture_lags.md, source notes.
static uint8_t gPresetOld[8 * 0x2D + 0x1E], gPresetOldSide;
static const CtBattleHost* gPresetOldH; static int gPresetOldF = -1;
void battlePresetKeepOld(CtBattleHost* h) {
  memcpy(gPresetOld, h->mem + BR_HDMA_TABLES, sizeof gPresetOld); gPresetOldSide = h->mem[BR_HUD_SIDE_INSTALLED];
  gPresetOldH = h; gPresetOldF = h->frames;
}
void CtBattlePictureTables(const CtBattleHost* h, uint8_t* page) {
  // (in the exit tail the fight's frames stand still, and the picture's tables are the field's)
  if (!h || !h->mem || gPresetOldH != h || gPresetOldF != h->frames || gBattleTailHdma) return;
  for (int k = 0; k <= gBattleFxCutN; k++) {                       // the page, then each line cut's copy of it
    uint8_t* m = k ? gBattleLineCutRam[k - 1] : page;
    memcpy(m + BR_HDMA_TABLES, gPresetOld, sizeof gPresetOld); m[BR_HUD_SIDE_INSTALLED] = gPresetOldSide;
  }
}
// The fixed colour carries over. COLDATA ($2132) is written only through channel 3's HDMA tables (no CPU store in the
// battle code), and an entry writes only the components its bits 5-7 name, so a frame's top lines keep the others from
// the previous frame's last run. That run is line 210's: at line 211 the V-IRQ D1/FE97 stores 0 into $420C and the HDMA
// stands. The compose leaves the components of that line here for the next compose (--sweepfxcompose sets them from the
// oracle's PPU). R | G << 5 | B << 10.
int gBattleFxFixCarry = 0;
// `x0` > 0 / `wide`: the widescreen mod's arena (settings.h widescreen): `fb` is the wider picture with the view's
// column 0 at x0. A column outside the view takes its windows from the view's nearest column and samples BG3 at its own
// place; the frame's state (rows, front marks, the fixed colour's carry) stays the view's compose's, and BG3's front
// pixels are finished here, since no sprite stands in the sides.
// A line whose colour math adds a sub screen of the sprites alone (TS = OBJ, CGWSEL bit 1) to BG3 and nothing else
// (battle_effect_orbit.md sec. 12); and one whose sub screen is the main screen less BG3 (sec. 10), the two screens
// windowed alike: a layer's TMW / TSW bit counts only where one of its windows is on (ppu_getWindowState).
int battleFxSubRest(int TM, int TS, int TMW, int TSW, int cgwsel, int cgadsub, const uint8_t* ws) {
  const int won = ((ws[0] & 0x0A) ? 0x01 : 0) | ((ws[0] & 0xA0) ? 0x02 : 0) | ((ws[1] & 0xA0) ? 0x08 : 0)
                | ((ws[2] & 0x0A) ? 0x10 : 0);                    // (THE LAYERS A WINDOW IS ON)
  return (cgwsel & 0x02) && (TS & 0x1B) && !(TS & 0x04) && (TS & 0x1B) == (TM & 0x1B) && !((TSW ^ TMW) & 0x1B & won)
         && !(cgadsub & 0x3B);
}
int battleFxSubMore(int TM, int TS, int TMW, int TSW, int cgwsel, int cgadsub, const uint8_t* ws) {
  const int won = ((ws[0] & 0x0A) ? 0x01 : 0) | ((ws[0] & 0xA0) ? 0x02 : 0) | ((ws[1] & 0xA0) ? 0x08 : 0)
                | ((ws[2] & 0x0A) ? 0x10 : 0);
  const int ex = TS & 0x03 & ~TM;
  return (ex == 1 || ex == 2) && (cgwsel & 0x02) && !(TS & 0x04) && (TS & 0x1B & ~ex) == (TM & 0x1B)
         && !((TSW ^ TMW) & 0x1B & ~ex & won) && !(TSW & ex & won) && !(cgadsub & 0x3B);
}
int battleFxSubArena(int TM, int TS, int TMW, int TSW, int cgwsel, int cgadsub, const uint8_t* ws) {
  const int won = ((ws[0] & 0x0A) ? 0x01 : 0) | ((ws[0] & 0xA0) ? 0x02 : 0);
  return (cgwsel & 0x02) && (TS & 0x03) && (TS & 0x1F) == (TM & 0x03) && !((TSW ^ TMW) & 0x03 & won) && !(cgadsub & 0x3B);
}
int battleFxSubObjOnly(int TS, int TSW, int cgwsel, int cgadsub, const uint8_t* ws) {
  return (cgwsel & 0x02) && (TS & 0x1F) == 0x10 && !(cgadsub & 0x3B) && !((TSW & 0x10) && (ws[2] & 0x0A));
}
// A band row that shows the arena takes the registers of arena row `best`, except what a program writes a line at a time,
// four bytes a record. There the row takes its own record, counted on from the best row's: the tables only leave the
// records for the band. docs/WIDESCREEN.md.
//   $C161 / $C4E1  a record a line: a circle's edges (CD/35A5, to line DE), BG3's scroll (ops B3, EB, ED, F3, to line 211)
//   $BD89          BG3's scroll, 32 records over and over (CD/0706)
//   $BB05          the colour ramp, 96 records over and over, each one setting B, G or R (CD/2D51)
static uint16_t btFxRecOn(uint16_t p, int d) {      // the record d lines on from p, or 0
  static const struct { uint16_t at, size; uint8_t loop; } T[] = {
    { BR_FX_LINE_BUFFER_A, 0x380, 0 }, { BR_FX_LINE_BUFFER_B, 0x380, 0 },
    { BR_ARENA_BG3_SCROLL_REC, 0x80, 1 }, { BR_COLRAMP_REC, 0x180, 1 } };
  for (int i = 0; i < 4; i++) {
    int o = p - T[i].at;
    if (o < 0 || o >= T[i].size) continue;
    o += 4 * d;
    if (T[i].loop) o = ((o % T[i].size) + T[i].size) % T[i].size;
    return o >= 0 && o < T[i].size ? (uint16_t)(T[i].at + o) : 0;
  }
  return 0;
}
BtFxBelow gFxBelow[2][2];
uint16_t btFxEdges(const uint8_t* rd, int buf, int w, int line) {   // window w's edges on a line: left, right << 8
  const uint8_t* p = rd + (buf ? BR_FX_LINE_BUFFER_B : BR_FX_LINE_BUFFER_A) + 4 * line + 2 * w;
  return (uint16_t)(p[0] | (p[1] << 8));
}
// Window w's edges on a line the ROM left out: 1 and the kept shape's (none past its end), or 0: no shape is kept there.
int btFxEdgesKept(const uint8_t* rd, int buf, int w, int line, uint16_t* edges) {
  const BtFxBelow* t = &gFxBelow[buf][w];
  if (!t->n || line < t->from || btFxEdges(rd, buf, w, t->from - 1) != t->last) return 0;
  *edges = line < t->from + t->n ? t->row[line - t->from] : BT_FX_NO_EDGES;
  return 1;
}
BtFxSide gFxSide[2][2][BT_FX_KEPT];
void btFxSideKeep(int buf, int w, int line, uint16_t edges, int left, int right) {
  if (line >= 0 && line < BT_FX_KEPT) gFxSide[buf][w][line] = (BtFxSide){ 1, 0, edges, (int16_t)left, (int16_t)right };
}
BtFxAbove gFxAbove[2][2];
uint16_t btFxCut(int left, int right) {      // the edges as the line buffer would have them
  return left > 255 || right < 0 || left > right ? BT_FX_NO_EDGES : (uint16_t)((left < 0 ? 0 : left) | (right > 255 ? 255 : right) << 8);
}
int btFxDrawn(const uint8_t* s) { return s[BR_NMI_FRAME_COUNT] & 1; }   // the line buffer being drawn
void btFxSidesDrop(const uint8_t* s, int w, int other) {   // (`other`: something that is no circle's takes the window)
  memset(gFxSide[btFxDrawn(s)][w], 0, sizeof gFxSide[0][0]); gFxAbove[btFxDrawn(s)][w].on = 0;
  battleFxGoOnEmptied(w, other);
}
void btFxSidesForget(const uint8_t* s, int w) { btFxSidesDrop(s, w, 1); }
void battleFxSidesForgetAll(void) { memset(gFxSide, 0, sizeof gFxSide); memset(gFxAbove, 0, sizeof gFxAbove); battleFxGoOnForget(); }
static int btFxInLineBuffers(uint16_t at) { return at >= BR_FX_LINE_BUFFER_A && at < BR_FX_LINE_BUFFER_B + 4 * BT_FX_LINES; }
// The edges past the view of the windows R has from line `line` of the buffer the record `at` stands in.
static void btFxSidesTake(CtFrameFightRegs* R, uint16_t at, int line) {
  R->sideOn = 0;
  if (!btFxInLineBuffers(at)) return;
  for (int w = 0; w < 2; w++) {
    const BtFxSide* const e = &gFxSide[at >= BR_FX_LINE_BUFFER_B][w][line];
    if (!e->on || e->edges != (R->reg[0x26 + 2 * w] | (R->reg[0x27 + 2 * w] << 8))) continue;
    R->sideOn |= (uint8_t)(1 << w); R->side[w][0] = e->left; R->side[w][1] = e->right;
    if (e->reach && battleFxPictureWide()) { const uint16_t cut = btFxCut(e->left, e->right); R->reg[0x26 + 2 * w] = (uint8_t)cut; R->reg[0x27 + 2 * w] = (uint8_t)(cut >> 8); }
  }
}
static int btFxRecLine(uint16_t at) { return (at - (at >= BR_FX_LINE_BUFFER_B ? BR_FX_LINE_BUFFER_B : BR_FX_LINE_BUFFER_A)) / 4; }
// Every table of the fight ends after line 211 (each preset at CE:F58E is 212 lines long): no line below reads a record.
enum { BT_FX_LAST_READ = 211, BT_FX_LAST_EDGE = 0xDE };   // (...and the last line a circle's edges are written for)
static uint16_t s_fxRec[CT_FIGHT_LINES][3];        // the record the line's BG3 scroll, colour math and window edges were read from, or 0
enum { BT_FX_RAMP = 0x180 / 4 };                    // (the colour ramp's records, a line each: the block goes round)
// The colour the ramp has given the fixed colour by the record `d` lines on from `rec`: each of the three as the last record up
// to there set it. 0: `rec` is not the ramp's.
static int btFxRampAt(CtFrameFightRegs* R, const uint8_t* rd, uint16_t rec, int d) {
  if (rec < BR_COLRAMP_REC || rec >= BR_COLRAMP_REC + 4 * BT_FX_RAMP) return 0;
  for (int l = d, left = 7; left && l > d - BT_FX_RAMP; l--) {
    const uint8_t v = rd[btFxRecOn(rec, l) + 2]; const int now = (v >> 5) & left;
    if (now & 4) R->fixB = v & 0x1F;
    if (now & 2) R->fixG = v & 0x1F;
    if (now & 1) R->fixR = v & 0x1F;
    left &= ~now;
  }
  return 1;
}
static CtFrameFightRegs btFxBandRow(const CtFrameFight* o, const uint8_t* mem, int best, int line) {
  CtFrameFightRegs R = o->regs[best];
  const uint8_t* rd = mem;
  for (int k = 0; k < gBattleFxCutN; k++) if (line < gBattleFxCutLine[k]) { rd = gBattleFxCutSnap[k]; break; }
  // (BG3's scroll in the line buffers is written to line 211 and holds below; the 32 records at $BD89 go round)
  const uint16_t at = s_fxRec[best][0];
  uint16_t p = btFxRecOn(at, (btFxInLineBuffers(at) && line > BT_FX_LAST_READ ? BT_FX_LAST_READ : line) - best);
  if (p) { R.hs3 = (rd[p] | (rd[p + 1] << 8)) & 0x3FF; R.vs3 = (rd[p + 2] | (rd[p + 3] << 8)) & 0x3FF; }
  const int ramp = line - BT_FX_RAMP > best ? line - BT_FX_RAMP : best;   // (once round the ramp's records is enough)
  for (int l = ramp + 1; l <= line; l++) {                      // (COLDATA: each record sets one of the three, the rest hold)
    if (!(p = btFxRecOn(s_fxRec[best][1], l - best))) break;
    const uint8_t v = rd[p + 2];
    if (v & 0x80) R.fixB = v & 0x1F;
    if (v & 0x40) R.fixG = v & 0x1F;
    if (v & 0x20) R.fixR = v & 0x1F;
  }
  if (line < best) btFxRampAt(&R, rd, s_fxRec[best][1], line - best);   // (the band over the arena)
  p = btFxRecOn(s_fxRec[best][2], (line > BT_FX_LAST_EDGE ? BT_FX_LAST_EDGE : line) - best);
  if (p) memcpy(R.reg + 0x26, rd + p, 4);
  for (int w = 0; w < 2 && line > BT_FX_LAST_READ && btFxInLineBuffers(p); w++) {
    uint16_t edges;
    if (btFxEdgesKept(rd, p >= BR_FX_LINE_BUFFER_B, w, line, &edges)) { R.reg[0x26 + 2 * w] = (uint8_t)edges; R.reg[0x27 + 2 * w] = (uint8_t)(edges >> 8); }
  }
  if (p) btFxSidesTake(&R, p, line);
  return R;
}
#define BT_FX_SIG(R) (((R).TM & 0xFF) | (((R).cgwsel & 0xFF) << 8) | (((R).cgadsub & 0xFF) << 16))
// The arena line a band's line takes its registers from: the nearest with the arena's setup `sig`, towards the screen's
// middle first (the arena the band borders, not the margin rows past it). -1 = none.
static int btFxNearest(const CtFrameFight* o, int line, int sig) {
  const int dir = line < CT_FIGHT_LINES / 2 ? 1 : -1;
  for (int d = 1; d < 256; d++) {
    const int a = line + dir * d, b = line - dir * d;
    if (a >= 0 && a < CT_FIGHT_LINES && o->own[a] && BT_FX_SIG(o->regs[a]) == sig) return a;
    if (b >= 0 && b < CT_FIGHT_LINES && o->own[b] && BT_FX_SIG(o->regs[b]) == sig && d > 64) return b;
  }
  return -1;
}
// The registers of the lines past the picture's edge (0: above, line -1 - k at row k; 1: under it, line 224 + k), counted on from
// arena row `best`: what a program writes line by line goes on, a window's edges with the shape the ROM cut there.
static void btFxPastTake(CtFrameFight* o, const uint8_t* mem, int best, int edge) {
  // (the lines the tables no longer reach hold line 211's records: count from that one)
  const int from = edge && best > BT_FX_LAST_READ && o->own[BT_FX_LAST_READ] ? BT_FX_LAST_READ : best;
  if (edge) { for (int k = 0; k < CT_FIGHT_PAST; k++) o->under[k] = btFxBandRow(o, mem, from, CT_FIGHT_LINES + k); return; }
  const CtFrameFightRegs first = btFxBandRow(o, mem, from, 0);     // (its windows: the buffer has no line above its first)
  const uint16_t at = btFxRecOn(s_fxRec[from][2], -from);
  for (int k = 0; k < CT_FIGHT_PAST; k++) {
    CtFrameFightRegs* R = &o->over[k];
    *R = btFxBandRow(o, mem, from, -1 - k);
    memcpy(R->reg + 0x26, first.reg + 0x26, 4); R->sideOn = first.sideOn; memcpy(R->side, first.side, sizeof R->side);
    for (int w = 0; w < 2 && btFxInLineBuffers(at); w++) {
      const BtFxAbove* const t = &gFxAbove[at >= BR_FX_LINE_BUFFER_B][w];
      if (!t->on || t->first != (first.reg[0x26 + 2 * w] | (first.reg[0x27 + 2 * w] << 8))) continue;
      const uint16_t cut = btFxCut(t->row[k][0], t->row[k][1]);
      R->reg[0x26 + 2 * w] = (uint8_t)cut; R->reg[0x27 + 2 * w] = (uint8_t)(cut >> 8);
      R->sideOn |= (uint8_t)(1 << w); R->side[w][0] = t->row[k][0]; R->side[w][1] = t->row[k][1];
    }
  }
}
// The colour ramp goes on where the tables leave it, for the lines a mod shows: under the bottom windows (the table's last entry
// is one record, held to the end), and past the screen's first and last line.
static void btFxRampOn(CtFrameFight* o, const uint8_t* mem, int sig) {
  int at = -1;
  for (int l = 0; l <= BT_FX_LAST_READ; l++)
    if (o->own[l] && BT_FX_SIG(o->regs[l]) == sig && s_fxRec[l][1] >= BR_COLRAMP_REC && s_fxRec[l][1] < BR_COLRAMP_REC + 4 * BT_FX_RAMP) at = l;
  if (at < 0) return;
  const uint16_t rec = s_fxRec[at][1];
  for (int l = at + 1; l < CT_FIGHT_LINES; l++) {
    if (!o->own[l] || s_fxRec[l][1] || BT_FX_SIG(o->regs[l]) != sig) continue;
    o->band[l] = o->regs[l]; o->side[l] = 1; btFxRampAt(&o->band[l], mem, rec, l - at);
    if (l > BT_FX_LAST_READ) o->regs[l] = o->band[l];            // (under the screen's last the game shows none: a mod's, as the sides')
  }
  const uint8_t* const top = gBattleFxCutN ? gBattleFxCutSnap[0] : mem;   // (the lines over the first cut)
  if (o->edgeOn[0]) for (int k = 0; k < CT_FIGHT_PAST; k++) btFxRampAt(&o->over[k], top, rec, -1 - k - at);
  if (o->edgeOn[1]) for (int k = 0; k < CT_FIGHT_PAST; k++) btFxRampAt(&o->under[k], mem, rec, CT_FIGHT_LINES + k - at);
}
// Under a circle that goes on, and where a mod shows lines over the screen's first, the first lines too: until the ramp has set
// each of the three they hold what the last picture ended with. The game's own circle is gone by the time its ramp turns, and the
// lines above have the ramp's colours: the first ones would be a band of another colour between.
static void btFxRampTop(CtFrameFight* o, const uint8_t* mem) {
  const uint8_t* const rd = gBattleFxCutN ? gBattleFxCutSnap[0] : mem;
  for (int l = 0, left = 7; l < BT_FX_RAMP && left && o->own[l]; l++) {
    const uint16_t rec = s_fxRec[l][1];
    if (!btFxRampAt(&o->regs[l], rd, rec, 0)) return;
    left &= ~(rd[rec + 2] >> 5);
  }
}
// The fight's eight channels: 0, 3-7 the effect layer's (battle_effect_orbit.md sec. 8.4, 9, 10), 1 and 2 the arena's scroll
// (tables CD/09F1 sets up; sec. 8.3), 6 $2105 and the MOSAIC. In the order of `BT_CH_*`, not the DMA's.
enum { BT_CH_BASES, BT_CH_BG3, BT_CH_SCREENS, BT_CH_MATH, BT_CH_MODE, BT_CH_WIN, BT_CH_BG1, BT_CH_BG2, BT_CHANNELS };
void CtBattleLinesFill(CtFrameFight* o, const uint8_t* mem, const uint8_t* words, const CtBattleHost* h) {
  btFxDrawReady();                                                  // (the lines are drawn on every core)
  const int H = CT_FIGHT_LINES;
  o->on = mem != NULL; o->fx = mem && h && h->mvInited; o->mosaics = 0; o->edgeOn[0] = o->edgeOn[1] = 0;
  if (!mem) return;
  static const uint16_t tblFight[BT_CHANNELS] = { BR_HDMA_TABLE(0), BR_HDMA_TABLE(3), BR_HDMA_TABLE(4), BR_HDMA_TABLE(5), BR_HDMA_TABLE(6), 0, BR_HDMA_TABLE(1), BR_HDMA_TABLE(2) };
  static const int unitFight[BT_CHANNELS] = { 4, 4, 4, 4, 2, 4, 4, 4 };
  // The exit tail (gBattleTailHdma): the FIELD's program, FD/C1EE's channels over the table set `$0153 & 0F` names (FD/C264-C2BD:
  // $7F:0F80 or $7F:1238, a channel every $57 bytes) -- 0 the map bases, 1 / 2 / 3 the layers' scrolls, 4 TM / TS and their
  // windows, 5 window 1's edges ($2126, mode 1), 6 CGADSUB and COLDATA ($2131, mode 1), none for BGMODE. CGWSEL, BGMODE, the
  // mosaic and window 2 keep what the fight's last line left (gBtRegHeld); in the frames without HDMA every one of these does.
  // The scrolls do not: D1/F4F5-F545 store `$2C70`-`$2C7A` into them on every tail NMI (long stores), and the channels go on
  // from there.
  static const uint16_t tblField[BT_CHANNELS] = { 0 * 0x57, 3 * 0x57, 4 * 0x57, 6 * 0x57, 0, 5 * 0x57, 1 * 0x57, 2 * 0x57 };
  static const int unitField[BT_CHANNELS] = { 4, 4, 4, 2, 0, 2, 4, 4 };
  static const uint8_t onField[BT_CHANNELS] = { 0x01, 0x08, 0x10, 0x40, 0, 0x20, 0x02, 0x04 };   // (their bits of `$28`, the mask C0/0AFF returns)
  static uint8_t gBtRegHeld[0x40];
  const int tail = gBattleTailHdma;
  const int* unit = tail ? unitField : unitFight;
  const uint16_t setBase = (mem[FR_HDMA_BUILD_FLAGS] & 0x0F) ? 0x1238 : 0x0F80;
  const uint8_t hdmaen = tail == 1 ? mem[FR_HDMAEN_SHADOW] : 0;
  // The scroll counters the records were filled from, as the picture has them ($2C70..$2C7B: a drifting layer's step is not a shake).
  const uint8_t* const sw = words ? words : mem + BR_BATTLE_SCROLL;
  int base[4], cur[4]; for (int k = 0; k < 4; k++) o->words[k] = (int16_t)(base[k] = cur[k] = (sw[k * 2] | (sw[k * 2 + 1] << 8)) & 0x3FF);
  const uint8_t* fw = tail ? words : NULL;
  if (tail) mem += 0x10000;                                        // (the tables and their records are bank $7F's)
  BtHdmaCh ch[BT_CHANNELS];
  const uint8_t* early = !tail && gBattleFxCutN ? gBattleFxCutSnap[0] : mem;  // the tables the runs below the first cut read
  for (int i = 0; i < BT_CHANNELS; i++) {                          // dma_initHdma (line 0: before the cut)
    BtHdmaCh* c = &ch[i];
    c->mem = mem; c->unit = unit[i];
    c->tbl = tail ? (uint16_t)(setBase + tblField[i]) : i == BT_CH_WIN ? (h ? h->fxWinTbl : 0) : tblFight[i];
    c->rep = early[c->tbl++]; c->term = c->rep == 0 || (tail && !(hdmaen & onField[i])) || (i == BT_CH_WIN && !h);
    c->ind = c->base = (uint16_t)(early[c->tbl] | (early[(uint16_t)(c->tbl + 1)] << 8)); c->tbl += 2;
    c->doT = 1;
  }
  uint8_t reg[0x40]; if (tail) memcpy(reg, gBtRegHeld, sizeof reg); else memset(reg, 0, sizeof reg);
  // The entry each channel's registers came from (its base, at the last transfer): the table steps to its NEXT entry a
  // line before that entry's first transfer, so `ch[i].base` on a band's last row is already the next band's.
  // battle_effect_orbit.md, source notes.
  uint16_t from[BT_CHANNELS]; for (int i = 0; i < BT_CHANNELS; i++) from[i] = ch[i].base;
  int rowOf[2] = { -1, -1 };                                       // (the record BG1's / BG2's scroll was read from)
  static const int rowLo[2] = { BR_ARENA_BG1_SCROLL_REC, BR_ARENA_BG2_SCROLL_REC };
  int mosAt = 0, mosBand = 0;                                      // (the mosaic's anchor line, whose shadow it is)
  int hs3 = fw ? (fw[8] | (fw[9] << 8)) & 0x3FF : 0, vs3 = fw ? (fw[10] | (fw[11] << 8)) & 0x3FF : 0, sp = 0, sp2 = 0;
  static const uint8_t noWin[5];
  const uint8_t* ws = h ? h->fxWinSel : noWin;                     // $2123 $2124 $2125 $212A $212B
  int fixR = gBattleFxFixCarry & 0x1F, fixG = (gBattleFxFixCarry >> 5) & 0x1F, fixB = (gBattleFxFixCarry >> 10) & 0x1F;
  static int dbgF = -2; if (dbgF == -2) { const char* e = getenv("CT_BATTLE_FXLINES"); dbgF = e ? atoi(e) : -1; }
  uint16_t rec[3] = { 0, 0, 0 };                                   // (channels 1, 3, 5: the record this line read, or 0)
  for (int line = 0; line < H; line++) {
    const uint8_t* rd = mem;                                       // this run is line `line`'s (h 1104): the cuts
    for (int k = 0; k < gBattleFxCutN && !tail; k++) if (line < gBattleFxCutLine[k]) { rd = gBattleFxCutSnap[k]; break; }
    if (line == CT_FIGHT_IRQ_LINE) {                               // the V-IRQ D1/FE97: `STA $420C` = 0, the registers hold
      if (o->fx) { gBattleFxFixCarry = fixR | (fixG << 5) | (fixB << 10); memcpy(gBtRegHeld, reg, sizeof gBtRegHeld); }
      if (tail) for (int i = 0; i < BT_CHANNELS; i++) ch[i].term = 1;   // (the fight's tables are read on: frame.h)
    }
    for (int i = 0; i < BT_CHANNELS; i++) {                        // dma_doHdma: transfers
      BtHdmaCh* c = &ch[i];
      if (c->term || !c->doT) continue;
      from[i] = c->base;
      if ((i & 1) && i < BT_CH_BG1) rec[i >> 1] = c->rep & 0x80 ? c->ind : 0;
      if (i >= BT_CH_BG1) rowOf[i - BT_CH_BG1] = c->ind;
      if (i == BT_CH_MODE) { mosAt = line; mosBand = c->ind == BR_BAND_BGMODE; }
      for (int j = 0; j < c->unit; j++) {
        uint8_t v = rd[c->ind++];
        switch (i) {
          case BT_CH_BASES: reg[0x07 + j] = v; break;
          case BT_CH_BG3: if (j < 2) { hs3 = ((v << 8) | (sp & 0xF8) | (sp2 & 7)) & 0x3FF; sp = sp2 = v; }   // ppu.c $2111
                  else { vs3 = ((v << 8) | sp) & 0x3FF; sp = v; } break;                              //       $2112
          case BT_CH_SCREENS: reg[0x2C + j] = v; break;
          case BT_CH_MATH: reg[(tail ? 0x31 : 0x30) + j] = v;
                  if (j == (tail ? 1 : 2)) { if (v & 0x80) fixB = v & 0x1F; if (v & 0x40) fixG = v & 0x1F; if (v & 0x20) fixR = v & 0x1F; }
                  break;
          case BT_CH_MODE: reg[0x05 + j] = v; break;
          case BT_CH_WIN: reg[0x26 + j] = v; break;
          default: { int* const w = &cur[(i - BT_CH_BG1) * 2 + (j >> 1)];   // BG1's / BG2's (H, V), low byte then high
                  *w = j & 1 ? (*w & 0xFF) | ((v & 3) << 8) : v; } break;
        }
      }
    }
    for (int i = 0; i < BT_CHANNELS; i++) {                        // dma_doHdma: updates
      BtHdmaCh* c = &ch[i];
      if (c->term) continue;
      c->rep--; c->doT = (c->rep & 0x80) != 0;
      uint8_t nr = rd[c->tbl];
      if ((c->rep & 0x7F) == 0) {
        c->rep = nr; c->tbl++;
        if (c->rep == 0) c->term = 1;                              // the table's end: the registers (and the block they came
        else { c->ind = c->base = (uint16_t)(rd[c->tbl] | (rd[(uint16_t)(c->tbl + 1)] << 8)); c->tbl += 2; }   //   from) hold
        c->doT = 1;
      }
    }
    // The arena's scroll and the mosaic (CD/0A91-0A9B; the shadows `$BE9A` / `$C150`, battle_flee.md): a run on line L sets the
    // lines after it and anchors the blocks' rows there.
    for (int k = 0; k < 4; k++) o->scroll[line][k] = (int16_t)((((cur[k] - base[k]) + 0x200) & 0x3FF) - 0x200);
    o->arena[line] = 0;
    for (int b = 0; b < 2; b++) if (tail || (rowOf[b] >= rowLo[b] && rowOf[b] < rowLo[b] + 0x80)) o->arena[line] |= (uint8_t)(1 << b);
    { const int sz = (reg[0x06] >> 4) + 1, mos = sz > 1 && (reg[0x06] & 0x0F);   // row `line` of the fb = PPU line line + 1
      o->mosSize[line] = (uint8_t)(mos ? sz : 1); o->mosSrc[line] = (int16_t)(mos ? line - (line + 1 - mosAt) % sz : line);
      o->mosBand[line] = (uint8_t)mosBand; o->mosaics += mos; }
    if (!o->fx) continue;
    // row `line` of the fb = PPU line line+1, rendered with the transfers of lines 0..line
    int TM = reg[0x2C], TS = reg[0x2D], TMW = reg[0x2E], TSW = reg[0x2F];
    int cgwsel = reg[0x30], cgadsub = reg[0x31];
    if (dbgF == h->frames)                                         // CT_BATTLE_FXLINES=<frame>: the evaluated registers
      printf("fxline f%d line %3d TM=%02X TS=%02X TMW=%02X TSW=%02X CGWSEL=%02X CGADSUB=%02X fix=(%d,%d,%d) W1=%d..%d W2=%d..%d "
             "BG3SC=%02X bg3=(%d,%d) mode=%02X sel=%02X/%02X/%02X log=%02X/%02X\n", h->frames, line + 1, TM, TS, TMW, TSW,
             cgwsel, cgadsub, fixR, fixG, fixB, reg[0x26], reg[0x27], reg[0x28], reg[0x29], reg[0x09], hs3, vs3, reg[0x05],
             ws[0], ws[1], ws[2], ws[3], ws[4]);
    const int addSub = (cgwsel & 0x02) != 0;
    int subRest = battleFxSubRest(TM, TS, TMW, TSW, cgwsel, cgadsub, ws);   // the sub screen = the main screen less BG3
    // Whose line this is: the effect's registers reach a line only through the shadow blocks: channel 4's entry at $BE8D
    // (D1/E7AF) and channel 5's at $BE95, or a per-line colour ramp's records $BB05..$BC84 (`80 00` / `80 10`, cleared by
    // CD/0CF7). The HUD band's lines ($C02B / $C02F) are CtBattleHudRender's. battle_effect_orbit.md sec. 9.
    if (tail) { from[2] = BR_PPU_HDMA_TM; from[3] = BR_PPU_HDMA_CGWSEL; }              // (the field's program has no band: every line is the arena's)
    const int ok = from[2] == BR_PPU_HDMA_TM && (from[3] == BR_PPU_HDMA_CGWSEL || (from[3] >= BR_COLRAMP_REC && from[3] < BR_COLRAMP_REC + 0x180))
                   && !(cgwsel & 0x01) && (!(addSub && (TS & 0x1B) && (cgadsub & 0x3F)) || subRest
                                           || battleFxSubObjOnly(TS, TSW, cgwsel, cgadsub, ws)
                                           || battleFxSubArena(TM, TS, TMW, TSW, cgwsel, cgadsub, ws)
                                           || battleFxSubMore(TM, TS, TMW, TSW, cgwsel, cgadsub, ws));
    CtFrameFightRegs* R = &o->regs[line]; o->own[line] = (uint8_t)ok;
    o->hud[line] = from[2] == BR_BAND_LAYERS || from[2] == BR_BAND_RAMP_REC || from[3] == BR_BAND_LAYERS || from[3] == BR_BAND_RAMP_REC;
    R->TM = TM; R->TS = TS; R->TMW = TMW; R->TSW = TSW; R->cgwsel = cgwsel; R->cgadsub = cgadsub;
    R->fixR = fixR; R->fixG = fixG; R->fixB = fixB; R->hs3 = hs3; R->vs3 = vs3; memcpy(R->reg, reg, sizeof R->reg);
    btFxSidesTake(R, tail ? 0 : rec[2], btFxRecLine(rec[2]));
    if (tail) memset(s_fxRec[line], 0, sizeof s_fxRec[line]); else memcpy(s_fxRec[line], rec, sizeof rec);
  }
  if (!o->fx) return;
  // The lines past the tables' end, which the game leaves black and a mod may show: with the windows at the top they are the
  // arena's, and go on from line 211's records as the uncovered lines of a band do.
  if (!tail && o->own[BT_FX_LAST_READ])
    for (int line = BT_FX_LAST_READ + 1; line < H; line++)
      if (o->own[line]) o->regs[line] = btFxBandRow(o, mem, BT_FX_LAST_READ, line);
  int pic = 0;                                                     // (BG3 with 16-pixel tiles on a line of the arena's)
  for (int line = 0; line < H && !pic; line++) pic = o->own[line] && ((o->regs[line].TM | o->regs[line].TS) & 0x04) && (o->regs[line].reg[0x05] & 0x40);
  CtBattleFxPicMake(pic ? h : NULL, gBattleFxBg3Placed, gBattleFxBg3At[0], gBattleFxBg3At[1]);
  // For the mods that show the arena on the HUD band's lines (the widescreen's sides, a lowered window): the arena's effect as
  // the nearest arena row has it (a tech's flash covers the whole screen). The
  // arena's setup is the TM, CGWSEL and CGADSUB most arena rows carry, so a band's edge line with its own setup (the
  // HUD's border) is not taken for the arena.
  int sigBulk = -1;
  { int sigs[CT_FIGHT_LINES], cnts[CT_FIGHT_LINES], ns = 0, bestN = 0;
    for (int l = 0; l < H; l++) {
      if (!o->own[l]) continue;
      int s = BT_FX_SIG(o->regs[l]), k = 0;
      while (k < ns && sigs[k] != s) k++;
      if (k == ns) { sigs[ns] = s; cnts[ns++] = 0; }
      if (++cnts[k] > bestN) { bestN = cnts[k]; sigBulk = s; }
    } }
  for (int e = 0; e < 2; e++) {
    int best = -1;
    for (int k = 0; k < H && best < 0; k++) { const int l = e ? H - 1 - k : k;
      if (o->own[l] && BT_FX_SIG(o->regs[l]) == sigBulk) best = l; }
    o->edgeOn[e] = best >= 0;
    if (best < 0) continue;
    btFxPastTake(o, mem, best, e);
  }
  for (int line = 0; line < H; line++) {
    // (the band's rows, and its border lines: an arena row touching the band whose layer set is not the arena's -- the
    //  HUD's edge line under the top HUD, TM 05 without math)
    int band = !o->own[line] && o->hud[line];
    if (!band && o->own[line] && BT_FX_SIG(o->regs[line]) != sigBulk)
      for (int e = -1; e <= 1; e += 2) { int n = line + e;
        if (n >= 0 && n < H && !o->own[n] && o->hud[n]) band = 1; }
    const int best = band || !o->own[line] ? btFxNearest(o, line, sigBulk) : -1;
    o->near[line] = best >= 0; o->side[line] = (uint8_t)(band && best >= 0);
    if (best >= 0) o->band[line] = btFxBandRow(o, mem, best, line);
  }
  if (!tail) btFxRampOn(o, mem, sigBulk);
  uint8_t lines[CT_FIGHT_LINES];                                   // (the widescreen's circles that go on, a mod)
  for (int line = 0; line < H; line++) lines[line] = (uint8_t)btFxInLineBuffers(s_fxRec[line > BT_FX_LAST_READ ? BT_FX_LAST_READ : line][2]);
  const int goOn = !tail && battleFxGoOnApply(o, mem, h->frames, lines);
  if (goOn || (!tail && battleFxPictureAbove())) btFxRampTop(o, mem);
}
