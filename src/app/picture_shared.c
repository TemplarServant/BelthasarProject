// picture_shared.c -- what the picture's drawers share: the pictures of the frame being composed, a point plotted, the sprite cells
// within the line limits, a tile's front half.
#include "rom_tables.h"
#include "romview.h"
#include "SDL.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>
#include <time.h>
#include <math.h>
#include "scene.h"
#include "assets.h"
#include "ct_vm.h"
#include "field_vm.h"
#include "battle.h"
#include "settings.h"
#include "overlay.h"
#include "touchpad.h"
#include "launcher.h"
#include "present.h"
#include "motion.h"
#include "fieldnative.h"
#include "widext.h"
#include "tables/ow_gullmap.h"
#include "menu.h"
#include "field_cost.h"
#include "title_intro.h"
#include "title_pic.h"
#include "audio.h"
#include "seq_gwarp.h"
#include "seq_pic.h"
#include "obj_limits.h"
#include "seq_entry7.h"
#include "host_text.h"
#include "field_host.h"
#include "host_world.h"
#include "world_pic.h"
#include "field_canvas.h"
#include "battle_draw.h"
#include "scene_art.h"
#include "tables/ct_charbase.h"
#include "player.h"
#include "move.h"
#include "draw_list.h"
#include "tables/ct_ng_pan.h"
#include "world.h"
#include "tables/ow_era_placard.h"
#include "artmap.h"
#include "artpack.h"
#include "field_modes.h"
#include "field_window.h"
#include "field_hd.h"
#include "menu_sfx.h"
#include "plain_post.h"
#include "door_chest.h"
#include "timing_rule.h"
#include "field_caption.h"
#include "field_collide.h"
#include "field_wide.h"
#include "field_wide_rooms.h"
#include "field_sprite.h"
#include "field_tilecopy.h"
#include "field_load.h"
#include "field_battle.h"
#include "field_pad.h"
#include "menu_tilebuf.h"
#include "field_lock.h"
#include "field_main.h"
#include "field_menu.h"
#include "field_setup.h"
#include "field_tests.h"
#include "field_menuloop.h"
#include "field_worldloop.h"
#include "field_audioloop.h"
#include "field_bcompose.h"
#include "field_tall.h"
#include "field_frameloop.h"
#include "field_flow.h"
#include "field_wide_scenes.h"
#include "field_nmi.h"
#include "field_sound.h"
#include "field_scene.h"
#include "field_ram.h"
#include "battle_ram.h"
#include "menu_ram.h"
#include "world_ram.h"
#include "field_state.h"
#include "field_maphd.h"
#include "field_frames.h"
#include "field_fill.h"
#include "field_fight.h"
#include "field_snapshot.h"
#include "map_layers.h"
#include "tile_ids_check.h"
#include "crash_report.h"
#include "ct_need.h"
#include "exits.h"
#include "treasure.h"
#include "bank7f_ram.h"
#include "frame_phases.h"
#include "host_screen.h"

