// frame.h -- the picture seam (docs/DECOUPLING_PLAN.md, seam 2, phase P3): what the core publishes for a backend to
// draw. A backend reads these structs and nothing else -- not the WRAM image, not the VRAM image, not the scene.
// The parts arrive one at a time; each one replaces the reads a compositor made of the engine's state, and the
// picture stays pixel-identical.
//
// First part: the field's sprites, cut AFTER the OAM placement (C0/B271's walk and C0/B309's copy, move.c
// CtAnimDrawPass). That is the hardware's list, not yet the plan's object list (cut before C0/B276): the walk, the
// release gate C0/B701 and the copy run inside the tick and write bytes the oracle compares, so lifting the cut above
// them is its own step. Until then the list is the 128 entries the ROM placed, in its order.
// The ids (sheet, frame, unit) say what a piece shows, for an override to be keyed by (P6). No drawer here reads them.
#ifndef CT_FRAME_H
#define CT_FRAME_H
#include <stddef.h>
#include <stdint.h>

// The console's sprite limits of one line (obj_limits.h has the mod that lifts them for the picture).
#define CT_OBJ_LINE    32              // the PPU's sprites a line (range over)
#define CT_OBJ_SLIVERS 34              // ... and their 8-pixel slivers (time over)
#define CT_OBJ_ALL     128             // OAM's entries: what a line can hold with no limit

// BG3 in the field's VRAM (word addresses): its characters, the pointing hand's four among them, and its tilemap.
enum { CT_VRAM_BG3_CHARS = 0x5000, CT_VRAM_BG3_HAND = 0x57E0, CT_VRAM_BG3_MAP = 0x7000,
       CT_BG3_CHARS = 0x400, CT_BG3_CHAR_WORDS = 0x1000 };   // the characters a tilemap word names, and their words

// One placed sprite piece. Its index in CtFrameObjs.e is the ROM's draw order (a lower index is in front).
typedef struct CtFrameObj {
  int16_t x;            // screen X, signed 9-bit (-256..255)
  uint8_t y;            // screen Y as placed: the piece shows from the line after it; 224 and up wraps onto the top
  uint8_t size;         // 8 or 16
  uint16_t tile;        // its first 8x8 tile in CtFrameObjs.tilePx (0..511); a 16x16 piece takes the 2x2 block from it
  uint8_t hflip, vflip;
  uint8_t pal;          // row of CtFrameObjs.pal (0..7)
  uint8_t prio;         // 0..3 against the map's layers
  int16_t owner;        // the field object it belongs to, or -1 (none, or a fight's)
  int16_t ownerX, ownerY;   // that object's position (the frames between follow it)
  uint8_t gated;        // the object takes the colour window's clip
  int16_t sheet;        // what it shows: a sprite sheet (CT_ASSET_SPRITE's id), or -1 where nobody knows (sheet 0 is Crono's)
  uint8_t frame, unit;  // ...the sheet's frame (the facing is in it) and which of the frame's 16x16 units
} CtFrameObj;

// One of the field's figures: a run of the entries, from the draw list (draw_list.h).
typedef struct CtFrameFigure {
  int16_t obj, sheet;        // the object, and the sheet its pieces show (-1: nobody knows)
  uint8_t first, count;      // its entries
} CtFrameFigure;

typedef struct CtFrameObjs {
  CtFrameObj e[128];
  CtFrameFigure fig[64]; int nfig;   // (none in a fight nor on the overworld)
  uint8_t tilePx[512][64];   // the OBJ tiles as colour indexes (0 = clear), row by row
  uint8_t pal[8][16 * 3];    // the OBJ palettes as RGB888
} CtFrameObjs;

// The field objects a mod draws past the 256 view (the widescreen's sides, the extra lines), where the ROM places no OAM
// entry: from their sprite sheets, each on a frame of its own playback. In the order they are drawn.
typedef struct CtFrameSheetObj {
  int16_t obj, spr, af;      // the object, its sheet, the frame it shows
  int16_t x, y;              // its foot in the map
  uint8_t topPrio, botPrio;  // each half's priority, as drawSprite takes it
  int8_t pal;                // its OBJ palette row, or -1: the colours the mod keeps for it (fieldWideObjRow), else the sheet's
} CtFrameSheetObj;
typedef struct CtFrameSheetObjs { CtFrameSheetObj e[64]; int n; } CtFrameSheetObjs;
// The colours one of them is drawn in: the row the mod keeps for it (BGR555, 16 colours; have 0: its sheet's own), and the
// row's number, 0-7 -- the colour math takes the sprites of rows 4-7 alone.
typedef struct CtFrameObjTint { uint8_t have, pal, row[32]; } CtFrameObjTint;

// The overworld's sprites this frame: the entries as the OAM holds them, and what the options read beside them -- whose
// figure each entry is (CtFrameWorldFigs; the frames between move it with that), and the same build's pieces without the
// 256 view's cut.
#define CT_FRAME_FREE_MAX 256
typedef struct CtFrameObjFree {
  int16_t x, y;         // screen place, past the view's edges too (an era placard's already moved)
  uint16_t tile;        // as CtFrameObj.tile
  uint8_t size, hflip, vflip, pal, prio;
  uint8_t fig;          // its figure (CtFrameWorldFigs)
} CtFrameObjFree;
typedef struct CtFrameWorldObjs {
  CtFrameObjs o;
  uint8_t fig[128];          // per entry: its figure, or CT_FRAME_NO_FIG
  int placard;               // the era placard's figure, drawn placardDx / placardDy further (a mod); -1: none, or not moved
  int placardDx, placardDy;
  CtFrameObjFree piece[CT_FRAME_FREE_MAX]; int pieceN;   // the uncut pieces, the first in front (the widescreen, a mod)
} CtFrameWorldObjs;

