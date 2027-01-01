// battle_fx_priv.h -- what the battle_fx*.c files share and nothing else reads.
#ifndef CT_BATTLE_FX_PRIV_H
#define CT_BATTLE_FX_PRIV_H
#include <stdint.h>
#include "battle.h"
#include "frame.h"

// The line cuts (docs/DECISIONS.md): every raster wait of the NMI's service (CD/3B82: CD/09AA's line 64, op C1's
// CD/1D93) ends at a line. Cut k keeps WRAM as it stood at its wait's exit; the HDMA runs above it read that copy, the
// runs from the last cut on the live WRAM. gBattleFxCutN = 0: no cut.
#define BT_LINE_CUTS 4
// What a line buffer's two windows would have on the lines under the screen's last one, had the ROM gone on: its programs
// stop where the console stops showing. A circle's placer trims the rows past line DE, and more with the top clipped too
// (CD/35E1, CD/33FD), and op B2 carries 216 lines of the 224 from one buffer to the other. The lines a mod shows there take
// what was left out, not the buffer's own words, which are empty or an earlier frame's. `from`: the first line left out;
// `last`: the edges the ROM did write on the line above, by which a reader knows the buffer still holds that shape. The
// game reads none of this. BT_FX_KEPT: past the buffers' 224 lines, for the display's taller picture.
enum { BT_FX_LINES = CT_FIGHT_LINES, BT_FX_CARRIED = 216, BT_FX_KEPT = BT_FX_LINES + CT_FIGHT_PAST, BT_FX_NO_EDGES = 0x00FF };   // (left FF, right 00: empty)
typedef struct { int from, n; uint16_t last, row[BT_FX_KEPT]; } BtFxBelow;
// A window edge is a byte: a shape that goes on past the view's 256 columns has it cut at 0 or FF, and the line buffer does not
// tell where the shape ends. The ops that work an edge out in more bits leave it here too, for the widescreen's sides (a mod),
// by buffer, window and line. `edges`: the bytes the line got, by which a reader knows the buffer still holds that shape; an op
// that fills lines without a shape forgets them. The game reads none of this.
// `reach`: the shape ends short of the view's own edge, at the column the ROM keeps its points inside (btFxPolySides).
typedef struct { uint8_t on, reach; uint16_t edges; int16_t left, right; } BtFxSide;
// ...and the shape's edges on the lines above the buffer's first, for the display's taller picture (line -1 - k at row k), while
// line 0 still has the edges `first`.
typedef struct { uint8_t on; uint16_t first; int16_t row[CT_FIGHT_PAST][2]; } BtFxAbove;

// battle_effects.c
extern int gBattleFxBg3Placed;
extern int gBattleFxBg3At[2];
void battleFxPalReload(CtBattleHost* h);
int battleFxTrig(const uint8_t* rom, int a, int w);
// battle_fx_shapes.c
int battleFxSlope(int xend, int xstart, int dy);
void battleFxRaster(CtBattleHost* h, int n);
void battleFxLine(CtBattleHost* h, int n, int k);
void battleFxWinClear(uint8_t* s);
void battleFxWinCarry(uint8_t* s, int k);
void battleFxShapeSet(uint8_t* s, int b0, int b1, int b2, int b3);
void battleFxShapeStep(uint8_t* s, int b0, int b1, int b2, int b3);
void battleFxShapeAt(uint8_t* s, int b);
int battleFxShapeDraw(CtBattleHost* h, int k);
uint32_t battleFxOpDE(CtBattleHost* h, const uint8_t* rom, uint32_t p);
uint32_t battleFxOpB7(CtBattleHost* h, const uint8_t* rom, uint32_t p);
uint32_t battleFxOp8F(CtBattleHost* h, const uint8_t* rom, uint32_t p);
uint32_t battleFxOp97(CtBattleHost* h, const uint8_t* rom, int X, uint32_t p);
uint32_t battleFxOpC9(CtBattleHost* h, uint32_t p);
uint32_t battleFxOpE1(CtBattleHost* h, uint32_t p);
void battleFxTriRasterV(CtBattleHost* h, uint8_t v[6], int wedge);
void battleFxTriRaster(CtBattleHost* h, uint8_t v[6]);
int battleFxOpsQuadTri(CtBattleHost* h, int X, int op, const uint8_t* b, int* pp);
// battle_fx_lines.c
extern const uint8_t* gBattleFxCutSnap[BT_LINE_CUTS];
extern int gBattleFxCutLine[BT_LINE_CUTS], gBattleFxCutN;
extern uint8_t gBattleLineCutRam[BT_LINE_CUTS][0x10000];
int battleFxSubRest(int TM, int TS, int TMW, int TSW, int cgwsel, int cgadsub, const uint8_t* ws);
int battleFxSubMore(int TM, int TS, int TMW, int TSW, int cgwsel, int cgadsub, const uint8_t* ws);
int battleFxSubArena(int TM, int TS, int TMW, int TSW, int cgwsel, int cgadsub, const uint8_t* ws);
int battleFxSubObjOnly(int TS, int TSW, int cgwsel, int cgadsub, const uint8_t* ws);
extern BtFxBelow gFxBelow[2][2];
uint16_t btFxEdges(const uint8_t* rd, int buf, int w, int line);
int btFxEdgesKept(const uint8_t* rd, int buf, int w, int line, uint16_t* edges);
extern BtFxSide gFxSide[2][2][BT_FX_KEPT];
void btFxSideKeep(int buf, int w, int line, uint16_t edges, int left, int right);
extern BtFxAbove gFxAbove[2][2];
uint16_t btFxCut(int left, int right);
int btFxDrawn(const uint8_t* s);
void btFxSidesDrop(const uint8_t* s, int w, int other);
void btFxSidesForget(const uint8_t* s, int w);
// fight_fx.c
void btFxDrawReady(void);
#endif
