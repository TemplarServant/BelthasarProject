// fight_sprites_fx.c - what an effect adds to the list: the numbers, its objects and cloud, a combatant that dissolves.
#include <stdio.h>
#include <stdlib.h>
#include "rom_tables.h"
#include "battle_ram.h"
#include "romview.h"
int hostWideW(void);                // field_host.h: the columns of the picture shown (a mod's; else CAMW or 0)
#include "battle_draw.h"
#include "fight_figures.h"
#include "battle_pieces_cmp.h"   // (the pieces check: the classes and the VRAM image it reads)
#include "fight_figures_priv.h"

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
void battleDissolveRender(CtFramePieces* fp, const uint8_t* mem, const CtBattleHost* h) {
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
// origin (battle_popups.c battlePopupOrigin), y = restY + the popup animator CF/E781's rise (battle_popups.c battlePopupRise).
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
void battleFxPopupRender(CtFramePieces* fp, const CtBattleHost* h, int i) {
  if (!h || i < 0 || i >= CT_BATTLE_FX_POOL || g_bNoPopups) return;
  {
    const CtFxPopup* p = &h->popups[i];
    if (!p->active) return;
    int dy = p->rise;                                // CF/E781's steps so far (battle_popups.c battlePopupRise: D1/5E10, or
    int y = p->restY + dy;                            //   D1/5E49 on a row whose $A0DC is set -- the MP restore's)
    g_recOwn = CtFightFiguresOwner(g_recOwners, 0x31000 + i, p->centerX, y);   // (the frames between: it rises)
    // battle_miss_evade.md sec. 2: a miss popup (kind 1) draws the 2-tile "MISS" glyph (OBJ tiles 0x19A/0x19B, pal0)
    // instead of digits, with the same anchor, rise arc and life.
    if (p->kind == 1) {
      int leftX = p->centerX - (2 * FX_GLYPH_W) / 2;
      if (getenv("CT_FX_DEBUG")) fprintf(stderr, "[fxpopup] slot=%d MISS age=%d dy=%d centerX=%d restY=%d leftX=%d y=%d\n",
                                          i, p->age, dy, p->centerX, p->restY, leftX, y);
      g_recPal = 0;                                         // attr 0x31: OBJ palette 0 (the sprites' colour math)
      g_bGlyphX0 = leftX - 2 * FX_GLYPH_W;
      for (int k = 1; k >= 0; k--)
        battleFxBlitTile(fp, battleFxGlyph(FX_GLYPH_MISS + k), leftX + k * FX_GLYPH_W, y, battleFxObjRow(h, 0));
      g_recPal = -1;
      g_recOwn = CT_MOT_FIXED;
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
    g_recPal = (p->romKind == 1 || p->romKind == 2) ? 4 : 0;   // attr 0x39 / 0x31 (the sprites' colour math)
    g_bGlyphX0 = leftX - (4 - nd) * FX_GLYPH_W;
    for (int k = nd - 1; k >= 0; k--)
      battleFxBlitTile(fp, battleFxGlyph(digits[k]), leftX + k * FX_GLYPH_W, y, dpal);
    g_recPal = -1;
  }
  g_recOwn = CT_MOT_FIXED;
}

// One OBJ entry as the PPU draws it: `x` sign-folded, name = tile | attr bit 0 << 8, palette = attr bits 1-3 of the
// uploaded CGRAM (h->fxCgram), H/V flip = attr bits 6/7, pixels from the effect's OBJ sheets (h->fxObjChr = VRAM words
// $0C00-$17FF). A program's sprite cloud (op 80 09 = CD/2BFC) is OAM entries 4-19 drawn this way, entry 19 first.
// battle_fx_sprites.md.
static void battleFxDrawOam(CtFramePieces* fp, const CtBattleHost* h, int x, int y, int tile, int attr, int size) {
  int pal = (attr >> 1) & 7, page = attr & 1;
  int hf = (attr & 0x40) != 0, vf = (attr & 0x80) != 0;
  int keepPal = g_recPal; g_recPal = pal;                   // the entry's own palette (the sprites' colour math)
  // ...and its own priority (attribute bits 4-5): mode 1's OBJ3 is in front of BG1's priority tiles, which the fight's
  // foreground pass puts back over any pixel not marked so. MEASURED on the rule's cartridge, playthrough leg 125 (the
  // Blackbird, Byte's fight, f750): a smoke cloud, OAM 12-23 attribute 30, stands whole over the floor's priority
  // tiles (lines 160-171, the plain picture = the OBJ layer); the port's floor took its lower rows (351 px).
  int keepPr = g_recPrio; if (g_recPriorities) g_recPrio = (attr >> 4) & 3;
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
  g_recPal = keepPal; g_recPrio = keepPr;
  bpEnd();
}
// The effect objects attached to combatant `cmb` (h->fxObjMatShown[o*11 + cmb]): CF/EDB8 puts the objects marked 80
// in front of its cells, CF/EDF7 the ones marked 40 behind; CF/EEEB lays an object's frame ($A2C0 & 3F ->
// CC:F7C0[f*2]) at its point. Painted back to front; `bit` = 0x40 or 0x80. battle_fx_sprites.md.
#define ROM_FXFRAME_BASE_F 0x0CF7C0u   /* CC:F7C0[f*2] (C1/4952, CF/EF2E) */
void battleFxObjRender(CtFramePieces* fp, const CtBattleHost* h, int cmb, int bit) {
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