// The field's windows this frame, as the ROM's tables hand them out line by line: window 1 on the map's layers (the
// iris C0/21E1 through HDMA channel 5) and window 1 as the colour math's window (C0/2409). The per-line
// rows; what they are, where the ROM says it, is .circle or .quad.
//
// The circle window 1 is, as C3/0077 was asked for it: what the rows below were made from, beside them. The picture is
// drawn from the rows; ctFrameCircleRows (field_window.c) makes the same rows from this alone. disasm/notes/field_iris_window.md
// sec. 12.
typedef struct CtFrameCircle {
  int on;                       // window 1's lines are a circle's (0: none, or lines nobody asked C3/0077 for)
  int cx, cy, r;                // $0350, $0352, $0354
  int half;                     // the argument's low 7 bits are 1: below the centre every other line, half as tall
  int bare;                     // the argument's bit 7: the lines outside the circle are not written, they stay as they were
} CtFrameCircle;
// The four-sided window (C3/0EFA), as it was asked for: the corners. ctFrameQuadRows makes the rows from them.
// disasm/notes/field_quad_window.md, "The window as an intent".
typedef struct CtFrameQuad {
  int on;                       // window 1's lines are a quad's
  int x[4], y[4];               // $0360-$0367, in the order the edges are walked
  int foot;                     // $036A: the line the empty ones below start on. The corners give it, except when all four are on one
                                // line: then it is the quad's before
} CtFrameQuad;
// How window 1's channel (HDMA 5) hands its buffer out, a circle's or a quad's.
typedef struct CtFrameWin1Table {
  int lines;                    // how many lines the table hands out; past them the last one stays (212; with a box above 219, below 211, or 212 fully open)
  int boxTop, boxLines;         // the lines the text box's window takes instead of the shape's (0: no box)
  int boxL, boxR;               // ...and that window
} CtFrameWin1Table;
// The curtain (the window wipe C3/01E4), as what it is: which way it goes, how far, and its ragged edge's seeds. wipe.h
// CtWipeEdges makes the moving edge's lines from them. disasm/notes/field_window_wipe.md, "The curtain as an intent".
typedef struct CtFrameCurtain {
  int on;                       // the lines are a wipe's (0: none, or tables whose wipe nobody saw begin)
  int mode, step;               // $0350: 1 the edge goes right, 2 left; the step shown, 1..31 ($0351)
  uint8_t seed[32];             // each step's, 1..step
  int right;                    // the edge that moves is the window's right one (else its left)
  int still;                    // ...and where the other one stands
  int lines;                    // how many lines the table hands out; past them the last one stays
} CtFrameCurtain;
enum { CT_OBJ_OFF_BOX = 2 };
typedef struct CtFrameWindows {
  CtFrameCircle circle;         // window 1 this frame, map's or colour math's
  CtFrameQuad quad;             // ...or this
  CtFrameWin1Table win1;        // ...and how its lines are handed out
  int16_t bgL[256], bgR[256];   // window 1's edges per line
  int bgOn;                     // it masks map layers on the main screen
  int bgMask;                   // which: TMW's bits 0 (BG1) and 1 (BG2)
  int bg3On;                    // it masks BG3 on the main screen
  // The map inside it: its layers less the masked ones, one pixel at a time (map_layers.h CtMapPixelAt). Filled once a
  // frame, before the passes that draw it (field_frames.c fieldWindowMapFill).
  const struct CtMapLayers* map;    // NULL: no window on the map, or no bake
  int mapOff;                   // the layers taken off there (BL1 1, BL2 2, BL3 4)
  int mapPart;                  // BG1 or BG2 stands there: the sprites meet it, its priority tiles are drawn over them
  int bare;                     // window 1 on BG3 leaves the backdrop alone there, over every sprite too (fieldBg3WindowBare)
  int line;                     // 0: a row is the view's; n: every row takes the view's line n - 1 (the extra lines, a mod)
  int16_t colL[256], colR[256]; // the colour window's edges per line
  int colOn;                    // the colour window is drawn (window 1, math inside it)
  int colHalf;                  // the math halves (CGADSUB bit 6, the sub screen not added)
  int colAddSub;                // the sub pixel is added (CGWSEL bit 1 with a sub screen)
  int colPrevent;               // the prevent mode: 0 never, 1 outside, 2 inside, 3 always
  uint8_t colMath;              // CGADSUB as shipped
  uint8_t colFix[3];            // the fixed colour (COLDATA)
  int colObjMath;               // sprites on the main screen take the math
  int colFixMap;                // the map's pixels take the fixed colour where no sub layer covers them
  int colObjOnSub;              // a sprite pixel is its own sub pixel
  int colObjMain;               // the main screen holds OBJ (TM bit 4)
  int colObjSub;                // the sub screen holds OBJ (TS bit 4)
  uint8_t objOffRow[224];       // per line: the sprites are on neither screen (TM / TS / CGADSUB as HDMA hands them out);
                                //   CT_OBJ_OFF_BOX: only in the middle's 256 columns (a text box's line in the widescreen)
  int objOff;                   // ...on some line
  CtFrameCurtain curtain;       // the screen wipe as what it is, the field's (window 2) or the overworld's (window 1); its lines:
  uint8_t wipeOn[224];          // per line: the screen wipe (C3/01E4) is drawn on it
  int16_t wipeL[224], wipeR[224];   // ...its open span
  uint8_t wipeBd[3];            // ...and the colour outside it (RGB)
} CtFrameWindows;

// The field's map this frame, as the compositor crops it: a canvas of the whole room's size (map_layers.h CtMapCanvas:
// BG1-BG3 in BGMODE 09's order, both screens and the colour math already mixed), its side planes, and the crop's state
// (where the screen sits on it, line by line). The canvas is composed from the layers' grids of cells, a block at a time,
// only where the frame reads it: what a pass reads outside fieldMapNeed's rectangle (field_frames.c) must be asked for
// with CtMapCanvasNeed first (CT_MAPPOISON shows a pass that did not).
// The planes are BORROWED from the canvas and valid for the scene's last bake only: `gen` names it (CtFieldSceneBakeGen);
// the next bake empties them. The part is filled once a frame, after the frame's last bake and the crop's inputs, and
// nothing in it is written by its readers.
// Some mods are baked INTO the canvas (the widescreen's still backdrop and glow band, the taller picture's BG3 rows),
// so with a mod on the canvas is the mod's picture, not the 256 view's.
// What lies past the room's edge, for the mods that show it (the widescreen's sides, the extra lines, a fight's sides, the
// frames between): decided once a frame, read by each. The room ends at its scroll mask; past it are other rooms of the
// same map, so what goes on there is a background, the Steam margins, or nothing (field_wide.c, docs/WIDESCREEN.md).
typedef struct CtFrameEdge {
  int x0, x1, y0, y1;           // the room's scroll mask, in canvas pixels
  int wrapX, wrapY;             // the mask is wider / taller than the map: the camera wraps it, no edge there
  const struct FieldWideExtPic* ext;    // the Steam margins' picture (field_wide.h), or NULL
  // Layer bits (BG2 2, BG3 4) of the backgrounds, which go on past an edge:
  int bg;                       // the frame's, past the top or the bottom
  int bgX;                      // past a side: 0 where the room wraps
  int bgL, bgR;                 // ...each side's: without the margins, none on a side the Steam release draws over
  int cut, cutL, cutR;          // with them, such a side's (bit 0 left, 1 right) end at the margins' own columns
  uint8_t dark[3];              // the black past it as a flash of the arena's palettes leaves it (a fight; else 0)
  const uint8_t* pal;           // the bake's palette (RGB888): the margins' pixels are colour numbers
  int still, stillVx, stillVw;  // the backgrounds that never move (bits as `bg`): the 256 view's map column, and that of the
                                //   picture's middle 256 (field_wide.c fieldStillCol)
  const int16_t* bg3Dx; int bg3Y0;   // BG3's scroll a line at a time, from canvas row bg3Y0, CAMH rows; NULL: none
} CtFrameEdge;

typedef struct CtFrameMap {
  uint32_t gen;                 // the bake the planes are (0: none, the planes NULL)
  int W, H;                     // the canvas, in pixels; it wraps (the tilemaps repeat the map)
  const uint8_t* rgb;           // the composed picture, RGB888, W x H
  const uint8_t* fgPrio;        // 1 where BG1 / BG2's priority-1 tiles are on top (they draw over OBJ 0-2), or NULL
  const uint8_t* cov;           // the main screen's top layer per pixel (BG1 1, BG2 2, BG3 4; 0 the backdrop), or NULL
  int covW, covH;               // ...its size (the bake's)
  const uint8_t* motCov;        // the layer each pixel moves with (motion.h); NULL unless its size is the canvas's
  const uint8_t* mainLvl;       // per pixel, each screen's top BG pixel against the sprites (BG_OBJ_LVL: the lowest
  const uint8_t* subLvl;        //   OBJ priority that wins it, 4 = none, 0 = no BG pixel); both NULL when not kept
  const uint8_t* mainPre;       // the main screen before the colour math, or NULL
  const uint8_t* subRgb;        // the sub screen and its layer bits (0 = transparent), NULL when the bake kept none,
  const uint8_t* subCov;        //   and the math the bake applied everywhere with it:
  int bakeBlend, bakeSubOp, bakeHalf;
  int o2x, o2y, o3x, o3y;       // BG2's / BG3's offsets from BG1 the bake drew at
  const struct CtSceneLayers* layers;   // the map's six layers apart (scene.h), back to front, of the same bake; NULL unless
                                //   a mod asks for them (the sides, the extra lines, the frames between)
  const struct CtMapLayers* cells;      // the map as cells (map_layers.h), of the same bake; NULL when it is not the canvas's size
  int ring;                     // cells of it are the tilemap ring's, not the map's (scene.h CtFieldSceneRingCells)
  CtFrameEdge edge;             // what lies past the room's edge; filled under the same condition, else all 0
  // The colour math as the picture takes it: one value for the whole picture (the per-line screens of HDMA channels 4
  // and 6 reach the sprites only, CtFrameWindows.objOffRow).
  int mainT, subT, mathEn;      // TM / TS / the math's layer enables (BL1 1, BL2 2, BL3 4)
  int mathByte;                 // the whole CGADSUB (the backdrop's bit 5 too)
  const uint8_t* objSubPre;     // where a sprite is the SUB pixel under a main pixel with math (OBJ on the sub screen
  int objSubBlend, objSubOp;    //   with math on): the main screen before the math, else NULL; the math's layers,
  int objSubHalf, objSubBoth;   //   subtract, half; OBJ on both screens (then mainLvl / subLvl say where)
  // The crop: the canvas pixel under picture pixel (x, y) is (camX + x + lineD[y][0], camY + y + lineD[y][1]), wrapped.
  int camX, camY;               // the canvas pixel under the picture's (0, 0): the scroll, the HDMA set's lag, +1 line,
                                //   the mods' held origin (fillHold) and the widescreen's columns (wideX) folded in
  int cw, ch;                   // the picture drawn (wideW x 224)
  int wideW, wideX;             // the widescreen's width and the 256 view's first column in it (a mod; 256 / 0 off)
  int fillHold, bRaise;         // the bottom lines' held origin and a fight's raise by it (a mod; 0 off)
  int lineShift;                // a fight's line records move the rows (lineD / lineRow hold them)
  int16_t lineD[224][4];        // per line: BG1's (dx, dy), then BG2's, from the fight's records (0 on the field)
  uint8_t lineRow[224];         // per line: whose records those are (field_frames.c fieldArenaScrollFrame)
} CtFrameMap;