// The battle's OBJ palette per pixel (the sprites' colour math, fight_fx.c CtBattleFxObjMath). While the battle compose
// records it (g_bObjPalMask != NULL), every plot stamps its pixel with the OBJ palette the drawer is plotting with --
// g_bObjPalCur, the palette field (bits 1-3) of the OAM attribute the ROM gives those cells -- or 0xFF when the drawer is
// not a sprite (g_bObjPalCur < 0), so a pixel something else painted over is no sprite's any more.
uint8_t* g_bObjPalMask = NULL;
int g_bObjPalCur = -1;
// The picture's owners (motion.h): while the field compositor draws, g_mot is this frame's record and every pixel it puts
// down says what it moves with -- g_motOwn for what plot() draws (the object being drawn), the map's own passes tag theirs.
CtMotFrame* g_mot;
int g_motOwn;
CtMotFrame g_motBuf[2];                   // this frame's record and the previous one's (hostPresent swaps them)
int g_motIdx;
int g_motViewX;                           // the 256-wide view's left in this frame's picture (the widescreen's sides)
// The widescreen field (settings.h widescreen): the field's compositor draws a picture wider than 256 -- the same passes,
// the camera FIELD_WX pixels further left -- and the 256-wide view in its middle is what the text box, the wipe and the
// rest draw on, as always. g_fw / g_fx are the picture being composed: its width and the view's left (256 / 0 outside
// the compositor, and always without the option).
// (FIELD_WMAX, the widest picture: field_host.h)
int g_fw = CAMW, g_fx = 0;
uint8_t g_wfb[FIELD_WMAX * CAMH * 3];     // the wide picture (the compositor's target while it is wide)
uint8_t g_wide[FIELD_WMAX * CAMH * 3];    // the frame shown: the wide picture's sides around the finished view
// The widescreen battle (a mod): the arena composed wide -- the field map at the battle's row scroll, the room's end black,
// the flee mosaic, the effect layer's BG3 and colour math (CtBattleFxLayerComposeWide), the crit flash, the brightness --
// whose sides go round the battle's own 256 view (its combatants, HUD and popups stay the view's). 0 = not this frame.
uint8_t g_bwFb[FIELD_WMAX * CAMH * 3], g_bwPre[FIELD_WMAX * CAMH * 3];   // (Pre: before the brightness)
int g_bwW, g_bwX, g_bwXc;                  // (X: where the battle's 256 view stands in it; Xc: the middle)
uint8_t g_bWorld[CAMW * CAMH * 3];         // the battle's view before its screen-fixed boxes (the results, the HUD)
uint8_t g_bBoxRow[CAMH];                   // (the view's rows those boxes drew, whole: 256 columns each)
uint8_t g_bMotCanvas[CAMW * CAMH * 3];     // the battle's frames between: the arena before the combatants
uint8_t g_bwBand[CAMH];                    // (the rows whose wide arena borrows an arena row's scroll: the HUD band's)
uint8_t g_seqWide[FIELD_WMAX * CAMH * 3];  // a translated stage's picture, wide (its PPU's side columns); 0 = none
int g_seqWideW;
uint8_t g_seqTall[FIELD_WMAX * CAMH * 3];  // ...its extra lines in the taller picture (seq_pic.h g_seqPicTallOut, R6)
int g_seqTallW, g_seqTallTop, g_seqTallBottom;   // (this frame's: 0 = none)
uint8_t g_motPic[FIELD_WMAX * CAMH * 3];  // the picture as the compositor left it, before the overlays
int16_t arenaD[CAMH * 4]; uint8_t arenaRow[CAMH];   // the fight's per-row scroll records
int g_bDriftAdj[4];   // a fight's drifting layers: the records' counter less the live one
int arenaApartOk = 0;
uint8_t fillArena[CAMH];                    // (...and the lines a lowered box of the fight's leaves: the arena's)

