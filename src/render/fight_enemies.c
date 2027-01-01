// fight_enemies.c - an enemy as pieces of the list: its place, its pose's cells and its trail.
#include <stdio.h>
#include <stdlib.h>
#include "battle_ram.h"
#include "battle_draw.h"
#include "fight_figures.h"
#include "battle_pieces_cmp.h"   // (the pieces check: the classes and the VRAM image it reads)
#include "fight_figures_priv.h"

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
void battleEnemyLiveDelta(const uint8_t* mem, const CtBattleHost* h, int slot, int* dx, int* dy) {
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
// ---- GATO's pose gather for the self-check (battle_anim_engine.md sec. B.1) ----
// The fight draws GATO through the general enemy path (battleEnemyGenRender: the ROM's E3 records, CtBattleEnemyCells,
// and his sheet decompressed from $DF:0000). The self-check gathers his poses the same way -- the ROM's gather
// C1/1C4A for combatant 6, type 2 (CtBattleEnemyGatherTiles) over that sheet -- so tools/animeng_gather_cmp.py and
// tools/animeng_pose_cmp.py grade the engine's own tiles against the cartridge's VRAM. (The captured E3 records,
// windows and sheet, src/data/animeng_{e3,e4,sheet}_gato.h, are retired: ROADMAP D7.)

// reverse8(b) = the C0/FD00 bit-reversal table (H-flip a 4bpp tile byte; tiles sec. 2).
uint8_t ctAnimengRev8(uint8_t b) {
  b = (uint8_t)(((b & 0xF0u) >> 4) | ((b & 0x0Fu) << 4));
  b = (uint8_t)(((b & 0xCCu) >> 2) | ((b & 0x33u) << 2));
  b = (uint8_t)(((b & 0xAAu) >> 1) | ((b & 0x55u) << 1));
  return b;
}
// Debug (CT_ANIMENG_ATKTRACE -> stderr): log the engine's per-frame GATO pose selection during the attack/song
// branches (which E3 assembly the script and facing select). Inert unless the env is set.
// CT_ANIMENG_ATKTRACE: the pose and the foot an enemy is drawn with (battleEnemyGenRender), one line per enemy drawn.
static void battleEnemyPoseTrace(const CtBattleHost* h, const char* tag, int fac, int idx, int fx, int fy) {
  static int on = -1; if (on < 0) { const char* t = getenv("CT_ANIMENG_ATKTRACE"); on = (t && *t) ? 1 : 0; }
  if (on) fprintf(stderr, "animengpose f%d %s facing=%d idx=0x%02X foot=(%d,%d)\n", h->frames, tag, fac, idx, fx, fy);
}
CtEnemySheet ctEnemyShCache[8];   // per-slot ROM sheet
// The tile raster is per type: C1/1CBE indexes a 14-byte block at CC:F3B6 by type * $0E (+$0C = the words per row,
// +$0D = the rows). The cells come from CtBattleEnemyCells (battle_enemy_cells.md).
// The tile `src` of the enemy in `slot`: through the combatant's own sheet pointer when it names the ROM (battle.c
// CtBattleCmbRawSheetTile), else from the id's decompressed sheet. NULL: blank, or past the sheet.
const uint8_t* g_bEnemyMem;                               // the page the enemies are being drawn from
const uint8_t* battleEnemySheetTile(int slot, int id, int src) {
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
int g_fieldVramReal = 1;          // 0: a WRAM seed with no VRAM (CT_SEED_VRAM) -- the image is not the cartridge's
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
int g_bTrailMode;
// The afterimage of an enemy (CF/E92C, battle.c battleTrailCompose), as the PCs': the combatant's current cells four
// more times at the recorded points (the foot + `$A4A4` / `$A4AF`), behind the body, painted oldest first. The arm
// `A4 rr dd` (C1/691B) serves any combatant. battle_afterimage.md.
static void battleEnemyTrail(CtFramePieces* fp, const CtBattleHost* h, int slot, int id, int pose, int etype, const uint16_t* pal) {
  const int c = 3 + slot;
  if (!h || !h->trailShown[c] || g_bTrailMode == 2) return;
  for (int k = 3; k >= 0; k--) { g_bRunSlot = k; BPCLS_CALL(CT_BPCLS_TRAIL, battleEnemyPoseBlitT(fp, slot, id, pose, etype, h->trailXShown[c][k], h->trailYShown[c][k], pal)); }
  g_bRunSlot = 0;
}
void battleEnemyGenRender(CtFramePieces* fp, const uint8_t* mem, const CtBattleHost* h) {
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