// A fight's picture, line by line: what the HDMA hands the PPU on each line, read once a picture from the tables in WRAM as
// that picture has them (battle_fx_lines.c CtBattleLinesFill). The arena's scroll, the flee's mosaic, the effect layer and its
// colour math, the widescreen's sides and the extra lines read it, never the tables. Registers, not intents: an effect is a
// program of lines. The cartridge feeds lines 0..210 (its V-IRQ stops the HDMA at 211 and blanks the screen); the ones after
// are the tables read on, for the mods that show them.
enum { CT_FIGHT_LINES = 224, CT_FIGHT_IRQ_LINE = 211, CT_FIGHT_PAST = 256 };
typedef struct CtFrameFightRegs {
  int TM, TS, TMW, TSW, cgwsel, cgadsub, fixR, fixG, fixB, hs3, vs3;   // (hs3 / vs3: BG3's scroll)
  uint8_t reg[0x40];            // the registers $2100-$213F the channels write (the windows' edges, the map bases, $2105)
  // The two windows' left and right edges before the cut at the view's columns 0 and 255 (bit w of sideOn: known), for the
  // widescreen's sides. The view goes by reg.
  uint8_t sideOn; int16_t side[2][2];
} CtFrameFightRegs;
typedef struct CtFrameFight {
  int on;                       // 0: no fight's picture this frame, nothing below counts
  int16_t words[4];             // the counters' BG1 x y, BG2 x y the records were filled from
  int16_t scroll[CT_FIGHT_LINES][4];    // BG1 dx dy, BG2 dx dy: each layer's scroll less the counters' (the shake, a line wave)
  uint8_t arena[CT_FIGHT_LINES];        // bit 0 / 1: BG1's / BG2's scroll is the arena's (CD/06B4's records), not the HUD band's
  int mosaics;                  // the lines with a mosaic
  uint8_t mosSize[CT_FIGHT_LINES];      // the block (1 = none)
  int16_t mosSrc[CT_FIGHT_LINES];       // the line its pixels are taken from (-1 = the one above the picture)
  uint8_t mosBand[CT_FIGHT_LINES];      // the line reads the HUD band's shadow
  int fx;                       // the registers below count (the fight's module runs)
  CtFrameFightRegs regs[CT_FIGHT_LINES];
  uint8_t own[CT_FIGHT_LINES];          // the effect layer draws the line from regs
  uint8_t hud[CT_FIGHT_LINES];          // the line is the HUD band's
  // For the mods that show the arena on the HUD band's lines: the registers of the nearest arena line, with the records that a
  // program writes line by line counted on to this one.
  uint8_t near[CT_FIGHT_LINES];         // band[] holds them
  uint8_t side[CT_FIGHT_LINES];         // ...and the widescreen's sides take them there
  CtFrameFightRegs band[CT_FIGHT_LINES];
  // For the mods that show lines past the picture's edge: over[k] is line -1 - k, under[k] line 224 + k, counted on the same way.
  int edgeOn[2];                        // over[] / under[] hold them
  CtFrameFightRegs over[CT_FIGHT_PAST], under[CT_FIGHT_PAST];
} CtFrameFight;

// The canvas pixel (an index into rgb and the planes) at canvas (x, y), wrapped; and the one under picture pixel (x, y).
static inline size_t ctFrameMapWrap(const CtFrameMap* m, int x, int y) {
  x %= m->W; if (x < 0) x += m->W;
  y %= m->H; if (y < 0) y += m->H;
  return (size_t)y * (size_t)m->W + (size_t)x;
}
static inline size_t ctFrameMapAt(const CtFrameMap* m, int x, int y) {
  return ctFrameMapWrap(m, m->camX + x + m->lineD[y][0], m->camY + y + m->lineD[y][1]);
}

// The field's screen level this frame, as the compositor applies it: the RESULT of the brightness's decisions, not the
// decisions. The level is not one byte with one writer: the field takes min($0119, the host's transition fade) with the
// menu's fade frames over it, the defeat's wait the same level after the fight's last sprites, a fight its $2100 as its
// NMI shipped it, the overworld min($1C|$1D, the fade) -- the game state that decides them ($0119, fadeBri, the menu's
// and the defeat's flow) stays where it is and is not read through this part. Filled at the lines that compute each
// value (main()'s field compose; the overworld's frame); read by the passes that apply it and by the mods (the
// widescreen's sides, the taller picture, the frames between). Not yet the ROM's order (the INIDISP the NMI ships):
// that cut moves a fill point, a step of its own.
typedef struct CtFrameScreen {
  int level;      // 0..15: the level the field's (or the overworld's) picture takes; 0 = black
  int levelOver;  // 0..15: the level over everything composed after the field picture (the defeat's, a fight's $2100);
                  //   15 when none -- the port draws a fight over a frozen field picture, so a field frame has two stages
  int over;       // what levelOver is: 0 none, 1 the defeat's wait (after the fight's sprites), 2 a fight (its $2100)
  int blankFrom;  // the first line the V-IRQ force-blanks (C0/ECCC: 211), or 224 when none this frame
  int halt;       // the boot stopped (C0/2E1E, no layer on): the backdrop's BGR555 word, all 224 lines; 0 = none
  int motLevel;   // the level the frames between and the mods dim what they redraw with (the field's, or a fight's)
} CtFrameScreen;

// The palette this frame: CGRAM as the NMI shipped it, BGR555 words, and the same words as RGB888. The field's (C0/712E,
// the page $7E:2200): its BG colours are already baked into CtFrameMap.rgb and the OBJ rows are CtFrameObjs.pal; this part
// is for what the compositor still draws from the palette itself (the caption plane, the text box's window and glyphs,
// the backdrop). The overworld's (C2/01A6, the shadow $0920; host_world.c g_frame.worldPalette): every colour its picture
// takes -- the map's layers, the sprites, the backdrop, the colour math's operands.
typedef struct CtFramePalette {
  uint16_t cgram[256];
  uint8_t rgb[256][3];   // cgram[i] as RGB888: each 5-bit component c as (c << 3) | (c >> 2)
  int valid;      // 0 until the first upload
} CtFramePalette;

// Entry i of the part from its BGR555 word.
static inline void ctFramePaletteSet(CtFramePalette* p, int i, uint16_t bgr) {
  const int r = bgr & 31, g = (bgr >> 5) & 31, b = (bgr >> 10) & 31;
  p->cgram[i] = bgr;
  p->rgb[i][0] = (uint8_t)((r << 3) | (r >> 2)); p->rgb[i][1] = (uint8_t)((g << 3) | (g >> 2)); p->rgb[i][2] = (uint8_t)((b << 3) | (b >> 2));
}

// The overworld's line records this frame (host_world.c g_frame.world.lines): the registers its NMI pushed (the direct page
// as the last pass left it, C2/01D5-02AD, and HDMAEN / WH0 / WH1, C2/025F-0326) and, line by line, the words its HDMA
// channels hand out from the tables in WRAM as the pass left them, decoded per B-bus target (an indirect channel's
// `n ptr` records walked from the frame's top), with window 1's edges and BG3's per-line H. Filled once a frame after the
// world's pass, before the first compose (owFrameLinesFill); every reader of the overworld's picture -- the 256 view, the
// widescreen's wider pass, the taller picture's bands (their table lines clamp to the view's), the mode-7 pictures and
// the frames between at the present -- reads it and not the WRAM. Still the raster program's records, not intents.
enum { CT_OWLN_BG1H, CT_OWLN_BG1V, CT_OWLN_BG2H, CT_OWLN_BG2V,   // $210D / $210E / $210F / $2110, any channel HDMAEN enables
       CT_OWLN_FIX,                                             // $2132 (the fixed colour's write: bits 5-7 pick R / G / B)
       CT_OWLN_WIN2,                                            // $2128 as a pair (WH2 / WH3), channel 2 only
       CT_OWLN_WIN1PAIR,                                        // $2126 as a pair (WH0 / WH1), any channel
       CT_OWLN_M7A, CT_OWLN_M7B, CT_OWLN_M7C, CT_OWLN_M7D,      // $211B-$211E
       CT_OWLN_N };