// A sprite on the sub screen alone (scene.c CtFieldSceneObjSub): per screen pixel, set each frame from the bake, 1 where
// the main screen's top layer there has colour math, and that layer's colour before the math. drawSprite adds (subtracts,
// halves) the sprite's colour to it in 5 bits, as ppu_handlePixel does with the sub pixel the sprite is. Example: the
// Manoria cathedral (loc 081, header $B4: TM BG3, TS BG1 BG2 OBJ, CGADSUB $24), whose sunbeams brighten the sprites under them.
uint8_t g_objSubOn, g_objSubSub, g_objSubHalf;
// ...and OBJ on NO screen that reaches the picture: TM without OBJ (bit 4) and no sub-screen OBJ the math can show (TS
// without OBJ, CGWSEL not adding the sub screen, or CGADSUB with no layer in the math): the sprites draw nothing. Kept
// per line (g_frame.windows.objOffRow), as TM / TS are channel 4's data and CGADSUB channel 6's; g_frame.windows.objOff = some line has
// it. disasm/notes/field_hdma_tables.md.
// (g_frame.windows.objOff / .objOffRow, frame.h)
uint8_t g_objSubMask[FIELD_WMAX * CAMH], g_objSubRgb[FIELD_WMAX * CAMH * 3];
// g_objSubMask is a level: a sprite pixel of priority p is the sub pixel there when p < the mask (the main pixel is
// a BG's that beats it and has the math) and p >= g_objSubTop (it wins the sub screen's own BG pixel). OBJ on the sub
// screen alone: 4 and 0, every sprite pixel. g_objSubDone marks the pixels a sprite was mixed into this frame, for
// the foreground's re-draw to leave them (g_objSubBoth: OBJ on both screens).
uint8_t g_objSubTop[FIELD_WMAX * CAMH], g_objSubDone[FIELD_WMAX * CAMH], g_objSubBoth;
int g_objSubMixed;                        // sprite pixels mixed that way this frame (OBJ on both screens)
// ...and a fight's sprites are the same OBJ layer under the same screens: g_bObjSubPrio is the OBJ priority of the
// battle sprite being drawn (its attribute's bits 4-5; -1: not one), and plot() makes its pixel the sub pixel of a
// main-screen BG pixel that beats it and has the math, as drawSprite does for the field's. disasm/notes/oam.md.
int g_bObjSubPrio = -1;
uint8_t* g_bObjPrioMask;                  // (below: the OBJ priority on top, per pixel of a fight's picture)
// The PPU's per-line OBJ limits in a fight (snes/ppu.c ppu_evaluateSprites): the first 32 entries in range are kept and
// their 8-pixel slivers fetched from the last kept entry back, at most 34. The pieces' backend (battle_pieces.c
// CtFramePiecesLimits) lists the entries the painter recorded (mode 1: the list's last is OAM's first),
// battleObjCellLimits works out the slivers each keeps, and the drawing walk (mode 2) plots those.
// disasm/notes/battle_enemy_cells.md, battle_oam_build.md sec. 6.
static struct { int16_t x, y; uint8_t size; } g_bCell[256];
static uint8_t g_bCellKeepTab[256][16];          // per listed entry and sprite row: the slivers drawn (bit per 8 px)
int g_bCellN, g_bCellSeq;
int g_bCellMode;                               // mode 0 = off, 1 = list, 2 = draw
const uint8_t* g_bCellKeep; static int g_bCellX, g_bCellY;
int battleObjCellBegin(int x, int y, int size) {
  if (g_bCellMode == 1) {
    if (g_bCellN < 256) { g_bCell[g_bCellN].x = (int16_t)x; g_bCell[g_bCellN].y = (int16_t)y; g_bCell[g_bCellN].size = (uint8_t)size; g_bCellN++; }
    return 0;
  }
  if (g_bCellMode == 2) {
    const int k = g_bCellSeq++;
    g_bCellKeep = (k < g_bCellN && g_bCell[k].x == x && g_bCell[k].y == y && g_bCell[k].size == size) ? g_bCellKeepTab[k] : NULL;
    g_bCellX = x; g_bCellY = y;
  }
  return 1;
}
void battleObjCellEnd(void) { g_bCellKeep = NULL; }
void battleObjCellLimits(void) {
  memset(g_bCellKeepTab, g_objNoLimits ? 0xFF : 0, sizeof g_bCellKeepTab);   // (the mod: every sliver kept)
  for (int p = 0; p < 224 && !g_objNoLimits; p++) {        // the picture's rows = the PPU's lines 1-224
    int found[CT_OBJ_LINE], nf = 0;
    for (int k = g_bCellN - 1; k >= 0; k--) {              // range: the first 32 in range, OAM index 0 up
      const int row = p - g_bCell[k].y, size = g_bCell[k].size, x = g_bCell[k].x;
      if (row < 0 || row >= size || x <= -size || x > 255) continue;
      if (nf == CT_OBJ_LINE) break;                                 // range over
      found[nf++] = k;
    }
    int tiles = 0;
    for (int q = nf - 1; q >= 0 && tiles <= CT_OBJ_SLIVERS; q--) {     // time: the slivers, last found first, at most 34
      const int k = found[q], row = p - g_bCell[k].y, size = g_bCell[k].size, x = g_bCell[k].x;
      for (int col = 0; col < size; col += 8)
        if (col + x > -8 && col + x < 256) { if (++tiles > CT_OBJ_SLIVERS) break; g_bCellKeepTab[k][row] |= (uint8_t)(1 << (col >> 3)); }
    }
  }
  { static int tr = -1; if (tr < 0) { const char* e = getenv("CT_BATTLE_OBJLINETRACE"); tr = (e && *e) ? 1 : 0; }
    if (tr) { printf("objline n=%d:", g_bCellN);           // the list in OAM order: x,y,size and * where a sliver is lost
      for (int k = g_bCellN - 1; k >= 0; k--) { int lost = 0;
        for (int r = 0; r < g_bCell[k].size; r++) { const int p = g_bCell[k].y + r;
          if (p < 0 || p >= 224) continue;
          for (int col = 0; col < g_bCell[k].size; col += 8)
            if (col + g_bCell[k].x > -8 && col + g_bCell[k].x < 256 && !((g_bCellKeepTab[k][r] >> (col >> 3)) & 1)) lost = 1; }
        printf(" %d,%d,%d%s", g_bCell[k].x, g_bCell[k].y, g_bCell[k].size, lost ? "*" : ""); }
      putchar(10); } }
}
void plot(uint8_t* fb, int x, int y, int r, int g, int b) {
  if (g_bCellKeep) { const int rr = y - g_bCellY, cc = x - g_bCellX;   // a sliver the line's limit dropped (above)
    if (rr >= 0 && rr < 16 && cc >= 0 && cc < 16 && !((g_bCellKeep[rr] >> (cc >> 3)) & 1)) return; }
  if (x >= 0 && x < g_fw && y >= 0 && y < CAMH) { size_t o = ((size_t)y * g_fw + x) * 3;
    int sub = 0;
    if (g_bObjSubPrio >= 0 && g_objSubOn) {                // a battle sprite's pixel (above)
      size_t i = (size_t)y * g_fw + x;
      g_objSubDone[i] = 0;
      if (g_bObjSubPrio < g_objSubMask[i] && g_bObjSubPrio >= g_objSubTop[i]) {
        const uint8_t* m = g_objSubRgb + i * 3; int c[3] = { r, g, b };
        for (int k = 0; k < 3; k++) {                       // ppu_handlePixel: main5 +/- sub5, halved, clamped
          int d = m[k] >> 3, sv = c[k] >> 3, r5 = g_objSubSub ? d - sv : d + sv;
          if (g_objSubHalf) r5 >>= 1;
          if (r5 < 0) r5 = 0; if (r5 > 31) r5 = 31;
          c[k] = (r5 << 3) | (r5 >> 2);
        }
        r = c[0]; g = c[1]; b = c[2]; sub = 1; g_objSubDone[i] = 1;
      }
    }
    fb[o] = r; fb[o + 1] = g; fb[o + 2] = b;
    // (the priority of the sprite on top here: every pixel it draws, whatever colour was under it -- a number's white
    //  over a PC's white is still the number's. Leg 43 f654-f664: six pixels of a rising number over Marle's cells, the
    //  number OBJ 3 and the cells OBJ 2 under a BG priority tile -- the tile took them back.)
    if (g_bObjPrioMask && g_bObjSubPrio >= 0 && g_fw == CAMW) g_bObjPrioMask[(size_t)y * CAMW + x] = (uint8_t)g_bObjSubPrio;
    if (g_bObjPalMask) g_bObjPalMask[(size_t)y * g_fw + x] = (uint8_t)((g_bObjPalCur < 0 || sub) ? 0xFF : g_bObjPalCur);   // (a BG pixel is on top of a mixed one)
    if (g_mot) { g_mot->own[(size_t)y * g_fw + x] = (uint8_t)g_motOwn; int n0 = g_mot->nspx; CtMotSpritePixel(g_mot, x, y, r, g, b, g_motOwn);
                 if (g_mot->nspx > n0) { g_mot->spx[n0].pal = (uint8_t)(g_bObjPalCur < 0 || sub ? 0xFF : g_bObjPalCur & 7);
                                         g_mot->spx[n0].prio = (uint8_t)(g_bObjSubPrio < 0 ? 0xFF : g_bObjSubPrio); } } }
}

