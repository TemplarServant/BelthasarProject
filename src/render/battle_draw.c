// battle_draw.c - the battle's picture: the HUD strip, the combatants (the stance, the pose engines, the enemies'
// sheets), the effects' sprites, the popups, the results box and the target hand, drawn over the picture the host's
// compositor made (field_canvas.h). The battle's logic is battle.c; the host (field.c) calls these through
// battle_draw.h on the frames a fight is on screen.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include "rom_tables.h"
#include "battle_ram.h"
#include "romview.h"
#include "ct_vm.h"
#include "battle.h"
#include "objslot.h"
#include "motion.h"
#include "tileanim.h"
#include "menu.h"
#include "move.h"
#include "field_cost.h"
#include "title_intro.h"
#include "seq_race.h"
// The PC pose engine, Crono and Marle (battle_anim_engine.md sec. B.3); the same builder as GATO.
#include "tables/animeng_e3_pc.h"     // sprite-assembly records: Crono $DC27B0, Marle $DC9AD8 (sparse)
#include "tables/animeng_sheet_pc.h"  // sheets: Crono $D272C0, Marle $D40000 (uncompressed in ROM)
#include "tables/animeng_e4_pc.h"     // pose selections: idle cycle, attack ladder, foot origins
#include "field_canvas.h"
int hostWideW(void);                // field_host.h: the columns of the picture shown (a mod's; else CAMW or 0)
int hostPicH(void);                 // field_worldloop.h: the lines of the picture shown (CAMH, or a taller one's)
#include "battle_draw.h"
#include "battle_pieces_cmp.h"   // (the pieces check: the classes and the VRAM image it reads)
#include "fight_list.h"
#include "rom_verify.h"

// ---- Battle HUD strip ----
// Drawn over the composed field at renderY CT_BHUD_Y0..+CT_BHUD_H from the strip's VRAM image (battle.c
// CtBattleStripVram): the tilemap at word $7800 as the NMI last uploaded it. BG1 is the opaque window chrome, BG3 the
// text on top. disasm/notes/battle_hud_render.md, battle_hud_upload_pipeline.md.
static int g_bhudStripDy;         // the strip's Y origin (0 = the bottom layout, -152 = top), set by battleHudRenderStrip
char g_bhudShotBand[32];   // the iris band measured on the live compose (CT_BATTLESHOT_FIELD)
// ASCII -> CT textcode: the inverse of battle.c's ctChar() (battle_boot.md Section 4):
// 'A'-'Z'=0xA0-0xB9, 'a'-'z'=0xBA-0xD3, '0'-'9'=0xD4-0xDD, space=0xFF (else: unmapped -> space; ctChar's
// own ASCII decode -- which CtBattleEnemyName uses -- only ever emits letters/digits/space/'?').
static int battleHudCtEncode(char c) {
  if (c >= 'A' && c <= 'Z') return 0xA0 + (c - 'A');
  if (c >= 'a' && c <= 'z') return 0xBA + (c - 'a');
  if (c >= '0' && c <= '9') return 0xD4 + (c - '0');
  if (c == ':') return 0xE3;   // the submenu-panel separators (oracle strip tilemap, battle_ai_interp.md sec. 15:
  if (c == '-') return 0xEB;   //   the item ": count" colon + the tech MP-column "cur - cost" dash)
  return 0xFF;
}
// Seed char-id's battle-HUD name record $7E2C23 (6 bytes: <=5 CT glyph codes + $00) from an ASCII name, as the naming
// screen writes the records the new-game script fills (battle_hud_names_blink.md sec. C1). Letters and digits map
// exactly; any other glyph encodes to 0xFF (the HUD's space; a mid-name 0xFF is drawn, not a terminator).
// Not derived: the CT codes of non-letter symbols.
void battleHudSeedName7E(uint8_t* s7, int id, const char* nm) {
  if (!s7 || id < 0 || id >= 8 || !nm) return;
  int i = 0;
  for (; i < 5 && nm[i]; i++) s7[0x2C23 + id * 6 + i] = (uint8_t)battleHudCtEncode(nm[i]);
  if (i < 6) s7[0x2C23 + id * 6 + i] = 0x00;   // terminator (record width 6 = <=5 codes + $00)
}
// ---- Strip's visible band (disasm/notes/battle_hud_band_anim.md) ----
// The band is read from the table HDMA channel 0 reads, $7E:C867: the entry that points at the strip's block $BE9B
// and lies inside the strip's own rows (the message window's second $BE9B entry sits on the opposite side). The
// entry's first line is the fb row `acc`. Returns 0 when no entry points at $BE9B.
static int ctBattleHudBand(const uint8_t* mem, int* top, int* lines) {
  int acc = 0;
  int y0 = CT_BHUD_Y0 + (battleWindowsBottom(mem) ? 0 : (CT_BHUD_Y0_TOP - CT_BHUD_Y0));
  for (int a = 0xC867; a + 2 < 0xC867 + 0x1E; a += 3) {           // the 0x1E bytes CE/EE6E's MVN copies
    int c = mem[a];
    if (!c) break;                                                  // the table's end
    int n = (c & 0x80) ? ((c & 0x7F) ? (c & 0x7F) : 0x80) : c;      // bit 7 = repeat mode; the count is bits 0..6
    if ((mem[a + 1] | (mem[a + 2] << 8)) == 0xBE9B && acc < y0 + CT_BHUD_H && acc + n > y0) {
      *top = acc; *lines = n; return 1;
    }
    acc += n;
  }
  return 0;
}
static void battleHudRenderStrip(uint8_t* fb, const uint8_t* mem, const uint8_t* vram) {
  if (!mem || !vram || !menuFont) return;
  // ---- Strip origin (disasm/notes/battle_hud_strip_position.md) ----
  // CF/FB86 `LDA $2989 / AND #02 / LSR A / STA $EC`, latched into $CA22 (D1/F1DF): 1 -> renderY 160..207, 0 -> 8..55.
  // Y flips it (CD/092F); the strip is only translated.
  int bottom = battleWindowsBottom(mem);
  g_bhudStripDy = bottom ? 0 : (CT_BHUD_Y0_TOP - CT_BHUD_Y0);
  // 1. BG1, the frame rows 16..21 of the tilemap at $7800 as the NMI last uploaded them (CF/E384 `$99E2`; the boot's
  //    CC/E1B0). The tiles are the field window's (F0..FF and 3FC..3FF of the $1000 char base, palette 0), coloured
  //    from the live page $2200, then channel 5's colour math ($C948). disasm/notes/battle_hud_render.md.
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  const uint8_t* winTiles = CtRomPtr(rom, romLen, ROM_WINDOW_TILES + (long)(mem[BR_CONFIG_CURSOR_MEMORY] & 7) * 0x280, 0x280);   // C0/6E5C's source
  uint8_t mathOp[CT_BHUD_H], mathFix[CT_BHUD_H][3];
  {
    int sy0 = CT_BHUD_Y0 + g_bhudStripDy, acc = 0, ind = 0, n = 0, rep = 0, a = 0xC948;
    uint8_t op = 0, fix[3] = { 0, 0, 0 };
    for (int line = 0; line < sy0 + CT_BHUD_H; line++) {
      if (line == acc + n) {                                        // the next entry (or the table's end: registers hold)
        int c = mem[a];
        if (!c || a >= 0xC948 + 0x1E) { n = 0x7FFF; ind = -1; }
        else { acc = line; n = (c & 0x7F) ? (c & 0x7F) : 0x80; rep = c & 0x80; ind = mem[a + 1] | (mem[a + 2] << 8); a += 3; }
      }
      if (ind >= 0 && (rep || line == acc)) {
        int r = (ind + 4 * (rep ? line - acc : 0)) & 0xFFFF;
        uint8_t cd = mem[(r + 2) & 0xFFFF];
        op = mem[(r + 1) & 0xFFFF];
        if (cd & 0x20) fix[0] = cd & 0x1F;
        if (cd & 0x40) fix[1] = cd & 0x1F;
        if (cd & 0x80) fix[2] = cd & 0x1F;
      }
      if (line >= sy0) { mathOp[line - sy0] = op; memcpy(mathFix[line - sy0], fix, 3); }
    }
  }
  for (int ry = 0; ry < CT_BHUD_H; ry++) {
    int y = CT_BHUD_Y0 + g_bhudStripDy + ry;
    for (int col = 0; col < 32; col++) {
      int a = CT_BSTRIP_FRAME_OFS + (ry >> 3) * 0x40 + col * 2;
      uint16_t w = (uint16_t)(vram[a] | (vram[a + 1] << 8));
      int t = w & 0x3FF, k = (t >= 0xF0 && t <= 0xFF) ? t - 0xF0 : (t >= 0x3FC) ? 16 + (t - 0x3FC) : -1;
      int ty = (w & 0x8000) ? 7 - (ry & 7) : (ry & 7);
      for (int x = col * 8; x < col * 8 + 8; x++) {
        if (k < 0 || !winTiles) { plot(fb, x, y, 0, 0, 0); continue; }
        int tx = (w & 0x4000) ? 7 - (x & 7) : (x & 7), b = 7 - tx;
        const uint8_t* g = winTiles + k * 32 + ty * 2;
        int p = ((g[0] >> b) & 1) | (((g[1] >> b) & 1) << 1) | (((g[16] >> b) & 1) << 2) | (((g[17] >> b) & 1) << 3);
        int ci = p ? ((w >> 10) & 7) * 16 + p : 0;
        int cw = mem[BR_CGRAM_LIVE + ci * 2] | (mem[BR_CGRAM_LIVE + 1 + ci * 2] << 8);
        uint8_t op = mathOp[ry], rgb[3];
        for (int c = 0; c < 3; c++) {
          int c5 = (cw >> (5 * c)) & 0x1F;
          if (op & (p ? 0x01 : 0x20)) {
            c5 = (op & 0x80) ? c5 - mathFix[ry][c] : c5 + mathFix[ry][c];
            if (op & 0x40) c5 >>= 1;
            c5 = c5 < 0 ? 0 : c5 > 31 ? 31 : c5;
          }
          rgb[c] = (uint8_t)((c5 << 3) | (c5 >> 2));
        }
        plot(fb, x, y, rgb[0], rgb[1], rgb[2]);
      }
    }
  }
  // 2. BG3, the text rows of the same tilemap (CF/E338's upload). Per strip line the HDMA's BG3 scroll record, 4 bytes
  //    from $BEAB (top strip) or $BF6B (bottom), picks the line; only words with the priority bit (13) show, the others
  //    lie under BG1's opaque window ($2105 bit 3). disasm/notes/battle_hud_render.md.
  int tbl = bottom ? 0xBF6B : 0xBEAB;
  for (int ry = 0; ry < CT_BHUD_H; ry++) {
    int y = CT_BHUD_Y0 + g_bhudStripDy + ry;
    if (y < 0 || y >= CAMH) continue;
    int rec = tbl + ry * 4;
    int hofs = (mem[rec] | (mem[rec + 1] << 8)) & 0x3FF, vofs = (mem[rec + 2] | (mem[rec + 3] << 8)) & 0x3FF;
    int line = (y + 1 + vofs) & 0xFF, row = line >> 3, fine = line & 7;
    if (row * 0x40 + 0x40 > CT_BSTRIP_TEXT_SIZE) continue;               // (the image holds rows 0..8)
    for (int x = 0; x < CAMW; x++) {
      int bx = (x + hofs) & 0xFF, a = row * 0x40 + (bx >> 3) * 2;
      uint16_t w = (uint16_t)(vram[a] | (vram[a + 1] << 8));
      int tile = w & 0x3FF;
      if (!(w & 0x2000) || tile < 0x100 || tile >= 0x200) continue;
      const uint8_t* g = menuFont + (tile - 0x100) * 16;
      int fy = (w & 0x8000) ? 7 - fine : fine, px = bx & 7, bit = (w & 0x4000) ? px : 7 - px;
      int v = ((g[fy * 2] >> bit) & 1) | (((g[fy * 2 + 1] >> bit) & 1) << 1);
      if (!v) continue;
      // The colour: BG3's 2bpp palette the word names (2 = 29xx white, 3 = 2Dxx grey), CGRAM (pal * 4 + v) of the live
      // page $2200 the battle NMI uploads, then channel 5's colour math where the record's CGADSUB enables BG3 (bit 2)
      // -- the same read as the message window's text below (battleMsgWindowDraw).
      int ci = ((w >> 10) & 7) * 4 + v, cw = mem[BR_CGRAM_LIVE + ci * 2] | (mem[BR_CGRAM_LIVE + 1 + ci * 2] << 8);
      uint8_t op = mathOp[ry], rgb[3];
      for (int c = 0; c < 3; c++) {
        int c5 = (cw >> (5 * c)) & 0x1F;
        if (op & 0x04) {
          c5 = (op & 0x80) ? c5 - mathFix[ry][c] : c5 + mathFix[ry][c];
          if (op & 0x40) c5 >>= 1;
          c5 = c5 < 0 ? 0 : c5 > 31 ? 31 : c5;
        }
        rgb[c] = (uint8_t)((c5 << 3) | (c5 >> 2));
      }
      plot(fb, x, y, rgb[0], rgb[1], rgb[2]);
    }
  }
}
// The strip drawn through the iris band: the rows the band does not cover are restored (battle_hud_band_anim.md).
// `vram` is the strip's VRAM image (CtBattleStripVram of the live host); NULL for a WRAM-only fixture, whose image is
// what the NMI would upload from it (CtBattleStripVramSeed).
void CtBattleHudRender(uint8_t* fb, const uint8_t* mem, const uint8_t* vram) {
  if (!mem) return;
  static uint8_t seed[CT_BSTRIP_VRAM_SIZE];
  if (!vram) { CtBattleStripVramSeed(mem, seed); vram = seed; }
  int top = 0, n = 0;
  if (!ctBattleHudBand(mem, &top, &n) || n <= 0) return;  // no strip entry installed: the strip is not on screen
  int y0 = CT_BHUD_Y0 + (battleWindowsBottom(mem) ? 0 : (CT_BHUD_Y0_TOP - CT_BHUD_Y0));   // same origin as the strip
  int r0 = top - y0, r1 = r0 + n - 1;                      // the band, in strip rows (the centred iris: [23-s, 24+s])
  for (int r = r0 < 0 ? 0 : r0; r <= r1 && r < CT_BHUD_H; r++)   // (the rows it draws, for the widescreen's assembly)
    if (y0 + r + g_fillBoxDy >= 0 && y0 + r + g_fillBoxDy < CAMH) g_bBoxRow[y0 + r + g_fillBoxDy] = 1;
  if (r0 <= 0 && r1 >= CT_BHUD_H - 1) { battleHudRenderStrip(fb, mem, vram); return; }   // whole strip
  static uint8_t keep[CT_BHUD_H][256 * 3];
  for (int r = 0; r < CT_BHUD_H; r++)
    memcpy(keep[r], fb + ((size_t)(y0 + r) * CAMW) * 3, 256 * 3);
  battleHudRenderStrip(fb, mem, vram);
  for (int r = 0; r < CT_BHUD_H; r++)
    if (r < r0 || r > r1)
      memcpy(fb + ((size_t)(y0 + r) * CAMW) * 3, keep[r], 256 * 3);
}

// ---- Battle entry stance (disasm/notes/battle_stance.md part 2) ----
// The battle builds its own OAM $7E0700 of combatant sprites (the boot clears the field object arrays, C1:CE04),
// drawn here over the field BG and under the HUD strip. A dead combatant is not drawn ($AF02[slot] == 0xFF, writer
// C1:B2C3; dead flag block+0x1D bit 7, C1/ED04).
// CT_BATTLE_COMBAT_LIVE_F: the frames after the module boot at which the HUD and stance have settled.
#define CT_BATTLE_COMBAT_LIVE_F 82

// The enemy idle animation is clocked in battle.c: the $A4 group scheduler (three advances every five frames) and the
// idle-tick cursor walk battleIdleWalk (C1/333D-34A6: one group per dispatch, the dwell timer $9694 decremented per
// visit, cursor $969C, the published pose $9907). The render reads the published pose (h->idlePub / the seed's $9907).
// Measurements: battle_facing_engine.md (ADDENDUM-DWELL-RATE).
#define CT_BATTLE_IDLE_DWELL_F 10   /* no reader: the mean of the group scheduler's 13/7 visit gaps */