typedef struct CtFrameLines {
  int on;                       // the world had a WRAM image (else every reader takes its defaults and no line has a word)
  // the registers as pushed: TM, TS, TMW, W12SEL, W34SEL, WOBJSEL, WOBJLOG, CGWSEL, CGADSUB, COLDATA's red / green / blue
  // (5 bits), MOSAIC, WH2 / WH3; and HDMAEN, WH0 / WH1 as the NMI latched them
  uint8_t bgmode, tm, ts, tmw, w12sel, w34sel, wobjsel, wobjlog, cgwsel, cgadsub, fixR, fixG, fixB, mosaic, wh2, wh3;
  uint8_t hdmaen, wh0, wh1;
  uint16_t m7hofs, m7vofs, m7a, m7b, m7c, m7d, m7x, m7y;   // mode 7's shadows: BG1's scroll, the matrix, the centre
  // per table line 0..223 (screen row y + OW_HDMA_LINE): word[k][line], valid where have[line] has bit k
  uint16_t word[CT_OWLN_N][224];
  uint16_t have[224];
  int16_t win1L[224], win1R[224];   // window 1's edges on line i + 1 (1..224; host_world.c owWin1Line), when `on`
  uint16_t bg3h[240];           // BG3's H on row y (owBg3HLine: the scroll latch, or the wave's word)
} CtFrameLines;

// The overworld's map this frame (host_world.c g_frame.world.map): the layers' scroll as the NMI latched it (the frame before
// the pass's), the streamed tilemaps and the tiles' pixels. A cell is the SNES's tilemap word: the tile in bits 0-9, its
// palette in 10-12, the priority in 13, the flips in 14-15. Filled once a frame after the world's pass, before the first
// compose; the overworld's drawers (world_pic.c) read it through one sampler and no VRAM.
typedef struct CtFrameWorldMap {
  uint16_t bg1h, bg1v, bg2h, bg2v, bg3h, bg3v;   // the scrolls (a line's own word: CtFrameLines)
  int haveBg3;                  // BG3's tiles are loaded
  int wide;                     // the widescreen is on (a mod): the assembly draws the full-width curtains
  uint16_t cell[2][32 * 64];    // BG1 / BG2, row by row
  uint16_t cell3[32 * 64];      // BG3
  uint8_t px[1024][64];         // BG1 / BG2's tiles as colour indexes (0 = clear), 4 bpp
  uint8_t px3[1024][64];        // BG3's, 2 bpp
} CtFrameWorldMap;

// The whole world as one map, and where the camera stands on it: no window of cells to keep round the camera. The map is a
// torus (C2/0568, C2/066C wrap the camera at its edges). The picture without the mods is drawn from CtFrameWorldMap's
// cells, the ones the ROM streams; where the picture shows them they are this map's (host_world.c owLandCompare).
#define CT_LAND_COLS 192
#define CT_LAND_ROWS 128
typedef struct CtFrameWorldLand {
  uint8_t block[2][(CT_LAND_COLS / 2) * (CT_LAND_ROWS / 2)];   // BG1 / BG2, row by row: a block is 2 x 2 cells
  uint16_t def[2][256][4];      // the blocks: top left, top right, bottom left, bottom right, the tile word as CtFrameWorldMap's
  int camX[2], camY[2];         // the pixel of it at the view's top left, per layer
} CtFrameWorldLand;
static inline uint16_t CtLandCell(const CtFrameWorldLand* ld, int bg, int r, int c) {   // (on the map: no turn at its edges)
  return ld->def[bg][ld->block[bg][(r >> 1) * (CT_LAND_COLS / 2) + (c >> 1)]][(r & 1) * 2 + (c & 1)];
}

// One picture of the world: its width, the column where the SNES's 256 stand, and the map it is drawn from.
typedef struct CtFrameWorldView {
  const CtFrameWorldLand* land; // the whole world (the widescreen, the taller picture's bands; mods); NULL: the streamed cells
  int W, X0;
  int y0, band;                 // the picture moved y0 rows down the map, for the rows past the 224 (a band of the taller picture)
} CtFrameWorldView;

// The overworld's mode-7 screens (the time gauge, the world map): the plane, and the screen's own sprites. The matrix, the
// scroll and the windows are the line records'.
typedef struct CtFrameWorldM7 {
  uint8_t cell[128 * 128];      // the tile of each cell, row by row
  uint8_t px[256][64];          // the tiles as colour indexes (0 = clear)
  CtFrameWorldObjs objs;        // its sprites (`o` alone)
} CtFrameWorldM7;

// The figures the overworld shows this frame: one a node of the ROM's draw list, in its order, which is the OAM's (an
// earlier figure is in front). What a figure is, is its object's class: the routine that runs it (ct_owobj.h). The objects
// the worlds' scripts run are all one class, OWOBJ_CLASS_VM ($0F63), and the ROM has no more of a name for them: what
// tells them apart is the picture they show. `desc` is that picture, exactly: the list of pieces C2/0D08 decodes.
// The list holds 64 nodes (C2/0BF6, C2/0C4D: $7E:B000-$B3FF, sixteen bytes a node); past them are the copies the
// widescreen flies on (host_world.c owGhosts, a mod).
#define CT_WORLD_LIST_MAX 64
#define CT_WORLD_FIG_MAX  128
#define CT_FRAME_NO_FIG   0xFF
typedef struct CtFrameWorldFig {
  uint16_t cls;                  // its object's class word
  uint8_t slot;                  // the party's members and what is theirs: the place in the party (0 the lead); else 0
  uint8_t descBank; uint16_t desc;   // the frame of its animation: the descriptor's address
  uint16_t base; uint8_t attr;   // the first tile and the size (bit 14); the palette, the priority and the plane, as the object has them
  int16_t x, y;                  // its place on the screen
  int key;                       // its object's block, for as long as the object lives (a copy: a key of its own)
  uint8_t first, count;          // its OAM entries
  uint8_t pieces;                // how many pieces it has without the 256 view's cut (CtFrameWorldObjs.piece)
  uint8_t randomPlace;           // its place is a random one of the 256 columns: the widescreen's sides repeat it (a mod)
} CtFrameWorldFig;
typedef struct CtFrameWorldFigs { CtFrameWorldFig e[CT_WORLD_FIG_MAX]; int n, list; } CtFrameWorldFigs;   // list: the ROM's; the copies after

// The overworld's frame (host_world.c g_frame.world): everything its drawers (world_pic.c) read, filled once a frame by
// owFrameFill after the world's pass, before the first compose.
enum { CT_WORLD_LAND,   // the walkable world
       CT_WORLD_GAUGE,  // the time gauge (mode 7)
       CT_WORLD_MAP,    // the world map, and a script's mode 7 (world 0's defeat scene)
       CT_WORLD_OFF };  // the NMI-off stretches round those two: black
enum { CT_WORLD_VIEW_SNES,     // the 256 columns by 224 lines
       CT_WORLD_VIEW_WIDE,     // the widescreen's width (a mod)
       CT_WORLD_VIEW_TOP, CT_WORLD_VIEW_BOTTOM,   // the taller picture's lines above and below the 224 (a mod)
       CT_WORLD_VIEW_N };
typedef struct CtFrameWorld {
  int kind;                      // CT_WORLD_*
  int level;                     // 0..15: the brightness the picture is shown at
  int W, H;                      // the whole picture's size: 256 x 224 without the mods
  const CtFramePalette* pal;     // its colours
  const CtFrameWindows* win;     // the frame's windows (the rows a wide picture's curtain leaves to the assembly)
  CtFrameLines lines;
  CtFrameWorldMap map;
  CtFrameWorldLand land;         // filled for a picture larger than 256 x 224, or asked for (OwFrameAsk)
  CtFrameWorldObjs objs;
  CtFrameWorldFigs figs;         // what those sprites are
  CtFrameWorldM7 m7;             // filled for the gauge and the world map alone
  CtFrameWorldView view[CT_WORLD_VIEW_N];   // the views of the land; past the first, the mods' (W and H)
} CtFrameWorld;