// Window 1's edges as HDMA channel 5 hands them out: the channel's table in the set FD/C2C1 built this frame (`$0153`
// bit 0 clear = set A, $7F:1133; set = set B, $7F:13EB). DMAP 41, indirect: `<count> <addr16>` entries, a count above
// $80 one word (WH0, WH1) a line, else one word held, 00 the end. Screen row y takes the table's line y.
// disasm/notes/field_hdma_tables.md. g_fillBoxOn / g_fillBoxDy: the bottom lines drawn (a mod; fillBoxBegin below).
int g_fillBoxOn;
int g_fillBoxDy;

// Position-based sprite priority (C0/9B41 -> $6E/$6F -> $0C00/$0C01): the foot tile sets each sprite half's OAM
// priority. Top half = prop1&0x40 ($6E, zb bit7), bottom half = prop2&0x40 ($6F, zb bit6); a set flag = that half is
// OAM priority 3 (in front of the foreground), else priority 2.
void footPrio(const Coll* c, int wx, int wy, int* topF, int* botF) {
  // Foot tile = (worldX.hi, worldY.hi) = floor(footPixel/16) (C0/9AA1 AND $1E). wx/wy are (int)(word/16) (an
  // object's fx/fy, the lead's px/py), so the tile is plain wy/16, also for a mover resting on a tile's top edge.
  *topF = 0; *botF = 0;
  if (!c->shp) return;
  int tx = wx / 16, ty = wy / 16;
  if (tx < 0 || ty < 0 || tx >= c->cw || ty >= c->ch) return;
  int i = ty * c->cw + tx;
  *topF = (c->zb[i] & 0x80) ? 1 : 0;                       // prop1&0x40 ($6E -> $0C00, top half)
  *botF = (c->zb[i] & 0x40) ? 1 : 0;                       // prop2&0x40 ($6F -> $0C01, bottom half)
}

// The mode-3 open prelude C2/8096 (core/menu/menu_sfx.c menuPreludePosts) in its place in SPC time: the first store stands 263,564
// master cycles past the vblank and the open's frame is two of the SPC's -- menuPreludeSpc runs the lead before the posts and one
// more frame after. disasm/notes/field_load_cost.md.
void menuShellPrelude(uint8_t* m, const char* who) {
  if (!m) return;
  menuPreludeSpc(0);
  menuPreludePosts(m);
  menuPreludeSpc(1);
  if (getenv("CT_MENUSFX"))
    printf("menusfx-menu: %s prelude 5 -> 70/00, 18/FF, 19/FF, 82/01, 83/01 (C2/8096, unthrottled)\n", who);
}
