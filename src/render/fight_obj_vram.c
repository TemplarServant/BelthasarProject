// fight_obj_vram.c - the OBJ characters of a fight over the field's VRAM: each combatant's upload, and the field's words
// given back.
#include <stdio.h>
#include <stdlib.h>
#include "rom_tables.h"
#include "battle_ram.h"
#include "romview.h"
#include "battle_draw.h"
#include "fight_figures.h"
#include "fight_figures_priv.h"

// An enemy's tiles are what VRAM holds: the gather C1/1C4A builds a pose's tiles into the $7E OBJ mirror and only
// the NMI ships them (CF/E3F8 one group a call on `$A4`, CF/E481 the combatant `$9679`). This image is VRAM words
// $0000-$17FF for the fight: the field's at the entry, each upload's tiles, the effect's six OBJ sheets (CD/3ED2 to
// CD:1308's word). CT_BATTLE_OBJVRAM=0 draws from the sheets instead. battle_enemy_cells.md, Host drawing notes.
uint16_t g_bObjVram[0x1800];
uint8_t g_bObjVramDirty[0x1800];   // 1 = a word the fight's uploads wrote (the return gives those back)
int g_bObjVramOn;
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
// The sheet each of the effect's six slots holds (words $0C00-$17FF, $0200 each) and its words as they went up: whose tile a
// name is, for the art packs (a mod). Nothing of the game reads it.
enum { FX_SLOTS = 6, FX_SLOT_WORDS = 0x200, FX_FIRST_WORD = 0x0C00 };
static struct { int sheet; uint16_t w[FX_SLOT_WORDS]; } s_fxSlot[FX_SLOTS];
static void fxSlotsClear(void) { for (int i = 0; i < FX_SLOTS; i++) s_fxSlot[i].sheet = -1; }
int CtBattleObjSheetOf(int name, int* place) {
  const int w = name * 16 - FX_FIRST_WORD, slot = w / FX_SLOT_WORDS, at = w % FX_SLOT_WORDS;
  if (w < 0 || slot >= FX_SLOTS || !g_bObjVramOn) return CT_OBJ_NO_EFFECT;
  if (s_fxSlot[slot].sheet < 0 || memcmp(s_fxSlot[slot].w + at, g_bObjVram + FX_FIRST_WORD + w, 16 * sizeof(uint16_t))) return CT_OBJ_UNKNOWN;
  *place = at / 16;
  return s_fxSlot[slot].sheet;
}
int16_t g_bObjPoseUp[11];                           // the pose whose tiles the image holds, per combatant (an enemy's); -1: the fight's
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
    const int slot = (cmb - FX_FIRST_WORD) / FX_SLOT_WORDS;       // (CD/1331: the loader's cursor still names the sheet)
    if (cmb >= FX_FIRST_WORD && slot < FX_SLOTS) {
      s_fxSlot[slot].sheet = mem[BR_FX_SHEET_CURSOR];
      memcpy(s_fxSlot[slot].w, g_bObjVram + FX_FIRST_WORD + slot * FX_SLOT_WORDS, sizeof s_fxSlot[slot].w);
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
  fxSlotsClear();
  g_bObjVramOn = !off && g_fieldVramReal;
}
const uint16_t* CtBattleObjVramImage(void) { return g_bObjVramOn ? g_bObjVram : NULL; }   // (the pieces check)
void battleObjVramLeave(void) {                            // the return: those words are the field's again
  if (!g_bObjVramOn) return;
  for (int k = 0; k < 0x1800; k++) if (g_bObjVramDirty[k]) { g_fieldVram[k] = g_bObjVram[k]; fieldLowKnown(k, 1, 1); }
  g_bObjVramOn = 0;
  fxSlotsClear();
}