// The field's text box this frame. The box: its place, its open band, its lines of text, the decision's hand, its colours
// (fieldTextBoxFill, field_frames.c). And the window as its HDMA hands it out line by line: channel 4's lines (TM's BG3
// bit, and whether the line is the box's own record, not the map's block $7F:1520), channel 6's colour math (CGADSUB,
// COLDATA as it stands on the line) with channel 4's TS, CGWSEL / WOBJSEL as the field NMI pushes them ($0BDE / $0BDB),
// and channel 5's window 1 edges (fieldHdmaTmRows / fieldHdmaMathRows, field_window.c): the raster's records, which the
// reference backend needs and another one would not. Read by drawTextBox (host_text.c).
typedef struct CtFrameTextBox {
  uint8_t bg3Row[224];      // per line: BG3 is on the main screen (channel 4's TM bit 2)
  uint8_t boxRow[224];      // per line: the line is one of the box's records (not the map's block)
  int bg3On;                // channel 4 was walked (bg3Row / boxRow hold)
  uint8_t math[224];        // per line: CGADSUB (channel 6)
  uint8_t ts[224];          // per line: TS (channel 4)
  uint8_t fix[224][3];      // per line: the fixed colour (COLDATA), 5-bit components
  uint8_t cgwsel, wobjsel;  // CGWSEL / WOBJSEL as the NMI pushes them
  int16_t winL[256], winR[256];   // channel 5's window 1 edges per line, when winOn
  int winOn;                // channel 5 is on
  int mathOn;               // channel 6 was walked (math / ts / fix / cgwsel / wobjsel hold)
  // The box itself (fieldTextBoxFill, field_frames.c), a dialogue's or a decision's: what is on the screen, not how the
  // SNES draws it.
  int on;                   // a box is shown (its close ramp included)
  int top;                  // its first line (TB_TOPY / TB_BOTY), before the "fill the bottom lines" mod lowers it
  int band;                 // the half-height open around its middle, in lines ($0127 while a ramp runs; CT_TB_OPEN = whole)
  const char* str; int len; // the string its lines are cut from (NULL = no text)
  int linePos[4], lineN[4]; // per line of the window, as VRAM holds it: where it starts in str (-1 = blank), characters typed
  int handLine;             // the line the decision's hand points at (C0/F05E's), -1 = no hand
  const CtFramePalette* pal;   // the colours of the window, the text and the hand (NULL: a host without the field's VM)
} CtFrameTextBox;
#define CT_TB_OPEN (1 << 20)

// The field's caption plane this frame (BG3 drawn from the VRAM image the staff roll and the captions write,
// field_caption.c): whether the compose draws it, its scroll, and BG3SC as channel 0 ships it ($7F:14F2). The tiles and
// the map are the VRAM image's and the colours the palette part's; the latch that turns the plane on (g_bg3Plane, the
// VRAM sink's) is the engine's state, not this part. Filled by fieldBg3PlaneFill (field_frames.c), read by
// fieldBg3PlaneRow and fieldCaptionPlaneImage.
typedef struct CtFrameCaption {
  int on;                   // the plane is drawn this frame
  int hofs, vofs;           // BG3's scroll the plane is sampled at (the picture's line y is BG3 line vofs + y)
  uint8_t bg3sc;            // BG3SC: the map's word address (bits 2-7) and its size (bit 0 wide, bit 1 high)
} CtFrameCaption;

// The fight's sprites: one piece per OAM entry, in the painter's order (back to front). The recorder (fight_figures.c)
// records them with the pixels and colours it computed; the compose then publishes the shipped OAM as the fight's
// CtFrameObjs (the entries; tilePx from the fight's OBJ VRAM image, pal from the shipped CGRAM's OBJ rows) and points
// each piece at its entry there (src = CT_PIECE_SRC_OBJS, obj = the entry): its tiles, colours, palette, priority and
// flips are the entry's (field_bpieces_oam.c, disasm/notes/battle_oam_build.md sec. 8). The piece keeps what the
// entries cannot carry: the list's order and the SNAP / STAMP marks among it, the plot order, the place as painted (the
// rows wrapped at 256), whether a priority is kept (-1) and the frames between's owner. Left with their own pixels
// (src = CT_PIECE_SRC_OWN): a corpse's dissolve, the status icon, the port's own fallback flash, and every piece of a
// fight with no image. A backend (battle_pieces.c) draws the list through plot() from those two parts and nothing else.
enum { CT_PIECE_OBJ = 0,     // one OAM entry
       CT_PIECE_SNAP = 1,    // the painter's priority pass: remember the picture as it stands
       CT_PIECE_PAST = 3,    // an entry with no pixel on the screen: the widescreen's sides alone (a mod) read it
       CT_PIECE_STAMP = 2 }; // ...and give the pixels changed since the SNAP the OBJ priority `prio`
enum { CT_PIECE_SRC_OWN = 0,   // the piece's own px / rgb (the painter's)
       CT_PIECE_SRC_OBJS = 1 }; // its entry `obj` of the fight's CtFrameObjs (tilePx, pal; prio when prio >= 0)
enum { CT_PIECE_ROWS = 0,   // plot order: the piece's rows top to bottom
       CT_PIECE_QUADS = 1 }; // ...its four 8x8 tiles TL, TR, BL, BR, each row by row in the source tile (flips applied)
typedef struct CtFramePiece {
  uint8_t kind;              // CT_PIECE_*
  uint8_t size;              // 8 or 16
  uint8_t order;             // CT_PIECE_ROWS / CT_PIECE_QUADS
  uint8_t hflip, vflip;
  int8_t prio;               // the OBJ priority its pixels take (0..3; -1: not a battle sprite's); a STAMP's priority
  int8_t pal;                // its OBJ palette (0..7; -1: none)
  int16_t x, y;              // the entry's top-left on screen (rows already wrapped at 256)
  uint8_t placed;            // (atX, atY): the sums its two bytes were cut from, where the figure really is (the sides' too)
  int16_t atX, atY;
  int32_t owner;             // the frames between's owner of its pixels
  int16_t sheet;             // the sheet whose art it is, as CtFrameObj.sheet (-1: not a combatant's cell) ...
  uint8_t frame, unit;       // ...the frame and the unit of it that its tiles hold
  uint8_t src;               // CT_PIECE_SRC_*: where its pixels are
  uint8_t obj;               // ...CT_PIECE_SRC_OBJS: its entry in the fight's CtFrameObjs.e
  uint8_t px[16][16];        // CT_PIECE_SRC_OWN: colour indexes in screen layout (flips and clips applied), 0 = no pixel
  uint8_t rgb[16][3];        // ...and its colours as RGB888
} CtFramePiece;

// What the screens' colour math makes of a sprite's pixel where it stands: each of its 5-bit channels v becomes
// (a * v + b) >> half, kept within 0-31.
typedef struct CtFrameMix { int8_t a, b[3]; uint8_t half; } CtFrameMix;
static inline void ctFrameMixApply(const CtFrameMix* m, const uint8_t rgb[3], uint8_t out[3]) {
  for (int z = 0; z < 3; z++) {
    int v = m->a * (rgb[z] >> 3) + m->b[z];
    if (m->half) v >>= 1;
    v = v < 0 ? 0 : v > 31 ? 31 : v;
    out[z] = (uint8_t)((v << 3) | (v >> 2));
  }
}

#define CT_FRAME_PIECES_MAX 1024
typedef struct CtFramePieces {
  int n;
  CtFramePiece e[CT_FRAME_PIECES_MAX];
} CtFramePieces;

