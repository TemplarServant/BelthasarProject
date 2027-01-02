// fight_fx.c -- draws an effect's layer over the arena: BG3 through the two windows and the colour math, from the lines
// battle_fx_lines.c hands over. In a pack's art (a mod: battle.h CtBattleFxArt) only the number a point of BG3 has is another.
#include <string.h>
#include "battle_fxmix.h"
#include "battle_fxpic.h"
#include "battle_fxscatter.h"
#include "battle_fx_priv.h"

// The layer's tile at a pixel: its map word, its number, and the pixel of it, turned as the word says.
typedef struct { int word, tile, x, y; } BtFxCell;
static inline int battleFxBg3PixelP(const CtBattleHost* h, int x, int line, int bg3sc, int hs, int vs, int big, int* pri);
static int battleFxBg3Pixel(const CtBattleHost* h, int x, int line, int bg3sc, int hs, int vs, int big) {
  return battleFxBg3PixelP(h, x, line, bg3sc, hs, vs, big, NULL);
}
static inline int battleFxBg3Cell(const CtBattleHost* h, int x, int line, int bg3sc, int hs, int vs, int big, BtFxCell* c) {
  int lx = (x + hs) & 0x3FF, ly = (line + vs) & 0x3FF;
  int tb = big ? 4 : 3, hb = big ? 0x200 : 0x100;
  int wider = bg3sc & 1, higher = (bg3sc >> 1) & 1;
  int adr = ((bg3sc & 0xFC) << 8) + ((((ly >> tb) & 0x1F) << 5) | ((lx >> tb) & 0x1F));
  if ((lx & hb) && wider) adr += 0x400;
  if ((ly & hb) && higher) adr += wider ? 0x800 : 0x400;
  adr &= 0x7FFF;
  if (adr < 0x7C00) return 0;                                      // outside the effect's VRAM window: not modelled
  int o = (adr - 0x7C00) * 2;
  int tile = h->fxBg3Map[o] | (h->fxBg3Map[o + 1] << 8);
  int tn = tile & 0x3FF;
  if (big) { if (((lx & 8) != 0) ^ ((tile & 0x4000) != 0)) tn += 1;
             if (((ly & 8) != 0) ^ ((tile & 0x8000) != 0)) tn += 0x10; }
  *c = (BtFxCell){ tile, tn & 0x3FF, (tile & 0x4000) ? 7 - (lx & 7) : (lx & 7), (tile & 0x8000) ? 7 - (ly & 7) : (ly & 7) };
  return 1;
}
// ...and the tile's priority bit (map word bit 13) into *pri when asked.
static inline int battleFxBg3PixelP(const CtBattleHost* h, int x, int line, int bg3sc, int hs, int vs, int big, int* pri) {
  BtFxCell c;
  if (x >= CT_FXPIC_COLOUR) { if (pri) *pri = (x & CT_FXSCATTER_FRONT) != 0; return x & (CT_FXSCATTER_FRONT - 1); }   // (a scatter's, past the screen)
  if (!battleFxBg3Cell(h, x, line, bg3sc, hs, vs, big, &c)) return 0;
  const int tile = c.word, col = 7 - c.x;
  long ba = (0x5000 + (long)c.tile * 8 + c.y) * 2 - 0xA000;        // 2bpp: tileNum * 4 * bitDepth words
  if (ba < 0 || ba + 1 >= (long)sizeof h->fxBg3Chr) return 0;
  int plane = h->fxBg3Chr[ba] | (h->fxBg3Chr[ba + 1] << 8);
  int px = ((plane >> col) & 1) | (((plane >> (8 + col)) & 1) << 1);
  if (pri) *pri = (tile & 0x2000) != 0;
  return px ? 4 * ((tile & 0x1C00) >> 10) + px : 0;
}
static int battleFxWinState(int en1, int inv1, int en2, int inv2, int logic, int x, int w1l, int w1r, int w2l, int w2r) {
  if (!en1 && !en2) return 0;                                      // ppu_getWindowState
  int t1 = x >= w1l && x <= w1r, t2 = x >= w2l && x <= w2r;
  if (en1 && !en2) return inv1 ? !t1 : t1;
  if (!en1 && en2) return inv2 ? !t2 : t2;
  if (inv1) t1 = !t1;
  if (inv2) t2 = !t2;
  switch (logic & 3) { case 0: return t1 || t2; case 1: return t1 && t2; case 2: return t1 != t2; default: return t1 == t2; }
}
uint8_t gBattleFxRowModelled[256];                                 // per row: 1 = this compositor's model covers it
uint8_t gBattleFxArenaRows[256];                                   // (a mod's: the band rows the view shows as arena, battle.h)
// The MOSAIC register row by row: HDMA channel 6 feeds $2106 (CD/0A91-0A9B, table $7E:C975; the shadows `$BE9A` /
// `$C150`). A run on line L sets the lines after it and anchors the blocks' rows there; runs above a line cut read that
// cut's copy. battle_flee.md, "The MOSAIC" and its source notes.
// CtBattleLinesFill reads it with the other channels.
// gBattleFxFront[y * 256 + x] = 1 where the pixel this compositor wrote is BG3 in front of the sprites: mode 1 with $2105
// bit 3 (ppu.c's actMode 8: BG3's priority tiles ahead of OBJ priority 3). The host puts those pixels back after drawing
// the combatants (the attract 07D's Frog Squash frog covers the enemies that way).
uint8_t gBattleFxFront[256 * 256];
// gBattleFxArenaOff[y * 256 + x] = 1 where the row's windows take BG1 and BG2 off the main screen (btFxRowPixels): the
// arena's priority tiles are not put back over the fighters there.
uint8_t gBattleFxArenaOff[256 * 256];
// For a pixel marked 2: BG3's colour (5 bits each, bits 0-14, after the colour window's clip), subtract (15), half (16) and
// the line's fixed colour (17-21 R, 22-26 G, 27-31 B) -- what ppu_handlePixel needs once the sub-screen pixel is known.
uint32_t gBattleFxFrontMath[256 * 256];
// What the compositor evaluated for each fb row, kept for the sprites' pass after it (CtBattleFxObjMath): the row's
// colour registers, window positions and BG3's scroll/map. `on` = the row is the compositor's; every compose rewrites
// all rows.
typedef struct {
  uint8_t on, cgwsel, cgadsub, ts, tsw, bg3sc, big3, fix[3];
  int16_t w[4];                                                    // (a side's column may ask past the screen's 0-255)
  uint16_t hs3, vs3;
} BtFxRow;
static BtFxRow gBattleFxRow[256];
// The sub screen is the arena alone (`TS & 1F` = `TM & 03`): a BG3 pixel takes the arena's pixel under it, or the fixed
// colour over the backdrop. And the main screen less BG3 with one more BG layer (`TS & 3 & ~TM`): the extra layer's
// pixels are the field's to hand in (CtBattleFxLayerAlone: R G B and flag bits 0-4). battle_effect_orbit.md,
// "The sub screen with one more BG layer" and source notes.
static const uint8_t* gBattleFxAlone[2]; static const uint8_t* gBattleFxSubEObjPrio;   // BG1's, BG2's own picture
void CtBattleFxLayerAlone(int layer, const uint8_t* rgbf) { if (layer == 1 || layer == 2) gBattleFxAlone[layer - 1] = rgbf; }
void CtBattleFxObjPrio(const uint8_t* objPrio) { gBattleFxSubEObjPrio = objPrio; }
// ...whose own picture this frame has none of (it is drawn after the lines are read: the reading goes by the registers alone, and
// whoever draws from them asks here). 1: the line's math cannot be made, the arena stands.
static int btFxAloneNone(const CtFrameFightRegs* R) {
  const int ex = R->TS & 0x03 & ~R->TM;
  return (R->cgwsel & 0x02) && (R->cgadsub & 0x3F) && (ex == 1 || ex == 2) && !gBattleFxAlone[ex - 1];
}
// The probe's picture in a pack's art, one point of it for each of the game's pixels (CT_HDART_REF=pack), or none.
static struct { const CtBattleFxArt* art; int i, j; int16_t at[CT_FIGHT_LINES][256]; } s_ref;   // (at: BG3's colour there, for the sprites' math; -1: the game's)
void CtBattleFxArtRef(const CtBattleFxArt* art, int i, int j) { s_ref.art = art; s_ref.i = i; s_ref.j = j; }
// A line under its registers (R = what the HDMA left for it): what decides its pixels, and which of its columns' it shares. It
// reads nothing of another line's pixels and marks its own line only: the lines are drawn on every core. `past`: a line of a
// taller picture past the screen's, `line` the line it would be. 0 = no math, no BG3, no window on it: the arena stands.
static int btFxLineOf(CtBattleFxLine* c, const CtBattleHost* h, int W, int x0, int wide, int line, const CtFrameFightRegs* R, int past) {
    const uint8_t* ws = h->fxWinSel;
    const int TM = R->TM, TS = R->TS, TMW = R->TMW, TSW = R->TSW, cgwsel = R->cgwsel, cgadsub = R->cgadsub;
    const int hs3 = R->hs3, vs3 = R->vs3; const uint8_t* reg = R->reg;
    int bg3Main = (TM & 0x04) != 0;
    c->subRest = battleFxSubRest(TM, TS, TMW, TSW, cgwsel, cgadsub, ws);
    c->subObj = battleFxSubObjOnly(TS, TSW, cgwsel, cgadsub, ws);   // the sub screen is the sprites alone (below)
    c->subArena = battleFxSubArena(TM, TS, TMW, TSW, cgwsel, cgadsub, ws);   // ...or the arena alone
    c->subMore = battleFxSubMore(TM, TS, TMW, TSW, cgwsel, cgadsub, ws);     // ...or the main screen's and one more BG
    // ...the arena's layers the main screen carries (`TM & 3`), every one of them behind a window (its TMW bit and an
    // enable in W12SEL): where they are all inside, the pixel is the backdrop's. battle_effect_orbit.md, source notes.
    const int tmA = TM & 0x03;
    const int arenaWin = tmA && (!(tmA & 1) || ((TMW & 1) && (ws[0] & 0x0A))) && (!(tmA & 2) || ((TMW & 2) && (ws[0] & 0xA0)));
    const int oneWin = tmA == 3 && !arenaWin && (((TMW & 1) && (ws[0] & 0x0A)) || ((TMW & 2) && (ws[0] & 0xA0)))
                       && gBattleFxAlone[((TMW & 1) && (ws[0] & 0x0A)) ? 1 : 0];
    if (!(cgadsub & 0x3F) && !bg3Main && !arenaWin && !oneWin) return 0;
    const int sub3 = (TS & 0x04) != 0, big3 = (reg[0x05] & 0x40) != 0;
    // Past the view (mods): a figure the program placed has its own pixels there, and of the map's repeats (every 256, 512 or
    // 1024 columns) only the one nearest the view (`once`: the columns on each side); a picture of the screen goes on by
    // battle_fxpic.h, and on the taller picture's lines (`past`) where its map has nothing.
    int ly = line;
    c->once = !gBattleFxBg3Placed ? 1 << 20 : (((big3 ? 0x200 : 0x100) << (reg[0x09] & 1)) - 256) / 2;
    c->pic = (bg3Main || sub3) && big3 && CtBattleFxPicLine(c, line, hs3, vs3, past, &ly);
    c->h = h; c->R = R; c->W = W; c->x0 = x0; c->wide = wide; c->line = line; c->arenaWin = arenaWin; c->oneWin = oneWin;
    c->ly = ly; c->marks = !wide && W <= 256 && line < 256;
    c->art = s_ref.art; c->artOn = s_ref.art != NULL; c->artI = s_ref.i; c->artRow = s_ref.j; c->artAt = NULL; c->part = 0;
    return 1;
}
// The 8 bits of a channel whose math came to v (-62..124), whole or halved, clamped to 5 bits: s_actOut[v + ACT_ZERO(halved)].
#define ACT_ZERO(half) (64 + 192 * (half))
static uint8_t s_actOut[2 * 192];
void btFxDrawReady(void) {
  if (s_actOut[191]) return;
  for (int i = 0; i < 2 * 192; i++) { int v = (i % 192 - 64) >> (i / 192); v = v < 0 ? 0 : v > 31 ? 31 : v; s_actOut[i] = (uint8_t)(v << 3 | v >> 2); }
}
// The windows' edges as column xs of a side meets them: the shape's own where they are known; else the column is in or out of
// the window as the view's nearest column is (a flash that fills the view fills the sides).
static void btFxSideEdges(const CtFrameFightRegs* R, int xs, int w, int* left, int* right) {
  if (R->sideOn >> w & 1) { *left = R->side[w][0]; *right = R->side[w][1]; return; }
  const int near = xs < 0 ? 0 : 255, in = *left <= near && near <= *right;
  *left = in ? xs : xs + 1; *right = xs;
}
// BG3's pixel at its column xb of the line. Where the pack has the tile it says so, and `v` is the number the art has at the point
// asked for (-1: the game's own).
static inline int btFxBg3At(const CtBattleFxLine* c, int xb, int* pri, int v, CtBattleFxAct* o) {
  const CtFrameFightRegs* R = c->R; BtFxCell e; const int big3 = (R->reg[0x05] & 0x40) != 0;
  if (c->art && xb < CT_FXPIC_COLOUR && battleFxBg3Cell(c->h, xb, c->ly + 1, R->reg[0x09], R->hs3, R->vs3, big3, &e) && e.tile < 256 && c->art->tile[e.tile]) {
    o->art = 1;
    if (v >= 0) { if (pri) *pri = (e.word & 0x2000) != 0; return v ? 4 * ((e.word & 0x1C00) >> 10) + v : 0; }
  }
  return battleFxBg3PixelP(c->h, xb, c->ly + 1, R->reg[0x09], R->hs3, R->vs3, big3, pri);
}
// What the line does to a pixel of column x whose arena layer is `layer` (0 BG1, 1 BG2, 2 BG3, 5 the backdrop), whatever the
// arena's colour there: s_actOut[mul * arena + add], 5 bits a channel; and what it marks (the view's). `v`: btFxBg3At's.
static void btFxAct(const CtBattleFxLine* c, int x, int layer, int v, CtBattleFxAct* o) {
    const CtBattleHost* h = c->h; const CtFrameFightRegs* R = c->R; const uint8_t* ws = h->fxWinSel; const uint8_t* reg = R->reg;
    const int TM = R->TM, TS = R->TS, TMW = R->TMW, TSW = R->TSW, cgwsel = R->cgwsel, cgadsub = R->cgadsub, wide = c->wide, line = c->line;
    const int fixR = R->fixR, fixG = R->fixG, fixB = R->fixB, tmA = TM & 0x03;
    const int subRest = c->subRest, subObj = c->subObj, subArena = c->subArena, subMore = c->subMore;
    int bg3Main = (TM & 0x04) != 0, addSub = (cgwsel & 0x02) != 0;
    int sub3 = (TS & 0x04) != 0, win3M = (TMW & 0x04) != 0, win3S = (TSW & 0x04) != 0;
    int half = (cgadsub & 0x40) != 0, subtract = (cgadsub & 0x80) != 0;
    int clip = (cgwsel >> 6) & 3, prevent = (cgwsel >> 4) & 3;
    int bg3Top = (reg[0x05] & 0x07) == 1 && (reg[0x05] & 0x08);    // ppu.c actMode 8: BG3's priority tiles ahead of everything
    int w1l = reg[0x26], w1r = reg[0x27], w2l = reg[0x28], w2r = reg[0x29];
    int e31 = (ws[1] >> 1) & 1, i31 = ws[1] & 1, e32 = (ws[1] >> 3) & 1, i32 = (ws[1] >> 2) & 1, l3 = (ws[3] >> 4) & 3;
    int e51 = (ws[2] >> 5) & 1, i51 = (ws[2] >> 4) & 1, e52 = (ws[2] >> 7) & 1, i52 = (ws[2] >> 6) & 1, l5 = (ws[4] >> 2) & 3;
    const int back = layer > 1;                                    // (no pixel of BG1's or BG2's there)
    int mul = 1, r = 0, g = 0, b = 0, shift = 0;                   // the pixel: mul times the arena's own, and r g b
    #define BT_FX_MATH(m, R_, G_, B_, H_) { shift = H_; if (subtract) { mul -= m; r -= R_; g -= G_; b -= B_; } else { mul += m; r += R_; g += G_; b += B_; } }
    #define BT_FX_PENDING() ((uint32_t)r | (uint32_t)g << 5 | (uint32_t)b << 10 | (uint32_t)subtract << 15 | (uint32_t)half << 16 \
                             | (uint32_t)fixR << 17 | (uint32_t)fixG << 22 | (uint32_t)fixB << 27)
    memset(o, 0, sizeof *o);
      const int xs = x - c->x0;                                    // (the view's column)
      if (xs < 0 || xs > 255) { btFxSideEdges(R, xs, 0, &w1l, &w1r); btFxSideEdges(R, xs, 1, &w2l, &w2r); }
      const int xb = CtBattleFxPicColumn(c, xs), far3 = xb == CT_FXPIC_NOTHING;   // (BG3's column)
      int w3 = -1, px3 = -1, front = 0, low3 = 0, r3 = 0, g3 = 0, b3 = 0;
      // The arena's own layers through the windows (ppu_getPixel: TMW with W12SEL's enables, WBGLOG combining): both taken
      // away -> the backdrop's pixel; one of the two alone -> inside its window the other layer's own
      // (CtBattleFxLayerAlone) or the backdrop's. battle_effect_orbit.md, "one arena layer behind a window".
      if (layer < 2 && c->oneWin && !wide && xs >= 0 && xs < 256 && line < 256) {
        const int wl = ((TMW & 1) && (ws[0] & 0x0A)) ? 1 : 2;      // the layer its window takes away
        const int in = wl == 1 ? battleFxWinState((ws[0] >> 1) & 1, ws[0] & 1, (ws[0] >> 3) & 1, (ws[0] >> 2) & 1, ws[3] & 3, xs, w1l, w1r, w2l, w2r)
                               : battleFxWinState((ws[0] >> 5) & 1, (ws[0] >> 4) & 1, (ws[0] >> 7) & 1, (ws[0] >> 6) & 1, (ws[3] >> 2) & 3, xs, w1l, w1r, w2l, w2r);
        if (in) {
          const uint8_t* e = gBattleFxAlone[2 - wl] + ((size_t)line * 256 + xs) * 4;
          if (e[3] & 1) { mul = 0; r = e[0] >> 3; g = e[1] >> 3; b = e[2] >> 3; layer = 2 - wl; }
          else { int wv = h->fxCgram[0] | (h->fxCgram[1] << 8); mul = 0; r = wv & 0x1F; g = (wv >> 5) & 0x1F; b = (wv >> 10) & 0x1F; layer = 5; }
          o->off = c->W <= 256;     // (the layer's priority tiles are gone with it)
        }
      }
      if (layer < 2 && c->arenaWin) {
        int in1 = !(tmA & 1) || battleFxWinState((ws[0] >> 1) & 1, ws[0] & 1, (ws[0] >> 3) & 1, (ws[0] >> 2) & 1, ws[3] & 3, xs, w1l, w1r, w2l, w2r);
        int in2 = !(tmA & 2) || battleFxWinState((ws[0] >> 5) & 1, (ws[0] >> 4) & 1, (ws[0] >> 7) & 1, (ws[0] >> 6) & 1, (ws[3] >> 2) & 3, xs, w1l, w1r, w2l, w2r);
        if (in1 && in2) {
          int wv = h->fxCgram[0] | (h->fxCgram[1] << 8);
          mul = 0; r = wv & 0x1F; g = (wv >> 5) & 0x1F; b = (wv >> 10) & 0x1F; layer = 5;
          if (c->marks) o->off = 1;
        }
      }
      if ((layer == 5 || bg3Top) && bg3Main) {                     // the backdrop: BG3 shows through on the main screen --
        w3 = battleFxWinState(e31, i31, e32, i32, l3, xs, w1l, w1r, w2l, w2r);   // or, in actMode 8, its priority tiles
        if (!(win3M && w3) && !far3) {                             //   in front of the arena's BG1/BG2
          int pri3 = 0;
          px3 = btFxBg3At(c, xb, &pri3, v, o);
          if (px3 && (layer == 5 || pri3)) {
            int wv = h->fxCgram[px3 * 2] | (h->fxCgram[px3 * 2 + 1] << 8);
            mul = 0; r = wv & 0x1F; g = (wv >> 5) & 0x1F; b = (wv >> 10) & 0x1F; layer = 2;
            if (bg3Top && pri3 && c->marks) { o->mark = 1; front = 1; }
            else if (!bg3Top && pri3 && c->marks) { low3 = 1; r3 = r; g3 = g; b3 = b; }
            else if (bg3Top && pri3 && wide) front = 1;
          }
        }
      }
      int cw = battleFxWinState(e51, i51, e52, i52, l5, xs, w1l, w1r, w2l, w2r);
      if (clip == 3 || (clip == 2 && cw) || (clip == 1 && !cw)) mul = r = g = b = 0;
      int math = ((cgadsub >> layer) & 1) && !(prevent == 3 || (prevent == 2 && cw) || (prevent == 1 && !cw));
      if (math && layer == 2 && px3 > 0 && subArena) {             // the arena under BG3, sprite or not (the pixel in the
        if (back) BT_FX_MATH(0, fixR, fixG, fixB, 0) else BT_FX_MATH(1, 0, 0, 0, half)   //  fb is the arena's: the sprites come after)
        goto done;
      }
      if (math && layer == 2 && px3 > 0 && subMore && !front && !wide && xs >= 0 && xs < 256 && line < 256) {
        const uint8_t* e = gBattleFxAlone[(TS & 0x03 & ~TM) - 1] + ((size_t)line * 256 + xs) * 4;   // BG3 over the backdrop: the extra
        if (!(e[3] & 1)) BT_FX_MATH(0, fixR, fixG, fixB, 0)          //  layer's pixel is the sub screen's there, or nothing
        else BT_FX_MATH(0, (e[0] >> 3), (e[1] >> 3), (e[2] >> 3), half)
        goto done;
      }
      if (math && front && subMore && c->marks == 1) {   // in front of the sprites: finished once they
        o->mark = (uint8_t)(3 + (TS & 0x03 & ~TM));   //   are drawn (CtBattleFxFrontApply): 4 BG1, 5 BG2
        o->math = BT_FX_PENDING(); o->keep = 1; return;
      }
      if (math && front && (subRest || subMore) && c->marks == 2) { o->mark = 2; o->math = BT_FX_PENDING(); o->keep = 1; return; }   // (a side's sprite)
      if (math && front && (subRest || subMore) && wide) {         // (the sides: no sprite here -- CtBattleFxFrontApply's
        if (back) BT_FX_MATH(0, fixR, fixG, fixB, 0) else BT_FX_MATH(1, 0, 0, 0, half)   //  math against the arena's pixel, now)
        goto done;
      }
      if (math && front && subRest && !wide) {                     // in front of the sprites, over the sprites: finished
        o->mark = 2;                          //   by CtBattleFxFrontApply once they are drawn
        o->math = BT_FX_PENDING(); o->keep = 1; return;            // the fb keeps the arena's pixel for now
      }
      if (math && front && subObj) {                               // the sub screen is the sprites alone: the sprite under
        if (wide && c->marks != 2) {                               //   this pixel, or the fixed colour (no halving) where
          BT_FX_MATH(0, fixR, fixG, fixB, 0)                       //   there is none -- the sides have no sprite
          goto done;
        }
        o->mark = 3;                          // finished by CtBattleFxFrontApply once the sprites
        o->math = BT_FX_PENDING(); o->keep = 1; return;            //   are drawn (the fb keeps the arena's pixel)
      }
      if (math) {
        int sr = fixR, sg = fixG, sb = fixB, subLayer = 5;
        if (addSub && sub3) {
          if (w3 < 0) w3 = battleFxWinState(e31, i31, e32, i32, l3, xs, w1l, w1r, w2l, w2r);
          if (!(win3S && w3) && !far3) {
            int p = btFxBg3At(c, xb, NULL, v, o);
            if (p) { int wv = h->fxCgram[p * 2] | (h->fxCgram[p * 2 + 1] << 8);
                     sr = wv & 0x1F; sg = (wv >> 5) & 0x1F; sb = (wv >> 10) & 0x1F; subLayer = 2; }
          }
        }
        if (addSub && subLayer != 5) BT_FX_MATH(0, sr, sg, sb, half) else BT_FX_MATH(0, fixR, fixG, fixB, half && !addSub)
      }
      // Mode 1 without BGMODE bit 3 puts BG3's priority tiles between the sprites of OBJ priority 1 and 0: a sprite of
      // priority 0 drawn later is BEHIND this pixel, and BG3's math takes it as the sub pixel when the sub screen is the
      // sprites (CtBattleFxFrontApply marks 6-8). battle_effect_orbit.md, source notes.
      if (low3 && layer == 2 && (!math || !addSub || !(TS & 0x1B) || subObj)) {
        const int toObj = math && addSub && subObj;
        o->mark = (uint8_t)(!math ? 6 : toObj ? 8 : 7);
        o->math = (uint32_t)r3 | (uint32_t)g3 << 5 | (uint32_t)b3 << 10 | (uint32_t)subtract << 15
                                           | (uint32_t)(half && (toObj || !addSub)) << 16 | (uint32_t)fixR << 17
                                           | (uint32_t)fixG << 22 | (uint32_t)fixB << 27;
      }
    done:
      o->mul = (int8_t)mul;
      o->add[0] = (int16_t)(r + ACT_ZERO(shift)); o->add[1] = (int16_t)(g + ACT_ZERO(shift)); o->add[2] = (int16_t)(b + ACT_ZERO(shift));
    #undef BT_FX_MATH
    #undef BT_FX_PENDING
}
static inline int btFxLayerAt(int cov) { return cov & 1 ? 0 : cov & 2 ? 1 : cov & 4 ? 2 : 5; }   // ppu_getPixel's returned layer
static inline void btFxActDo(const CtBattleFxAct* a, uint8_t* d) {
  const int m = a->mul;
  d[0] = s_actOut[m * (d[0] >> 3) + a->add[0]]; d[1] = s_actOut[m * (d[1] >> 3) + a->add[1]]; d[2] = s_actOut[m * (d[2] >> 3) + a->add[2]];
}
// Where the art of the line's column x is: the first of the points of its row c->artRow, and the next one's place from it. The sides' own
// columns and lines may be the screen's mirrored (battle_fxpic.h).
// (NULL: the pack has not the tile. *row: the eight colours' palette row of it.)
static const uint8_t* btFxArtRow(const CtBattleFxLine* c, int x, int* step, int* row) {
  const CtFrameFightRegs* R = c->R; const int xs = x - c->x0, xb = CtBattleFxPicColumn(c, xs), n = c->art->n; BtFxCell e;
  if (xb >= CT_FXPIC_COLOUR || xb == CT_FXPIC_NOTHING || !battleFxBg3Cell(c->h, xb, c->ly + 1, R->reg[0x09], R->hs3, R->vs3, (R->reg[0x05] & 0x40) != 0, &e)
      || e.tile > 255 || !c->art->tile[e.tile]) return NULL;
  if (row) *row = (e.word & 0x1C00) >> 10;
  const int back = (((xb - xs) & 511) != 0) != ((e.word & 0x4000) != 0), up = (c->ly != c->line) != ((e.word & 0x8000) != 0);
  *step = back ? -1 : 1;
  return c->art->tile[e.tile] + (size_t)(e.y * n + (up ? n - 1 - c->artRow : c->artRow)) * (CT_FXART_ROW * n) + e.x * n + (back ? n - 1 : 0);
}
// The probe's point of it, found another way, so that it can be held against the above: how the tile lies is read off its next pixel on the picture.
static int btFxRefCell(const CtBattleFxLine* c, int x, int down, BtFxCell* e) {
  const CtFrameFightRegs* R = c->R; const int xb = CtBattleFxPicColumn(c, x - c->x0);
  return xb < CT_FXPIC_COLOUR && xb != CT_FXPIC_NOTHING && battleFxBg3Cell(c->h, xb, c->ly + 1 + down, R->reg[0x09], R->hs3, R->vs3, (R->reg[0x05] & 0x40) != 0, e);
}
static int btFxRefPoint(const CtBattleFxLine* c, int x) {   // (its colour; -1: the pack has not the tile)
  BtFxCell e, o; const int n = c->art->n; int i = c->artI, j = c->ly != c->line ? n - 1 - c->artRow : c->artRow;
  if (!btFxRefCell(c, x, 0, &e) || e.tile > 255 || !c->art->tile[e.tile]) return -1;
  for (int d = 1; d >= -1; d -= 2) if (btFxRefCell(c, x + d, 0, &o) && o.tile == e.tile && o.x - e.x == -d) { i = n - 1 - c->artI; break; }
  for (int d = 1; d >= -1; d -= 2) if (btFxRefCell(c, x, d, &o) && o.tile == e.tile && o.y - e.y == -d) { j = n - 1 - j; break; }
  const int v = c->art->tile[e.tile][(size_t)(e.y * n + j) * (CT_FXART_ROW * n) + e.x * n + i] & 3;
  return v ? 4 * ((e.word & 0x1C00) >> 10) + v : 0;
}
// One row of a picture `d`, its arena layers `cv`.
static void btFxRowPixels(uint8_t* d, int W, const uint8_t* cv, const CtBattleHost* h, int x0, int wide, int line, const CtFrameFightRegs* R, int past) {
  CtBattleFxLine c;
  if (!btFxLineOf(&c, h, W, x0, wide, line, R, past)) return;
  for (int x = 0; x < W; x++, d += 3) {
    CtBattleFxAct a; btFxAct(&c, x, btFxLayerAt(cv[x]), -1, &a);
    if (c.artOn) {
      const int p = btFxRefPoint(&c, x);
      if (c.marks) s_ref.at[line][x] = (int16_t)p;
      if (a.art) btFxAct(&c, x, btFxLayerAt(cv[x]), p & 3, &a);
    }
    if (a.off) gBattleFxArenaOff[line * 256 + x] = 1;
    if (a.mark) { gBattleFxFront[line * W + x] = a.mark; if (a.mark > 1) gBattleFxFrontMath[line * W + x] = a.math; }
    if (!a.keep) btFxActDo(&a, d);
  }
}
// A line of several pictures (battle.h): each column's act is worked out once; where the pack's art is drawn, once a number of the art's (the
// points of a pixel have few).
void CtBattleFxLineDo(CtBattleFxLine* c, uint8_t* rgb, const uint8_t* cov, int n) {
  CtBattleFxAct own[4][4];
  for (int x = 0; x < c->W; x++) {
    if (c->part && ((unsigned)(x - c->x0) < 256) != (c->part == 1)) { rgb += n * 3; cov += n; continue; }
    const uint8_t* p = NULL; int step = 0; uint8_t got[4][4];
    for (int i = 0; i < n; i++, rgb += 3) {
      const int layer = btFxLayerAt(*cov++), l = layer > 2 ? 3 : layer;
      const CtBattleFxAct* a = &c->act[l][x];
      if (!c->have[l][x]) { c->have[l][x] = 1; btFxAct(c, x, layer, -1, &c->act[l][x]); }
      if (a->art) {
        if (c->artAt) c->artAt[x] = 1;
        if (c->artOn) {
          if (!p) { p = btFxArtRow(c, x, &step, NULL); memset(got, 0, sizeof got); }
          const int v = p[(c->artI + i) * step] & 3;
          if (!got[l][v]) { got[l][v] = 1; btFxAct(c, x, layer, v, &own[l][v]); }
          a = &own[l][v];
        }
      }
      btFxActDo(a, rgb);
    }
  }
}
// The registers a line is drawn from, or NULL: nobody's. The view: its own; a band row it shows as arena (a mod: a lowered HUD
// or message window leaves the top of its band to the arena, host_text.c fillBoxArenaRows), the nearest arena row's.
static const CtFrameFightRegs* btFxViewRegs(const CtFrameFight* F, int line) {
  const CtFrameFightRegs* R = F->own[line] ? &F->regs[line] : gBattleFxArenaRows[line] && F->near[line] ? &F->band[line] : NULL;
  return R && !btFxAloneNone(R) ? R : NULL;
}
static const CtFrameFightRegs* btFxSideRegs(const CtFrameFight* F, int line) {
  const CtFrameFightRegs* R = F->side[line] ? &F->band[line] : F->own[line] ? &F->regs[line] : NULL;
  return R && !btFxAloneNone(R) ? R : NULL;
}
static void btFxDraw(const CtFrameFight* F, uint8_t* fb, int W, int H, const uint8_t* cov, const CtBattleHost* h, int x0, int wide) {
  int line;
  #pragma omp parallel for schedule(dynamic, 8)
  for (line = 0; line < H; line++) {
    const CtFrameFightRegs* R = wide ? btFxSideRegs(F, line) : btFxViewRegs(F, line);
    if (R) btFxRowPixels(fb + (size_t)line * W * 3, W, cov + (size_t)line * W, h, x0, wide, line, R, 0);
  }
}
static void btFxRowOf(const CtFrameFightRegs* R, BtFxRow* rw) {
  rw->on = 1; rw->cgwsel = (uint8_t)R->cgwsel; rw->cgadsub = (uint8_t)R->cgadsub; rw->ts = (uint8_t)R->TS; rw->tsw = (uint8_t)R->TSW;
  rw->bg3sc = R->reg[0x09]; rw->big3 = (R->reg[0x05] & 0x40) != 0; rw->hs3 = (uint16_t)R->hs3; rw->vs3 = (uint16_t)R->vs3;
  rw->fix[0] = (uint8_t)R->fixR; rw->fix[1] = (uint8_t)R->fixG; rw->fix[2] = (uint8_t)R->fixB;
  for (int k = 0; k < 4; k++) rw->w[k] = R->reg[0x26 + k];
}
void CtBattleFxLayerCompose(uint8_t* fb, int W, int H, const uint8_t* cov, const CtFrameFight* F, const CtBattleHost* h) {
  if (H > CT_FIGHT_LINES) H = CT_FIGHT_LINES;
  if (W > 0 && H > 0 && W <= 256) memset(gBattleFxFront, 0, (size_t)W * H);
  memset(gBattleFxArenaOff, 0, sizeof gBattleFxArenaOff);
  memset(gBattleFxRow, 0, sizeof gBattleFxRow);
  if (s_ref.art) memset(s_ref.at, 0xFF, sizeof s_ref.at);
  if (!F->fx || !fb || !cov || W <= 0 || H <= 0) return;
  for (int line = 0; line < H; line++) {                           // the rows, for the sprites' pass
    const CtFrameFightRegs* R = btFxViewRegs(F, line); BtFxRow* rw = &gBattleFxRow[line];
    gBattleFxRowModelled[line] = F->own[line] && R;
    if (!R) continue;
    btFxRowOf(R, rw);
  }
  btFxDraw(F, fb, W, H, cov, h, 0, 0);
}
int CtBattleFxWideLine(CtBattleFxLine* c, int W, const CtFrameFight* F, const CtBattleHost* h, int x0, int line) {
  const CtFrameFightRegs* R = F->fx ? btFxSideRegs(F, line) : NULL;
  if (!R || !btFxLineOf(c, h, W, x0, 1, line, R, 0)) return 0;
  memset(c->have, 0, sizeof c->have); return 1;
}
void CtBattleFxLayerComposeWide(uint8_t* fb, int W, int H, const uint8_t* cov, const CtFrameFight* F, const CtBattleHost* h, int x0) {
  if (F->fx) btFxDraw(F, fb, W, H, cov, h, x0, 1);
}
// BG3's front pixels, once the sprites are in `fb`. Marked 1: the compositor's pixel comes back (`atCompose`), in front
// of every OBJ and BG1/BG2 priority tile. Marked 2: ppu_handlePixel's math against the sub screen, now the pixel under
// it. A sub-screen pixel that is the backdrop (no BG1/BG2 there in `cov`, and no sprite) is layer 5: the fixed colour is
// added instead, without halving.
// fxFrontMix: what becomes of the pixel the compositor marked 2-8, as math on the colour that stands there now. `obj`: a
// sprite's, of OBJ priority `prio`. 0: it stays.
// (fxMarkMix: by the mark and its math, `e` the extra BG layer's pixel or NULL, `arena`: BG1 or BG2 is there.)
static int fxMarkMix(int mark, uint32_t m, const uint8_t* e, int arena, int obj, int prio, CtFrameMix* o) {
  const int main[3] = { m & 0x1F, (m >> 5) & 0x1F, (m >> 10) & 0x1F }, minus = (m >> 15) & 1;
  const int fix[3] = { (m >> 17) & 0x1F, (m >> 22) & 0x1F, (m >> 27) & 0x1F };
  int sub[3] = { 0, 0, 0 }, under = 0;                             // the sub screen's pixel: `under`, the one there now, or this
  int half = (m >> 16) & 1;
  if (mark >= 6) {                                                 // BG3's priority tile over a sprite of OBJ priority 0
    if (!obj || prio != 0) return 0;                               // (any other sprite is in front of it: its own pixel)
    if (mark == 6) half = 0; else if (mark == 8) under = 1; else memcpy(sub, fix, sizeof sub);
  } else {
    const int ec = e && (e[3] & 1), ep = e ? (e[3] >> 1) & 1 : 0, mb = e ? (e[3] >> 2) & 1 : arena,
              mp = e ? (e[3] >> 3) & 1 : 0, e1 = e ? (e[3] >> 4) & 1 : 0;
    // (a sprite on the main screen is on the sub screen too, unless the extra layer is in front of it. 3: the sub screen is
    //  the sprites alone)
    const int extra = ec && (obj ? (ep ? prio <= 2 : prio <= 1) : !mb || ep > mp || (ep == mp && e1));
    const int back = !obj && !extra && (mark == 3 || (mark == 2 ? !arena : !mb));
    if (back) { memcpy(sub, fix, sizeof sub); half = 0; }
    else if (extra) for (int z = 0; z < 3; z++) sub[z] = e[z] >> 3;
    else under = 1;
  }
  o->a = (int8_t)(under ? minus ? -1 : 1 : 0); o->half = (uint8_t)half;
  for (int z = 0; z < 3; z++) o->b[z] = (int8_t)(mark == 6 ? main[z] : minus ? main[z] - sub[z] : main[z] + sub[z]);
  return 1;
}
static int fxFrontMix(int i, int obj, int prio, const uint8_t* cov, CtFrameMix* o) {
  const int mark = gBattleFxFront[i];
  if (mark < 2 || mark > 8) return 0;
  const uint8_t* al = mark == 4 || mark == 5 ? gBattleFxAlone[mark - 4] : NULL;   // the sub screen has one BG layer more (battleFxSubMore)
  return fxMarkMix(mark, gBattleFxFrontMath[i], al ? al + (size_t)i * 4 : NULL, cov ? (cov[i] & 3) != 0 : mark == 2, obj, prio, o);
}
void CtBattleFxFrontApply(uint8_t* fb, int W, int H, const uint8_t* atCompose, const uint8_t* cov, const uint8_t* objPal) {
  if (!fb || !atCompose || W != 256 || H <= 0 || H > 256) return;
  for (int i = 0; i < W * H; i++) {
    const int mark = gBattleFxFront[i], obj = objPal && objPal[i] != 0xFF;
    uint8_t* d = fb + (size_t)i * 3;
    CtFrameMix m;
    const uint8_t* c = atCompose + (size_t)i * 3;
    if (mark == 1) { memcpy(d, c, 3); continue; }
    // (2: a sprite with no palette of its own -- objPal has none of it -- is told by its colour)
    const int mixed = fxFrontMix(i, obj || (mark == 2 && memcmp(d, c, 3)), gBattleFxSubEObjPrio ? gBattleFxSubEObjPrio[i] & 3 : 3, cov, &m);
    if (mixed) ctFrameMixApply(&m, d, d);
    if (mark >= 6 && mark <= 8) gBattleFxFront[i] = (uint8_t)mixed;   // (BG3's pixel now: not the sprite's for its own math)
  }
}
void CtBattleFxNoSprites(uint8_t* fb, const uint8_t* cov, uint8_t* front) {
  CtFrameMix m;
  for (int i = 0; i < 256 * 224; i++) {
    if (fxFrontMix(i, 0, 3, cov, &m)) ctFrameMixApply(&m, fb + (size_t)i * 3, fb + (size_t)i * 3);
    front[i] = gBattleFxFront[i] == 1;
  }
}
// ---- The sprites under the colour math (disasm/notes/battle_effect_orbit.md sec. 11) ----
// ppu_handlePixel's rule for an OBJ pixel (clip, math for palettes 4-7 with CGADSUB bit 4, sub pixel or fixed colour),
// applied after the port's sprite pass. `objPal` = per pixel the OBJ palette (0-7) of the sprite drawn on top, 0xFF =
// none; pixels BG3 took back in front (gBattleFxFront) are not the sprite's. Returns the pixels it changed.
// fxObjMix: what it makes of a sprite's pixel of palette `pal` at column x of row y, of registers `rw`; `xb` BG3's column
// there (< -1000: it has none), or its pixel's colour `px3` where that is known (-1: not). 0: nothing.
static int fxObjMix(const CtBattleHost* h, const BtFxRow* rw, int x, int xb, int px3, int y, int pal, CtFrameMix* o) {
  const uint8_t* ws = h->fxWinSel;                                 // $2123 $2124 $2125 $212A $212B
  if (!rw->on) return 0;
  const int clip = (rw->cgwsel >> 6) & 3, prevent = (rw->cgwsel >> 4) & 3, addSub = (rw->cgwsel & 0x02) != 0;
  const int minus = (rw->cgadsub & 0x80) != 0, objMath = (rw->cgadsub & 0x10) != 0 && (pal & 7) >= 4;
  if (!clip && !objMath) return 0;                                 // nothing an OBJ pixel of this row takes
  const int cw = battleFxWinState((ws[2] >> 5) & 1, (ws[2] >> 4) & 1, (ws[2] >> 7) & 1, (ws[2] >> 6) & 1, (ws[4] >> 2) & 3,
                                  x, rw->w[0], rw->w[1], rw->w[2], rw->w[3]);
  const int black = clip == 3 || (clip == 2 && cw) || (clip == 1 && !cw);
  const int math = objMath && !(prevent == 3 || (prevent == 2 && cw) || (prevent == 1 && !cw));
  if (!black && !math) return 0;
  memset(o, 0, sizeof *o); o->a = (int8_t)!black;
  if (!math) return 1;
  int sub[3] = { rw->fix[0], rw->fix[1], rw->fix[2] }, back = 1;
  if (addSub && (rw->ts & 0x04)) {
    const int w3 = battleFxWinState((ws[1] >> 1) & 1, ws[1] & 1, (ws[1] >> 3) & 1, (ws[1] >> 2) & 1, (ws[3] >> 4) & 3,
                                    x, rw->w[0], rw->w[1], rw->w[2], rw->w[3]);
    const int p = ((rw->tsw & 0x04) && w3) || xb == CT_FXPIC_NOTHING ? 0 : px3 >= 0 ? px3 : battleFxBg3Pixel(h, xb, y + 1, rw->bg3sc, rw->hs3, rw->vs3, rw->big3);
    if (p) { const int wv = h->fxCgram[p * 2] | (h->fxCgram[p * 2 + 1] << 8);
             sub[0] = wv & 0x1F; sub[1] = (wv >> 5) & 0x1F; sub[2] = (wv >> 10) & 0x1F; back = 0; }
  }
  for (int z = 0; z < 3; z++) o->b[z] = (int8_t)(minus ? -sub[z] : sub[z]);
  o->half = (rw->cgadsub & 0x40) && (!back || !addSub);
  return 1;
}
long CtBattleFxObjMath(uint8_t* fb, int W, int H, const uint8_t* objPal, const CtBattleHost* h) {
  if (!fb || !objPal || !h || W <= 0 || H <= 0 || W > 256 || H > 256) return 0;
  long changed = 0;
  for (int y = 0; y < H; y++) {
    if (!gBattleFxRow[y].on) continue;
    for (int x = 0; x < W; x++) {
      const int i = y * W + x;
      uint8_t* d = fb + (size_t)i * 3; uint8_t was[3]; CtFrameMix m;
      if (objPal[i] == 0xFF || gBattleFxFront[i] || !fxObjMix(h, &gBattleFxRow[y], x, x, s_ref.art && y < CT_FIGHT_LINES ? s_ref.at[y][x] : -1, y, objPal[i], &m)) continue;
      memcpy(was, d, 3); ctFrameMixApply(&m, d, d);
      if (was[0] >> 3 == d[0] >> 3 && was[1] >> 3 == d[1] >> 3 && was[2] >> 3 == d[2] >> 3) memcpy(d, was, 3);
      else changed++;
    }
  }
  return changed;
}
int CtBattleFxInFront(int x, int y) { return gBattleFxFront[y * 256 + x] != 0; }
int CtBattleFxSpriteMix(int x, int y, int prio, int pal, const uint8_t* cov, const CtBattleHost* h, CtFrameMix* out) {
  const int i = y * 256 + x, mark = gBattleFxFront[i];
  if (pal == 0xFF && mark != 2) return fxFrontMix(i, 0, prio, cov, out);   // (as CtBattleFxFrontApply tells such a sprite)
  if (fxFrontMix(i, 1, prio, cov, out)) return 1;
  return pal != 0xFF && (!mark || mark >= 6) && fxObjMix(h, &gBattleFxRow[y], x, x, -1, y, pal, out) ? 2 : 0;
}
// A sprite under BG3 in a pack's art (a mod): what CtBattleFxFrontApply and CtBattleFxObjMath make of the sprite's pixel, at each point of the art.
int CtBattleFxOnSprites(const CtFrameFight* F) {
  for (int line = 0; F->fx && line < CT_FIGHT_LINES; line++) {
    const CtFrameFightRegs* R = btFxViewRegs(F, line);
    if (R && (R->TS & 0x04) && (R->cgwsel & 0x02) && (R->cgadsub & 0x10)) return 1;
  }
  return 0;
}
int CtBattleFxViewLine(CtBattleFxLine* c, const CtFrameFight* F, const CtBattleHost* h, int line) {
  const CtFrameFightRegs* R = F->fx && line < CT_FIGHT_LINES ? btFxViewRegs(F, line) : NULL;
  return R && btFxLineOf(c, h, 256, 0, 0, line, R, 0);
}
int CtBattleFxPointOf(CtBattleFxLine* c, int x, int cov, CtBattleFxPoint* o) {
  const int n = c->art->n; int step, row = 0;
  o->num = 0; o->used = 0;
  for (c->artRow = 0; c->artRow < n; c->artRow++) {
    const uint8_t* const p = btFxArtRow(c, x, &step, &row);
    if (!p) return 0;
    for (int i = 0; i < n; i++) { const int v = p[i * step] & 3; o->num |= (uint32_t)v << 2 * (c->artRow * 4 + i); o->used |= (uint8_t)(1 << v); }
  }
  o->row = (uint8_t)row;
  for (int v = 0; v < 4; v++) if (o->used >> v & 1) btFxAct(c, x, btFxLayerAt(cov), v, &o->act[v]);
  return 1;
}
int CtBattleFxPointMix(const CtBattleFxPoint* q, int v, int x, int y, int prio, int pal, const uint8_t* cov, const CtBattleHost* h, CtFrameMix* out) {
  const CtBattleFxAct* const a = &q->act[v]; const int at = y * 256 + x;
  if (a->mark == 1) return -1;
  const uint8_t* const e = a->mark == 4 || a->mark == 5 ? gBattleFxAlone[a->mark - 4] : NULL;
  if (a->mark && fxMarkMix(a->mark, a->math, e ? e + (size_t)at * 4 : NULL, (cov[at] & 3) != 0, pal != 0xFF || a->mark == 2, prio, out)) return 1;
  return pal != 0xFF && (!a->mark || a->mark > 5) && fxObjMix(h, &gBattleFxRow[y], x, x, v ? 4 * q->row + v : 0, y, pal, out) ? 2 : 0;
}
void CtBattleFxSpritePoints(const CtBattleFxPoint* q, int n, int x, int y, const uint8_t* cov, const CtBattleHost* h, const uint8_t sprite[3], int prio, int pal, uint8_t* rgb, size_t stride) {
  uint8_t of[4][3], own[4] = { 0 };
  for (int v = 0; v < 4; v++) {
    CtFrameMix m; const int mixed = q->used >> v & 1 ? CtBattleFxPointMix(q, v, x, y, prio, pal, cov, h, &m) : -1;
    if (mixed < 0) { own[v] = 1; continue; }       // (BG3's own, on the arena: `rgb` has it)
    memcpy(of[v], sprite, 3);
    if (mixed) ctFrameMixApply(&m, of[v], of[v]);
    if (mixed == 2 && !((of[v][0] ^ sprite[0]) >> 3 | (of[v][1] ^ sprite[1]) >> 3 | (of[v][2] ^ sprite[2]) >> 3)) memcpy(of[v], sprite, 3);
  }
  for (int k = 0; k < n; k++, rgb += stride)
    for (int i = 0; i < n; i++) { const int v = q->num >> 2 * (k * 4 + i) & 3; if (!own[v]) memcpy(rgb + i * 3, of[v], 3); }
}
int CtBattleFxBothLine(CtBattleFxLine* view, CtBattleFxLine* sides, int W, const CtFrameFight* F, const CtBattleHost* h, int x0, int line) {
  if (line < 0 || line >= CT_FIGHT_LINES) return CtBattleFxBandLine(sides, W, F, h, x0, line) ? 2 : 0;
  const CtFrameFightRegs* const R = F->fx ? btFxViewRegs(F, line) : NULL;
  const int seen = R && btFxLineOf(view, h, W, x0, 1, line, R, 0), past = W > 256 && CtBattleFxWideLine(sides, W, F, h, x0, line);
  if (seen) { memset(view->have, 0, sizeof view->have); view->part = 1; }
  if (past) sides->part = 2;
  return seen | past << 1;
}
// The widescreen's sides (a mod): a sprite that stands past the view (battle_fxmix.h).
int CtBattleFxSideLine(CtBattleFxLine* c, int W, const CtFrameFight* F, const CtBattleHost* h, int x0, int line) {
  const CtFrameFightRegs* R = F->fx ? btFxSideRegs(F, line) : NULL;
  if (!R) return 0;
  const int full = btFxLineOf(c, h, W, x0, 1, line, R, 0);
  if (!full) { c->h = h; c->R = R; c->W = W; c->x0 = x0; c->line = line; c->pic = 0; c->once = 1 << 20; }
  c->marks = 2;
  return full ? 2 : 1;
}
int CtBattleFxSideSpriteMix(const CtBattleFxLine* c, int kind, int x, int prio, int pal, int cov, CtFrameMix* out, int* off) {
  *off = 0;
  if (!kind) return 0;
  CtBattleFxAct a; memset(&a, 0, sizeof a);
  if (kind == 2) btFxAct(c, x, btFxLayerAt(cov), -1, &a);
  *off = a.off;
  if (a.mark == 1) return -1;
  if (a.mark >= 2 && fxMarkMix(a.mark, a.math, NULL, (cov & 3) != 0, 1, prio, out)) return 1;
  if (pal == 0xFF || (a.mark && a.mark < 6)) return 0;
  const CtFrameFightRegs* R = c->R; const int xs = x - c->x0;
  BtFxRow rw; btFxRowOf(R, &rw);
  int l[2] = { rw.w[0], rw.w[2] }, r[2] = { rw.w[1], rw.w[3] };
  for (int w = 0; w < 2; w++) if (xs < 0 || xs > 255) btFxSideEdges(R, xs, w, &l[w], &r[w]);
  const int xb = CtBattleFxPicColumn(c, xs);
  rw.w[0] = l[0]; rw.w[1] = r[0]; rw.w[2] = l[1]; rw.w[3] = r[1];
  return fxObjMix(c->h, &rw, xs, xb, -1, c->line, pal, out) ? 2 : 0;
}
// The colour registers the last compose evaluated for fb row y (1 = the row is the compositor's): ct --sweepfxcompose
// sets them beside the PPU's own per-line fields.
int CtBattleFxRowRegs(int y, uint8_t* cgwsel, uint8_t* cgadsub, uint16_t* fix) {
  if (y < 0 || y >= 256 || !gBattleFxRow[y].on) return 0;
  const BtFxRow* rw = &gBattleFxRow[y];
  if (cgwsel) *cgwsel = rw->cgwsel;
  if (cgadsub) *cgadsub = rw->cgadsub;
  if (fix) *fix = (uint16_t)(rw->fix[0] | (rw->fix[1] << 5) | (rw->fix[2] << 10));
  return 1;
}