// ---- Battle sprite z-order (disasm/notes/battle_sprite_zorder.md) ----
// CF/E83F-E8B2 sorts the present render objects by screen Y every frame ($1D23+cmb; an $A5C1/$A5CD combatant gets a
// second entry keyed FE, always frontmost); the compose CF/E8B4 walks the list front-first, lower OAM index in front.
static int g_bDrawOnly = -1;      // -1 = draw everyone; else only this combatant (the sorted walk's filter)
// Per screen pixel of a CAMW x CAMH frame: the OBJ PRIORITY (0-3) of the combatant whose cells won it in
// battleCombatantsRender, 0xFF where none drew. NULL = not recorded (the headless vehicles). See the battle compose.
/* g_bObjPrioMask: declared with plot(), which stamps it */
#define BATTLE_ZSKIP(cmb) (g_bDrawOnly >= 0 && (cmb) != (g_bDrawOnly))
// The painter records, a backend draws (frame.h CtFramePieces; battle_pieces.c; battle_oam_build.md sec. 6): every
// blitter below opens one piece per OAM entry (bpBegin) with the sixteen colours it chose, puts its colour indexes in it
// where it used to plot (bpPix, screen coordinates), and the priority pass's picture compares become SNAP / STAMP
// marks. The piece takes the OBJ priority, palette and owner set around the blitter, as plot() read them.
static CtFramePiece* g_bRecCur;                     // the piece being recorded (NULL: none)
// (the pieces check's bookkeeping, battle_pieces_cmp.h: what drew each piece -- the game reads none of it)
static int g_bPieceCls;
static uint8_t g_bPieceClsOf[CT_FRAME_PIECES_MAX];
const uint8_t* CtBattlePieceClasses(void) { return g_bPieceClsOf; }
// ...and whose piece it is, in the words of the list the builder records (fight_list.h): the walk's combatant, which of its
// runs of the class (an effect object's matrix row, an afterimage's copy), and the place in the run -- the ROM loop's own
// count, so a cell the painter leaves out keeps its number.
static int g_bRunSlot, g_bRunAt;                    // (the next piece's; bpEnd puts the place back to 0)
static CtFightKey g_bPieceKeyOf[CT_FRAME_PIECES_MAX];
const CtFightKey* CtBattlePieceKeys(void) { return g_bPieceKeyOf; }
#define BPCLS_CALL(c, call) do { const int k_ = g_bPieceCls; g_bPieceCls = (c); call; g_bPieceCls = k_; } while (0)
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
static void bpFigure(CtFramePieces* fp, int sheet, int frame, int unit) {
  if (!fp || fp->n < 1) return;
  CtFramePiece* p = &fp->e[fp->n - 1];
  p->sheet = (int16_t)sheet; p->frame = (uint8_t)frame; p->unit = (uint8_t)unit;
}
// An entry's Y is one byte (`$0701,X`) and the PPU's lines wrap at 256: a piece whose sum passes the top of the picture
// (the bracket's C1/112E, the hand's C1/19D4, the shadow's CF/EAA5, a number's C1/5C16) stands at Y = F1-FF and shows its
// last rows on the first lines. The piece is placed there once, whatever the blitter's sum: its pixels move with it.
// In a picture taller than the 224 lines (a mod) a sum below 0 stays above it and one from 0 up below it, where the fighter is.
static int g_bRecDy;                                // (the blitter's y - the piece's)
// ...and where the figure really is, which the entry's bytes do not say: the compose's sums before the cut (CF/EB4F-EB7F,
// CF/EF42-EF8A). A cell over the picture's top (Y under FFF0) stands on a line of its low byte with X bit 8 set, out of the
// screen's columns; the widescreen's sides show those, so they place a piece by the sums (field_bcompose.c battleSideSprites).
static struct { int on; int16_t x, y; } g_bAt;      // the next piece's, from a blitter that cuts them itself
static void bpBegin(CtFramePieces* fp, int x, int y, int size, int order, int hf, int vf, const uint16_t* palw) {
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
  p->prio = (int8_t)g_bObjSubPrio; p->pal = (int8_t)g_bObjPalCur; p->owner = g_motOwn;
  for (int v = 0; v < 16; v++) {                      // BGR555 -> RGB888, as the blitters handed plot() their colours
    const uint16_t w = palw[v];
    p->rgb[v][0] = (uint8_t)(((w & 31) << 3) | ((w & 31) >> 2));
    p->rgb[v][1] = (uint8_t)((((w >> 5) & 31) << 3) | (((w >> 5) & 31) >> 2));
    p->rgb[v][2] = (uint8_t)((((w >> 10) & 31) << 3) | (((w >> 10) & 31) >> 2));
  }
}
static void bpPix(int x, int y, int v) {             // colour index v (not 0) at screen (x, y)
  CtFramePiece* p = g_bRecCur;
  if (!p) return;
  const int rx = x - p->x, ry = y - g_bRecDy - p->y;
  if (rx >= 0 && rx < p->size && ry >= 0 && ry < p->size) p->px[ry][rx] = (uint8_t)v;
}
static void bpEnd(void) { g_bRecCur = NULL; g_bRunAt = 0; }
static void bpMark(CtFramePieces* fp, int kind, int prio) {
  CtFramePiece* p = bpNew(fp, kind);
  if (p) p->prio = (int8_t)prio;
}
// Until the fight's first compose is on the screen (CF:EB60's first store of the mirror `$0700`) the OAM is the
// field's last upload, in the order C0/B2A5 walked the draw list as C0/0918 saved it to $7F:2000. g_bFieldOam = the
// live page ($7E, with the save at +$12000) while the picture's sprites are the field's, else NULL.
// battle_sprite_zorder.md, Host drawing notes.
const uint8_t* g_bFieldOam;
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
static const uint16_t* battleFlashPalFor(const CtBattleHost* h, int idx) {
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
static void battleEnemyPalTail(const CtBattleHost* h, int cmb, uint16_t* pal) {
  if (!h || cmb < 0 || cmb >= 11) return;
  const uint8_t* row = (const uint8_t*)h->fxCgram + (8 + ((BT_OBJPAL(h, cmb) >> 1) & 7)) * 32;
  for (int c = 13; c < 16; c++) pal[c] = (uint16_t)(row[c * 2] | (row[c * 2 + 1] << 8));
}
static const uint16_t* battleFleeObjPal(const CtBattleHost* h, int cmb, const uint16_t* src, uint16_t* tmp) {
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
uint8_t g_bMosArenaSize[CAMH]; int16_t g_bMosArenaSrc[CAMH]; uint8_t g_bMosWideLast[CT_MOT_W * 3];
// The same for an arena drawn on the HUD band's rows (the mods: the widescreen's columns beside the HUD, the rows a
// lowered box leaves): the band reads its own shadow (no mosaic), so such a row goes on with the block grid of the
// arena row nearest it, towards the screen's middle first -- the rule of its scroll and its colour math.
void battleMosaicArenaRows(const uint8_t* band) {
  memcpy(g_bMosArenaSize, g_bMosSize, sizeof g_bMosArenaSize); memcpy(g_bMosArenaSrc, g_bMosSrc, sizeof g_bMosArenaSrc);
  for (int y = 0; y < CAMH; y++) {
    if (!band[y]) continue;
    int best = -1;
    for (int d = 1, dir = y < CAMH / 2 ? 1 : -1; d < CAMH && best < 0; d++) {
      const int a = y + dir * d, b = y - dir * d;
      if (a >= 0 && a < CAMH && !band[a]) best = a;
      else if (b >= 0 && b < CAMH && !band[b]) best = b;
    }
    if (best < 0 || g_bMosSize[best] <= 1) continue;
    const int sz = g_bMosSize[best], v = y - g_bMosSrc[best];
    g_bMosArenaSize[y] = (uint8_t)sz; g_bMosArenaSrc[y] = (int16_t)(y - ((v % sz) + sz) % sz);
  }
}
// The fight's sprites and strip as the NMI uploaded them, a frame after they were computed: the compose's OAM mirror
// (battle.c CtBattleOamShown) and the strip's posted image (CF/E334-E3C0: g_bStripShown). The registers HDMA feeds
// from the line-64 shadows are read in the frame itself. disasm/notes/battle_picture_lags.md.
CtBattleHost g_bOamHost; uint8_t g_bStripShown[sizeof ((CtBattleHost*)0)->stripVram]; int g_bStripOn;
// ...and on the `n` lines a held picture (a mod: fieldBattleCompose's bRaise) shows above the SNES's line 0: the same grid.
void battleMosaicTop(uint8_t* top, int n, int W, int vx) {
  const int sz = g_bMosArenaSize[0];
  for (int r = n - 1; r >= 0 && sz > 1; r--) {                     // (upwards: a block's first line is read before it is written)
    const int v = r - n - g_bMosArenaSrc[0], s = r - ((v % sz) + sz) % sz;
    const uint8_t* q = top + (size_t)(s < 0 ? 0 : s) * W * 3;
    for (int x = 0; x < W; x++) {
      const int o = x - (((x - vx) % sz) + sz) % sz;
      memmove(top + ((size_t)r * W + x) * 3, q + (size_t)(o < 0 ? 0 : o) * 3, 3);
    }
  }
}
void battleMosaicApply(uint8_t* fb, int W, int vx, const uint8_t* above, uint8_t* pre, const uint8_t* size, const int16_t* src) {
  memcpy(pre, fb, (size_t)W * CAMH * 3);
  for (int y = 0; y < CAMH; y++) {
    int sz = size[y];
    if (sz <= 1) continue;
    const uint8_t* srow = src[y] >= 0 ? pre + (size_t)src[y] * W * 3 : above ? above : pre;
    for (int x = 0; x < W; x++) {
      int v = x - vx, o = v - ((v % sz) + sz) % sz + vx;           // ppu.c:424 `lx -= lx % mosaicSize`
      if (o < 0) o = 0;
      memcpy(fb + ((size_t)y * W + x) * 3, srow + (size_t)o * 3, 3);
    }
  }
}

// ---- Computed formation anchor (battle_stance.md ADDENDUM 8, A8.1/A8.3) ----
// footScreen = (16*relX + fineX, 16*relY + fineY) from the staged record $29BF + 12*slot (+0 relX, +1 relY, +2 fineX,
// +3 fineY, +6 == 0 valid); anchor = footScreen + extent[sprite]. Returns the delta from the `baked` anchor (0 when
// the record reproduces the bake or is invalid).
static void battleEnemyAnchorDelta(const uint8_t* mem, int slot, int extX, int extY,
                                   int bakedX, int bakedY, int* dx, int* dy) {
  const uint8_t* r = mem + 0x29BF + slot * 12;
  if (r[6] != 0) { *dx = 0; *dy = 0; return; }        // +6 != 0 -> record invalid -> no shift (baked fallback)
  *dx = (16 * r[0] + r[2] + extX) - bakedX;
  *dy = (16 * r[1] + r[3] + extY) - bakedY;
}
// Absolute computed anchor (min-corner) of enemy `slot` from its staged record + id-keyed extent (used to home
// Marle's impact ring on the target). Returns 0 (no anchor) for an invalid slot.
static int battleEnemyComputedAnchor(const uint8_t* mem, int slot, int* ax, int* ay) {
  if (slot < 0 || slot >= 8) return 0;
  const uint8_t* r = mem + 0x29BF + slot * 12;
  if (r[6] != 0) return 0;
  int gato = (r[5] == 0x92);
  *ax = 16 * r[0] + r[2] + (gato ? CT_EXT_GATO_X : CT_EXT_HETAKE_X);
  *ay = 16 * r[1] + r[3] + (gato ? CT_EXT_GATO_Y : CT_EXT_HETAKE_Y);
  return 1;
}
// Live-position delta (battle_enemy_move_target.md sec. A/D.1): when an enemy walks, its live foot $1D0C+cmb /
// $1D23+cmb drifts from the staged foot (16*rel+fine), and the render shifts the whole cluster by the difference (0 at
// rest). The compose (CF/EAF2) places the cells at the live foot: a live host keeps it in mvLiveX/Y, the
// CT_BATTLE_RENDERWRAM host (mvInited = 0) reads the seed's own bytes. 0 for an invalid staged record.
static void battleEnemyLiveDelta(const uint8_t* mem, const CtBattleHost* h, int slot, int* dx, int* dy) {
  *dx = 0; *dy = 0;
  if (!h || !mem || slot < 0 || slot >= 8) return;
  const uint8_t* r = mem + 0x29BF + slot * 12;
  if (r[6] != 0) return;                                // invalid staged record -> no shift
  int cmb = slot + 3;
  int lx = h->mvInited ? BT_LIVEX(h, cmb) : mem[BR_FOOT_X + cmb];
  int ly = h->mvInited ? BT_LIVEY(h, cmb) : mem[BR_FOOT_Y + cmb];
  *dx = lx - (16 * r[0] + r[2]);                        // live foot - staged foot (0 while idle at home)
  *dy = ly - (16 * r[1] + r[3]);
}
// $A4AF,X: CF/EAF8 adds it to $1D23 for the combatant's CELLS (and only for them -- the status icon (CF/EE42) and
// the ground shadow (CF/EAA0) read $1D23 bare). Non-zero only while a mode-1 slide hops (battle.c battleAscHopTick).
// $A4A4, the X draw offset (CF/EAE3), signed: the orbit / shake / ellipse ops move the cells, never the shadow.
static int battleHopX(const CtBattleHost* h, int cmb) {
  return (h && h->mvInited && cmb >= 0 && cmb < 11) ? (int)(int8_t)h->mem[BR_DRAW_OFFSET_X + cmb] : 0;
}
static int battleHopY(const CtBattleHost* h, int cmb) {
  return (h && h->mvInited && cmb >= 0 && cmb < 11) ? h->ascHopY[cmb] : 0;
}
// battle_entry_camera.md D.2: the same computed-anchor law applies to the PCs. `$29B0+5*seat` carries each PC's own
// tile (ct_vm.c op 0xD9, D.3: the WRAM position-mirror sync and the per-frame arrival check). The extent is the GATO
// sword-stance assembly's min-corner offset from the foot (dossier B.2), the one stance the engine ships.
// Not ported: a non-GATO PC pose (the stance bake).
#define CT_EXT_CRONO_X (-25)
#define CT_EXT_CRONO_Y (-36)
#define CT_EXT_MARLE_X (-12)
#define CT_EXT_MARLE_Y (-48)
// Returns the render delta = computed anchor - baked reference anchor for PC `seat` (0 = Crono, 1 = Marle), as
// battleEnemyAnchorDelta does.
static void battlePcAnchorDelta(const uint8_t* mem, int seat, int extX, int extY,
                                int bakedX, int bakedY, int* dx, int* dy) {
  const uint8_t* r = mem + 0x29B0 + seat * 5;         // +0 relX +1 relY +2 fineX +3 fineY +4 prio (no validity
  *dx = (16 * r[0] + r[2] + extX) - bakedX;           // byte -- a PC seat is always staged when it's rendered)
  *dy = (16 * r[1] + r[3] + extY) - bakedY;
}

static void ctAnimengPcBlit(CtFramePieces* fp, int charId, int idx, int footX, int footY, const uint16_t* palw);  // sec. B.3 (charId-keyed)
static void ctAnimengPcBlitOn(CtFramePieces* fp, int charId, int idx, int lay, int footX, int footY, const uint16_t* palw);   // (...its tiles, another record's offsets)

static void battleBlitCell(CtFramePieces* fp, const uint8_t (*tiles)[32], int ntile, int tile,
                           int bx, int by, const uint16_t* palw, int hf, int vf);   // fwd (defined below)

// ---- Status icon OBJ (battle_status_render.md sections 3/6) ----
// Drawn from the ROM's record table at the combatant's live foot + the record's (dx,dy): $A48E armed, $A4D0 the
// group, $A4DB the cursor the OAM builder advances every $A4C5 frames (battle.c battleIconBuildFrame).
// Not verified against an oracle frame (no pinned fight reaches a slept combatant).
static void battleStatusIconRender(CtFramePieces* fp, const uint8_t* mem, const CtBattleHost* h,
                                   int cmb, int footX, int footY) {
  if (!fp || !mem || cmb < 0 || cmb > 10) return;
  if (mem[BR_ACTION_ACTIVE] || mem[BR_OUTCOME_STAGED]) return;           // CF/EDC0's gate: suppressed while an action runs
  int dx = 0, dy = 0, tile = 0, pal = 0;
  if (!CtBattleStatusIconLive(mem, cmb, &dx, &dy, &tile, &pal)) return;
  // ONE 16x16 OAM entry (CF/EE2C): the names n, n+1, n+16, n+17, at the blitter's 0, 1, 0x10, 0x11. (It was four
  // calls of the blitter, which draws a 16x16 block a call: the second one put the name n+16 again 16 px to the right
  // of the icon -- 19 px of the ring's lower left beside every ringed PC. MEASURED on the rule's cartridge, playthrough
  // leg 119, f6600: OAM 12 and 21 are the two icons, one large entry each, name 1A8, and nothing is beside them.)
  static uint8_t cell[0x12][32];
  for (int q = 0; q < 4; q++) {
    const uint8_t* src = CtBattleStatusIconTile(tile + (q & 1) + (q >> 1) * 16);
    if (!src) return;
    memcpy(cell[(q & 1) + (q >> 1) * 0x10], src, 32);
  }
  // The colours are the record's OBJ palette row of the CGRAM the battle's NMI uploaded (CF/E3C0; h->fxCgram), as
  // the bracket and the seats read theirs -- not a captured palette. A seed render (no live host) reads
  // the page $7E:2300 the upload ships.
  uint16_t palw[16];
  { const uint8_t* src = h ? h->fxCgram + (128 + (pal & 7) * 16) * 2 : mem + 0x2300 + (pal & 7) * 32;
    for (int k = 0; k < 16; k++) palw[k] = (uint16_t)(src[k * 2] | (src[k * 2 + 1] << 8)); }
  int keepPal = g_bObjPalCur; g_bObjPalCur = pal & 7;        // the record's own palette (the sprites' colour math)
  battleBlitCell(fp, cell, 0x12, 0, footX + dx, footY + dy, palw, 0, 0);   // the 16x16 entry, top-left origin
  g_bObjPalCur = keepPal;
}

// Song flinch (battle_gato_polish.md item 3): the gate only (rel 42-236, selector $9877 == 0x10, an enemy action).
// The live pose engine draws the flinch (CD/61F0[0x10] = CD/9EDA arms the victim's window); this returns -1 (the
// idle stance).
static int battleSongFlinchPose(const uint8_t* mem, const CtBattleHost* h, int who) {
  if (!mem || !h || !h->actActive || h->actAttacker < 3) return -1;   // an enemy action must be live
  if (mem[BR_ANIM_SELECTOR] != 0x10) return -1;                                 // the SONG tech selector only (C1/469A)
  int rel = h->frames - h->actStart;
  if (rel < 42 || rel > 236) return -1;                              // outside the effect window (co-timed with the spotlight)
  (void)who;
  return -1;
}
// Per-charId idle stance E3 assembly index, selected by the staged facing (battle_facing_engine.md sec. 3): the ROM
// idle window (ptrA[cid] + facing*stride + 0x0C), slot win[0] for Crono and win[1] for the others. ROM absent -> the
// baked instances; -1 = an un-baked PC (Robo/Ayla/Magus, in ROM-free runs only).
int pcStanceIdx(int charId, int facing) {
  uint8_t win[4];
  if (CtBattlePcIdleWin(charId, facing & 3, win, NULL))
    return win[(charId & 7) == 0 ? 0 : 1];
  switch (charId & 7) {                        // ROM-free fallback: the pinned-facing bakes
    case 0:  return CT_ANIMENG_CRONO_STANCE;   // 0xC6 (f0 win[0])
    case 1:  return CT_ANIMENG_MARLE_STANCE;   // 0xDA (f2 win[1])
    case 2:  return CT_ANIMENG_LUCCA_STANCE;   // 0x31 (f0 win[1]; sec. 1.4)
    case 4:  return CT_ANIMENG_FROG_STANCE;    // 0x3B (f3 win[1]; sec. 1.4)
    default: return -1;
  }
}
static int g_bTrailMode;   // (the afterimage's own pass: battleEnemyTrail's note)
static void battleStanceRender(CtFramePieces* fp, const uint8_t* mem, const CtBattleHost* h) {
  if (!mem) return;
  int gatoDead  = (mem[BR_ENEMY_ALIVE_ID + 3] == 0xFF);              // enemy slot3 alive-list (FF = removed on death)
  int combatLive = h && CtBattleRenderClock(h) >= CT_BATTLE_COMBAT_LIVE_F;
  int flashPal = h ? h->fxFlashPal : -1;   // the flashing combatant's own stance palette number (-1 = none)
  // The PC stances come from the pose engine (battle_anim_engine.md sec. B.3; battle_3pc_lucca_frog.md sec. 2/4), for
  // each present seat < 3, dispatched on charId: pal = 5 + seat (an OBJ palette slot whose live CGRAM row holds the
  // seat's own colours), foot = 16*rel + fine from $29B0+5*seat, the stance index per charId.
  // Not ported: Lucca's and Frog's attack, death and entrance poses (they fall through to this idle).
  for (int seat = 0; seat < 3; seat++) {
    if (BATTLE_ZSKIP(seat)) continue;                      // Z-sorted walk (a PC seat is its combatant)
    if (mem[BR_PARTY_CHAR_ID + seat] & 0x80) continue;               // absent seat (bit7 = empty party slot)
    int charId = mem[BR_PARTY_CHAR_ID + seat] & 7;
    int pal = 5 + seat;                                    // OBJ palette slot (flash/suppress gates key on it)
    // The pose-window ladder owns the seat whenever it has published (the victory celebration, or the one-shot fallen
    // pose): the ROM's machine, one per-charId window read out of E4:ptrA/ptrB.
    int ladderPose = CtBattlePcLadderPose(h, seat);
    // The celebration never blanks a seat: the victory stager C1/356D and its copier C1/35DD never write $9907,X, and
    // the first publish lands on the stepper's second call (C1/369A). -1 = the ladder is not the drawing owner: the seat
    // falls through to its idle stance (pcPub). A published ladder pose owns the seat. battle_pc_pose_ladder.md.
    const uint8_t* r = mem + 0x29B0 + seat * 5;            // staged foot = 16*rel + fine (the anchor identity)
    int footX = 16 * r[0] + r[2], footY = 16 * r[1] + r[3];
    // The live foot: the ROM's OAM for a PC is $1D0C/$1D23 + the E3 record's (dx,dy) and nothing else. The staged
    // record above is that foot until something moves it (the victim track's A9 recoil does); enemies draw at their
    // live foot too (battleEnemyLiveDelta).
    if (h && h->mvInited && seat >= 0 && seat < 3) { footX = BT_LIVEX(h, seat); footY = BT_LIVEY(h, seat); }
    // The colours are the seat slot's CGRAM row: CC/E6F8 gives seats 0/1/2 OBJ palettes 5/6/7 ($9888 = 0A/0C/0E). The
    // row is the OAM attribute's palette field, $993C as the compose read it (h->objPalShown); a seed render (no live
    // host) keeps the staged byte. battle_stance.md, Host drawing notes.
    uint16_t livePal[16];
    { int slot = (h ? (h->mvInited ? h->objPalShown[seat] : BT_OBJPALDEF(h, seat)) : (0x0A + 2 * seat)) >> 1 & 7;
      const uint8_t* src = h ? h->fxCgram + (128 + slot * 16) * 2 : mem + 0x2300 + slot * 32;
      for (int k = 0; k < 16; k++) livePal[k] = (uint16_t)(src[k * 2] | (src[k * 2 + 1] << 8));
      // CT_BATTLE_PCPALTRACE: the sixteen colours a seat is drawn with, printed when they change -- beside an
      // oracle --peek's CGRAM row (the .oam sidecar's tail) it grades the renderer's choice, not only the page.
      { static int pt = -1; if (pt < 0) { const char* t = getenv("CT_BATTLE_PCPALTRACE"); pt = (t && *t) ? 1 : 0; }
        if (pt && seat >= 0 && seat < 3) {
          static uint16_t last[3][16]; static int have[3];
          if (!have[seat] || memcmp(last[seat], livePal, sizeof livePal)) {
            memcpy(last[seat], livePal, sizeof livePal); have[seat] = 1;
            fprintf(stderr, "pcpal f%d seat%d cid%d slot%d", h ? h->frames : -1, seat, charId, slot);
            for (int k = 0; k < 16; k++) fprintf(stderr, " %04X", livePal[k]);
            fputc('\n', stderr);
          } } } }
    const uint16_t* palw = (h && (h->fxScriptFlashMask & (1 << seat))) ? battleFlashPalFor(h, seat)   // a script's op 69
                         : (flashPal == pal) ? battleFlashPalFor(h, -1) : livePal;   // P3 hurt-flash swap (op 69's 0)
    // The song's target PC's flinch (battleSongFlinchPose; the pose engine draws it), else the settled stance.
    int flinch = battleSongFlinchPose(mem, h, seat);
    // ---- Status -> pose + icon (disasm/notes/battle_status_render.md) ----
    // The ROM's per-combatant status scan C1/2F97 emits a pose class ($A440) that shifts the pose window by cls*4, and an
    // icon state ($A441,X). Class 3 (no status) is the normal case, window offset 0x0C, and stays on the pinned stance
    // path. Not derived: that path's idle cursor (CtBattlePcIdleWin's ptrB dwell decode).
    int stCls = 3, stIcon = -1;
    CtBattleStatusScan(mem, seat, &stCls, &stIcon);
    // Report the scan's two outputs when a seat's class or icon changes, so the mechanism is checkable, not only its
    // pixels.
    { static int lastCls[3] = { 3, 3, 3 }, lastIcon[3] = { -1, -1, -1 };
      if (seat >= 0 && seat < 3 && (stCls != lastCls[seat] || stIcon != lastIcon[seat])) {
        lastCls[seat] = stCls; lastIcon[seat] = stIcon;
        fprintf(stderr, "battle-status-render f%d seat%d +0x1E=%02X -> poseCls=%02X (win +0x%02X) icon=%d\n",
                h ? h->frames : -1, seat, mem[BR_COMBATANT_BLOCK + seat * 0x80 + 0x1E], stCls, stCls * 4, stIcon);
      } }
    int poseIdx;
    // ---- Victim flinch (disasm/notes/battle_enemy_anim_script.md sec. 7.2) ----
    // The pose engine's publish (ascPmPose[seat], bounded by ascOn) owns the seat when present: a victim's flinch until
    // the idle stepper re-publishes (C1/2E89), a PC tech's caster and co-actor poses alike.
    // (a pose the ladder published on its last pass is not in VRAM yet: battle.c CtBattlePcTileHeld; the cells stand
    // where the published record puts them, ctAnimengPcBlitOn)
    const int tileHeld = (h && h->mvInited && !(h->ascOn && h->ascPmPose[seat] >= 0) && flinch < 0) ? CtBattlePcTileHeld(seat) : -1;
    if (ladderPose >= 0) poseIdx = ladderPose;             // the ladder wins: it only publishes while
                                                           //   the seat is celebrating or fallen
    else if (h && h->ascOn && h->ascPmPose[seat] >= 0) poseIdx = h->ascPmPose[seat];
    else if (flinch >= 0) poseIdx = flinch;
    // The published pose, $9907,X (pcPub for the live host; the seed's byte for a synthetic render): what the ROM's OAM
    // stager reads every frame, whoever wrote it last (the boot's first publish C1/34A7, the entrance ladder C1/36F6,
    // the idle-tick walk battlePcWalk, a status window, the fallen one-shot). FF = never published (an empty seat).
    else if (h && h->mvInited ? (BT_PCPUB(h, seat) != 0xFF) : (mem[BR_PUBLISHED_POSE + seat] != 0xFF))
      poseIdx = (h && h->mvInited) ? BT_PCPUB(h, seat) : mem[BR_PUBLISHED_POSE + seat];
    else if (stCls != 3)  poseIdx = CtBattlePcWinPose(charId, stCls * 4, 0,
                                                      CtBattlePcFacing(mem, h, seat));
    else                  poseIdx = pcStanceIdx(charId, CtBattlePcFacing(mem, h, seat));
    if (poseIdx < 0) continue;                             // un-baked PC (Robo/Ayla/Magus) -> nothing
    const int gfxPose = tileHeld >= 0 ? tileHeld : poseIdx;   // (the tiles in VRAM; the offsets are poseIdx's)
    // The afterimage (CF/E92C, battle.c battleTrailCompose): on the frames its countdown lands, the compose puts this
    // combatant's current cells down again at its four recorded points (foot x + $A4A4, y + $A4AF as CF/ED18 kept them),
    // in OAM after the body (behind it), newest first; painted back to front, oldest first.
    const int bpClsKeep = g_bPieceCls; g_bPieceCls = CT_BPCLS_TRAIL;   // (the pieces check: the copies' class)
    g_bRunSlot = 3;                                      // (the oldest copy's run; each copy painted steps it down)
    if (g_bTrailMode != 2 && h && seat >= 0 && seat < 3 && h->trailShown[seat])
      for (int k = 3; k >= 0; k--) ctAnimengPcBlitOn(fp, charId, gfxPose, poseIdx, h->trailXShown[seat][k], h->trailYShown[seat][k], palw);
    g_bPieceCls = bpClsKeep; g_bRunSlot = 0;
    if (g_bTrailMode == 1) continue;                     // (the entry's trail pass: the copies alone)
    ctAnimengPcBlitOn(fp, charId, gfxPose, poseIdx, footX + battleHopX(h, seat), footY + battleHopY(h, seat), palw);   // CF/EAE3 / EAF8
    // CT_BATTLE_PCBLITTRACE: the four OAM cells this seat's pose puts on screen (foot + the E3 record's (dx,dy)),
    // printed when the pose or the foot changes -- comparable cell for cell with an oracle OAM peek.
    { static int pt = -1; if (pt < 0) { const char* t = getenv("CT_BATTLE_PCBLITTRACE"); pt = (t && *t) ? 1 : 0; }
      if (pt && h) {
        static int lastPose[3] = { -1, -1, -1 }, lastFx[3] = { -1, -1, -1 }, lastFy[3] = { -1, -1, -1 };
        if (seat >= 0 && seat < 3 && (poseIdx != lastPose[seat] || footX != lastFx[seat] || footY != lastFy[seat])) {
          uint16_t cw[16]; int8_t pos[8];
          lastPose[seat] = poseIdx; lastFx[seat] = footX; lastFy[seat] = footY;
          if (CtBattlePcE3Rec(charId, poseIdx, cw, pos))
            fprintf(stderr, "pcblit f%d seat%d cid%d pose=%02X foot=(%d,%d) cells=(%d,%d)(%d,%d)(%d,%d)(%d,%d)\n",
                    h->frames, seat, charId, poseIdx, footX, footY,
                    footX + pos[0], footY + pos[1], footX + pos[2], footY + pos[3],
                    footX + pos[4], footY + pos[5], footX + pos[6], footY + pos[7]);
          // which publisher the pose came from -- the hand-off arbiter's view, so a moved pin can be attributed
          fprintf(stderr, "pcowner f%d seat%d %s ladder=%d asc=%d flinch=%d pub=%02X\n", h->frames, seat,
                  ladderPose >= 0 ? "ladder" : (h->ascOn && h->ascPmPose[seat] >= 0) ? "asc" : flinch >= 0 ? "flinch"
                  : (h->mvInited ? BT_PCPUB(h, seat) != 0xFF : mem[BR_PUBLISHED_POSE + seat] != 0xFF) ? "pub" : "stance",
                  ladderPose, h->ascOn ? h->ascPmPose[seat] : -1, flinch, BT_PCPUB(h, seat) & 0xFF);
        } } }
    BPCLS_CALL(CT_BPCLS_ICON, battleStatusIconRender(fp, mem, h, seat, footX, footY));     // after the pose: lower OAM index = on top
  }
}

// Shared 16x16-OBJ compositor for the anim/end bakes: draw the sprite `tile` from the 8x8 tile sheet `tiles`
// (T,T+1,T+0x10,T+0x11) at screen (bx,by), palette `palw`, honouring h/v flip -- same rule as the stance
// (4bpp planar, CGRAM idx 0 transparent, fb row = OAM y + 8 already in the 256x224 buffer). ntile bounds the
// sheet (0xA0 for battle_anim, 0x40 for battle_end).
static void battleBlitCell(CtFramePieces* fp, const uint8_t (*tiles)[32], int ntile, int tile,
                           int bx, int by, const uint16_t* palw, int hf, int vf) {
  bpBegin(fp, bx, by, 16, CT_PIECE_QUADS, hf, vf, palw);  // (one OAM entry)
  for (int cy = 0; cy < 2; cy++)
    for (int cx = 0; cx < 2; cx++) {
      int ti = tile + cx + 0x10 * cy;
      if (ti < 0 || ti >= ntile) continue;
      const uint8_t* t = tiles[ti];
      for (int yy = 0; yy < 8; yy++) {
        int p0 = t[yy*2], p1 = t[yy*2+1], p2 = t[16+yy*2], p3 = t[16+yy*2+1];
        for (int xx = 0; xx < 8; xx++) {
          int b = 7 - xx;
          int v = ((p0>>b)&1) | (((p1>>b)&1)<<1) | (((p2>>b)&1)<<2) | (((p3>>b)&1)<<3);
          if (v == 0) continue;                        // CGRAM index 0 = transparent
          int sx = cx*8+xx, sy = cy*8+yy;
          if (hf) sx = 15 - sx;
          if (vf) sy = 15 - sy;
          bpPix(bx + sx, by + sy, v);
        }
      }
    }
  bpEnd();
}

// The hurt flash's pal4 white swap for the enemy layers (battle_actionfx.md P3): h->flashTarget is the struck
// combatant while h->fxFlashPal >= 0; a tech's whole hit set pulses through fxScriptFlashMask
// (battle_tech_cyclone_fx.md).
static int battleEnemyFlashing(const CtBattleHost* h, int idx) {
  if (!h || idx < 0 || idx >= 11) return 0;
  if (h->fxScriptFlashMask & (1 << idx)) return 1;
  return h->fxFlashPal >= 0 && h->flashTarget == idx;
}

// GATO is singing: an enemy action is live with the song tech selector $9877==0x10 (same gate the
// spotlight uses; battleGatoRender only draws GATO, so "an enemy sings" == GATO sings in the GATO fight).
static int battleGatoSinging(const uint8_t* mem, const CtBattleHost* h) {
  return h && h->actActive && h->actAttacker >= 3 && mem[BR_ANIM_SELECTOR] == 0x10;
}
// Cyclone's screen darken is the script's `80 02 F0` / `80 12 F0`: two objslot fade records on CGRAM $10-$7F (battle.c
// battleFxPalStage), drawn through the live page (the arena baked with the battle's CGRAM), as the run-off's fade and
// X-Strike's `80 02 C0`.

// The song's spotlight is the arena's own colour math (CtBattleFxLayerCompose).
// The battle's message window (disasm/notes/battle_message_window.md): 24 lines of the band preset with BG1 and BG3
// reading the tilemap at VRAM $7800 -- BG1 at ch1's record $CA02 / $CA06 (the frame rows 28-30), BG3 at ch3's $CA0E /
// $CA12 (the text rows 24-27, the strip the text engine drew at $7E:B400). The rows are the boot's image
// (CC/E4FC-E563; battle.c CtBattleMsgWindowRows).
static uint16_t battleMsgWindowWord(int row, int col) {
  if (row < 24 || row >= 36) return 0;
  const uint8_t* b = CtBattleMsgWindowRows() + (row - 24) * 0x40 + (col & 31) * 2;
  return (uint16_t)(b[0] | (b[1] << 8));
}
static void battleMsgWindowDraw(uint8_t* fb, const uint8_t* mem, const uint8_t* tiles, int top) {
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  const uint8_t* frame = CtRomPtr(rom, romLen, ROM_WINDOW_TILES + (long)(mem[BR_CONFIG_CURSOR_MEMORY] & 7) * 0x280, 0x280);   // the Window Color's tiles
  int below = (top == CT_BRESULT_Y_BOTTOM);
  int r1 = below ? 0xCA02 : 0xCA06, r3 = below ? 0xCA0E : 0xCA12;
  int h1 = (mem[r1] | (mem[r1 + 1] << 8)) & 0x3FF, v1 = (mem[r1 + 2] | (mem[r1 + 3] << 8)) & 0x3FF;
  int h3 = (mem[r3] | (mem[r3 + 1] << 8)) & 0x3FF, v3 = (mem[r3 + 2] | (mem[r3 + 3] << 8)) & 0x3FF;
  uint8_t fix[3] = { 0, 0, 0 };
  for (int r = 0; r < CT_BRESULT_H; r++) {
    int y = top + r;
    const uint8_t* rec = mem + 0xC0EF + 4 * r;
    uint8_t op = rec[1], cd = rec[2];
    if (cd & 0x20) fix[0] = cd & 0x1F;
    if (cd & 0x40) fix[1] = cd & 0x1F;
    if (cd & 0x80) fix[2] = cd & 0x1F;
    if (y < 0 || y >= CAMH) continue;
    int l1 = (y + 1 + v1) & 0xFF, l3 = (y + 1 + v3) & 0xFF;
    for (int x = 0; x < 256; x++) {
      int cw = mem[BR_CGRAM_LIVE] | (mem[BR_CGRAM_LIVE + 1] << 8), layer = 0x20;        // the backdrop
      { int bx = (x + h1) & 0xFF;
        uint16_t w = battleMsgWindowWord(l1 >> 3, bx >> 3);
        int t = w & 0x3FF, k = (t >= 0xF0 && t <= 0xFF) ? t - 0xF0 : (t >= 0x3FC) ? 16 + (t - 0x3FC) : -1;
        if (k >= 0 && frame) {
          int ty = (w & 0x8000) ? 7 - (l1 & 7) : (l1 & 7), bit = (w & 0x4000) ? (bx & 7) : 7 - (bx & 7);
          const uint8_t* g = frame + k * 32 + ty * 2;
          int p = ((g[0] >> bit) & 1) | (((g[1] >> bit) & 1) << 1) | (((g[16] >> bit) & 1) << 2) | (((g[17] >> bit) & 1) << 3);
          if (p) { int ci = ((w >> 10) & 7) * 16 + p; cw = mem[BR_CGRAM_LIVE + ci * 2] | (mem[BR_CGRAM_LIVE + 1 + ci * 2] << 8); layer = 0x01; }
        } }
      { int bx = (x + h3) & 0xFF;
        uint16_t w = battleMsgWindowWord(l3 >> 3, bx >> 3);
        int t = w & 0x3FF;
        const uint8_t* g = (t >= 0x100 && t < 0x120) ? tiles + (t - 0x100) * 16
                         : (t >= 0x130 && t < 0x150) ? tiles + 0x200 + (t - 0x130) * 16 : NULL;
        if ((w & 0x2000) && g) {
          int fy = (w & 0x8000) ? 7 - (l3 & 7) : (l3 & 7), bit = (w & 0x4000) ? (bx & 7) : 7 - (bx & 7);
          int v = ((g[fy * 2] >> bit) & 1) | (((g[fy * 2 + 1] >> bit) & 1) << 1);
          if (v) { int ci = ((w >> 10) & 7) * 4 + v; cw = mem[BR_CGRAM_LIVE + ci * 2] | (mem[BR_CGRAM_LIVE + 1 + ci * 2] << 8); layer = 0x04; }
        } }
      uint8_t rgb[3];
      for (int c = 0; c < 3; c++) {
        int c5 = (cw >> (5 * c)) & 0x1F;
        if (op & layer) {
          c5 = (op & 0x80) ? c5 - fix[c] : c5 + fix[c];
          if (op & 0x40) c5 >>= 1;
          c5 = c5 < 0 ? 0 : c5 > 31 ? 31 : c5;
        }
        rgb[c] = (uint8_t)((c5 << 3) | (c5 >> 2));
      }
      plot(fb, x, y, rgb[0], rgb[1], rgb[2]);
    }
  }
}
// The window is up while its band preset is (`$CCEC = $10`), opposite the HUD strip: the preset's second $BE9B entry
// in $7E:C867, outside the strip's rows (ctBattleHudBand). Returns the entry's lines (0: no window on screen), *top
// its first row. disasm/notes/battle_message_window.md.
static int ctBattleMsgBand(const uint8_t* mem, int* top) {
  int acc = 0;
  int y0 = CT_BHUD_Y0 + (battleWindowsBottom(mem) ? 0 : (CT_BHUD_Y0_TOP - CT_BHUD_Y0));
  for (int a = 0xC867; a + 2 < 0xC867 + 0x1E; a += 3) {
    int c = mem[a];
    if (!c) break;
    int n = (c & 0x80) ? ((c & 0x7F) ? (c & 0x7F) : 0x80) : c;
    if ((mem[a + 1] | (mem[a + 2] << 8)) == 0xBE9B && !(acc < y0 + CT_BHUD_H && acc + n > y0)) { *top = acc; return n; }
    acc += n;
  }
  return 0;
}
void battleResultsRender(uint8_t* fb, const CtBattleHost* h, const uint8_t* font, const uint8_t* rom, long romLen) {
  (void)font; (void)rom; (void)romLen;
  if (!fb || !h || !h->mem) return;
  int bandTop = 0;
  // (...once the fight's own NMI has run CD/088D: until the boot's CD/0399 the table in WRAM is whatever the last
  // fight left, and the cartridge's NMI, on CD/09F1, shows none of it.)
  int band = h->msgStripLive ? ctBattleMsgBand(h->mem, &bandTop) : 0;
  // No window in the table: a live fight has none on screen. A host staged by hand has no installed table to read, and
  // its window is the preset byte's or the results machine's phase (CT_BATTLE_RENDER_RESULTLINE).
  if (!band && h->msgStripLive) return;
  if (!band && h->mem[BR_MSG_WINDOW_PRESET] != 0x10) {
    int vhold = (h->mem[BR_BATTLE_FLAGS] & 0x01) ? CT_BATTLE_VICTORY_CELEBRATE - CT_BATTLE_VICTORY_LADDER : CT_BATTLE_VICTORY_CELEBRATE;
    if (!h->victoryHold || h->victoryHold < vhold) return;
    if (h->resultLine < 0 || h->resultLine >= h->resultN) return;
    // CD/01FD `STZ $CCEC` closes the window between lines: phases 2/3 are the 16-frame post-close hold plus the next
    // line's build, and the screen has no box for those 19-20 frames.
    if (h->resultPhase < 0 || h->resultPhase >= 2) return;
  }
  int boxTop = battleWindowsBottom(h->mem) ? CT_BRESULT_Y_TOP : CT_BRESULT_Y_BOTTOM;
  if (band) boxTop = bandTop;
  for (int y = boxTop + g_fillBoxDy; y < boxTop + g_fillBoxDy + CT_BRESULT_H; y++) if (y >= 0 && y < CAMH) g_bBoxRow[y] = 1;
  // The text tiles: VRAM's copy where the fight's NMI keeps one (battle.c battleMsgStripUpload: a half a frame), else
  // the strip itself ($7E:B400-$B7FF is the two halves in VRAM's order) -- a host staged by hand.
  battleMsgWindowDraw(fb, h->mem, h->msgStripLive ? h->msgStripVram : h->mem + 0xB400, boxTop);
}
// ---- GATO's pose gather for the self-check (battle_anim_engine.md sec. B.1) ----
// The fight draws GATO through the general enemy path (battleEnemyGenRender: the ROM's E3 records, CtBattleEnemyCells,
// and his sheet decompressed from $DF:0000). The self-check gathers his poses the same way -- the ROM's gather
// C1/1C4A for combatant 6, type 2 (CtBattleEnemyGatherTiles) over that sheet -- so tools/animeng_gather_cmp.py and
// tools/animeng_pose_cmp.py grade the engine's own tiles against the cartridge's VRAM. (The captured E3 records,
// windows and sheet, src/data/animeng_{e3,e4,sheet}_gato.h, are retired: ROADMAP D7.)

// reverse8(b) = the C0/FD00 bit-reversal table (H-flip a 4bpp tile byte; tiles sec. 2).
static uint8_t ctAnimengRev8(uint8_t b) {
  b = (uint8_t)(((b & 0xF0u) >> 4) | ((b & 0x0Fu) << 4));
  b = (uint8_t)(((b & 0xCCu) >> 2) | ((b & 0x33u) << 2));
  b = (uint8_t)(((b & 0xAAu) >> 1) | ((b & 0x55u) << 1));
  return b;
}
#define CT_GATO_ID      0x92
#define CT_GATO_CMB     6        // the fair's formation stages GATO in enemy slot 3 ($5FAD + 3 * 0x80 = 92): combatant 6
#define CT_GATO_TYPE    2        // his staged record's +7 & 7 ($967C): 12 cells
static uint8_t g_gatoSheet[0x4000];
static int g_gatoSheetBytes = -1;   // -1 = not yet decompressed
static const uint8_t* ctGatoSheet(int* bytes) {
  if (g_gatoSheetBytes < 0) g_gatoSheetBytes = CtBattleDecompressEnemySheet(CT_GATO_ID, g_gatoSheet, (int)sizeof g_gatoSheet);
  *bytes = g_gatoSheetBytes > 0 ? g_gatoSheetBytes : 0;
  return g_gatoSheet;
}
// Gather (C1/1C4A): GATO's E3 record `idx` -> a 0xA0-entry 8x8 tile buffer indexed by VRAM tile (0x68-0x9F for
// combatant 6); a word's tile from the sheet, bit-reversed on bit 14 (C0/FD00); word 0 clears its tile (C1/1D01).
static void ctAnimengGather(int idx, uint8_t win[0xA0][32]) {
  memset(win, 0, 0xA0 * 32);
  int16_t vt[96]; uint16_t wd[96];
  int n = CtBattleEnemyGatherTiles(CT_GATO_CMB, CT_GATO_ID, idx, CT_GATO_TYPE, vt, wd, 96), bytes;
  const uint8_t* sheet = ctGatoSheet(&bytes);
  for (int i = 0; i < n; i++) {
    int src = wd[i] & 0x07FF;
    if (vt[i] < 0 || vt[i] >= 0xA0 || src == 0 || (src + 1) * 32 > bytes) continue;
    const uint8_t* s = sheet + src * 32;
    if (wd[i] & 0x4000) for (int k = 0; k < 32; k++) win[vt[i]][k] = ctAnimengRev8(s[k]);
    else                memcpy(win[vt[i]], s, 32);
  }
}
// ---- Anim engine, stage 3: the PC pose engine, parallel to GATO's above ----
// The same builder and compose (C1/1C4A); the tick source (C1/2E00) and the 4-cell record form differ. Records:
// animeng_e3_pc.h, tiles: animeng_sheet_pc.h, windows: animeng_e4_pc.h. Poses are foot-relative.
// battle_animeng_builder.md.
static const CtAnimengPcRec* ctAnimengPcRec(const CtAnimengPcRec* t, int n, int idx) {
  for (int i = 0; i < n; i++) if (t[i].idx == idx) return &t[i];   // sparse idx -> record (~10 entries)
  return 0;
}
static const uint8_t* ctAnimengPcSheet(const CtAnimengPcSheetTile* s, int n, int src) {
  for (int i = 0; i < n; i++) if (s[i].src == src) return s[i].px; // sparse src -> 8x8 sheet tile
  return 0;
}
// Gather a 4-cell PC record's 16 cell-words into a tile buffer indexed by absolute VRAM tile (Crono 0x08-
// 0x1F / Marle 0x20-0x37). raster: word i -> vt0 + (i%8) + 0x10*(i/8); bit-reverse (C0/FD00) on Hflip bit14.
static void ctAnimengPcGather(const CtAnimengPcRec* r, const CtAnimengPcSheetTile* sheet, int nsheet,
                              int vt0, uint8_t win[0x40][32]) {
  memset(win, 0, 0x40 * 32);
  for (int i = 0; i < 16; i++) {
    uint16_t w = r->cw[i]; int src = w & 0x07FF, vt = vt0 + (i & 7) + 0x10 * (i >> 3);
    if (src == 0 || vt < 0 || vt >= 0x40) continue;      // word 0 = blank/skip
    const uint8_t* t = ctAnimengPcSheet(sheet, nsheet, src);
    if (!t) continue;
    if (w & 0x4000) for (int k = 0; k < 32; k++) win[vt][k] = ctAnimengRev8(t[k]);   // H-flip
    else            memcpy(win[vt], t, 32);
  }
}
// Per-charId PC pose-engine binding: E3 records, sheet and the internal gather-buffer base vt0 (charId 0 Crono /
// 1 Marle / 2 Lucca / 4 Frog; battle_3pc_lucca_frog.md sec. 1.1). vt0 is a self-contained buffer index (each blit
// re-gathers), not the real per-combatant VRAM slot. Unknown charId -> 0.
typedef struct { const CtAnimengPcRec* e3; int e3n; const CtAnimengPcSheetTile* sheet; int sheetn; int vt0; } CtPcPoseBind;
static int ctPcPoseBind(int charId, CtPcPoseBind* b) {
  switch (charId & 7) {
    case 0: *b=(CtPcPoseBind){ctAnimengE3Crono,CT_ANIMENG_E3_CRONO_N,ctAnimengSheetCrono,CT_ANIMENG_SHEET_CRONO_N,0x08}; return 1;
    case 1: *b=(CtPcPoseBind){ctAnimengE3Marle,CT_ANIMENG_E3_MARLE_N,ctAnimengSheetMarle,CT_ANIMENG_SHEET_MARLE_N,0x20}; return 1;
    case 2: *b=(CtPcPoseBind){ctAnimengE3Lucca,CT_ANIMENG_E3_LUCCA_N,ctAnimengSheetLucca,CT_ANIMENG_SHEET_LUCCA_N,0x08}; return 1;
    case 4: *b=(CtPcPoseBind){ctAnimengE3Frog, CT_ANIMENG_E3_FROG_N, ctAnimengSheetFrog, CT_ANIMENG_SHEET_FROG_N, 0x20}; return 1;
    default: return 0;   // Robo/Ayla/Magus (3/5/6): no baked E3 base/sheet (the ROM path serves them)
  }
}
// Blit a PC pose (4 cells) at the live foot. idx = an E3 assembly index; the cells' top-left tiles are vt0 +
// {0,2,4,6}. Record and tiles come from the sparse bakes first, then the ROM (battle_facing_engine.md sec. 3.1).
// `lay`: the record whose cell offsets the entries take when it is not the tiles' own -- the builder C1/1C4A stores
// the new dx,dy at once and its tiles reach VRAM later or not at all. battle_picture_lags.md.
static const CtAnimengPcRec* ctAnimengPcRecOf(const CtPcPoseBind* b, int charId, int idx, CtAnimengPcRec* romRec) {
  const CtAnimengPcRec* r = ctAnimengPcRec(b->e3, b->e3n, idx);
  if (r) return r;
  uint16_t cw[16]; int8_t pos[8];                        // ROM-direct record (E4:2300[cid] + idx*0x28)
  if (!CtBattlePcE3Rec(charId, idx, cw, pos)) return NULL;
  romRec->idx = (uint8_t)idx;
  for (int i = 0; i < 16; i++) romRec->cw[i] = cw[i];
  for (int c = 0; c < 4; c++) { romRec->pos[c].dx = pos[c * 2]; romRec->pos[c].dy = pos[c * 2 + 1]; }
  return romRec;
}
// A combatant's cell where the compose puts it (CF/EB31-EB7F; the afterimage's twin CF/EA27-EA75): the cell's 16-bit
// X (`$32` = `$9F47,Y` + the foot's `$2E`) and Y (`$38` = `$9F49,Y` + `$30`) store their LOW bytes in the mirror
// (`$0700,X` / `$0701,X`), and the entry's X bit 8 (`$0900[$902D,X] |= $8E2D,Y`) is set
//   - with Y's high byte not zero: when Y's low byte is under `$F0` (EB64-EB68) -- whatever X is;
//   - with Y's high byte zero: when X's high byte is not zero (EB6C-EB6E).
// So a cell 1-16 lines above the picture (Y = FFF0-FFFF) never takes the bit: left of the screen (X negative) it shows
// at the RIGHT edge, its X's low byte. MEASURED on the rule's cartridge, dual 47 (`battle_ab.py combos 47`), f1065:
// `$0760` = 04 E4 / F4 E4 / 04 F4 / F4 F4, `$0906` = AF -- bits 1,1,0,0 where X's sign alone gives 0,1,0,1.
// disasm/notes/battle_animeng_builder.md sec. 3.
static void battleBlitCellEB60(CtFramePieces* fp, const uint8_t (*tiles)[32], int ntile, int tile, int X, int Y,
                               const uint16_t* palw) {
  const int xl = X & 0xFF, yl = Y & 0xFF;
  const int x8 = ((Y >> 8) & 0xFF) ? yl < 0xF0 : ((X >> 8) & 0xFF) != 0;
  g_bAt.on = 1; g_bAt.x = (int16_t)X; g_bAt.y = (int16_t)Y;
  battleBlitCell(fp, tiles, ntile, tile, x8 ? xl - 256 : xl, yl > 256 - 16 ? yl - 256 : yl, palw, 0, 0);   // (rows wrap at 256)
  g_bAt.on = 0;
}
static void ctAnimengPcBlitOn(CtFramePieces* fp, int charId, int idx, int lay, int footX, int footY, const uint16_t* palw) {
  static uint8_t win[0x40][32];
  CtPcPoseBind b;
  if (!ctPcPoseBind(charId, &b)) {
    // Robo/Ayla/Magus: no sparse bake -- ROM-only bind (vt0 0x08; self-contained gather buffer)
    b.e3 = NULL; b.e3n = 0; b.sheet = NULL; b.sheetn = 0; b.vt0 = 0x08;
  }
  CtAnimengPcRec romRec, layRec;
  const CtAnimengPcRec* r = ctAnimengPcRecOf(&b, charId, idx, &romRec);
  if (!r) return;
  const CtAnimengPcRec* rl = lay == idx ? r : ctAnimengPcRecOf(&b, charId, lay, &layRec);
  if (!rl) rl = r;
  memset(win, 0, sizeof win);
  for (int i = 0; i < 16; i++) {
    uint16_t w = r->cw[i]; int src = w & 0x07FF, vt = b.vt0 + (i & 7) + 0x10 * (i >> 3);
    if (src == 0 || vt < 0 || vt >= 0x40) continue;      // word 0 = blank/skip
    const uint8_t* t = ctAnimengPcSheet(b.sheet, b.sheetn, src);
    if (!t) t = CtBattlePcSheetTile(charId, src);        // ROM-direct raw sheet (E4:2000[cid] + src*0x20)
    if (!t) continue;
    if (w & 0x4000) for (int k = 0; k < 32; k++) win[vt][k] = ctAnimengRev8(t[k]);   // H-flip (C0/FD00)
    else            memcpy(win[vt], t, 32);
  }
  const uint16_t order[4] = { (uint16_t)b.vt0, (uint16_t)(b.vt0+2), (uint16_t)(b.vt0+4), (uint16_t)(b.vt0+6) };
  for (int j = 3; j >= 0; j--) {                         // high oidx first (SNES low index = on top)
    g_bRunAt = j;
    battleBlitCellEB60(fp, win, 0x40, order[j], footX + rl->pos[j].dx, footY + rl->pos[j].dy, palw);
    bpFigure(fp, charId, idx, j);
  }
  if (g_bPieceCls == CT_BPCLS_TRAIL) g_bRunSlot--;       // (the next copy is the newer one)
}
static void ctAnimengPcBlit(CtFramePieces* fp, int charId, int idx, int footX, int footY, const uint16_t* palw) {
  ctAnimengPcBlitOn(fp, charId, idx, idx, footX, footY, palw);
}
// Debug (CT_ANIMENG_ATKTRACE -> stderr): log the engine's per-frame GATO pose selection during the attack/song
// branches (which E3 assembly the script and facing select). Inert unless the env is set.
// CT_ANIMENG_ATKTRACE: the pose and the foot an enemy is drawn with (battleEnemyGenRender), one line per enemy drawn.
static void battleEnemyPoseTrace(const CtBattleHost* h, const char* tag, int fac, int idx, int fx, int fy) {
  static int on = -1; if (on < 0) { const char* t = getenv("CT_ANIMENG_ATKTRACE"); on = (t && *t) ? 1 : 0; }
  if (on) fprintf(stderr, "animengpose f%d %s facing=%d idx=0x%02X foot=(%d,%d)\n", h->frames, tag, fac, idx, fx, fy);
}
// CT_ANIMENG_SELFCHECK (battle_anim_engine.md sec. B.1): the pose gathers for the cartridge comparisons.
// tools/animeng_pose_cmp.py: CT_ANIMENG_POSEDUMP=<file> writes GATO's gather(0x00) and gather(0x05), 56 tiles each
// (0x68-0x9F, 32 bytes a tile), then the PCs' poses (below), then GATO's decompressed sheet (a uint32 byte count and
// the bytes), which the tool meets with the cartridge's $7F:8000.
int ctAnimengSelfcheck(void) {
  static uint8_t win[0xA0][32];
  if (!CtBattleRom(0)) {                                   // the selfcheck runs before the battle ROM load
    const char* rp = getenv("CT_ROM"); if (!rp) rp = CT_ROM_FILE;
    CtBattleLoadRom(rp);
  }
  const char* pd = getenv("CT_ANIMENG_POSEDUMP");
  FILE* pf = (pd && *pd) ? fopen(pd, "wb") : NULL;
  if (pf) { ctAnimengGather(0x00, win); fwrite(win[0x68], 32, 0xA0 - 0x68, pf);
            ctAnimengGather(0x05, win); fwrite(win[0x68], 32, 0xA0 - 0x68, pf); }
  // Stage 2: the gather reproduces the attack poses, graded against the cartridge's own VRAM by
  // tools/animeng_gather_cmp.py: CT_ANIMENG_GATHERDUMP=<file> writes gather(0x11), the up rear-up, and gather(0x15),
  // the front claw swipe's first pose -- 56 tiles each (0x68-0x9F, 32 bytes a tile).
  { const char* gd = getenv("CT_ANIMENG_GATHERDUMP");
    if (gd && *gd) { FILE* gf = fopen(gd, "wb");
      if (gf) { ctAnimengGather(0x11, win); fwrite(win[0x68], 32, 0xA0 - 0x68, gf);
                ctAnimengGather(0x15, win); fwrite(win[0x68], 32, 0xA0 - 0x68, gf);
                fclose(gf); printf("animengcheck-atk: gather idx11 and idx15 written to %s\n", gd); } } }
  // Stage 3, PCs: written to the CT_ANIMENG_POSEDUMP file after GATO's idle poses for tools/animeng_pose_cmp.py, which
  // grades them against the cartridge's own VRAM and OAM: Crono's strike pose (A4 = E3 idx 0x51) over his 16 tiles
  // (0x08-0x0F, 0x18-0x1F); his stance (E3 0xC6) over the same tiles and Marle's (0xDA) over hers (0x20-0x27,
  // 0x30-0x37); then each stance's 4 cells as (name, x, y) int16 triples: the E3 (dx,dy) from the staged foot.
  static uint8_t pcwin[0x40][32];
  const CtAnimengPcRec* rs = ctAnimengPcRec(ctAnimengE3Crono, CT_ANIMENG_E3_CRONO_N, ctAnimengCronoAtkByPose[3]);
  const CtAnimengPcRec* rc = ctAnimengPcRec(ctAnimengE3Crono, CT_ANIMENG_E3_CRONO_N, CT_ANIMENG_CRONO_STANCE);
  const CtAnimengPcRec* rm = ctAnimengPcRec(ctAnimengE3Marle, CT_ANIMENG_E3_MARLE_N, CT_ANIMENG_MARLE_STANCE);
  if (pf) {
    static const uint8_t zero[8][32];
    const CtAnimengPcRec* recs[3] = { rs, rc, rm };
    for (int k = 0; k < 3; k++) {
      int base = (k == 2) ? 0x20 : 0x08;
      memset(pcwin, 0, sizeof pcwin);
      if (recs[k]) {
        if (k == 2) ctAnimengPcGather(recs[k], ctAnimengSheetMarle, CT_ANIMENG_SHEET_MARLE_N, base, pcwin);
        else        ctAnimengPcGather(recs[k], ctAnimengSheetCrono, CT_ANIMENG_SHEET_CRONO_N, base, pcwin);
        fwrite(pcwin[base], 32, 8, pf); fwrite(pcwin[base + 0x10], 32, 8, pf);
      } else { fwrite(zero, 32, 8, pf); fwrite(zero, 32, 8, pf); }
    }
    for (int k = 1; k < 3; k++) {
      const CtAnimengPcRec* r = recs[k];
      int fx = (k == 1) ? CT_ANIMENG_CRONO_FOOT_X : CT_ANIMENG_MARLE_FOOT_X;
      int fy = (k == 1) ? CT_ANIMENG_CRONO_FOOT_Y : CT_ANIMENG_MARLE_FOOT_Y;
      for (int j = 0; j < 4; j++) {
        int16_t rec[3] = { (int16_t)((k == 1 ? 0x08 : 0x20) + 2 * j),
                           (int16_t)(r ? fx + r->pos[j].dx : -999), (int16_t)(r ? fy + r->pos[j].dy : -999) };
        fwrite(rec, sizeof rec, 1, pf);
      }
    }
    { int bytes; const uint8_t* sh = ctGatoSheet(&bytes); uint32_t nb = (uint32_t)bytes;
      fwrite(&nb, 4, 1, pf); fwrite(sh, 1, nb, pf); }
    fclose(pf); printf("animengcheck: idle, strike and stance poses and GATO's sheet written to %s\n", pd);
  }
  // Stage 3, Lucca and Frog (battle_3pc_lucca_frog.md sec. 1.1/1.4/1.5): the per-charId binding gathers each PC's idle
  // stance from its ROM sheet with every non-blank cell-word resolved (Lucca 0x31: 8, Frog 0x3B: 9; the sheets $D36B40 /
  // $D30000 are uncompressed in ROM), plus the baked Lucca attack ladder (sec. 1.5, $9907[1] windup -> strike ->
  // recover).
  CtPcPoseBind lb, fbnd;
  int lBound = ctPcPoseBind(2, &lb), fBound = ctPcPoseBind(4, &fbnd);
  const CtAnimengPcRec* rl = lBound ? ctAnimengPcRec(lb.e3, lb.e3n, CT_ANIMENG_LUCCA_STANCE) : 0;
  const CtAnimengPcRec* rf = fBound ? ctAnimengPcRec(fbnd.e3, fbnd.e3n, CT_ANIMENG_FROG_STANCE) : 0;
  int lRes = 0, lNb = 0, fRes = 0, fNb = 0;
  if (rl) for (int i = 0; i < 16; i++) { int src = rl->cw[i] & 0x07FF; if (!src) continue; lNb++;
             if (ctAnimengPcSheet(lb.sheet, lb.sheetn, src)) lRes++; }
  if (rf) for (int i = 0; i < 16; i++) { int src = rf->cw[i] & 0x07FF; if (!src) continue; fNb++;
             if (ctAnimengPcSheet(fbnd.sheet, fbnd.sheetn, src)) fRes++; }
  uint32_t ladder = 2166136261u;                           // (her attack's poses, by their FNV-1a: the poses are the game's)
  for (int i = 0; i < CT_ANIMENG_LUCCA_ATK_N; i++) ladder = (ladder ^ ctAnimengLuccaAtkLadder[i]) * 16777619u;
  int ladderOk = ladder == 0xD2753533u;
  int okPC2 = (lBound && fBound && rl && rf && lRes == lNb && lNb == 8 && fRes == fNb && fNb == 9 && ladderOk);
  printf("animengcheck-pc2: lucca-idle(0x31) gather=%d/%d  frog-idle(0x3B) gather=%d/%d  lucca-ladder=%s -> %s\n",
         lRes, lNb, fRes, fNb, ladderOk ? "OK" : "BAD", okPC2 ? "BYTE-EXACT" : "MISMATCH");
  // Marle's melee ladder (battle_facing_engine.md ADDENDUM-MARLE-MELEE): the five flat window offsets give the f0
  // instance {1C 2D 90 91 6F} and the f2 instance {24 35 94 95 75} (battle_polish3.md sec. 3.1), the per-facing law.
  {
    static const int MOF[5] = { 0x18, 0x2A, 0xC9, 0xCA, 0x38 };
    static const int MF0[5] = { 0x1C, 0x2D, 0x90, 0x91, 0x6F };
    static const int MF2[5] = { 0x24, 0x35, 0x94, 0x95, 0x75 };
    if (!CtBattleRom(0)) {                                 // selfcheck may run before the battle ROM load
      const char* rp = getenv("CT_ROM"); if (!rp) rp = CT_ROM_FILE;
      CtBattleLoadRom(rp);
    }
    int okM = 1; char l0[64], l2[64]; int p0 = 0, p2 = 0;
    for (int k = 0; k < 5; k++) {
      int v0 = CtBattlePcWinPose(1, MOF[k], 0, 0), v2 = CtBattlePcWinPose(1, MOF[k], 0, 2);
      okM &= (v0 == MF0[k]) && (v2 == MF2[k]);
      p0 += snprintf(l0 + p0, sizeof l0 - p0, "%02X ", v0 & 0xFF);
      p2 += snprintf(l2 + p2, sizeof l2 - p2, "%02X ", v2 & 0xFF);
    }
    printf("animengcheck-marlemelee: f0=[%s] f2=[%s] -> %s\n", l0, l2, okM ? "BYTE-EXACT" : "MISMATCH");
    okPC2 &= okM;
    // crossbow ladder (ADDENDUM-CROSSBOW-FACING): +0xC4/C5/C6 + idle[0]; f0 = the bat3marle_f0 live
    // capture {2F 88 89 D3}, f2 = the bake {37 8C 8D D9}.
    static const int XOF[4] = { 0xC4, 0xC5, 0xC6, 0x0C };
    static const int XF0[4] = { 0x2F, 0x88, 0x89, 0xD3 };
    static const int XF2[4] = { 0x37, 0x8C, 0x8D, 0xD9 };
    int okX = 1; p0 = 0; p2 = 0;
    for (int k = 0; k < 4; k++) {
      int v0 = CtBattlePcWinPose(1, XOF[k], 0, 0), v2 = CtBattlePcWinPose(1, XOF[k], 0, 2);
      okX &= (v0 == XF0[k]) && (v2 == XF2[k]);
      p0 += snprintf(l0 + p0, sizeof l0 - p0, "%02X ", v0 & 0xFF);
      p2 += snprintf(l2 + p2, sizeof l2 - p2, "%02X ", v2 & 0xFF);
    }
    printf("animengcheck-marlebow: f0=[%s] f2=[%s] -> %s\n", l0, l2, okX ? "BYTE-EXACT" : "MISMATCH");
    okPC2 &= okX;
  }
  return okPC2 ? 0 : 1;
}
// CT_ENEMY_STAGE_SELFCHECK: the ROM-driven staging resolver (CtBattleEnemyPoseStage, disasm/notes/battle_pose_staging.md)
// must reproduce the oracle's staging for GATO/Naga-ette/Hetake/Diablos; the idle rest index (CtBattleEnemyIdleRest)
// must match the oracle-staged $97D9[0] window, and the idle pose must gather fully from each enemy's ROM sheet
// (CtBattleEnemyIdleGather). Needs the ROM.
int ctEnemyStageSelfcheck(void) {
  const char* rp = getenv("CT_ROM"); if (!rp) rp = CT_ROM_FILE;
  if (!CtBattleRom(0)) CtBattleLoadRom(rp);
  if (!CtBattleRom(0)) { printf("enemystagecheck: NO ROM (set CT_ROM) -> SKIP\n"); return 0; }
  // Expected = the oracle's staging (dossier sec. 3): {animId, ptrA, ptrB, E3, sheet, stride}.
  struct { int id; unsigned animId; long ptrA, ptrB, e3, sheet; int stride; const char* nm; } E[] = {
    { 0x92, 0x57, 0xE472C0L, 0xE4BF09L, 0xE30000L, 0xDF0000L, 0x28, "gato" },
    { 0x1E, 0x2A, 0xE45F50L, 0xE4BA24L, 0xDD4628L, 0xD6C77EL, 0x24, "naga" },
    { 0x5E, 0x30, 0xE462F0L, 0xE4BB0CL, 0xDD8610L, 0xD72AD8L, 0x20, "hetake" },
    { 0x48, 0x26, 0xE45CE0L, 0xE4B988L, 0xDD7E68L, 0xD70D18L, 0x28, "diablos" },
  };
  int all = 1; char line[256]; int p = snprintf(line, sizeof line, "enemystagecheck:");
  for (int i = 0; i < 4; i++) {
    CtEnemyPoseStage st;
    int ok = CtBattleEnemyPoseStage(E[i].id, &st) && st.animId == E[i].animId &&
             st.ptrA == E[i].ptrA && st.ptrB == E[i].ptrB && st.e3base == E[i].e3 &&
             st.sheetSrc == E[i].sheet && st.stride == E[i].stride;
    all &= ok; p += snprintf(line + p, sizeof line - p, " %s=%s", E[i].nm, ok ? "OK" : "BAD");
  }
  printf("%s -> %s\n", line, all ? "BYTE-EXACT" : "MISMATCH");
  // Idle rest index (cursor 0), derived from the staged (mode,facing) as the tick computes it, vs the
  // oracle-staged $97D9[0]: GATO(m1,f1)->0x03 (gato_t3), Naga(m4,f0)->0x17 (bat8), Diablos(m1,f0)->0x00 (bat9).
  struct { int id, mode, facing, rest, ncell, gcov, gnb; const char* nm; } I[] = {
    { 0x92, 1, 1, 0x03, 12, -1, -1, "gato"    },   // GATO = type-2 (12-cell) -- rest only (sheet is the GATO fixture check)
    { 0x1E, 4, 0, 0x17,  4, 16, 16, "naga"    },   // Naga  = type-0 (4-cell); idle gathers 16/16 from her ROM sheet
    { 0x48, 1, 0, 0x00,  4, 10, 10, "diablos" },   // Diablos = type-0; idle gathers 10/10 from his ROM sheet (O6)
  };
  int iall = 1; char il[256]; p = snprintf(il, sizeof il, "enemystagecheck-idle:");
  for (int i = 0; i < 3; i++) {
    int r = CtBattleEnemyIdleRest(I[i].id, I[i].mode, I[i].facing);
    int ok = (r == I[i].rest);
    if (I[i].gcov >= 0) {   // enemies with a ROM sheet gather pin (Naga/Diablos)
      int nb = 0, cov = CtBattleEnemyIdleGather(I[i].id, I[i].mode, I[i].facing, I[i].ncell, &nb);
      ok = ok && (cov == I[i].gcov) && (nb == I[i].gnb);
      p += snprintf(il + p, sizeof il - p, " %s=0x%02X(%d/%d)", I[i].nm, r < 0 ? 0xFF : r, cov, nb);
    } else {
      p += snprintf(il + p, sizeof il - p, " %s=0x%02X", I[i].nm, r < 0 ? 0xFF : r);
    }
    iall &= ok;
  }
  printf("%s -> %s\n", il, iall ? "BYTE-EXACT" : "MISMATCH");
  return (all && iall) ? 0 : 1;
}
// ENEMY_BLOCK slot->WRAM offset (battle.c's own macro, mirrored here for the render side -- ROM CC/4700
// staging, FD/B438: $5FAD + slot*0x80; battle_scenario2.md T4.1).
#define CT_ENEMY_BLOCK(slot) (0x5FADu + (unsigned)(slot) * 0x80u)

// The Hetake is drawn by the generic enemy renderer (battleEnemyGenRender / battleDissolveRender's generic branch): its
// idle walk publishes poses 00 / 01 / 02 / 07 into $9907 (C1:1C69) like every other enemy's, and the generic chain
// (E4:F600 -> the E3 record -> the LZ sheet, the published pose, the live foot + $A4A4/$A4AF) is what the cartridge
// draws for any id (tools/enemy_cells_cmp.py).

// General enemy idle render (battle_facing_engine.md sec. 5), for every staged enemy id without a dedicated
// renderer: the published pose -> the E3 record -> tiles from the enemy's CT-LZ ROM sheet (battle_sheet_decomp.md) ->
// blit at the live foot with the ROM palette E4:0000 + rec[+2]*24. A cell word names a sheet tile in 11 bits
// (C1/1D4A), so a sheet may hold 0x800 tiles = 0x10000 bytes. battle_enemy_cells.md, Host drawing notes.
static struct { int id; int nbytes; uint8_t px[0x10000]; } ctEnemyShCache[8];   // per-slot ROM sheet
// The tile raster is per type: C1/1CBE indexes a 14-byte block at CC:F3B6 by type * $0E (+$0C = the words per row,
// +$0D = the rows). The cells come from CtBattleEnemyCells (battle_enemy_cells.md).
// The tile `src` of the enemy in `slot`: through the combatant's own sheet pointer when it names the ROM (battle.c
// CtBattleCmbRawSheetTile), else from the id's decompressed sheet. NULL: blank, or past the sheet.
static const uint8_t* g_bEnemyMem;                               // the page the enemies are being drawn from
static const uint8_t* battleEnemySheetTile(int slot, int id, int src) {
  if (src <= 0) return NULL;
  if (CtBattleCmbSheetRaw(g_bEnemyMem, 3 + slot)) return CtBattleCmbRawSheetTile(g_bEnemyMem, 3 + slot, src);
  if (ctEnemyShCache[slot].id != id || ctEnemyShCache[slot].nbytes <= 0) {   // (re)decompress once per id
    ctEnemyShCache[slot].id = id;
    ctEnemyShCache[slot].nbytes = CtBattleDecompressEnemySheet(id, ctEnemyShCache[slot].px,
                                                              (int)sizeof ctEnemyShCache[slot].px);
  }
  if (src >= ctEnemyShCache[slot].nbytes / 32) return NULL;
  return ctEnemyShCache[slot].px + src * 32;
}
// An enemy's tiles are what VRAM holds: the gather C1/1C4A builds a pose's tiles into the $7E OBJ mirror and only
// the NMI ships them (CF/E3F8 one group a call on `$A4`, CF/E481 the combatant `$9679`). This image is VRAM words
// $0000-$17FF for the fight: the field's at the entry, each upload's tiles, the effect's six OBJ sheets (CD/3ED2 to
// CD:1308's word). CT_BATTLE_OBJVRAM=0 draws from the sheets instead. battle_enemy_cells.md, Host drawing notes.
static uint16_t g_bObjVram[0x1800];
static uint8_t g_bObjVramDirty[0x1800];   // 1 = a word the fight's uploads wrote (the return gives those back)
static int g_bObjVramOn;
int g_fieldVramReal = 1;          // 0: a WRAM seed with no VRAM (CT_SEED_VRAM) -- the image is not the cartridge's
// A corpse's dissolve dithers its own mirror away (CD/010A on CE:F166[cmb]) and ships it level by level: after the 32nd
// its VRAM words (CE:F17C[cmb], CE:F156[type] bytes) and its mirror are blank, and an upload ships the blank mirror until
// a gather builds the combatant again (g_bObjBlankGen = the gather count at the dissolve's end; ~0 = not blank).
static uint32_t g_bObjBlankGen[11] = { ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u };
// One DMA run into the image as channel 7 ships it (`$4370` = 01, `$4371` = 18): `bytes` from `src` -- `$7E:addr`
// (mem) or the ROM's long address `rom` (a bank-C0+ offset) -- to VRAM word `vw`.
static void battleObjShip(const uint8_t* mem, int src, long rom, int vw, int bytes) {
  long rl = 0; const uint8_t* rr = rom >= 0 ? CtBattleRom(&rl) : NULL;
  for (int k = 0; k + 1 < bytes; k += 2) {
    const int a = vw + k / 2;
    if (a < 0 || a >= 0x1800) continue;
    uint8_t lo, hi;
    if (rom >= 0) { if (!rr) return; lo = CtRomByte(rr, 0x400000L, rom + k); hi = CtRomByte(rr, 0x400000L, rom + k + 1); }
    else { lo = mem[(src + k) & 0xFFFF]; hi = mem[(src + k + 1) & 0xFFFF]; }
    g_bObjVram[a] = (uint16_t)(lo | (hi << 8)); g_bObjVramDirty[a] = 1;
  }
}
// The PC seats' uploads, from their OBJ mirror (`$7E:64AD..`, which the gather C1/1C4A builds from the PC sheets, the
// ROM's: E4:2000[3 * id]) -- the ROM's DMA literally. MEASURED on the rule's cartridge, saves/gato_inbattle.state: each
// group's two runs (CC:F957 / CC:F95F from $7E to CC:F967 / CC:F96F, CC:F977 / CC:F97F bytes) equal VRAM there, every
// group. disasm/notes/battle_oam_build.md sec. 7.
static int battleObjRd16(const uint8_t* rr, long a) { return CtRomByte(rr, 0x400000L, a) | (CtRomByte(rr, 0x400000L, a + 1) << 8); }
static int battleObjPcRuns(const uint8_t* mem, int group, int cmb) {
  long rl = 0; const uint8_t* rr = CtBattleRom(&rl);
  if (!rr) return 0;
  if (group == 0) {                                               // CF/E404-E473 on `$A4` = 0: $64AD x $100 -> $0080,
    for (int r = 0; r < 2; r++) {                                 //   $66AD x $500 -> $0180 (the three seats)
      const int by = battleObjRd16(rr, ROM_OBJ_UPLOAD_BYTES + r * 8);
      if (r == 1 && !by) break;                                   // CF/E45B: no second run
      battleObjShip(mem, battleObjRd16(rr, ROM_OBJ_UPLOAD_SRC + r * 8), -1, battleObjRd16(rr, (long)ROM_OBJ_UPLOAD_VRAM + r * 8), by);
    }
    return 1;
  }
  // CF/E481-E50C: the combatant `$9679`'s two runs from the boot's tables $A654 / $A680 / $A6AC (+ $16 the second),
  // which CC/EF38-F026 fills for each combatant present (`$96F5`): a type-2 combatant's are fixed, else the lengths by
  // type (CC:F9DF / CC:F9E9) and the source and VRAM word by combatant (CC:F987 / CC:F99D, CC:F9B3 / CC:F9C9). MEASURED
  // on saves/gato_inbattle.state: seats 0 and 1 $64AD / $66AD -> $0080 / $0180 and $67AD / $69AD -> $0200 / $0300, $100
  // bytes each run; the absent seat 2 zeros. (The enemies' uploads are the image's own path below.)
  if (group == -1 && cmb >= 0 && cmb < 3) {
    const int type = mem[BR_CELL_LAYOUT + cmb];
    if (type >= 3 || !mem[BR_PRESENT + cmb]) return 1;                // CF/E497 `CMP #03 / BCS`; CC/EF3D: never filled
    for (int r = 0; r < 2; r++) {
      if (type == 2)                                              // CC/EF50-EF92 (combatant 3 only: $6BAD / $71AD) and
        battleObjShip(mem, r ? 0x72AD : 0x70AD, -1, r ? 0x0780 : 0x0680, r ? 0x500 : 0x100);   //   CC/EF94-EFCD, the rest
      else
        battleObjShip(mem, battleObjRd16(rr, ROM_CMB_UPLOAD_SRC + r * 0x16 + cmb * 2), -1, battleObjRd16(rr, ROM_CMB_UPLOAD_VRAM + r * 0x16 + cmb * 2),
                      battleObjRd16(rr, ROM_CMB_UPLOAD_BYTES + r * 0x0A + type * 2));
    }
    return 1;
  }
  return 0;
}
// A corpse's dissolve, level by level (CD/00C4-0107): each level CD/010A ANDs one pixel of every tile of the corpse's
// own runs in its mirror (CE:F166[cmb] + CE:F192[type * 8 + run * 4]: offset, count of $20-byte tiles; type 2 in cmb 6
// takes type 5's, CD/0113-011C) twice -- the call's `$CCFF += CE:EFEA[$CD01 & 7]`, the word mask CE:F1C2[v & 7] into
// row (v & 0x38) >> 3 of planes 0-1 and of planes 2-3 (CD/0121-0197) -- then CD/3ED2 ships the region (CE:F17C[cmb],
// CE:F156[type] bytes) in packets of $400 (`$CE0F` clear) or $1000 bytes, one an NMI (CD/3EF8-3F8F: `$CA27` / `$CA2A`
// step by the packet). `levels` = the levels the NMI has shipped whole, `pkt` = the packets of the next one shipped:
// each own tile of the image takes the ANDs of every call its packet has shipped. The ANDs are cumulative, so the tile
// is the gathered one ANDed again whatever an upload put back. battle_dissolve.md "2026-12-14", battle_oam_build.md
// sec. 9.
static void battleObjDissolveLevels(const uint8_t* mem, int cmb, int levels, int pkt) {
  long rl = 0; const uint8_t* rr = CtBattleRom(&rl);
  int vw = 0, by = 0;
  if (!rr || cmb < 3 || cmb >= 11 || levels < 0 || !CtBattleDissolveRegion(cmb, mem[BR_CELL_LAYOUT + cmb] & 7, &vw, &by)) return;
  const int chunk = mem[BR_VRAM_POST_WIDE] ? 0x1000 : 0x400;               // CD/3EF8 `LDA $CE0F / BEQ`
  const int stepv = CtRomByte(rr, 0x400000L, ROM_DISSOLVE_STEPS + (mem[BR_DISSOLVE_STEP_SEL] & 7));   // CD/0121-012B
  uint16_t mask[2 * BT_DISSOLVE_LEVELS]; int row[2 * BT_DISSOLVE_LEVELS];
  uint8_t v = 0;                                                  // CD/00C7 `STZ $CCFF`
  for (int k = 0; k < 2 * BT_DISSOLVE_LEVELS; k++) {
    v = (uint8_t)(v + stepv);
    mask[k] = (uint16_t)battleObjRd16(rr, ROM_DISSOLVE_MASKS + 2 * (v & 7));   // CD/0135-013E
    row[k] = (v & 0x38) >> 3;                                     // CD/0141-0146 (bytes / 2: the row's word)
  }
  int t = mem[BR_CELL_LAYOUT + cmb];
  if (t == 2 && cmb == 6) t = 5;                                  // CD/0113 CMP #02 / CPX #0006 / LDA #05
  for (int run = 0; run < 2; run++) {
    const long e = ROM_DISSOLVE_RUNS + (long)((t * 8) & 0xFF) + run * 4;  // CD/0156-016E
    const int off = battleObjRd16(rr, e), cnt = battleObjRd16(rr, e + 2);
    for (int k = 0; k < cnt; k++) {
      const int b = off + k * 0x20, w0 = vw + b / 2;              // the tile's byte in the region, its VRAM word
      if (w0 < vw || w0 + 16 > vw + by / 2 || w0 + 16 > 0x1000) continue;
      int lv = levels + (b / chunk < pkt ? 1 : 0);
      if (lv > BT_DISSOLVE_LEVELS) lv = BT_DISSOLVE_LEVELS;
      for (int c = 0; c < 2 * lv; c++) {                          // CD/017F-018C: planes 0-1, then 2-3 at +$10
        g_bObjVram[w0 + row[c]] &= mask[c]; g_bObjVram[w0 + 8 + row[c]] &= mask[c];
        g_bObjVramDirty[w0 + row[c]] = g_bObjVramDirty[w0 + 8 + row[c]] = 1;
      }
    }
  }
}
static int16_t g_bObjPoseUp[11];                           // the pose whose tiles the image holds, per combatant (an enemy's); -1: the fight's
                                                           //  opening one, whose tiles the field had left there
static void battleObjUpload(const uint8_t* mem, int group, int cmb) {
  if (!g_bObjVramOn || !mem) return;
  { static int tr = -1; if (tr < 0) { const char* e = getenv("CT_BATTLE_OBJVRAMTRACE"); tr = (e && *e) ? 1 : 0; }
    if (tr) { fprintf(stderr, group == -3 || group == -5 ? "objvram %s %04X pub" : "objvram %s %d pub", group == -3 ? "sheet" : group == -5 ? "level" : group == -2 ? "dissolve" : group >= 0 ? "group" : "cmb", group >= 0 ? group : cmb);
              for (int c = 3; c < 11; c++) fprintf(stderr, " %02X", mem[BR_PUBLISHED_POSE + c]);
              fprintf(stderr, " staged"); for (int s = 0; s < 8; s++) fprintf(stderr, "%d", mem[BR_ENEMY_STAGE_REC + s * 12 + 6] == 0);
              fprintf(stderr, " type"); for (int c = 3; c < 11; c++) fprintf(stderr, "%d", mem[BR_CELL_LAYOUT + c] & 7);
              fprintf(stderr, "\n"); } }
  if (group == -4) {                                              // the boot NMI's step machine (`$98CA`, CC/E000)
    // MEASURED on the rule's cartridge (saves/battle_re/gato_wait.state, `100:8` then idle; --peek PEEK_SHOTS): `$98CA`
    // 01 02 03 04 on shots 276-279, D1/5E82 at word $0020 and D1/5EC2 at $0060 from shot 277, D1/5F02 at $0120 / $0160
    // from 278, the sheet $7E:2D00 at $1800 from 279 (step 3, CtBattleBootSheetFrame): steps 1 and 2 two and one frame
    // before it.
    if (cmb == 1) {                                               // CC/E047-E0A1 (after FF:8C60 x $1000 -> $5800, BG)
      battleObjShip(mem, 0, ROM_BRACKET_TILES, 0x0060, 0x40);             //   the selection bracket's corner, names 06 07
      battleObjShip(mem, 0, ROM_BATTLE_SHADOW_TILE, 0x0020, 0x40);             //   the ground shadow, names 02 03
    } else if (cmb == 2) {                                        // CC/E0EB-E147 (between the strip's BG uploads)
      battleObjShip(mem, 0, ROM_BLANK_UI_TILES, 0x0160, 0x40);             //   names 16 17
      battleObjShip(mem, 0, ROM_BLANK_UI_TILES, 0x0120, 0x40);             //   names 12 13
      battleObjShip(mem, 0, ROM_HAND_TILES_TOP, 0x0000, 0x40);             // CC/E1A9 JSR CC/E22E: the target hand, names 00 01
      battleObjShip(mem, 0, ROM_HAND_TILES_BOTTOM, 0x0100, 0x40);             //   ...and 10 11
    }
    return;
  }
  if (battleObjPcRuns(mem, group, cmb)) return;
  if (group == -3) {                                              // an effect sheet: CD/3ED2, $7E:2D00 -> word `cmb`
    for (int k = 0; k < 0x200; k++) {
      int a = cmb + k;
      if (a < 0 || a >= 0x1800) continue;
      g_bObjVram[a] = (uint16_t)(mem[0x2D00 + 2 * k] | (mem[0x2D01 + 2 * k] << 8)); g_bObjVramDirty[a] = 1;
    }
    return;
  }
  if (group == -5) {                                              // a dissolve's level packets, as the NMI shipped them
    battleObjDissolveLevels(mem, cmb & 0xFF, (cmb >> 8) & 0xFF, (cmb >> 16) & 0xFF);
    return;
  }
  if (group == -2) {                                              // a dissolve's end
    // CD/3ED2 ships the whole region (CE:F17C[cmb], CE:F156[type] bytes) from the mirror, but CD/010A dithered only the
    // corpse's own tiles in it: the neighbours' tiles in the same run go out as their gathers left them. MEASURED on the
    // rule's cartridge, playthrough leg 102 (the Reptites' fight): cmb 3's region (words $0400-$05FF) holds cmb 4's tiles
    // from $0480; cmb 3 dissolves on f12061-f12125 and cmb 4, alive, is on every picture after it (553 px, f12300).
    int vw = 0, by = 0;
    if (cmb < 3 || cmb >= 11 || !CtBattleDissolveRegion(cmb, mem[BR_CELL_LAYOUT + cmb] & 7, &vw, &by)) return;
    // ...and the corpse's own tiles are a fixed layout of its type: CD/010A clears the tiles of two runs, CE:F192 +
    // type * 8 (the mirror offset from CE:F166[cmb]; type 2 in cmb 6 takes type 5's, CD/0113-011C), shipped by CD/3ED2
    // to CE:F17C[cmb] + offset / 2. battle_dissolve.md, Host drawing notes.
    { long rl = 0; const uint8_t* rr = CtBattleRom(&rl);
      int t = mem[BR_CELL_LAYOUT + cmb];
      if (t == 2 && cmb == 6) t = 5;                              // CD/0113 CMP #02 / CPX #0006 / LDA #05
      for (int run = 0; rr && run < 2; run++) {
        long e = ROM_DISSOLVE_RUNS + (long)((t * 8) & 0xFF) + run * 4;
        int off = CtRomByte(rr, 0x400000L, e) | (CtRomByte(rr, 0x400000L, e + 1) << 8);
        int cnt = CtRomByte(rr, 0x400000L, e + 2) | (CtRomByte(rr, 0x400000L, e + 3) << 8);
        for (int k = 0; k < cnt; k++) {
          int w0 = vw + (off + k * 0x20) / 2;
          if (w0 < vw || w0 + 16 > vw + by / 2 || w0 + 16 > 0x1000) continue;
          for (int q = 0; q < 16; q++) { g_bObjVram[w0 + q] = 0; g_bObjVramDirty[w0 + q] = 1; }
        }
      } }
    g_bObjBlankGen[cmb] = CtBattleGatherGen(cmb);
    return;
  }
  int lo[2] = { 0, 0 }, hi[2] = { 0, 0 }, nr = 0;
  for (int k = group; group >= 0 && k < 8; k += 4) {              // the group's two runs (CF/E414 / CF/E445)
    int vw = 0, by = 0;
    if (CtBattleObjUploadRun(k, &vw, &by) && by > 0) { lo[nr] = vw * 2; hi[nr] = vw * 2 + by; nr++; }
  }
  // CF/E3F8 ships its runs whole from the mirror, which the boot zeroed (CF/FB92-FB9C): a word no gather wrote goes
  // out as 0. Groups 1-3 are the enemies' runs alone ($0400-$0BFF, CE:F17C); group 0 (the PC seats) and a fight with a
  // staged type-3 combatant are left as they were. battle_enemy_cells.md, Host drawing notes.
  if (group >= 1) {
    int t3 = 0;
    for (int c = 3; c < 11; c++) if (mem[BR_ENEMY_STAGE_REC + (c - 3) * 12 + 6] == 0 && (mem[BR_CELL_LAYOUT + c] & 7) == 3) t3 = 1;
    for (int r = 0; r < nr && !t3; r++)
      for (int b = lo[r]; b < hi[r] && b + 1 < (int)sizeof g_bObjVram; b += 2) { g_bObjVram[b >> 1] = 0; g_bObjVramDirty[b >> 1] = 1; }
  }
  const uint8_t* keep = g_bEnemyMem; g_bEnemyMem = mem;
  for (int c = 3; c < 11; c++) {
    if (cmb >= 0 && c != cmb) continue;
    int slot = c - 3;
    if (mem[BR_ENEMY_STAGE_REC + slot * 12 + 6] != 0) continue;               // no enemy staged in the slot
    int type = mem[BR_CELL_LAYOUT + c] & 7, pose = mem[BR_PUBLISHED_POSE + c];
    if (type >= 3 || pose == 0xFF) continue;                      // nothing gathered (C1/1C50-1C54)
    if (g_bObjBlankGen[c] != ~0u) {                               // a dissolved corpse: its mirror stays blank...
      if (g_bObjBlankGen[c] == CtBattleGatherGen(c)) continue;
      g_bObjBlankGen[c] = ~0u;                                    //   ...until it is gathered again
    }
    int id = mem[BR_ENEMY_BLOCK + slot * 0x80];
    int16_t vt[128]; uint16_t wd[128];
    int n = CtBattleEnemyGatherTiles(c, id, pose, type, vt, wd, 128);
    for (int i = 0; i < n; i++) {
      int b = vt[i] * 32;
      if (b < 0 || b + 32 > (int)sizeof g_bObjVram) continue;
      if (group >= 0 && !((b >= lo[0] && b < hi[0]) || (nr > 1 && b >= lo[1] && b < hi[1]))) continue;
      g_bObjPoseUp[c] = (int16_t)pose;
      uint8_t t[32]; memset(t, 0, sizeof t);
      int src = wd[i] & 0x07FF;
      const uint8_t* p = src ? battleEnemySheetTile(slot, id, src) : NULL;
      if (p) { if (wd[i] & 0x4000) for (int k = 0; k < 32; k++) t[k] = ctAnimengRev8(p[k]); else memcpy(t, p, 32); }
      for (int k = 0; k < 16; k++) { g_bObjVram[vt[i] * 16 + k] = (uint16_t)(t[2 * k] | (t[2 * k + 1] << 8)); g_bObjVramDirty[vt[i] * 16 + k] = 1; }
    }
  }
  g_bEnemyMem = keep;
}
void battleObjVramEnter(void) {                            // C0/0918's save: the field's VRAM under the fight
  static int off = -1; if (off < 0) { const char* e = getenv("CT_BATTLE_OBJVRAM"); off = (e && *e == '0') ? 1 : 0; }
  g_ctBattleObjUploadHook = battleObjUpload;
  memcpy(g_bObjVram, g_fieldVram, sizeof g_bObjVram); memset(g_bObjVramDirty, 0, sizeof g_bObjVramDirty);
  for (int c = 0; c < 11; c++) { g_bObjBlankGen[c] = ~0u; g_bObjPoseUp[c] = -1; }
  g_bObjVramOn = !off && g_fieldVramReal;
}
const uint16_t* CtBattleObjVramImage(void) { return g_bObjVramOn ? g_bObjVram : NULL; }   // (the pieces check)
void battleObjVramLeave(void) {                            // the return: those words are the field's again
  if (!g_bObjVramOn) return;
  for (int k = 0; k < 0x1800; k++) if (g_bObjVramDirty[k]) { g_fieldVram[k] = g_bObjVram[k]; fieldLowKnown(k, 1, 1); }
  g_bObjVramOn = 0;
}
static int battleEnemyPoseBlitT(CtFramePieces* fp, int slot, int id, int poseIdx, int type,
                                int footX, int footY, const uint16_t* palw) {
  CtEnemyCell cells[24];
  int ncell = CtBattleEnemyCells(3 + slot, id, poseIdx, type, cells, 24);
  if (ncell <= 0) return 0;
  // CT_BATTLE_CELLTRACE: the cells an enemy is drawn with, whenever they change -- `(x,y)=name` per cell, the OAM
  // the cartridge's shadow $0700 holds for the same combatant (tools/ct.py oam on a --peek .oam).
  if (getenv("CT_BATTLE_CELLTRACE")) {
    static char last[8][600]; char cur[600]; int p = 0;
    p += snprintf(cur, sizeof cur, "id=%02X type=%d pose=%02X foot=(%d,%d)", id, type, poseIdx, footX, footY);
    for (int c = 0; c < ncell && p < 520; c++)
      p += snprintf(cur + p, sizeof cur - (size_t)p, " (%02X,%02X)=%02X", (footX + cells[c].dx) & 0xFF,
                    (footY + cells[c].dy) & 0xFF, cells[c].name);
    if (slot >= 0 && slot < 8 && strcmp(cur, last[slot])) {
      snprintf(last[slot], sizeof last[slot], "%s", cur);
      fprintf(stderr, "enemycells slot%d %s\n", slot, cur);
      if (getenv("CT_BATTLE_CELLWORDS"))                          // ...and each cell's four tile words (TL TR BL BR)
        for (int c = 0; c < ncell; c++)
          fprintf(stderr, "  cell%d name=%02X words %04X %04X %04X %04X\n", c, cells[c].name,
                  cells[c].w[0], cells[c].w[1], cells[c].w[2], cells[c].w[3]);
    }
  }
  if (!CtBattleCmbSheetRaw(g_bEnemyMem, 3 + slot)) {
    battleEnemySheetTile(slot, id, 1);                           // (the id's sheet: decompressed once)
    if (ctEnemyShCache[slot].nbytes <= 0) return 0;
  }
  for (int c = ncell - 1; c >= 0; c--) {                         // high cell first (SNES low oidx on top)
    g_bRunAt = c;
    static uint8_t cellw[0x22][32];
    static const int vtb[4] = { 0x00, 0x01, 0x10, 0x11 };        // TL TR / BL BR
    memset(cellw, 0, sizeof cellw);
    if (g_bObjVramOn && type < 3) {                              // the tiles VRAM holds under the cell's OAM names
      for (int i = 0; i < 4; i++) {
        int nm = cells[c].name + vtb[i];
        if (nm < 0 || nm >= 0x100) continue;
        for (int k = 0; k < 16; k++) { uint16_t v = g_bObjVram[nm * 16 + k]; cellw[vtb[i]][2 * k] = (uint8_t)v; cellw[vtb[i]][2 * k + 1] = (uint8_t)(v >> 8); }
      }
      battleBlitCellEB60(fp, cellw, 0x22, 0, footX + cells[c].dx, footY + cells[c].dy, palw);
      bpFigure(fp, 0x100 + id, g_bObjPoseUp[3 + slot] < 0 ? poseIdx : g_bObjPoseUp[3 + slot], c);
      continue;
    }
    for (int i = 0; i < 4; i++) {
      uint16_t w = cells[c].w[i]; int src = w & 0x07FF;
      // (a type-3 combatant's tiles are the staging's, which this image does not keep -- but a word the fight wrote is
      //  known: its dissolve's blank region, CD/010A's layout, shipped by CD/3ED2. The cells over it show what VRAM holds.)
      { const int nm = cells[c].name + vtb[i];
        if (g_bObjVramOn && nm >= 0 && nm < 0x100 && g_bObjVramDirty[nm * 16]) {
          for (int k = 0; k < 16; k++) { uint16_t v = g_bObjVram[nm * 16 + k]; cellw[vtb[i]][2 * k] = (uint8_t)v; cellw[vtb[i]][2 * k + 1] = (uint8_t)(v >> 8); }
          continue; } }
      const uint8_t* t = battleEnemySheetTile(slot, id, src);   // word 0 = blank
      if (!t) continue;
      if (w & 0x4000) for (int k = 0; k < 32; k++) cellw[vtb[i]][k] = ctAnimengRev8(t[k]);   // H-flip (C0/FD00)
      else            memcpy(cellw[vtb[i]], t, 32);
    }
    battleBlitCellEB60(fp, cellw, 0x22, 0, footX + cells[c].dx, footY + cells[c].dy, palw);
    bpFigure(fp, 0x100 + id, poseIdx, c);
  }
  return 1;
}
// The afterimage's copies are the last OAM of their combatant's entry (CF/E909 -> CF/E92C, after the shadow
// CF/EA8A). g_bTrailMode 1: the copies alone; 2: everything but them; 0: both. battle_afterimage.md, Host drawing
// notes.
static int g_bTrailMode;
// The afterimage of an enemy (CF/E92C, battle.c battleTrailCompose), as the PCs': the combatant's current cells four
// more times at the recorded points (the foot + `$A4A4` / `$A4AF`), behind the body, painted oldest first. The arm
// `A4 rr dd` (C1/691B) serves any combatant. battle_afterimage.md.
static void battleEnemyTrail(CtFramePieces* fp, const CtBattleHost* h, int slot, int id, int pose, int etype, const uint16_t* pal) {
  const int c = 3 + slot;
  if (!h || !h->trailShown[c] || g_bTrailMode == 2) return;
  for (int k = 3; k >= 0; k--) { g_bRunSlot = k; BPCLS_CALL(CT_BPCLS_TRAIL, battleEnemyPoseBlitT(fp, slot, id, pose, etype, h->trailXShown[c][k], h->trailYShown[c][k], pal)); }
  g_bRunSlot = 0;
}
static void battleEnemyGenRender(CtFramePieces* fp, const uint8_t* mem, const CtBattleHost* h) {
  if (!fp || !mem || !h) return;
  g_bEnemyMem = mem;
  for (int slot = 0; slot < 8; slot++) {
    if (BATTLE_ZSKIP(3 + slot)) continue;                        // Z-sorted walk (slot -> cmb 3+slot)
    const uint8_t* rec = mem + 0x29BF + slot * 12;
    if (rec[6] != 0) continue;                                   // slot not staged
    int id = mem[BR_ENEMY_BLOCK + slot * 0x80 + 0];                      // enemy block+0 = id (stageAll)
    // The cell layout is the published type, not the record byte. The staging reads it once (`CC/EA70 LDA $29C6,X /
    // AND #07 / STA $967C,Y`, Y = the combatant), and the end-of-battle survivor pass rewrites the record byte
    // (`C1/B3E3 LDA $29C6,Y / AND #40 / ORA #40 / STA $29C6,Y`), so `$29C6,X & 7` reads 0 from then on.
    const int etype = mem[BR_CELL_LAYOUT + 3 + slot] & 7;
    // No id has a renderer of its own (GATO's went 2026-12-10, docs/ROADMAP.md B6): the formation's slot is data (the
    // op-0x83 loader stores (op2 & 0x7F) + 1 into $0D00,X, C0/47A3-47C6, and the staging turns it into `slot = op2 - 3`,
    // C0/0557-056E), and every id goes through this id-driven ROM chain (E4:F600 + id*0x10 -> the E3 record -> the
    // CT-LZ sheet -> E4:0000 + rec[+2]*24).
    if (getenv("CT_BATTLE_PALTRACE") && h->mvInited && h->frames % 30 == 0)
      fprintf(stderr, "enemypal f%d slot%d id=%02X AF02=%02X dissolve=%d shown=%02X def=%02X live=%02X flashing=%d row4=%04X\n",
              h->frames, slot, id, mem[BR_ENEMY_ALIVE_ID + slot], h->dissolveActive[slot], h->objPalShown[3 + slot], BT_OBJPALDEF(h, 3 + slot),
              BT_OBJPAL(h, 3 + slot), battleEnemyFlashing(h, 3 + slot),
              h->fxCgram[(128 + 64 + 1) * 2] | (h->fxCgram[(128 + 64 + 1) * 2 + 1] << 8));
    // A dissolving corpse is battleDissolveRender's. Anything else that is present is drawn, on the alive list or off
    // it: the compose's gate is the presence byte alone (FE845 `LDA $96E9,Y / BEQ`); `$AF02` is the target lists'.
    // battle_enemy_cells.md, Host drawing notes.
    if (mem[BR_ENEMY_ALIVE_ID + slot] == 0xFF && h->dissolveActive[slot]) continue;   // (OFF THE LIST, STILL THERE)
    // The pose on screen is the published one, $9907+cmb (C1/1C66): the idle walk's (battle.c battleIdleWalk) or the
    // boot's (C1/34BA); a raw WRAM seed render (mvInited = 0) reads the seed's own $9907. A type-3 combatant never
    // changes pose (C1/1C4A `LDA $967C,X / CMP #03 / BEQ RTS`): it stays the staging's (CC:E366, $9907,X = 00).
    // battle_enemy_cells.md, Host drawing notes.
    int pub = mem[BR_PUBLISHED_POSE + 3 + slot];
    int rest = etype == 3 ? pub : h->mvInited ? BT_IDLEPUB(h, slot) : pub;
    // The acting enemy's cells come from the live anim script (battle_enemy_anim_script.md), so an enemy with no
    // dedicated renderer animates its attack too.
    if (etype != 3 && h->ascOn && h->ascPmPose[3 + slot] >= 0) {
      uint16_t gp[16];
      if (CtBattleEnemyPalRom(id, gp) && etype <= 3) {
        battleEnemyPalTail(h, 3 + slot, gp);
        const uint16_t* gw = battleEnemyFlashing(h, 3 + slot) ? battleFlashPalFor(h, 3 + slot) : gp;
        int gx, gy, gdx, gdy;
        gx = 16 * rec[0] + rec[2]; gy = 16 * rec[1] + rec[3];
        battleEnemyLiveDelta(mem, h, slot, &gdx, &gdy);
        gx += gdx + battleHopX(h, 3 + slot); gy += gdy + battleHopY(h, 3 + slot);
        battleEnemyTrail(fp, h, slot, id, h->ascPmPose[3 + slot], etype, gw);   // (behind the body: OAM after it)
        if (g_bTrailMode == 1) continue;                 // (the entry's trail pass: the copies alone)
        if (battleEnemyPoseBlitT(fp, slot, id, h->ascPmPose[3 + slot], etype, gx, gy, gw))
          { battleEnemyPoseTrace(h, "asc", h->mvFacing[slot], h->ascPmPose[3 + slot], gx, gy); continue; }
      }
    }
    if (rest == 0xFF) continue;
    if (etype > 3) continue;                              // types 0-3: CtBattleEnemyCells
    uint16_t palw[16];
    if (!CtBattleEnemyPalRom(id, palw)) continue;
    battleEnemyPalTail(h, 3 + slot, palw);
    uint16_t fpal[16];                                           // the live CGRAM page (the run-off's fade)
    const uint16_t* pw = battleEnemyFlashing(h, 3 + slot) ? battleFlashPalFor(h, 3 + slot) : battleFleeObjPal(h, 3 + slot, palw, fpal);   // hurt-flash swap (P3)
    int footX, footY, ldx, ldy;                                  // live foot = staged 16*rel+fine + walk delta
    footX = 16 * rec[0] + rec[2]; footY = 16 * rec[1] + rec[3];
    battleEnemyLiveDelta(mem, h, slot, &ldx, &ldy);
    footX += ldx + battleHopX(h, 3 + slot); footY += ldy + battleHopY(h, 3 + slot);
    battleEnemyTrail(fp, h, slot, id, rest, etype, pw);
    if (g_bTrailMode == 1) continue;                     // (the entry's trail pass: the copies alone)
    if (battleEnemyPoseBlitT(fp, slot, id, rest, etype, footX, footY, pw))
      battleEnemyPoseTrace(h, "idle", h->deadStanding[slot] ? 1 : h->mvFacing[slot], rest, footX, footY);
  }
}

// One absolute-position 16x16-OBJ placement, used by the generic death-dissolve compositor below (both
// GATO's 12 independent stance OBJs and a Hetake's 4 anchor-relative idle cells normalize to this).
typedef struct { int16_t x; uint8_t y; uint16_t tile; } CtDissolveCell;

// The death recolor is the live OBJ palette the corpse's $993C names (battle_death_dissolve_gate.md part 5): CF/FE20
// moves the enemy to OBJ palette 4 and CD/00A5's record reddens it (FD:E989). Read from the uploaded CGRAM
// (h->fxCgram), the row from $993C as the compose read it (h->objPalShown).
static void battleDissolveLivePal(const CtBattleHost* h, int cmb, uint16_t* out) {
  int row = ((h->mvInited ? h->objPalShown[cmb] : BT_OBJPAL(h, cmb)) >> 1) & 7;   // $993C,X as shown (palette bits x2)
  for (int i = 0; i < 16; i++) {
    int c = (128 + row * 16 + i) * 2;
    out[i] = (uint16_t)(h->fxCgram[c] | (h->fxCgram[c + 1] << 8));
  }
}

// The dither, as CD/00CA's level loop clears the corpse's mirror: CD/00C7 `STZ $CCFF`, then two CD/010A calls a level
// (CD/00CA, CD/00CD), each `$CCFF += CE:EFEA[$CD01 & 7]` (CD/0121-012F; CD/00A0 set $CD01 = 7: step 0x17) and, in
// every tile of the corpse (CE:F192's ranges, 0x20 apart), the word mask CE:F1C2[v & 7] ANDed into the row
// (v >> 3) & 7 of planes 0-1 and 2-3 (CD/0132-0197): one pixel a call. D[y][x] = the level whose call clears (x, y),
// so a pixel stands while D >= the level; 32 levels x 2 calls clear all 64.
static void battleDissolveMatrix(const uint8_t* mem, uint8_t D[8][8]) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  memset(D, 0xFF, 64);
  int stepv = CtRomByte(rom, 0x400000L, ROM_DISSOLVE_STEPS + (mem ? (mem[BR_DISSOLVE_STEP_SEL] & 7) : 7));
  uint8_t v = 0;
  for (int k = 0; k < 2 * BT_DISSOLVE_LEVELS; k++) {
    v = (uint8_t)(v + stepv);
    int m = CtRomByte(rom, 0x400000L, ROM_DISSOLVE_MASKS + 2 * (v & 7)), y = (v >> 3) & 7;   // the mask's low byte (plane 0)
    for (int x = 0; x < 8; x++)
      if (!(m >> (7 - x) & 1) && D[y][x] == 0xFF) D[y][x] = (uint8_t)(k >> 1);
  }
}
// Generic death-dissolve compositor (battle_dissolve.md part 2): the last-alive pose cells in the corpse's palette
// `pal4`, each pixel gated on the dither D[y][x] >= step (battleDissolveMatrix; negative = the whole sprite).
// A level ships in packets, one an NMI (CD/3ED2): the tiles of the `pkt` packets already shipped show it, the others
// the level before; `pktTiles` = a packet's tiles (32 or 128).
static void battleDissolveBlitCells(CtFramePieces* fp, const CtDissolveCell* cells, int ncell, int step,
                                    const uint8_t (*tiles)[32], int ntile, const uint16_t* pal4, int pkt, int pktTiles,
                                    const uint8_t (*D)[8]) {
  for (int c = 0; c < ncell; c++) {
    int ti0 = cells[c].tile;
    g_bRunAt = ncell - 1 - c;                          // (the list is the cells back to front)
    bpBegin(fp, cells[c].x, cells[c].y, 16, CT_PIECE_QUADS, 0, 0, pal4);   // the corpse's live OBJ palette (battleDissolveLivePal)
    for (int cy = 0; cy < 2; cy++)
      for (int cx = 0; cx < 2; cx++) {
        int ti = ti0 + cx + 0x10 * cy;
        if (ti < 0 || ti >= ntile) continue;
        const int lv = (step >= 0 && pkt > 0 && pktTiles > 0 && ti / pktTiles < pkt) ? step + 1 : step;   // (A LEVEL IN PACKETS)
        const uint8_t* t = tiles[ti];
        for (int yy = 0; yy < 8; yy++) {
          int p0 = t[yy*2], p1 = t[yy*2+1], p2 = t[16+yy*2], p3 = t[16+yy*2+1];
          for (int xx = 0; xx < 8; xx++) {
            int b = 7 - xx;
            int v = ((p0>>b)&1) | (((p1>>b)&1)<<1) | (((p2>>b)&1)<<2) | (((p3>>b)&1)<<3);
            if (v == 0) continue;                          // CGRAM index 0 = transparent
            if (D[yy][xx] < lv) continue;                  // this pixel already dither-cleared
            bpPix(cells[c].x + cx*8 + xx, cells[c].y + cy*8 + yy, v);
          }
        }
      }
    bpEnd();
  }
}

// Death dissolve render (battle_dissolve.md T2/part 2): for every enemy slot with an active dissolve (battle.c
// battleAdvanceDissolves/battleApplyDamage), draw its corpse via the compositor above, dispatched by the surviving id
// byte (battleApplyDamage never clears block+0): the pose held at death through the generic cell chain.
static void battleDissolveRender(CtFramePieces* fp, const uint8_t* mem, const CtBattleHost* h) {
  if (!fp || !mem || !h) return;
  for (int slot = 0; slot < 8; slot++) {
    if (BATTLE_ZSKIP(3 + slot)) continue;                 // Z-sorted walk (slot -> cmb 3+slot)
    if (!h->dissolveActive[slot]) continue;
    // A fallen enemy listed again is the combatant, not a corpse: C1/86BC-86C3 `$AF02,X := $AF0D,X` relists it for its
    // block-2 counter, and the compose draws its live pose (battleEnemyGenRender). battle_counter_gating.md.
    if (mem[BR_ENEMY_ALIVE_ID + slot] != 0xFF) continue;
    int step = h->dissolveStepShown[slot];          // the level the NMI uploaded (CD/3ED2), not the routine's live one
    uint8_t id = mem[CT_ENEMY_BLOCK(slot) + 0];
    // (GATO had a branch of his own here that dissolved the captured stance, src/data/battle_stance.h. On the
    // cartridge he never dissolves: his staged record's +7 bit 6 takes CF/FE48 to FE7E, the corpse stays as it stood
    // (battle-gato-death-skips-the-death-routine-no-sound). A dissolve reaches the general path below, as any enemy's.)
    if (mem[BR_ENEMY_STAGE_REC + slot * 12 + 6] == 0 && (mem[BR_CELL_LAYOUT + 3 + slot] & 7) <= 3) {
      // Generic enemy (battle_facing_engine.md sec. 5): dissolve the pose held at death with the cells the live renderer
      // draws it with: the published type ($967C+cmb, CC/EA70; see battleEnemyGenRender) through CtBattleEnemyCells,
      // types 0-3. The pose held at death is the published pose ($9907+cmb) at the death frame, latched by the death
      // site (battle.c idleDeathPose; FF = no latch -> the live published pose). A seed render reads the seed's $9907.
      int etype = mem[BR_CELL_LAYOUT + 3 + slot] & 7;
      int pose = !h->mvInited ? mem[BR_PUBLISHED_POSE + 3 + slot]
               : (h->idleDeathPose[slot] != 0xFF) ? h->idleDeathPose[slot] : BT_IDLEPUB(h, slot);
      // ...with the fight's VRAM image the corpse is laid out as the compose lays it, from `$9907` (the dx,dy table the
      // last gather wrote, CF/EB94), over the tiles that gather's upload left in VRAM.
      if (h->mvInited && g_bObjVramOn && etype < 3) pose = BT_IDLEPUB(h, slot);
      if (pose == 0xFF) continue;
      CtEnemyCell ec[24];
      int ncell = CtBattleEnemyCells(3 + slot, id, pose, etype, ec, 24);
      if (ncell <= 0) continue;
      g_bEnemyMem = mem;
      if (!CtBattleCmbSheetRaw(mem, 3 + slot)) {
        battleEnemySheetTile(slot, id, 1);                           // (the id's sheet: decompressed once)
        if (ctEnemyShCache[slot].nbytes <= 0) continue;
      }
      // scratch sheet in the combatant's own VRAM raster: cell c's tiles are N, N+1, N+0x10, N+0x11 for its OAM name N
      // (CC:FAF3 through CF/EB94), counted from its tile base CC:F941, so a big enemy's cells run on into the next
      // combatants' names and split over a level's packets. battle_enemy_cells.md, Host drawing notes.
      static uint8_t scratch[0x60][32];
      memset(scratch, 0, sizeof scratch);
      static const int vtb[4] = { 0x00, 0x01, 0x10, 0x11 };        // TL TR / BL BR (battleEnemyPoseBlitT's order)
      const uint8_t* rec = mem + 0x29BF + slot * 12;
      int footX = 16 * rec[0] + rec[2], footY = 16 * rec[1] + rec[3], ldx, ldy;
      battleEnemyLiveDelta(mem, h, slot, &ldx, &ldy);
      footX += ldx + battleHopX(h, 3 + slot); footY += ldy + battleHopY(h, 3 + slot);   // CF/EAE3 / CF/EAF8, as alive
      CtDissolveCell cells[24];
      for (int c = 0; c < ncell; c++) {
        int base = ec[c].name - ec[0].name;                       // (the cell's name, from the combatant's first)
        if (base < 0 || base + 0x11 >= 0x60) base = (c % 8) * 2 + 0x20 * (c / 8);
        // The corpse is the tiles its VRAM holds (the last upload's gather, AN ENEMY'S TILES ARE WHAT VRAM HOLDS above):
        // CD/010A dithers the mirror that holds them, CD/3ED2 ships it level by level.
        if (g_bObjVramOn && etype < 3) {
          for (int i = 0; i < 4; i++) {
            int nm = ec[c].name + vtb[i];
            if (nm < 0 || nm >= 0x100) continue;
            for (int k = 0; k < 16; k++) { uint16_t v = g_bObjVram[nm * 16 + k]; scratch[base + vtb[i]][2 * k] = (uint8_t)v; scratch[base + vtb[i]][2 * k + 1] = (uint8_t)(v >> 8); }
          }
          cells[ncell - 1 - c].x = (int16_t)(footX + ec[c].dx);
          cells[ncell - 1 - c].y = (uint8_t)(footY + ec[c].dy);
          cells[ncell - 1 - c].tile = (uint16_t)base;
          continue;
        }
        for (int i = 0; i < 4; i++) {
          uint16_t w = ec[c].w[i]; int src = w & 0x07FF;
          const uint8_t* t = battleEnemySheetTile(slot, id, src); // word 0 = blank
          if (!t) continue;
          if (w & 0x4000) for (int k = 0; k < 32; k++) scratch[base + vtb[i]][k] = ctAnimengRev8(t[k]);   // H-flip
          else            memcpy(scratch[base + vtb[i]], t, 32);
        }
        // high cell first, as the live renderer (SNES low oidx on top): fill the list in reverse
        cells[ncell - 1 - c].x = (int16_t)(footX + ec[c].dx);
        cells[ncell - 1 - c].y = (uint8_t)(footY + ec[c].dy);
        cells[ncell - 1 - c].tile = (uint16_t)base;
      }
      uint16_t livePal[16];
      battleDissolveLivePal(h, 3 + slot, livePal);
      uint8_t D[8][8]; battleDissolveMatrix(mem, D);
      battleDissolveBlitCells(fp, cells, ncell, step, scratch, 0x60, livePal, h->dissolvePktShown[slot],
                              mem[BR_VRAM_POST_WIDE] ? 0x80 : 0x20, (const uint8_t (*)[8])D);   // CD/3EF8: the packet $1000 or $400 bytes
    }
    // types above 3: not drawn (as in the alive render)
  }
}

// Crono's swing had a render of its own (battleAttackRender, with the crit's double-slash ladder), drawn from the pose
// battle.c's route selected. That route ran only for a physical with no script, which needs a missing ROM image; a PC
// physical runs its CE script on the interpreter and is drawn as a published pose. It went with src/data/battle_anim.h
// (ROADMAP D7).

// Marle's physical has no render of its own: a PC physical runs its CE script on the interpreter (battlePcAtkArm,
// actPhysScript), which poses her like any tech. The route that posed her from a captured trajectory when no script
// ran (ctMarleAtkTraj, src/data/battle_marleatk.h) was reached only without a ROM image and is gone with the table
// (ROADMAP D7; disasm/notes/battle_pc_physical_script.md).

// The rising damage-number popup (battle_actionfx.md item 2 + part 2): one 8x8 OBJ per digit, centred on the target's
// origin (battle.c battlePopupOrigin), y = restY + the popup animator CF/E781's rise (battle.c battlePopupRise).
// The digits' and the MISS glyph's tiles: OBJ 0x190 + k, the boot's strip CC/EE8F-EEB3 builds at $7E:2F00 -- sixteen
// 4bpp tiles, each the sixteen bytes of D1:4C80 + 16k (its low planes) and sixteen zeros (its high planes). k 0-9 are
// the digits, k 10-11 MISS (0x19A / 0x19B, battle_miss_evade.md sec. 2).
#define FX_GLYPH_MISS  10
#define FX_GLYPH_W     8                              // one 8x8 OBJ a glyph (sz 0)
static const uint8_t* battleFxGlyph(int k) {
  static uint8_t t[32];
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  for (int i = 0; i < 16; i++) { t[i] = CtRomByte(rom, 0x400000L, ROM_POPUP_GLYPHS + 16L * k + i); t[16 + i] = 0; }
  return t;
}
// The OBJ palette row `row` as the battle's NMI uploaded it (CF/E3C0; h->fxCgram).
static const uint16_t* battleFxObjRow(const CtBattleHost* h, int row) {
  static uint16_t w[16];
  for (int k = 0; k < 16; k++) w[k] = (uint16_t)(h->fxCgram[(128 + 16 * row + k) * 2] | (h->fxCgram[(128 + 16 * row + k) * 2 + 1] << 8));
  return w;
}
// One 8x8 4bpp OBJ tile blit at (x,y) in the palette `pal` (16 colours). idx 0 = clear. It is a column of the number's
// row of four (C1/5BFF-5CAB, thousands first; a MISS is two blanks, then 9A 9B: C1/5B7E-5B95), whose first stands at g_bGlyphX0.
static int g_bGlyphX0;
static void battleFxBlitTile(CtFramePieces* fp, const uint8_t* t, int x, int y, const uint16_t* pal) {
  g_bRunAt = (x - g_bGlyphX0) / FX_GLYPH_W;
  bpBegin(fp, x, y, 8, CT_PIECE_ROWS, 0, 0, pal);
  for (int yy = 0; yy < 8; yy++) {
    int b0 = t[yy * 2], b1 = t[yy * 2 + 1], b2 = t[16 + yy * 2], b3 = t[16 + yy * 2 + 1];
    for (int xx = 0; xx < 8; xx++) {
      int bit = 7 - xx;
      int v4 = ((b0 >> bit) & 1) | (((b1 >> bit) & 1) << 1) | (((b2 >> bit) & 1) << 2) | (((b3 >> bit) & 1) << 3);
      if (v4 == 0) continue;                          // CGRAM index 0 = transparent
      bpPix(x + xx, y + yy, v4);                        // OBJ pal0 (damage/MISS) or pal4 (restore), per $AD9E
    }
  }
  bpEnd();
}
// One number is one combatant's: the compose lays its row at the head of that combatant's entry (CF/E8D4 `JSR
// CF/EDB8` -> CF/EE9F, the four OAM entries of `$922D + 16 * cmb`), in front of its own combatant and behind every
// one before it in the sorted list. battleCombatantsRender calls this one slot at a time. battle_picture_lags.md.
// Within the row the entries go up from left to right: C1/5BFF-5CAB writes digit k to `$922D + 16 * cmb + 4k`, MISS the same
// (9A 9B are k = 2, 3), and CF/EEC3-EEE6 copies the four in that order. The walk paints back to front, so the last glyph
// first: the leftmost is the row's lowest entry, and the one a full line drops (battleObjCellLimits).
int g_bNoPopups;                                  // (the defeat's hold draws none)
static void battleFxPopupRender(CtFramePieces* fp, const CtBattleHost* h, int i) {
  if (!h || i < 0 || i >= CT_BATTLE_FX_POOL || g_bNoPopups) return;
  {
    const CtFxPopup* p = &h->popups[i];
    if (!p->active) return;
    int dy = p->rise;                                // CF/E781's steps so far (battle.c battlePopupRise: D1/5E10, or
    int y = p->restY + dy;                            //   D1/5E49 on a row whose $A0DC is set -- the MP restore's)
    g_motOwn = g_mot ? CtMotSprite(g_mot, 0x31000 + i, p->centerX, y) : CT_MOT_FIXED;   // (the frames between: it rises)
    // battle_miss_evade.md sec. 2: a miss popup (kind 1) draws the 2-tile "MISS" glyph (OBJ tiles 0x19A/0x19B, pal0)
    // instead of digits, with the same anchor, rise arc and life.
    if (p->kind == 1) {
      int leftX = p->centerX - (2 * FX_GLYPH_W) / 2;
      if (getenv("CT_FX_DEBUG")) fprintf(stderr, "[fxpopup] slot=%d MISS age=%d dy=%d centerX=%d restY=%d leftX=%d y=%d\n",
                                          i, p->age, dy, p->centerX, p->restY, leftX, y);
      g_bObjPalCur = 0;                                         // attr 0x31: OBJ palette 0 (the sprites' colour math)
      g_bGlyphX0 = leftX - 2 * FX_GLYPH_W;
      for (int k = 1; k >= 0; k--)
        battleFxBlitTile(fp, battleFxGlyph(FX_GLYPH_MISS + k), leftX + k * FX_GLYPH_W, y, battleFxObjRow(h, 0));
      g_bObjPalCur = -1;
      g_motOwn = CT_MOT_FIXED;
      return;
    }
    char digits[6]; int nd = 0;                       // decimal(value), no leading zeros (P1.2; CF/FDAD's digits,
                                                      // drawn here: the port keeps no $949C-$949F)
    // battle_item_slice.md sec. 5: a heal popup carries a negative value (battleApplyDamage applies curHP -= delta); the
    // number shown is its magnitude (Tonic -> "50").
    int v = p->value < 0 ? -p->value : p->value;
    if (v == 0) digits[nd++] = 0;
    else { char tmp[6]; int nt = 0; while (v > 0 && nt < 6) { tmp[nt++] = (char)(v % 10); v /= 10; }
           for (int k = nt - 1; k >= 0; k--) digits[nd++] = tmp[k]; }
    int leftX = p->centerX - (nd * FX_GLYPH_W) / 2;      // centered on the target origin (dossier render rule)
    // CT_FX_DEBUG=1: print each live popup's computed placement (stderr only).
    if (getenv("CT_FX_DEBUG")) fprintf(stderr, "[fxpopup] slot=%d value=%d nd=%d age=%d dy=%d centerX=%d restY=%d leftX=%d y=%d romKind=%d pal=%s\n",
                                        i, p->value, nd, p->age, dy, p->centerX, p->restY, leftX, y, p->romKind,
                                        (p->romKind == 1 || p->romKind == 2) ? "4-green" : "0");
    // The palette is the ROM's kind (C1/5B99-5BAD): a restore number (kind 1 HP / kind 2 MP) draws with
    // OAM attr 0x39 = OBJ palette 4 (its colours 0-3 the green ramp D1/4D88, staged at $99A7 by CC/EF09 and put in the
    // live page by op 50's first visit); damage and MISS keep attr 0x31 = pal 0 (D1/4D80, $999F). The rows are the
    // CGRAM the NMI uploaded.
    const uint16_t* dpal = battleFxObjRow(h, (p->romKind == 1 || p->romKind == 2) ? 4 : 0);
    g_bObjPalCur = (p->romKind == 1 || p->romKind == 2) ? 4 : 0;   // attr 0x39 / 0x31 (the sprites' colour math)
    g_bGlyphX0 = leftX - (4 - nd) * FX_GLYPH_W;
    for (int k = nd - 1; k >= 0; k--)
      battleFxBlitTile(fp, battleFxGlyph(digits[k]), leftX + k * FX_GLYPH_W, y, dpal);
    g_bObjPalCur = -1;
  }
  g_motOwn = CT_MOT_FIXED;
}

// One OBJ entry as the PPU draws it: `x` sign-folded, name = tile | attr bit 0 << 8, palette = attr bits 1-3 of the
// uploaded CGRAM (h->fxCgram), H/V flip = attr bits 6/7, pixels from the effect's OBJ sheets (h->fxObjChr = VRAM words
// $0C00-$17FF). A program's sprite cloud (op 80 09 = CD/2BFC) is OAM entries 4-19 drawn this way, entry 19 first.
// battle_fx_sprites.md.
static void battleFxDrawOam(CtFramePieces* fp, const CtBattleHost* h, int x, int y, int tile, int attr, int size) {
  int pal = (attr >> 1) & 7, page = attr & 1;
  int hf = (attr & 0x40) != 0, vf = (attr & 0x80) != 0;
  int keepPal = g_bObjPalCur; g_bObjPalCur = pal;                   // the entry's own palette (the sprites' colour math)
  // ...and its own priority (attribute bits 4-5): mode 1's OBJ3 is in front of BG1's priority tiles, which the fight's
  // foreground pass puts back over any pixel not marked so. MEASURED on the rule's cartridge, playthrough leg 125 (the
  // Blackbird, Byte's fight, f750): a smoke cloud, OAM 12-23 attribute 30, stands whole over the floor's priority
  // tiles (lines 160-171, the plain picture = the OBJ layer); the port's floor took its lower rows (351 px).
  int keepPr = g_bObjSubPrio; if (g_bObjPrioMask) g_bObjSubPrio = (attr >> 4) & 3;
  uint16_t palw[16];                                                // its row of the uploaded CGRAM
  for (int v = 0; v < 16; v++) { const int ci = 128 + 16 * pal + v; palw[v] = (uint16_t)(h->fxCgram[ci * 2] | (h->fxCgram[ci * 2 + 1] << 8)); }
  const int y0 = (y & 0xFF) > 256 - size ? (y & 0xFF) - 256 : (y & 0xFF);   // (rows wrap at 256)
  bpBegin(fp, x, y0, size, CT_PIECE_ROWS, hf, vf, palw);
  for (int r = 0; r < size; r++) {
    int row = vf ? size - 1 - r : r;
    for (int col = 0; col < size; col += 8) {
      int usedCol = hf ? size - 1 - col : col;
      int usedTile = ((((tile >> 4) + (row / 8)) << 4) | (((tile & 0xF) + (usedCol / 8)) & 0xF)) & 0xFF;
      long word = (page ? 0x1000L : 0L) + usedTile * 16L;
      long b1 = (word + (row & 7) - 0x0C00) * 2, b2 = (word + 8 + (row & 7) - 0x0C00) * 2;
      if (b1 < 0 || b2 + 1 >= (long)sizeof h->fxObjChr) continue;
      int pl1 = h->fxObjChr[b1] | (h->fxObjChr[b1 + 1] << 8), pl2 = h->fxObjChr[b2] | (h->fxObjChr[b2 + 1] << 8);
      for (int px = 0; px < 8; px++) {
        int sh = hf ? px : 7 - px;
        int v = ((pl1 >> sh) & 1) | (((pl1 >> (8 + sh)) & 1) << 1) | (((pl2 >> sh) & 1) << 2) | (((pl2 >> (8 + sh)) & 1) << 3);
        if (!v) continue;
        bpPix(x + col + px, y0 + r, v);                // (past the screen's columns too: the sides')
      }
    }
  }
  g_bObjPalCur = keepPal; g_bObjSubPrio = keepPr;
  bpEnd();
}
// The effect objects attached to combatant `cmb` (h->fxObjMatShown[o*11 + cmb]): CF/EDB8 puts the objects marked 80
// in front of its cells, CF/EDF7 the ones marked 40 behind; CF/EEEB lays an object's frame ($A2C0 & 3F ->
// CC:F7C0[f*2]) at its point. Painted back to front; `bit` = 0x40 or 0x80. battle_fx_sprites.md.
#define ROM_FXFRAME_BASE_F 0x0CF7C0u   /* CC:F7C0[f*2] (C1/4952, CF/EF2E) */
static void battleFxObjRender(CtFramePieces* fp, const CtBattleHost* h, int cmb, int bit) {
  if (!fp || !h || !h->mem || cmb < 0 || cmb >= 11) return;
  if (!(h->fxObjGateShown & (bit == 0x80 ? 1 : 2))) return;
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  const uint8_t* m = h->mem;
  for (int k = 7; k >= 0; k--) {
    int v = h->fxObjMatShown[k * 11 + cmb];
    if (!v || ((bit == 0x80) != ((v & 0x80) != 0))) continue;     // CF/EDD7-EDD9 BEQ/BPL, CF/EE0C-EE0E BEQ/BMI
    int o = v & 7;                                                // CF/EEF0-EEF5 `AND #07`
    if (!h->fxObjShown[o].on) continue;                           // CF/EDDF $A1D8 / CF/EF13 $A1B0
    int f = h->fxObjShown[o].frame;
    int cnt = m[BR_FX_FRAME_CELLS + f];                                      // CF/EF21
    int base = CtRomByte(rom, 0x400000L, (long)(ROM_FXFRAME_BASE_F + f * 2)) | (CtRomByte(rom, 0x400000L, (long)(ROM_FXFRAME_BASE_F + f * 2 + 1)) << 8);   // CF/EF2E
    for (int c = cnt - 1; c >= 0; c--) {
      const uint8_t* cell = m + 0x4500 + base + c * 4;
      if (0x4500 + base + c * 4 + 3 >= 0x10000) continue;
      int xx = (cell[0] + h->fxObjShown[o].x) & 0xFFFF;           // CF/EF42-EF49
      int yy = (cell[1] + h->fxObjShown[o].y) & 0xFFFF;           // CF/EF51-EF58
      int xlo = xx & 0xFF, xhi = xx >> 8, ylo = yy & 0xFF, yhi = yy >> 8;
      int msb = yhi ? (ylo < 0xF0) : (xhi != 0);                  // CF/EF70-EF8A
      int x9 = xlo | (msb << 8); if (x9 > 255) x9 -= 512;
      if (x9 <= -16 && hostWideW() <= CAMW) continue;
      int attr = (cell[3] & 0xCF) | h->fxObjShown[o].attr;       // CF/EF66-EF6D
      g_bRunSlot = k; g_bRunAt = c;
      g_bAt.on = 1; g_bAt.x = (int16_t)xx; g_bAt.y = (int16_t)yy;
      const int was = fp->n;
      battleFxDrawOam(fp, h, x9, ylo, cell[2], attr, 16);
      g_bAt.on = 0;
      if (x9 <= -16 && fp->n > was) fp->e[was].kind = CT_PIECE_PAST;
    }
  }
  g_bRunSlot = 0;
}
void battleFxCloudRender(CtFramePieces* fp, const CtBattleHost* h) {
  g_bPieceCls = CT_BPCLS_CLOUD;                              // (the pieces check: what the pieces below are)
  { static int tr = -1; if (tr < 0) { const char* e = getenv("CT_BATTLE_CLOUDTRACE"); tr = (e && *e) ? 1 : 0; }
    if (tr && h && (h->fxOamCloudOn || h->fxCloudRan)) {   // the cloud this frame's upload carried (OAM 4-19)
      fprintf(stderr, "cloud f%d on=%d", h->frames, h->fxOamCloudOn);
      for (int e = 0; e < 16; e++) fprintf(stderr, " %02X%02X%02X%02X", h->fxOamCloud[e * 4], h->fxOamCloud[e * 4 + 1], h->fxOamCloud[e * 4 + 2], h->fxOamCloud[e * 4 + 3]);
      fprintf(stderr, " pal0="); for (int k = 0; k < 8; k++) fprintf(stderr, "%02X%02X", h->fxCgram[256 + k * 2], h->fxCgram[257 + k * 2]);
      fputc(10, stderr); } }
  if (!fp || !h || !h->fxOamCloudOn) return;
  for (int e = 15; e >= 0; e--) {
    const uint8_t* o = h->fxOamCloud + e * 4;
    int ent = 4 + e;
    int hb = (h->fxOamCloudHi[(ent >> 2) - 1] >> (2 * (ent & 3))) & 3;
    int size = (hb & 2) ? 16 : 8;
    int x = o[0] | ((hb & 1) << 8); if (x > 255) x -= 512;
    if (x <= -size) continue;
    g_bRunAt = e;
    battleFxDrawOam(fp, h, x, o[1], o[2], o[3], size);
  }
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
  { int keep = g_bObjPalCur; g_bObjPalCur = spal;                       // its attribute's palette (1)
    int keepPr = g_bObjSubPrio; if (g_bObjPrioMask) g_bObjSubPrio = (sattr >> 4) & 3;   // ...and priority
    battleBlitCell(fp, win, 0x12, 0, ox, oy, palw, 0, 0);
    g_bObjPalCur = keep; g_bObjSubPrio = keepPr; }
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
// (the frames between, a mod: while the battle's picture records its owners -- g_mot -- each combatant's pixels are an
//  object of it, keyed by the combatant and placed at its live foot, so they move between two frames as it does)
static int battleMotOwn(const CtBattleHost* h, int c) {
  if (!g_mot) return CT_MOT_FIXED;
  int x = (h && h->mvInited && c >= 0 && c < 11) ? BT_LIVEX(h, c) : 0, y = (h && h->mvInited && c >= 0 && c < 11) ? BT_LIVEY(h, c) : 0;
  return CtMotSprite(g_mot, 0x30000 + c, x, y);
}
// A combatant's number inside the walk: its pixels carry its own attribute's priority (31 / 39: OBJ priority 3), not its
// combatant's cells'.
static void battleFxPopupEntry(CtFramePieces* fp, const CtBattleHost* h, int cmb) {
  if (g_bObjPrioMask) bpMark(fp, CT_PIECE_SNAP, 0);
  const int keepPr = g_bObjSubPrio, keepPal = g_bObjPalCur, keepOwn = g_motOwn;
  if (g_bObjPrioMask) g_bObjSubPrio = 3;
  battleFxPopupRender(fp, h, cmb);
  g_bObjSubPrio = keepPr; g_bObjPalCur = keepPal; g_motOwn = keepOwn;
  if (g_bObjPrioMask) bpMark(fp, CT_PIECE_STAMP, 3);   // (the pixels it changed: priority 3)
}
// A combatant's ground shadow inside the walk: CF/EA8A is the last thing of a combatant's entry (CF/E906), behind
// its own combatant and in front of every entry after it, and its attribute carries the fight's OBJ priority (the
// foreground pass reads g_bObjPrioMask). battle_sprite_zorder.md, Host drawing notes.
static void battleShadowEntry(CtFramePieces* fp, const uint8_t* mem, const CtBattleHost* h, int cmb) {
  if (!mem || !h || cmb < 0 || cmb >= 11 || !h->ascShadow[cmb]) return;
  if (g_bObjPrioMask) bpMark(fp, CT_PIECE_SNAP, 0);
  const int keepOwn = g_motOwn;
  g_motOwn = battleMotOwn(h, cmb);
  battleShadowRender(fp, mem, h, cmb);
  g_motOwn = keepOwn;
  if (g_bObjPrioMask) {
    const uint8_t pr = (uint8_t)(((mem[BR_OBJ_PRIORITY_BASE] | mem[BR_OAM_PALETTE_BITS]) >> 4) & 3);
    bpMark(fp, CT_PIECE_STAMP, pr);                   // (the pixels it changed)
  }
}
void battleCombatantsRender(CtFramePieces* fp, const uint8_t* mem, const CtBattleHost* h) {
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
      const int keepPr = g_bObjSubPrio, keepPal = g_bObjPalCur, keepOwn = g_motOwn;
      g_motOwn = battleMotOwn(h, g_bDrawOnly);
      g_bObjSubPrio = (g_bObjPrioMask && mem) ? battleCmbObjPrio(mem, g_bDrawOnly) : -1;
      g_bObjPalCur = battleCmbObjPal(mem, h, g_bDrawOnly);
      g_bTrailMode = 1; BPCLS_CALL(CT_BPCLS_TRAIL, battleEnemyGenRender(fp, mem, h)); BPCLS_CALL(CT_BPCLS_TRAIL, battleStanceRender(fp, mem, h)); g_bTrailMode = 2;
      g_bObjSubPrio = keepPr; g_bObjPalCur = keepPal; g_motOwn = keepOwn;
    }
    if (ord[i] & 0x40) BPCLS_CALL(CT_BPCLS_SHADOW, battleShadowEntry(fp, mem, h, g_bDrawOnly));   // CF/E906 JSR CF/EA8A: the entry's last OAM
                                                                             //   (the FE entry has none: FE904 BRA)
    if ((ord[i] & 0x40) && (front & (1 << g_bDrawOnly))) continue;   // FE8C2 BMI: its cells are the FE entry's
    const int pop =h && g_bDrawOnly < CT_BATTLE_FX_POOL && h->popups[g_bDrawOnly].active && !g_bNoPopups;
    // A hidden combatant (`$9FF7,X`, op 29) loses its cells only: of the entry's CF/EDB8, CF/EAC5 and CF/EDF7 only the
    // cells' CF/EAD7 `LDA $9FEB,X / BEQ / RTS` is gated; the shadow (CF/EA8F) and the afterimage (CF/E9CB) read it too.
    // battle_picture_lags.md.
    const int hidden = battleHiddenObj(mem, h, g_bDrawOnly);
    g_motOwn = battleMotOwn(h, g_bDrawOnly);
    g_bObjSubPrio = (g_bObjPrioMask && mem)                // its cells' OBJ priority (below), for the screens' math
                  ? battleCmbObjPrio(mem, g_bDrawOnly) : -1;
    g_bObjPalCur = battleCmbObjPal(mem, h, g_bDrawOnly);  // its cells' palette (an effect object's own: battleFxDrawOam)
    BPCLS_CALL(CT_BPCLS_FX, battleFxObjRender(fp, h, g_bDrawOnly, 0x40));     // CF/EDF7: the effect objects drawn after it (behind)
    // (the pixels the CELLS change take the cells' priority below; an effect object's take its own attribute's, CF/EF66
    //  `($4503 & CF) | $AB5F`, in battleFxDrawOam. MEASURED on the rule's cartridge, playthrough leg 125 (Byte's fight,
    //  f750): the smoke cloud, OAM 12-23 attribute 30, in front of the floor's priority tiles; marked with its
    //  combatant's priority 2 the port's floor took the cloud's lower rows, 351 px.)
    if (g_bObjPrioMask) bpMark(fp, CT_PIECE_SNAP, 0);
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
    if (g_bObjPrioMask && mem) {
      uint8_t pr = (uint8_t)battleCmbObjPrio(mem, g_bDrawOnly);
      bpMark(fp, CT_PIECE_STAMP, pr);
    }
    BPCLS_CALL(CT_BPCLS_FX, battleFxObjRender(fp, h, g_bDrawOnly, 0x80));     // CF/EDB8: the effect objects drawn before it (in front)
    g_bPieceCls = CT_BPCLS_POPUP;                     // (the pieces check: the number's class)
    if (pop) battleFxPopupEntry(fp, h, g_bDrawOnly);   // CF/EE9F: its number, the entry's first OAM (in front of its cells)
    g_bPieceCls = CT_BPCLS_NONE;
  }
  g_bDrawOnly = -1; g_bTrailMode = 0;
  g_bObjPalCur = -1;
  g_bObjSubPrio = -1;
  g_motOwn = CT_MOT_FIXED;
}