// ---- The menu's widgets ----
// What the ROM leaves in VRAM and CGRAM across the menu's screens, and every one of them is drawn with.
typedef struct CtFrameMenuWindows {
  int colour;                   // the windows' colour, 0-7 (C2/C511: their tiles and colours 8-15 of palette 0)
  int dim;                      // the colour of the dim ones, as the last C2/A0E7 halved it into palette 4, -1 = none yet
} CtFrameMenuWindows;
typedef struct CtFrameMenuWeapons {   // the party sprites' colours 13-15, their weapons' (C2/F5A7)
  int on;                       // 0: not loaded yet, the menu's init left them black
  uint16_t colour[7][3];        // BGR555, by character
} CtFrameMenuWeapons;
// The Item screen (C2/AA34) as what it shows, not how: the rows of its list, its line of text, its hands, its scroll
// bar and, over them, the target overlay (C2/AF42) or the equipment's panel (C2/AE91). Filled once a frame by
// CtMenuItemFill (menu.c) from the WRAM image and the menu's state; its drawer (menu_pic.c) reads it and no WRAM. The
// ribbon's preview of the screen is the same part with no hand, no bar and no line. The screen's fixed words
// ("Use/Move" ..), its windows and its art are the drawer's.
// The texts here are longer than the game's: a mod's words (src/mods/wordpack.c) take two bytes a letter with its accent. The fills
// keep to what the game's own take.
#define CT_WORD_CELLS 24       // a word of the 8x8 font: eleven cells
#define CT_WORD_LINE 160       // a line of the proportional font
#define CT_MENU_DESC_CAP 48    // a description's own text at most
typedef struct CtFrameHand { int on, x, y; } CtFrameHand;      // a hand cursor, its 16x16 picture's top-left
typedef struct CtFrameMenuPanel {                             // one member's panel: name, LV, HP, MP, attack, defense
  int on;                       // the seat is taken (0: nothing is drawn)
  int charId;
  char name[16];
  int lv, hp, hpMax, mp, mpMax;
  int hpLow;                    // the HP at or under which it prints red (C2/813C's tenth)
  int attack, defense;
  int hpMaxTone, attackTone, defenseTone;   // a preview's value against the current one: 0 same, 1 higher, -1 lower
} CtFrameMenuPanel;
typedef struct CtFrameScrollbar {                             // C2/8BB8's two arrows
  int up, down;                 // each one shown (both 0 on the blink's off phase, or with nothing to scroll)
  int x, yUp, yDown;
} CtFrameScrollbar;
typedef struct CtFrameItemRow {
  uint8_t id;                   // the item, 0 = an empty slot: a blank row
  uint8_t count;
  uint8_t usable;               // usable here ($7700 bit 1): its name is yellow
  int16_t icon;                 // the type icon's character code, -1 = none
  char name[CT_WORD_CELLS], category[CT_WORD_CELLS];
} CtFrameItemRow;
typedef struct CtFrameItemMember {   // one of the target overlay's three members
  CtFrameMenuPanel panel;       // its hp / mp as last drawn (C2/AFED), not the sheet's while a pop-up runs
  int pose, cx, feetY;          // the sprite: its assembly frame, its centre and the line under its feet
  CtFrameHand hand;             // an all-party item's blinking hand on it
  int pop, popX, popY;          // the number floating over it (-1 = none)
} CtFrameItemMember;
#define CT_ITEM_ROWS 10         // the rows the list window shows
typedef struct CtFrameItemMenu {
  CtFrameMenuWindows windows;
  CtFrameMenuWeapons weapons;
  int preview;                  // shown behind the ribbon's command box, not entered
  char desc[CT_WORD_LINE]; int descId;   // the description, as far as it is typed, and the item it is of
  int rowN, row0;               // the rows given (0: the list is not drawn) and the window row the first stands on: a
  CtFrameItemRow row[CT_ITEM_ROWS + 1];   // slide has one row more, the one leaving or coming in (row0 = -1: above)
  int slide;                    // the lines the list is moved up by this frame (0 = at rest)
  CtFrameHand nav, pinned;      // the cursor's hand, and the blinking one on the item picked to be moved
  CtFrameScrollbar bar;
  int overlay;                  // the target overlay is up
  CtFrameItemMember member[3];
  int popDigits;                // the pop-ups' digit positions, less one, and where their colours are in the ROM
  long popPal;
  int info;                     // the equipment's panel is up:
  int infoKind, infoValue;      // 0 a weapon, 1-2 armour, 3 an accessory; its attack or defense
  int userN;                    // who can wear it
  char user[7][16];
} CtFrameItemMenu;

// The Equip/Status screen (C2/9C29), its slides and the ribbon's preview of it. Three pieces: the party's column (the
// member window, the TIME / G box), the gear's column that takes its place (the slot's name, the list of what fits it)
// and, on the right, one member's detail. Filled by CtMenuEquipFill (menu_equip.c), drawn by CtMenuDrawEquip
// (menu_equip_pic.c).
typedef enum CtFrameEquipView {
  CT_EQUIP_SELECT,              // the party's column and the detail
  CT_EQUIP_MEMBER_SLIDE,        // ..its window scrolling one member (C2/9DAF)
  CT_EQUIP_ENTRY,               // ..the gear's column rising over it (C2/A71E)
  CT_EQUIP_EXIT,                // the gear's column sinking again (C2/A85C)
  CT_EQUIP_GEAR,                // the picked member's panel, the gear's column and the detail
  CT_EQUIP_LIST                 // the same with the list risen, or on its way there or back (C2/A4AF, C2/A697)
} CtFrameEquipView;
typedef struct CtFrameEquipDetail {
  int charId;
  char name[16];
  int lv;
  uint8_t gearId[4];            // weapon, helmet, armor, accessory (0 = none); the id gives the type icon
  char gear[4][CT_WORD_CELLS];
  int brightGear;               // the row the cursor is on, the others are dim (-1 = all bright)
  int stat[7], statTone[7];     // Power, Stamina, Speed, Magic, Hit, Evade, M.Def; the tones as CtFrameMenuPanel's
  int exp, next;
} CtFrameEquipDetail;
#define CT_EQUIP_ROWS 8         // the rows the list box shows
typedef struct CtFrameEquipMenu {
  CtFrameMenuWindows windows;
  int view;                     // CtFrameEquipView
  int preview;                  // the ribbon is on: its layout of the windows
  // the party's column
  CtFrameMenuPanel member[3];
  int brightRow;                // the member that is not dim
  int hours, minutes, gold;
  CtFrameMenuPanel incoming;    // the member the window scrolls to, on row 3 (below) or -1 (above)
  int incomingRow;
  int columnUp;                 // the lines the column is moved up by
  // the gear's column
  CtFrameMenuPanel picked;      // the member's panel over it
  int slot;                     // the gear slot it names, 0-3
  int gearTop;                  // the line its top is on: 64 in place, 32 with the list risen
  int rowN, row0;               // the list's rows and the box's row the first stands on: a slide has one row more, the
  char row[CT_EQUIP_ROWS + 1][CT_WORD_CELLS];   // one leaving or coming in (row0 = -1: above)
  int slide;                    // the lines the list is moved up by this frame (0 = at rest)
  char desc[CT_WORD_LINE]; int descId;   // the candidate's description, as far as it is typed, and the item it is of
  CtFrameEquipDetail detail;
  CtFrameHand hand;             // on a member, a gear row or a row of the list
  CtFrameScrollbar bar;
} CtFrameEquipMenu;

// The Tech screen (C2/B353) as what it shows: the column of members, the tab, the list's rows, the hand, the bar's
// line, the scroll bar and, in place of the list, the target overlay (C2/BE79). Filled once a frame by CtMenuTechFill
// (menu_tech.c), drawn by CtMenuDrawTech (menu_tech_pic.c). The ribbon's preview of the screen is the same part with no
// list, no hand and no line. The words ("MP Used" ..), the tabs' and the windows' art are the drawer's.
typedef struct CtFrameTechSprite { int on, charId, pose, cx, feetY; } CtFrameTechSprite;   // a standing member: its
                                // assembly frame, its centre and the line under its feet