// A line of the arena past the screen (a mod: the display's picture, field_tall.c fieldTallRows; the lines a held picture shows
// above the SNES's first, field_bcompose.c), W wide, the view's column 0 at x0: `line` < 0 above, >= 224 below, counted on from
// the arena row nearest that edge; a line of the screen is the sides' (CtBattleFxWideLine). 0 when the frame has no effect
// layer, no row is the arena's or the line's registers leave the arena as it is.
int CtBattleFxBandLine(CtBattleFxLine* c, int W, const CtFrameFight* F, const CtBattleHost* h, int x0, int line) {
  if (!h || !F->fx) return 0;
  if (line >= 0 && line < CT_FIGHT_LINES) return CtBattleFxWideLine(c, W, F, h, x0, line);
  const int edge = line >= 0, past = edge ? line - CT_FIGHT_LINES : -1 - line, k = past < CT_FIGHT_PAST ? past : CT_FIGHT_PAST - 1;
  if (!F->edgeOn[edge]) return 0;
  const CtFrameFightRegs* R = edge ? &F->under[k] : &F->over[k];   // (`c` keeps it)
  if (btFxAloneNone(R) || !btFxLineOf(c, h, W, x0, 1, line, R, 1)) return 0;
  memset(c->have, 0, sizeof c->have); return 1;
}