// The selection bracket (disasm/notes/battle_bracket.md): OAM entries 0-3 as the menu-sprite rebuild last wrote them
// (C1/1115 via C1/1153, battle.c CtBattleBracketBuild) -- the UI tiles 06/07/16/17 at the chooser's foot + CC:F604's
// offsets, in the uploaded CGRAM. A live battle draws the host's latch; the WRAM render host rebuilds from the seed.
void battleBracketRender(CtFramePieces* fp, const uint8_t* mem, const CtBattleHost* h) {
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
    g_bObjPalCur = pal;                                  // the entry's palette (the sprites' colour math)
    g_bObjSubPrio = h->mvInited ? (e[k].attr >> 4) & 3 : -1;   // ...and its priority (a live fight's screens)
    g_bRunAt = k;
    // (Y from F4: the foot is under 12, the sum below 0; F1-F3: a foot of FD-FF, below the picture)
    battleBlitCell(fp, win, 0x12, 0, e[k].x, e[k].y >= 0xF4 ? e[k].y - 256 : e[k].y, palw, (e[k].attr >> 6) & 1, (e[k].attr >> 7) & 1);
    g_bObjPalCur = -1; g_bObjSubPrio = -1;
  }
}

// Battle target cursor (disasm/notes/battle_multitarget_cursor.md): four OAM sprites (entries 0-3), tile 0x000, attr
// 0x32, built by C1/1979 and dispatched by C1/17DD while $9609 != 0. The picture is the entries as the menu pass last
// placed them and the next NMI shipped them (h->handOamShown / handVisShown), not the live $9609 / $95D5.
void battleTargetCursorRender(CtFramePieces* fp, const uint8_t* mem, const CtBattleHost* h) {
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
    g_bObjPalCur = pal;
    g_bObjSubPrio = (attr >> 4) & 3;                        // (THE HAND UNDER THE MIST)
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
  g_bObjPalCur = -1; g_bObjSubPrio = -1;
}