typedef struct CtFrameTechMember {   // a panel of the column
  CtFrameMenuPanel panel;
  int mpUsed;                   // the highlighted tech's cost for this member (-1: the label alone)
  CtFrameTechSprite spr;
} CtFrameTechMember;
typedef struct CtFrameTechTarget {   // one of the target overlay's three members
  CtFrameMenuPanel panel;       // its hp / mp as last drawn (C2/BEDC), not the sheet's while a pop-up runs
  CtFrameTechSprite spr;
  int pop, popX, popY;          // the number floating over it (-1 = none)
} CtFrameTechTarget;
typedef struct CtFrameTechRow {
  char name[CT_WORD_CELLS];
  uint8_t magic;                // a magic tech: a star stands before its name
  uint8_t dim;                  // the next to learn, not learned yet
  uint8_t usable;               // castable from the menu: its name is yellow
} CtFrameTechRow;
#define CT_TECH_DESC_CAP 40     // the bar's own text at most
#define CT_TECH_ROWS 8          // the rows the list window shows
typedef struct CtFrameTechMenu {
  CtFrameMenuWindows windows;
  CtFrameMenuWeapons weapons;
  int preview;                  // shown behind the ribbon's command box, not entered
  int tab;                      // 0 Single, 1 Dual, 2 Triple
  int entered;                  // the list or the target overlay is entered: the column is the highlighted tech's
  CtFrameTechMember member[4];  //   participants (the caster alone under the overlay), not the party
  int slide;                    // the lines the column is moved up by this frame (0 = at rest). A slide has a fourth
                                //   member: the first one is leaving (slide > 0) or coming in (slide < 0)
  int need;                     // the "Skill Pts Need" block's TP, -1 = none
  int rowN, row0;               // the list's rows (0: not drawn) and the window's row the first stands on: a slide has one
  CtFrameTechRow row[CT_TECH_ROWS + 1];   // row more, the one leaving or coming in (row0 = -1: above)
  int listSlide;                // the lines the list is moved up by this frame (0 = at rest)
  CtFrameHand hand;
  char bar[CT_WORD_LINE]; int barX, barId;   // the bottom bar's line, as far as it is typed, where it starts and its number in CC:3A09
  CtFrameScrollbar scrollbar;
  int overlay;                  // the target overlay is up, in the list's window
  CtFrameTechTarget target[3];
  int popDigits;                // the pop-ups' digit positions, less one
} CtFrameTechMenu;

// The Form screen (C2/C621) and the exchange with the reserves (screen $07, C2/C7A6): their members' panels and hands.
// Filled once a frame by CtMenuFormFill / CtMenuExchFill (menu_form.c), drawn by menu_form_pic.c, which reads no WRAM
// and lays the screens' windows itself (a panel's window dims with its member).
typedef struct CtFrameFormMember {
  CtFrameMenuPanel panel;
  int dim;                      // C2/CC4F: the seat is locked or empty: its window is dim, a locked member too
  int pose;                     // the standing sprite's assembly frame
} CtFrameFormMember;
typedef struct CtFrameFormMenu {
  CtFrameMenuWindows windows;
  CtFrameMenuWeapons weapons;
  int preview;                  // shown behind the ribbon's command box, not entered
  CtFrameFormMember member[3];
  CtFrameHand nav, picked;      // the cursor's hand, and the blinking one on the member picked first
} CtFrameFormMenu;
#define CT_EXCH_WAVE_CHR_BYTES 0x5000
#define CT_EXCH_PROMPT_TILES 0x40
typedef struct CtFrameExchMenu {   // 26 KB: keep it off the stack
  CtFrameMenuWindows windows;
  CtFrameMenuWeapons weapons;
  CtFrameFormMember active[3], reserve[4];   // the party's column and the reserves' rows in view
  CtFrameHand nav, picked;      // as the Form's; on the reserves' column a hand is drawn mirrored
  int navFlip, pickedFlip;
  int figure;                   // the hooded figure beside the prompt is up
  // The wave behind the windows (BG3): its tilemap and its 2bpp characters.
  int wave;                     // it is set up
  int waveV, waveH[16];         // its V scroll, and its H scroll on the picture's line y, [y & 15]
  uint8_t waveMap[32 * 32 * 2]; // the cells, a little-endian word each
  uint8_t waveChr[CT_EXCH_WAVE_CHR_BYTES];   // 16 bytes a tile
  uint16_t wavePal[8][4];       // its palettes' colours, BGR555
  // The prompt's text, typed by the VWF: 4 rows of 8 cells whose tiles (0x100 on) are in the strip.
  uint16_t promptCell[4][8];
  uint8_t promptChr[CT_EXCH_PROMPT_TILES * 32];   // 4bpp tiles, 32 bytes each
  int promptId;                 // its number in FF:CF3B (4 or 5), 0 = it is not laid yet
  char promptLine[2][CT_WORD_LINE];   // a pack's words in place of a line's cells (a mod: wordpack.h), "" = the cells
} CtFrameExchMenu;

// The Config screen (menu screen 4): every setting's place on it, the hand, and the bar that names one of them. Filled
// by CtMenuConfigFill (menu_config.c), drawn by CtMenuDrawConfig (menu_config_pic.c). The ribbon's preview of the
// screen is the same part with no hand and no bar.
typedef struct CtFrameConfigMenu {
  CtFrameMenuWindows windows;
  int preview;                  // shown behind the ribbon's command box, not entered
  int ribbonWindow;             // the ribbon's colour window still stands (C2/9B92): no colour math where its box was
  uint8_t box[10];              // the grid's checkboxes, 1 = ticked: the left column from the top, then the right one
  int gaugeSpeed, messageSpeed; // the lit digit of each row of eight (1-8, 0 = none)
  int windowColour;
  int gauge;                    // the battle gauge: 0 Off, 1, 2
  uint8_t button[6][3];         // each button-map row's characters: its button, then the arrow and the new button of an
                                //   assignment (FF = a blank)
  CtFrameHand hand;
  int bar;                      // the bottom bar is up:
  int barIcon;                  // the grid setting whose icon it shows, -1 = none
  char barName[CT_WORD_LINE], barValue[CT_WORD_LINE];   // the setting's name and value, as far as they are typed
  int barNameId, barValueId;    // their numbers in FF:D3FE
  int barValueX;                // where the value starts, after the whole name
} CtFrameConfigMenu;
// Screen $0D's battle-mode selector (C2/E576): the hand on one of its two rows and the description under them. The
// title, the labels and the window are the drawer's. The description is typed into tiles of its own by a proportional
// typewriter (menu.c), so it is given as those: the map rows that hold it and the characters typed so far.
#define CT_ATBSEL_ROW0 17       // the description's first map row, and how many it has
#define CT_ATBSEL_ROWS 8
typedef struct CtFrameAtbSel {
  CtFrameMenuWindows windows;
  int windowColour;             // $0D8C, which its window's cells are made of
  CtFrameHand hand;
  uint16_t cell[CT_ATBSEL_ROWS][32];   // tile words, the characters from tile 100 on
  uint8_t chars[256 * 16];      // 2bpp characters, 16 bytes each
  int textId, line, typed;      // the description's number in FF:CF3B (0 = none yet), the line being typed and its letters so far
  char words[2][CT_WORD_LINE];  // a pack's words in place of a line's cells (a mod: wordpack.h), "" = the cells
} CtFrameAtbSel;

// The naming screen (C2/E21E) as what it shows: whose name, its letters, where the hand and the arrows stand and the
// prompt box. Filled once a frame by field_menu.c; drawn by menu_name_pic.c, which reads no WRAM. The keyboard and the
// words are the drawer's, the windows the ROM's in the window colour set in Config.
typedef struct CtFrameNaming {
  CtFrameMenuWindows windows;
  int charId;                   // the portrait: 0-6 the party, 7 the Epoch
  uint8_t name[5];              // the letters typed ($0F00), as characters of the menu font; 0 ends the name
  int letter;                   // the letter the arrows stand at (0-4)
  CtFrameHand hand;             // on the keyboard
  int prompt;                   // "Enter a name, then push the Start Button." is up
} CtFrameNaming;

// The Save screen (C2/CED4) and the boot's Load screen (C2/E60B) as what they show: the three saves, the bottom windows'
// summary of one of them, the hand, and the Save screen's overwrite prompt (C2/D4BB). Filled once a frame from the
// cart's SRAM image by CtMenuSaveFill (menu_save.c) / CtMenuLoaderFill (menu_load.c); drawn by menu_save_pic.c, which
// reads neither WRAM nor SRAM. The ribbon's preview of the Save screen is the same part with no cursor and no hand.
typedef struct CtFrameSaveSlot {
  char title[CT_WORD_LINE];              // the chapter's title, or "No data" (its leading spaces are its place)
  int colour;                   // the window colour it was saved with (0-7): its button's
} CtFrameSaveSlot;
typedef struct CtFrameSaveMember { int on, charId; char name[16]; int lv, hp, mp; } CtFrameSaveMember;
typedef struct CtFrameSaveSummary {   // the bottom windows: one save's era, play time, gold, number and party
  int on;                       // 0: both windows are blank
  char era[CT_WORD_LINE];
  int ask;                      // New Game + chooses its save: 1 = "Start using which data?" stands in the place of the
                                //   era, the time, the gold and the number; 2 = nothing does (the question just left);
                                //   3 = it stands over them (it just opened: C2/E743 clears them on the next frame)
  int hh, mm, gold, saveNo;
  CtFrameSaveMember member[3];
} CtFrameSaveSummary;
typedef struct CtFrameSaveMenu {
  CtFrameMenuWindows windows;   // (the Save screen's: the Load screen has none but the slots' own)
  int cursor;                   // the row that stays bright: a save 0-2, the Load screen's "New Game" 3; -1 = every row
  CtFrameSaveSlot slot[3];
  CtFrameSaveSummary sum;
  CtFrameHand hand;             // the hand on the cursor's row
  int prompt;                   // the Save screen's "Erase old save?" is up:
  int promptColour;             // its window's colour (0-7)
  CtFrameHand promptHand;       // the hand on its Yes or No
  int plus;                     // the Load screen of a cart with a finished game: "New Game" and "New Game +" side by side
} CtFrameSaveMenu;

// The shop (screen $0C, C2/D52B) as what it shows. Filled once a frame by CtMenuShopFill (menu_shop.c) from the shop's
// machine and the WRAM image; drawn by menu_shop_pic.c, which reads neither. The party's panels, the equip sub-mode's
// gear, stat and candidate rows are not told as values: the machine writes them once into its two text buffers and reads
// them back, as the ROM does, so for those the part holds a copy of what VRAM shows (bg1 / bg3).
#define CT_SHOP_BG1_ROWS 48     // the BG1 buffer rows the shop's DMA records reach ($2E00.., rows 0-47)
#define CT_SHOP_BG3_ROWS 26     // the BG3 buffer rows C2:FC1B uploads ($4E00.., rows 0-25)
enum { CT_SHOP_CHOOSE = 0, CT_SHOP_BUY = 1, CT_SHOP_SELL = 2, CT_SHOP_EQUIP = 3 };
typedef struct CtFrameShopRow { uint8_t id; int price; } CtFrameShopRow;   // id 0 = a blank row
typedef struct CtFrameShopMember {
  int on, charId, pose;         // the sprite, and its assembly frame
  int dim;                      // its palette halved (FF/F628)
  int weaponOn;                 // its weapon's three colours (BGR555, C2/F5ED) are loaded
  uint16_t weapon[3];
} CtFrameShopMember;
typedef struct CtFrameShop {
  CtFrameMenuWindows windows;
  int mode;                     // the label: Buy and Sell, one of the two, or Equip
  int gold;
  int equipWindows, equipLines; // the equip sub-mode's windows are up; its bands place the text (it changes them apart)
  int box, owned, equipped;     // the "# Owned" / "# Equipped" numbers are shown
  int rowN;                     // the list's rows given: 0 none, 8 the window's, 9 in a slide (the last one the incoming)
  CtFrameShopRow row[9];
  int slide, equipSlide;        // the lines the list / the candidate list is moved by this frame (0 = at rest)
  int qtyOpen, qtyId, qty;      // the quantity window: its item, how many,
  uint32_t total;               //   the price of them all,
  int statKind, stat;           //   and its attack (0) or defense (1), -1 = neither
  char desc[CT_WORD_LINE]; int descId;   // the description, as far as it is typed, and the item it is of
  CtFrameShopMember member[7];
  CtFrameScrollbar bar;
  CtFrameHand hand;
  CtFrameHand arrow;            // the down arrow under the list, on its blink
  uint16_t bg1[CT_SHOP_BG1_ROWS][32];   // tilemap rows as VRAM holds them: 2 (the "E" marks), 24-25 (the panels), 32-47 (the gear)
  uint16_t bg3[CT_SHOP_BG3_ROWS][32];   // the candidate list's
} CtFrameShop;

// What HDMA writes into the picture's registers in a sequence stage's frame (the race, entries 3-7, the endings, the gate
// warp: seq_pic.c), line by line: line n's registers are what stood before and every write of lines 0 to n - 1 (line 0: the
// transfer before the first line). Filled once a frame from the stage's tables (CtSeqPicLinesFill); the drawer reads this and
// no table. Eight channels of four bytes at most a line, in the hardware's order.
enum { CT_STAGE_LINE_WRITES = 32 };
typedef struct CtFrameStageLines {
  uint8_t n[225];
  uint8_t reg[225][CT_STAGE_LINE_WRITES];   // $21xx
  uint8_t val[225][CT_STAGE_LINE_WRITES];
} CtFrameStageLines;

// The title sequence's picture and the credits' (title_intro.c, the $C3 machine; drawn by title_pic.c, which reads this
// and nothing else of the machine): the layer setup its tasks write, what its vblank hooks latched for this frame, and
// the tiles. One value of each per frame: neither sequence changes a register between two lines.
typedef struct CtFrameTitleMove {    // what moves between two frames (the frames between go from one to the next)
  int16_t  m7[4];                    // $211B-$211E, the pendulum's matrix
  uint16_t bg1h, bg1v;               // $210D / $210E: BG1's scroll, or mode 7's
} CtFrameTitleMove;
enum { CT_FRAME_OAM_HIGH = 512, CT_FRAME_OAM_BYTES = 544,           // the PPU's OAM: four bytes an entry, then the high bits, two an entry
       CT_FRAME_VRAM_WORDS = 32768 };                              // ...and VRAM, whole
// What the title's sprites show: the figures drawn into the frame's OAM, in its order (an earlier figure is in front), each
// a package of pieces put down at one place. (The credits' letters are text, not figures: none here.)
typedef enum CtTitleFigId {
  CT_TITLE_FIG_CLOCK_TOP, CT_TITLE_FIG_CLOCK_BOTTOM,         // the clock's face, the C of the logo, in two halves
  CT_TITLE_FIG_H, CT_TITLE_FIG_R, CT_TITLE_FIG_O1, CT_TITLE_FIG_N, CT_TITLE_FIG_O2,   // HRONO, sliding out of it
  CT_TITLE_FIG_HANDS,                                        // the clock's hands
  CT_TITLE_FIG_1995, CT_TITLE_FIG_SQUARE,                    // the line under the logo
  CT_TITLE_FIG_COPYRIGHT,                                    // the opening's block
  CT_TITLE_FIGS
} CtTitleFigId;
typedef struct CtFrameTitleFig {
  uint8_t id;                        // CtTitleFigId
  uint8_t first, count;              // its OAM entries
  int16_t x, y;                      // where the package stands
} CtFrameTitleFig;
typedef struct CtFrameTitleFigs { CtFrameTitleFig e[16]; int n; } CtFrameTitleFigs;
typedef struct CtFrameTitle {
  uint8_t  mode, tm, ts;             // $2105 (7 the pendulum, 2 the logo, 0 the credits) / $212C / $212D
  uint8_t  bg1sc, bg2sc, bg12nba, obsel;   // $2107 / $2108 / $210B / $2101
  uint8_t  mathOn, addSub;           // $2131: the layers the sub screen is added to; $2130 bit 1
  uint8_t  bri;                      // $2100: the level, or $80 (forced blank)
  CtFrameTitleMove at;
  uint16_t bg3h;                     // $2111: where the offset table is read from
  uint16_t offs[64];                 // BG3's tilemap words: mode 2's offset per column (the logo's ripple)
  CtFrameTitleFigs figs;             // the title's sprites: its figures, latched with the OAM
  uint8_t  text;                     // 1: the sprites are text, not figures (the credits' letters), read from the OAM
  uint8_t  oam[CT_FRAME_OAM_BYTES];  // the OAM as the hook uploads it (the title's is what its figures give: --titlefigs)
  uint16_t cgram[256];
  uint16_t vram[CT_FRAME_VRAM_WORDS];
  // What the options (mods) read beside it:
  uint16_t offsTail[64];             // the ripple past the table's 32nd column
  int16_t  slideFrom, slideEnd; uint8_t slideOn;   // BG1's slide (the logo coming in): from where to where
} CtFrameTitle;

#endif
