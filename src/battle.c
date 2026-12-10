// battle.c -- the battle module: the field->battle staging (CF/FB65 -> C1/8000 -> FD/A982), the battle loop and its
// interpreters, working directly on the engine's $7E image. Boot chain FD/B274, FD/B2A9, FD/AE52, FD/B438:
// battle_boot.md, battle_menu_synthesis.md 1.7/1.12. C1/8357 is the controller-2 debug end (enemy curHP zeroed, outcome
// 0 in $7F01EC).
#include <stdio.h>
#include "romview.h"
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include "battle.h"
static int battleTechGroup(int techId);
static int battleBuildHitSet(CtBattleHost* h, int group, int primary, int* out, int cap);
#include "player.h"      // CtJoypadHeldWord: the battle NMI's C2/84D2 (the pad latch CD/0340 reads $F8)
#include "objslot.h"
#include "vwf.h"         // C2/0003 / C2/0009: the message window's text (battleMsgVwfBegin / battleMsgVwfRun)
#include "move.h"       // ctVmC1Gate: C1/D005, the drops' AddItem
void CtHdmaTableBuild(uint8_t* wram128);   // ct_vm.c: `JSL FD/C2C1`, the field's HDMA table builder
#include "lz.h"          // ct_lz_decompress: the CT LZ, used for the enemy sprite sheet (battle_sheet_decomp.md)
#include "tables/battle_fx.h"   // action-feedback bake: CT_FX_RISE_N / CT_FX_LIFETIME (the popup aging bounds)
#include "tables/battle_anim.h" // baked attack/idle trajectories: ctCronoAttackTraj (A2), ctGatoIdleTraj/Bob (ADD.4)
#include "tables/battle_dissolve.h"  // enemy-death dissolve: CT_DISSOLVE_STEPS + the matrix (battle_dissolve.md part 2)
#include "rom_verify.h"
#include "rom_census.h"
#include "tables/battle_trig.h"  // enemy-movement trig tables: ctBattleAtanTab/SinTab/FaceTab (battle_enemy_move_target.md sec. A)

// ---------------------------------------------------------------- ROM tables
uint8_t* gRom; long gRomLen;

int CtBattleLoadRom(const char* path) {
  if (gRom) return 1;
  FILE* f = fopen(path, "rb");
  if (!f) return 0;
  fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
  uint8_t* buf = (uint8_t*)malloc((size_t)sz);
  if (!buf || fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); return 0; }
  fclose(f);
  long rl = sz;                                      // the supported dump only (rom_verify.h)
  const uint8_t* img = CtRomVerify(buf, &rl, path);
  if (!img) { free(buf); return 0; }
  if (img != buf) memmove(buf, img, (size_t)rl);     // a copier header: keep the image at the buffer's start
  gRom = buf; gRomLen = rl;
  CtRomSetPath(path);                                // the process-wide image (rom_verify.h) finds it here too
  CtRomApplyMemPatch(gRom, gRomLen);                 // a measuring tool's instrumentation (CT_ROM_MEMPATCH), after the check
  gRom = CtRomCensusWrapMutable(gRom, gRomLen, "battle");   // CT_ROM_CENSUS: the pages this image's readers touch
  return 1;
}
static int gRomEmpty;
int CtBattleUseEmptyRom(void) {
  if (gRom) return 1;
  gRomEmpty = 1;
  uint8_t* buf = (uint8_t*)calloc(1, CT_ROM_SIZE);
  if (!buf) return 0;
  gRom = CtRomCensusWrapMutable(buf, CT_ROM_SIZE, "battle");      // CT_ROM_CENSUS: a read past the tables shows
  gRomLen = CT_ROM_SIZE;
  CtRomSetImage(gRom, gRomLen);                                  // ... and CtRomImage hands out the same one
  return 1;
}
const uint8_t* CtBattleDumpRom(long* lenOut) {
  static const uint8_t* dump; static long dumpLen; static int tried;
  if (gRom && !gRomEmpty) { if (lenOut) *lenOut = gRomLen; return gRom; }
  if (!tried) {
    tried = 1;
    const char* tries[2] = { getenv("CT_ROM"), "Chrono_Trigger_USA_SNES.sfc" };
    for (int i = 0; i < 2 && !dump; i++) {
      FILE* f = tries[i] && *tries[i] ? fopen(tries[i], "rb") : NULL;
      if (!f) continue;
      fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
      uint8_t* buf = (uint8_t*)malloc((size_t)sz);
      if (buf && fread(buf, 1, (size_t)sz, f) == (size_t)sz) {
        long rl = sz; const uint8_t* img = CtRomVerify(buf, &rl, tries[i]);
        if (img) { if (img != buf) memmove(buf, img, (size_t)rl); dump = buf; dumpLen = rl; buf = NULL;
                   CtRomApplyMemPatch((uint8_t*)dump, dumpLen); }
      }
      free(buf); fclose(f);
    }
  }
  if (lenOut) *lenOut = dump ? dumpLen : 0;
  return dump;
}
const uint8_t* CtBattleRom(long* lenOut) { if (lenOut) *lenOut = gRomLen; return gRom; }

#include "battle_rom.h"   // the offsets of the ROM tables the module reads
#include "battle_internal.h"
#include "battle_ai.h"
#include "battle_effects.h"
#include "battle_move.h"
#include "battle_formula.h"

const uint8_t* CtBattleFieldEnemyRecs(void) {
  return gRom ? CtRomPtr(gRom, gRomLen, ROM_FIELD_RECS, 256 * 10) : NULL;   // (the table: CT_ASSET_TABLE)
}

// ---------------------------------------------------------------- Enemy sheet
// Enemy `gfxid`'s compressed sheet: E4:F600[id*10 + 0] = the sheet index -> E4:2000[idx*3] = a 24-bit pointer to the LZ
// data (battle_sheet_decomp.md). Returns the HiROM file offset, or -1 (no ROM, entry out of range).
#define ROM_GFX_SRC_TBL 0x242000u   /* E4/2000: 24-bit graphics-source pointers (PC/field/battle sheets) */
long CtBattleEnemySheetSrc(int gfxid) {
  if (!gRom || gfxid < 0 || gfxid > 0xFF) return -1;
  if (gRomLen < (long)(ROM_FIELD_RECS + 256 * 10)) return -1;
  int bidx = CtRomByte(gRom, 0x400000L, (long)(ROM_FIELD_RECS + (unsigned)gfxid * 10 + 0));   // +0 = battle-sheet index into E4:2000
  long ent = (long)ROM_GFX_SRC_TBL + (long)bidx * 3;
  if (ent + 3 > gRomLen) return -1;
  int bank = CtRomByte(gRom, 0x400000L, (long)(ent + 2)), a16 = CtRomByte(gRom, 0x400000L, (long)(ent)) | (CtRomByte(gRom, 0x400000L, (long)(ent + 1)) << 8);
  if (bank < 0xC0) return -1;                                    // must be a HiROM code/data bank
  return ((long)(bank - 0xC0) << 16) | a16;
}

// Decompresses enemy `gfxid`'s sheet into `out`, up to `maxBytes` of the 4bpp stream (8x8 tiles at
// out + tile*0x20). Returns bytes written (0 on failure). Goes through a private scratch because
// ct_lz_decompress is unbounded.
int CtBattleDecompressEnemySheet(int gfxid, uint8_t* out, int maxBytes) {
  static uint8_t scratch[1 << 17];   // 128 KB (any CT sheet decompresses to <= ~0x3000)
  long src = CtBattleEnemySheetSrc(gfxid);
  if (src < 0 || !out || maxBytes <= 0) return 0;
  size_t n = ct_lz_decompress(gRom, scratch, (size_t)src);
  if (n == 0) return 0;
  int copy = (n < (size_t)maxBytes) ? (int)n : maxBytes;
  memcpy(out, scratch, (size_t)copy);
  return copy;
}

// ---------------------------------------------------------------- Enemy pose staging
// The battle-entry staging CC/EAD2-EB60 as a function of the enemy id: the E4:F600 record's +3 / +1 / +0 through E4:2600
// / E4:2800 / E4:2300 / E4:2000, stride $9671 (battle_pose_staging.md sec. 2). Returns SNES 24-bit addresses.
#define ROM_GFX_ASM_TBL  0x242300u   /* E4/2300: 24-bit E3-assembly base pointers (parallel to E4/2000, packet idx) */
#define ROM_POSE_A_TBL   0x242600u   /* E4/2600: 16-bit ptrA (pose-script A = assembly-frame windows), animId idx */
#define ROM_POSE_B_TBL   0x242800u   /* E4/2800: 16-bit ptrB (pose-script B = per-frame durations), animId idx */
#define ROM_POSE_CLASS_TBL 0x0CFB91u /* CC/FB91: mode -> pose class (0/1/2); the tick maps class -> $86 base */

static long romRd24(uint32_t off) {   // 24-bit LE ROM pointer -> value; requires gRom valid + in range
  return (long)CtRomByte(gRom, 0x400000L, (long)(off)) | ((long)CtRomByte(gRom, 0x400000L, (long)(off + 1)) << 8) | ((long)CtRomByte(gRom, 0x400000L, (long)(off + 2)) << 16);
}
static int romRd16(uint32_t off) { return CtRomByte(gRom, 0x400000L, (long)(off)) | (CtRomByte(gRom, 0x400000L, (long)(off + 1)) << 8); }

int CtBattleEnemyPoseStage(int id, CtEnemyPoseStage* out) {
  if (!out || !gRom || id < 0 || id > 0xFF) return 0;
  if (gRomLen < (long)(ROM_FIELD_RECS + 256 * 10)) return 0;
  const uint8_t* r = CtRomPtr(gRom, gRomLen, ROM_FIELD_RECS + (long)id * 10, 10);
  out->animId = r[3]; out->packet = r[1]; out->palIdx = r[2]; out->sizeByte = r[4];
  int an = r[3], pkt = r[1], sh = r[0];
  out->ptrA    = 0xE40000L | romRd16(ROM_POSE_A_TBL + (unsigned)an * 2);   // bank E4 (staging CC/EB23)
  out->ptrB    = 0xE40000L | romRd16(ROM_POSE_B_TBL + (unsigned)an * 2);   // bank E4 (staging CC/EB2A)
  out->e3base  = romRd24(ROM_GFX_ASM_TBL + (unsigned)pkt * 3);             // $1C78/$1C81 (staging CC/EAF7)
  out->sheetSrc= romRd24(ROM_GFX_SRC_TBL + (unsigned)sh * 3);              // the compressed sheet (E4/2000[+0])
  out->stride  = (romRd16(ROM_POSE_A_TBL + (unsigned)(an + 1) * 2)
                  - romRd16(ROM_POSE_A_TBL + (unsigned)an * 2)) >> 2;      // $9671 (staging CC/EB40)
  return 1;
}

// The idle rest assembly index (cursor 0 of the idle window) from the staged mode ($974A) and facing ($96E9),
// as the pose tick computes it (C1/33AE-33D5): mode -> class (CC/FB91[mode]) -> class base $86 (class 0 #0C,
// class 1 #04, class >= 2 #18) -> window $82 = $86 + facing*stride -> ptrA[$82]. Cursor 0 needs no
// $97D9 -> $967B remap (battle_pose_staging.md sec. 5). Returns the rest E3 index, or -1 on failure.
int CtBattleEnemyIdleRest(int id, int mode, int facing) {
  CtEnemyPoseStage st;
  if (!CtBattleEnemyPoseStage(id, &st)) return -1;
  if (mode < 0 || mode > 0xFF || facing < 0 || facing > 3) return -1;
  int cls  = CtRomByte(gRom, 0x400000L, (long)(ROM_POSE_CLASS_TBL + (unsigned)mode));          // CC/FB91[mode] -> class 0/1/2
  int base = (cls == 0) ? 0x0C : (cls == 1) ? 0x04 : 0x18;       // tick class->$86 immediate
  int off  = base + facing * st.stride;                          // $82 = $86 + facing*stride
  uint32_t ptrAflat = 0x240000u | ((uint32_t)st.ptrA & 0xFFFF);  // bank E4 -> flat file offset
  if ((long)(ptrAflat + off) >= gRomLen) return -1;
  return CtRomByte(gRom, 0x400000L, (long)(ptrAflat + off));                                   // cursor 0 = the rest index
}

// Idle-pose gather coverage: decodes the idle rest E3 record's cell-words (E3 base + rest*stride) and counts
// the non-blank ones whose tile the decompressed sheet holds. `ncell` = the enemy's OBJ-cell count (record
// stride ncell*10, ncell*4 cell-words). Returns the covered count, *nonblank = the non-blank count, -1 on
// failure. A check that the idle pose draws with no missing tile (battle_pose_staging.md sec. 5).
int CtBattleEnemyIdleGather(int id, int mode, int facing, int ncell, int* nonblank) {
  if (nonblank) *nonblank = 0;
  CtEnemyPoseStage st;
  int rest = CtBattleEnemyIdleRest(id, mode, facing);
  if (rest < 0 || !CtBattleEnemyPoseStage(id, &st) || ncell < 1 || ncell > 16) return -1;
  static uint8_t sheet[1 << 17];
  int n = CtBattleDecompressEnemySheet(id, sheet, (int)sizeof sheet);
  if (n <= 0) return -1;
  int ntiles = n / 32, ncw = ncell * 4;
  uint32_t e3flat = (uint32_t)((((st.e3base >> 16) - 0xC0) << 16) | (st.e3base & 0xFFFF));
  uint32_t rec = e3flat + (uint32_t)rest * (uint32_t)(ncell * 10);   // record = base + idx*stride
  if ((long)(rec + (uint32_t)ncw * 2) > gRomLen) return -1;
  int nb = 0, cov = 0;
  for (int i = 0; i < ncw; i++) {
    int src = (CtRomByte(gRom, 0x400000L, (long)(rec + i * 2)) | (CtRomByte(gRom, 0x400000L, (long)(rec + i * 2 + 1)) << 8)) & 0x07FF;   // cell-word: srcTile bits0-10
    if (!src) continue;                                                     // word 0 = blank/skip
    nb++;
    if (src < ntiles) cov++;                                                // the sheet has this tile
  }
  if (nonblank) *nonblank = nb;
  return cov;
}

// ---------------------------------------------------------------- Facing engine (battle_facing_engine.md)
// PC pose staging (CC/E97E): the same E4 tables keyed by charId 0..6.
int CtBattlePcPoseStage(int charId, long* e3base, long* sheetBase, long* ptrA, long* ptrB, int* stride) {
  if (!gRom || charId < 0 || charId > 6) return 0;
  long sh = romRd24(ROM_GFX_SRC_TBL + (unsigned)charId * 3);      // CE990: $1C57 <- E4:2000[cid*3] (raw 4bpp)
  long e3 = romRd24(ROM_GFX_ASM_TBL + (unsigned)charId * 3);      // CE9A5: $1C78 <- E4:2300[cid*3]
  int pa = romRd16(ROM_POSE_A_TBL + (unsigned)charId * 2);        // CE9BC: $1C99 <- E4:2600[cid*2] (bank E4)
  int pb = romRd16(ROM_POSE_B_TBL + (unsigned)charId * 2);        // CE9D3: $1CBA <- E4:2800[cid*2]
  int st = (romRd16(ROM_POSE_A_TBL + (unsigned)(charId + 1) * 2) - pa) >> 2;   // CEA0A: $966E stride
  if (e3base) *e3base = e3;
  if (sheetBase) *sheetBase = sh;
  if (ptrA) *ptrA = pa;
  if (ptrB) *ptrB = pb;
  if (stride) *stride = st;
  return 1;
}
// ---- Per-combatant status scan (C1/2F97, battle_status_render.md) ----
// The records CC/F77F {+0 offset from $5E4A + cmb*0x80 (bit 7 = end), +1 mask, +2 iconState, +3 pose class}: the first
// match wins; class 0xFF -> 3; iconState bit 7 -> no icon.
#define ROM_STATUS_SCAN_TBL 0x0CF77Fu
// When no record matches (C1/302C-3058): block +$02 bit 0 (the low-HP bit C1/B093 keeps, curHP <= maxHP / 8)
// with $A09B,Y == 0 gives $A441,Y := 80 (no icon) and pose class $12 (the kneel window, +$48), and resets a
// PC's pose cursor when `LDA #12 / CMP $A44C,Y` differs (C1/3041-3050). *lowHp reports it.
void CtBattleStatusScanEx(const uint8_t* mem, int cmb, int* poseCls, int* iconState, int* lowHp) {
  int cls = 3, icon = -1, low = 0, hit = 0;                // C1/2F97 defaults ($A09B/$A0A7 == 0 observed)
  if (mem && gRom && cmb >= 0 && cmb < 11 && (long)(ROM_STATUS_SCAN_TBL + 4) <= gRomLen) {
    uint32_t base = 0x5E4Au + (uint32_t)cmb * 0x80u;
    for (uint32_t r = ROM_STATUS_SCAN_TBL; (long)(r + 4) <= gRomLen; r += 4) {
      uint8_t off = CtRomByte(gRom, 0x400000L, (long)(r));
      if (off & 0x80) break;                               // bit 7 = end of the record list
      if (mem[base + off] & CtRomByte(gRom, 0x400000L, (long)(r + 1))) {                  // +1 = the bit mask
        uint8_t st = CtRomByte(gRom, 0x400000L, (long)(r + 2)), cl = CtRomByte(gRom, 0x400000L, (long)(r + 3));
        cls  = (cl == 0xFF) ? 3 : cl;                       // +3 = the pose class
        icon = (st & 0x80) ? -1 : st;                       // +2 = the icon state (bit 7 = none, e.g. dead)
        hit = 1;
        break;                                              // first match wins
      }
    }
    if (!hit && (mem[0x5E2F + (uint32_t)cmb * 0x80u] & 0x01) && !mem[0xA09B + cmb]) {   // C1/302C-303A
      cls = 0x12; icon = -1; low = 1;                       // C1/303C-3054 ($A441 := 80: no icon)
    }
  }
  if (poseCls)   *poseCls   = cls;
  if (iconState) *iconState = icon;
  if (lowHp)     *lowHp     = low;
}
void CtBattleStatusScan(const uint8_t* mem, int cmb, int* poseCls, int* iconState) {
  CtBattleStatusScanEx(mem, cmb, poseCls, iconState, NULL);
}

// ---- Status icon (C1/308C dispatch -> ($3216,X) handlers -> CC/F6D4 records) ----
// A handler arms a group offset into CC/F6D4 (4 x {int8 dx, int8 dy, tile, attr}, cycled), a dwell from CC/F5FD+k and
// the visibility flag. battle_status_render.md sec. 3.1/3.2/6.
#define ROM_STATUS_ICON_TBL    0x0CF6D4u   // 32 x 4-byte OAM records
#define ROM_STATUS_ICON_PERIOD 0x0CF5FDu   // the per-handler dwell periods
#define ROM_STATUS_ICON_SHEET  0x113900u   // the icon tile sheet; index = vramTile - 0x1A0

// CF/EE60-EE8F: the record the OAM builder draws for an armed icon, CC/F6D4[$A4D0,X + $A4DB,X * 4] (the
// handler's group offset plus the builder's 4-step cursor). Returns 0 when there is nothing to draw: the icon
// is not armed ($A48E), or $A4DB still holds the arm's $FF (the build pass runs before the main loop's arm in
// a frame, so an icon armed this frame is first drawn the next).
int CtBattleStatusIconLive(const uint8_t* mem, int cmb, int* dx, int* dy, int* tile, int* pal) {
  if (!gRom || !mem || cmb < 0 || cmb > 10) return 0;
  if (!mem[0xA48E + cmb]) return 0;
  int cur = mem[0xA4DB + cmb];
  if (cur > 3) return 0;
  uint32_t r = ROM_STATUS_ICON_TBL + (uint32_t)mem[0xA4D0 + cmb] + (uint32_t)cur * 4u;
  if ((long)(r + 4) > gRomLen) return 0;
  if (dx)   *dx   = (int)(int8_t)CtRomByte(gRom, 0x400000L, (long)(r));
  if (dy)   *dy   = (int)(int8_t)CtRomByte(gRom, 0x400000L, (long)(r + 1));
  if (tile) *tile = 0x100 | CtRomByte(gRom, 0x400000L, (long)(r + 2));
  if (pal)  *pal  = ((CtRomByte(gRom, 0x400000L, (long)(r + 3)) | mem[0xA5E3]) >> 1) & 7;      // FEE88 ORA $A5E3 (0x30: priority bits only)
  return 1;
}
// The icon's 4bpp tile data, mirroring CtBattlePcSheetTile's shape; vramTile is the full 0x1xx name. The ground shadow
// (CF/EA8A): one 16x16 OAM entry, name $02, attribute $A5E3 | $9F46; names $02/$03 match D1/5E82, palette 1's colours
// 13-15 are the boot's copy CC/E6D5. battle_sprite_zorder.md, "Source notes".
#define ROM_BATTLE_SHADOW_TILE 0x115E82u   /* D1/5E82: names $02,$03 */
#define ROM_BATTLE_OBJPAL1_TAIL 0x3F9E0Au  /* FF:9E0A: OBJ palette 1 colours 13..15 (CC/E6D5 -> $213A) */
const uint8_t* CtBattleShadowTile(int q) {             // q = 0..3 = names $02, $03, $12, $13 (the last two blank)
  static const uint8_t blank[32] = { 0 };
  if (!gRom || q < 0 || q > 3) return NULL;
  if (q >= 2) return blank;
  uint32_t a = ROM_BATTLE_SHADOW_TILE + (uint32_t)q * 32u;
  return CtRomPtr(gRom, gRomLen, a, 32);
}
// The boot's UI OBJ tiles: DMA channel 7 uploads at CC/E047-E0A1 and CC/E0EB-E147, 0x40 bytes (two 8x8 tiles)
// each from bank D1: D1/5EC2 -> $0060 (names 06 07, the selection bracket's corner), D1/5E82 -> $0020 (names
// 02 03, the ground shadow), D1/5F02 -> $0160 (names 16 17) and $0120 (names 12 13), the blank lower halves.
// CC/E22E: FF:9CF0 -> $0000 (names 00 01) and FF:9D30 -> $0100 (names 10 11), the target hand.
const uint8_t* CtBattleUiObjTile(int name) {
  long a;
  switch (name) {
    case 0x00: case 0x01: a = 0x3F9CF0L + (name - 0x00) * 32; break;
    case 0x10: case 0x11: a = 0x3F9D30L + (name - 0x10) * 32; break;
    case 0x02: case 0x03: a = 0x115E82L + (name - 0x02) * 32; break;
    case 0x06: case 0x07: a = 0x115EC2L + (name - 0x06) * 32; break;
    case 0x12: case 0x13: a = 0x115F02L + (name - 0x12) * 32; break;
    case 0x16: case 0x17: a = 0x115F02L + (name - 0x16) * 32; break;
    default: return NULL;
  }
  return gRom ? CtRomPtr(gRom, gRomLen, a, 32) : NULL;
}
int CtBattleObjPal1Tail(uint16_t out[16]) {           // colours 13..15 filled; the rest 0 (not derived here)
  if (!gRom || (long)(ROM_BATTLE_OBJPAL1_TAIL + 6) > gRomLen) return 0;
  for (int k = 0; k < 16; k++) out[k] = 0;
  for (int k = 0; k < 3; k++)
    out[13 + k] = (uint16_t)(CtRomByte(gRom, 0x400000L, (long)(ROM_BATTLE_OBJPAL1_TAIL + k * 2)) | (CtRomByte(gRom, 0x400000L, (long)(ROM_BATTLE_OBJPAL1_TAIL + k * 2 + 1)) << 8));
  return 1;
}
const uint8_t* CtBattleStatusIconTile(int vramTile) {
  if (!gRom || vramTile < 0x1A0) return NULL;
  uint32_t a = ROM_STATUS_ICON_SHEET + (uint32_t)(vramTile - 0x1A0) * 32u;
  return CtRomPtr(gRom, gRomLen, a, 32);
}

int CtBattlePcIdleWin(int charId, int facing, uint8_t poses[4], uint8_t dwells[4]) {
  long pa; int st;
  if (!CtBattlePcPoseStage(charId, 0, 0, &pa, 0, &st)) return 0;
  if (facing < 0 || facing > 3) return 0;
  uint32_t a = 0x240000u + (uint32_t)pa + (uint32_t)facing * (uint32_t)st + 3u * 4u;   // status class 3
  if ((long)(a + 4) > gRomLen) return 0;
  for (int i = 0; i < 4; i++) { if (poses) poses[i] = CtRomByte(gRom, 0x400000L, (long)(a + i)); if (dwells) dwells[i] = 0; }
  // Dwells are not decoded here (always 0): battlePcWalk reads them through CtBattlePcWinDwell.
  return 1;
}
int CtBattlePcWinPose(int charId, int winOff, int entry, int facing) {
  long pa; int st;
  if (!CtBattlePcPoseStage(charId, 0, 0, &pa, 0, &st)) return -1;
  if (facing < 0 || facing > 3 || winOff < 0 || entry < 0) return -1;
  uint32_t a = 0x240000u + (uint32_t)pa + (uint32_t)facing * (uint32_t)st + (uint32_t)(winOff + entry);
  if ((long)(a + 1) > gRomLen) return -1;
  int v = CtRomByte(gRom, 0x400000L, (long)(a));
  return (v == 0xFF) ? -1 : v;
}
// The per-entry dwell of a PC pose window, from ptrB (battle_pc_attack_sequencing.md sec. 2.1):
// E4:ptrB[charId] + winOff + entry, in frames. Unlike the pose byte it has no facing term: the pose index
// adds $82 = facing*stride at C1/42F6, the dwell reload at C1/42C9 does not, and C1/42EE stores the raw byte.
// 0 = the window terminator; -1 on failure.
int CtBattlePcWinDwell(int charId, int winOff, int entry) {
  long pb;
  if (!CtBattlePcPoseStage(charId, 0, 0, 0, &pb, 0)) return -1;
  if (winOff < 0 || entry < 0) return -1;
  uint32_t a = 0x240000u + (uint32_t)pb + (uint32_t)(winOff + entry);
  if ((long)(a + 1) > gRomLen) return -1;
  return CtRomByte(gRom, 0x400000L, (long)(a));
}
int CtBattlePcE3Rec(int charId, int idx, uint16_t cw[16], int8_t pos[8]) {
  long e3;
  if (!CtBattlePcPoseStage(charId, &e3, 0, 0, 0, 0)) return 0;
  uint32_t fl = (uint32_t)((((e3 >> 16) - 0xC0) << 16) | (e3 & 0xFFFF)) + (uint32_t)idx * 0x28;
  if ((long)(fl + 0x28) > gRomLen) return 0;
  for (int i = 0; i < 16; i++) cw[i] = (uint16_t)(CtRomByte(gRom, 0x400000L, (long)(fl + i * 2)) | (CtRomByte(gRom, 0x400000L, (long)(fl + i * 2 + 1)) << 8));
  for (int i = 0; i < 8; i++) pos[i] = (int8_t)CtRomByte(gRom, 0x400000L, (long)(fl + 0x20 + i));
  return 1;
}
const uint8_t* CtBattlePcSheetTile(int charId, int src) {
  long sh;
  if (!CtBattlePcPoseStage(charId, 0, &sh, 0, 0, 0) || src <= 0) return NULL;
  uint32_t fl = (uint32_t)((((sh >> 16) - 0xC0) << 16) | (sh & 0xFFFF)) + (uint32_t)src * 0x20;
  if ((long)(fl + 0x20) > gRomLen) return NULL;
  return CtRomPtr(gRom, gRomLen, fl, 0x20);
}
// A combatant's sheet as the tile builder C1/1C4A reads it, through the 24-bit pointer `$1C57 + 3 * cmb` the staging
// (CC/EAC4-EACF) fills from `$29C8,X` / `$29CA,X`: the decompressed sheet in bank $7F, or the ROM's own address for a
// raw 4bpp sheet (Magus as an enemy, id F9: D2:0000). battle_sheet_decomp.md.
int CtBattleCmbSheetRaw(const uint8_t* mem, int cmb) {
  return mem && cmb >= 0 && cmb < 11 && mem[0x1C59 + cmb * 3] >= 0xC0;
}
const uint8_t* CtBattleCmbRawSheetTile(const uint8_t* mem, int cmb, int src) {
  if (!gRom || src <= 0 || !CtBattleCmbSheetRaw(mem, cmb)) return NULL;
  long fl = (((long)mem[0x1C59 + cmb * 3] - 0xC0) << 16) | ((long)mem[0x1C58 + cmb * 3] << 8) | mem[0x1C57 + cmb * 3];
  fl += (long)src * 0x20;
  if (fl + 0x20 > gRomLen) return NULL;
  return CtRomPtr(gRom, gRomLen, fl, 0x20);
}
int CtBattleEnemyE3Rec(int id, int idx, int type, uint16_t cw[96], int8_t pos[48]) {
  CtEnemyPoseStage st;
  if (!CtBattleEnemyPoseStage(id, &st)) return 0;
  // Staged rec +7 & 7 -> $967C (CC/EA70-EA75); C1/1C69 `LDA $967C,X / ASL / LDA $CCF40A,X` reads the record
  // stride: CC:F40A = 0028 0050 0078 00F0 for types 0..3 = 4/8/12/24 cells * 10 bytes.
  if (type < 0 || type > 3 || (long)(0x0CF40A + type * 2 + 1) >= gRomLen) return 0;
  int rs = CtRomByte(gRom, 0x400000L, (long)(0x0CF40A + type * 2)) | (CtRomByte(gRom, 0x400000L, (long)(0x0CF40A + type * 2 + 1)) << 8);
  int ncell = rs / 10;                                            // record = [ncell*4 words][ncell dx,dy]
  if (ncell > 24) return 0;                                       // (the caller's buffers hold 24 cells)
  uint32_t fl = (uint32_t)((((st.e3base >> 16) - 0xC0) << 16) | (st.e3base & 0xFFFF)) + (uint32_t)idx * (uint32_t)rs;
  if ((long)(fl + (uint32_t)rs) > gRomLen) return 0;
  for (int i = 0; i < ncell * 4; i++) cw[i] = (uint16_t)(CtRomByte(gRom, 0x400000L, (long)(fl + i * 2)) | (CtRomByte(gRom, 0x400000L, (long)(fl + i * 2 + 1)) << 8));
  for (int i = 0; i < ncell * 2; i++) pos[i] = (int8_t)CtRomByte(gRom, 0x400000L, (long)(fl + (uint32_t)(ncell * 8) + i));
  return ncell;
}
// A combatant's cells, for every record type: the gather C1/1C4A-1F3C (rows at CC:F941 / CC:F3B6; type 2 outside
// combatant 3 takes layout 5, C1/1CA9-1CB8), the upload CF/E414 (CC:F957 -> CC:F967) and the names CF/EB94 (CC:F84D,
// CC:FAF3). A cell this combatant never wrote returns word 0; one past the 44 entries is dropped. battle_enemy_cells.md.
#define ROM_POSE_ROWS_TBL      0x0CF3B6u   /* CC:F3B6: 14-byte row layouts (six offsets, words per row, rows)    */
#define ROM_POSE_DEST_TBL      0x0CF941u   /* CC:F941: a combatant's first byte in the $7E OBJ mirror (C1/1CEB)  */
#define ROM_OBJ_UPLOAD_SRC     0x0CF957u   /* CC:F957: the NMI's upload sources (CF/E414)                        */
#define ROM_OBJ_UPLOAD_VRAM    0x0CF967u   /* CC:F967: their VRAM word addresses (CF/E434)                       */
#define ROM_OAM_TEMPLATE_PTR   0x0CF84Du   /* CC:F84D: an object's template entry (CF/E8E3)                      */
#define ROM_OAM_TEMPLATE       0x0CFAF3u   /* CC:FAF3: the name/attribute pairs CC/ED87 copies to $11B0          */
#define WRAM_OAM_TEMPLATE      0x11B0      /* CC/ED8B `STA $11B0,Y`                                              */
#define OAM_TEMPLATE_ENTRIES   44          /* CC/EDA5 `CPY #00B0`: 0xB0 / 4                                      */
int CtBattleEnemyCells(int cmb, int id, int pose, int type, CtEnemyCell* out, int max) {
  if (!gRom || cmb < 0 || cmb >= 11 || type < 0 || type > 3 || !out) return 0;
  if ((long)(ROM_OAM_TEMPLATE + 2 * OAM_TEMPLATE_ENTRIES) > gRomLen) return 0;
  uint16_t cw[96]; int8_t pos[48];
  int n = CtBattleEnemyE3Rec(id, pose, type, cw, pos);
  if (n <= 0) return 0;
  #define RD16(a) ((int)(CtRomByte(gRom, 0x400000L, (long)((a))) | (CtRomByte(gRom, 0x400000L, (long)((a) + 1)) << 8)))
  int lay = (type == 2 && cmb != 3) ? 5 : type;                      // C1/1CA6-1CB8
  const uint8_t* b = CtRomPtr(gRom, gRomLen, ROM_POSE_ROWS_TBL + (long)lay * 14, 14);
  int W = b[12], rows = b[13];                                       // C1/1CC3-1CCF
  int dst = RD16(ROM_POSE_DEST_TBL + (uint32_t)cmb * 2u);            // C1/1CEB
  int mirror0 = RD16(ROM_OBJ_UPLOAD_SRC) - 2 * RD16(ROM_OBJ_UPLOAD_VRAM);
  int16_t vt[256];
  for (int i = 0; i < 256; i++) vt[i] = -1;
  for (int r = 0, w = 0; r < rows && r < 6; r++) {                   // C1/1CE7-1F39
    int off = b[2 * r] | (b[2 * r + 1] << 8);
    for (int i = 0; i < W; i++, w++) {
      int a = dst + off + i * 0x20 - mirror0;
      if (a < 0 || (a & 0x1F) || w >= n * 4) continue;
      if ((a >> 5) < 256) vt[a >> 5] = (int16_t)w;
    }
  }
  int k0 = (RD16(ROM_OAM_TEMPLATE_PTR + (uint32_t)(0x0C + cmb) * 2u) - WRAM_OAM_TEMPLATE) / 4;
  #undef RD16
  int m = 0;
  for (int c = 0; c < n && m < max; c++) {
    int k = k0 + c;
    if (k < 0 || k >= OAM_TEMPLATE_ENTRIES) continue;
    int nm = CtRomByte(gRom, 0x400000L, (long)(ROM_OAM_TEMPLATE + (uint32_t)k * 2u));
    const int sub[4] = { nm, nm + 1, nm + 16, nm + 17 };
    CtEnemyCell* e = &out[m++];
    e->name = (uint8_t)nm; e->dx = pos[2 * c]; e->dy = pos[2 * c + 1];
    for (int q = 0; q < 4; q++) e->w[q] = (sub[q] < 256 && vt[sub[q]] >= 0) ? cw[vt[sub[q]]] : 0;
  }
  return m;
}
// The tiles the gather C1/1C4A writes for combatant `cmb`'s pose (the same rows as CtBattleEnemyCells): per tile its VRAM
// tile index (the OBJ mirror byte through the upload CF/E414, (m - $63AD) / 32) and the record's word (0 = the tile is
// cleared, C1/1D01; bit 14 = flipped through C0:FD00, C1/1DD3). Returns the count (at most `max`), 0 when unreadable.
int CtBattleEnemyGatherTiles(int cmb, int id, int pose, int type, int16_t* vtile, uint16_t* word, int max) {
  if (!gRom || cmb < 0 || cmb >= 11 || type < 0 || type > 3 || !vtile || !word) return 0;
  uint16_t cw[96]; int8_t pos[48];
  int n = CtBattleEnemyE3Rec(id, pose, type, cw, pos);
  if (n <= 0) return 0;
  #define RD16(a) ((int)(CtRomByte(gRom, 0x400000L, (long)((a))) | (CtRomByte(gRom, 0x400000L, (long)((a) + 1)) << 8)))
  int lay = (type == 2 && cmb != 3) ? 5 : type;                      // C1/1CA6-1CB8
  const uint8_t* b = CtRomPtr(gRom, gRomLen, ROM_POSE_ROWS_TBL + (long)lay * 14, 14);
  int W = b[12], rows = b[13];                                       // C1/1CC3-1CCF
  int dst = RD16(ROM_POSE_DEST_TBL + (uint32_t)cmb * 2u);            // C1/1CEB
  int mirror0 = RD16(ROM_OBJ_UPLOAD_SRC) - 2 * RD16(ROM_OBJ_UPLOAD_VRAM);
  #undef RD16
  int k = 0;
  for (int r = 0, w = 0; r < rows && r < 6; r++) {                   // C1/1CE7-1F39
    int off = b[2 * r] | (b[2 * r + 1] << 8);
    for (int i = 0; i < W; i++, w++) {
      int a = dst + off + i * 0x20 - mirror0;
      if (a < 0 || (a & 0x1F) || w >= n * 4 || k >= max) continue;
      vtile[k] = (int16_t)(a >> 5); word[k] = cw[w]; k++;
    }
  }
  return k;
}
// The NMI's OBJ uploads, for the picture's VRAM image of the fight's OBJ tiles (field.c): CF/E3F8 ships group `group`
// (`$A4`, cmb -1), CF/E481 the one combatant `cmb` (group -1); a corpse's dissolve ends (group -2, cmb); CD/3ED2 ships an
// effect OBJ sheet from `$7E:2D00` to VRAM word `cmb` (group -3, battleFxObjSheetPack). NULL: nobody keeps the image.
void (*g_ctBattleObjUploadHook)(const uint8_t* mem, int group, int cmb) = NULL;
// Run k (0-7) of CF/E3F8's table: group k & 3's first (k < 4) or second run -- its VRAM word (CC:F967[k]) and its byte
// count (CC:F977[k]; 0 = no run, CF/E45B). Returns 0 when unreadable.
// A combatant's gathers (C1/1C4A past its C1/1C60 equality test): the boot's (C1/34BA), an anim script's (C1/4307), the
// walks' (C1/2F10 / C1/345D) -- counted, so the picture knows when a dissolved corpse's mirror was built again.
static uint32_t gGatherGen[11];
uint32_t CtBattleGatherGen(int cmb) { return (cmb >= 0 && cmb < 11) ? gGatherGen[cmb] : 0; }
// A corpse's dissolve region: CE:F17C[cmb] (its VRAM word) and CE:F156[type] (the bytes a level ships, CD/00D4-00ED).
int CtBattleDissolveRegion(int cmb, int type, int* vramWord, int* bytes) {
  if (!gRom || cmb < 0 || cmb >= 11 || (long)0x0EF1A0 > gRomLen) return 0;
  *vramWord = CtRomByte(gRom, 0x400000L, (long)(0x0EF17C + cmb * 2)) | (CtRomByte(gRom, 0x400000L, (long)(0x0EF17D + cmb * 2)) << 8);
  *bytes = CtRomByte(gRom, 0x400000L, (long)(0x0EF156 + (type & 7) * 2)) | (CtRomByte(gRom, 0x400000L, (long)(0x0EF157 + (type & 7) * 2)) << 8);
  return 1;
}
int CtBattleObjUploadRun(int k, int* vramWord, int* bytes) {
  if (!gRom || k < 0 || k > 7 || (long)(ROM_OBJ_UPLOAD_VRAM + 0x20) > gRomLen) return 0;
  *vramWord = CtRomByte(gRom, 0x400000L, (long)(ROM_OBJ_UPLOAD_VRAM + k * 2)) | (CtRomByte(gRom, 0x400000L, (long)(ROM_OBJ_UPLOAD_VRAM + k * 2 + 1)) << 8);
  *bytes = CtRomByte(gRom, 0x400000L, (long)(ROM_OBJ_UPLOAD_VRAM + 0x10 + k * 2)) | (CtRomByte(gRom, 0x400000L, (long)(ROM_OBJ_UPLOAD_VRAM + 0x10 + k * 2 + 1)) << 8);
  return 1;
}
#define ROM_ENEMY_PAL_TBL 0x240000u   /* E4/0000 + record[+2]*24 = OBJ colors 1..12 */
int CtBattleEnemyPalRom(int id, uint16_t out[16]) {
  if (!gRom || id < 0 || id > 0xFF) return 0;
  int pi = CtRomByte(gRom, 0x400000L, (long)(ROM_FIELD_RECS + (unsigned)id * 10 + 2));
  uint32_t fl = ROM_ENEMY_PAL_TBL + (uint32_t)pi * 24;
  if ((long)(fl + 24) > gRomLen) return 0;
  memset(out, 0, 16 * sizeof(uint16_t));                          // idx 0 transparent; 13-15 unused
  for (int c = 0; c < 12; c++) out[1 + c] = (uint16_t)(CtRomByte(gRom, 0x400000L, (long)(fl + c * 2)) | (CtRomByte(gRom, 0x400000L, (long)(fl + c * 2 + 1)) << 8));
  return 1;
}
#define ROM_DWELL_REMAP_TBL 0x0CFBCEu /* CC/FBCE: raw ptrB byte -> dwell ticks (floor(raw/5) staircase);
                                         the tick C1/33F4-33FD: $9799[k] = CC/FBCE[[ptrB]+$86+k] */
int CtBattleEnemyIdleWin(int id, int mode, int facing, uint8_t poses[8], uint8_t dwells[8]) {
  CtEnemyPoseStage st;
  if (!CtBattleEnemyPoseStage(id, &st)) return 0;
  if (mode < 0 || mode > 0xFF || facing < 0 || facing > 3) return 0;
  int cls  = CtRomByte(gRom, 0x400000L, (long)(ROM_POSE_CLASS_TBL + (unsigned)mode));           // CC/FB91[mode]
  int base = (cls == 0) ? 0x0C : (cls == 1) ? 0x04 : 0x18;        // = anims 3 / 1 / 6, i.e. anim*4
  int off  = base + facing * st.stride;
  uint32_t a = 0x240000u | ((uint32_t)st.ptrA & 0xFFFF);
  uint32_t b = 0x240000u | ((uint32_t)st.ptrB & 0xFFFF);
  if ((long)(a + off + 8) > gRomLen || (long)(b + base + 8) > gRomLen) return 0;
  for (int i = 0; i < 8; i++) {
    if (poses) poses[i] = CtRomByte(gRom, 0x400000L, (long)(a + off + i));
    // Dwells (C1/33F1-3405): ptrB is indexed by the class base $86 only (no facing term), and the raw byte
    // passes through the CC/FBCE remap (battle_facing_engine.md).
    if (dwells) dwells[i] = CtRomByte(gRom, 0x400000L, (long)(ROM_DWELL_REMAP_TBL + CtRomByte(gRom, 0x400000L, (long)(b + base + i))));
  }
  return 1;
}

// CT text encoding (battle_boot.md sec. 4): 'A'-'Z'=0xA0-0xB9, 'a'-'z'=0xBA-0xD3, '0'-'9'=0xD4-0xDD.
static char ctChar(uint8_t c) {
  if (c >= 0xA0 && c <= 0xB9) return (char)('A' + c - 0xA0);
  if (c >= 0xBA && c <= 0xD3) return (char)('a' + c - 0xBA);
  if (c >= 0xD4 && c <= 0xDD) return (char)('0' + c - 0xD4);
  if (c == 0xFF) return ' ';
  return '?';
}
int CtBattleEnemyName(int id, char* out, int cap) {
  if (!out || cap < 1) return 0;
  out[0] = 0;
  if (!gRom || id < 0 || id > 255) return 0;
  const uint8_t* r = CtRomPtr(gRom, gRomLen, ROM_ENEMY_NAMES + (long)id * 11, 11);
  int n = 0;
  // 0xEF is a space, not a terminator: the 11 bytes are the name left-justified and 0xEF-padded, and a
  // two-word name carries 0xEF inside it ("Blue Imp", id 0x0C). Only the trailing run is trimmed.
  for (int i = 0; i < 11 && n < cap - 1; i++) out[n++] = (r[i] == 0xEF) ? ' ' : ctChar(r[i]);
  while (n > 0 && out[n - 1] == ' ') n--;
  out[n] = 0;
  return n;
}

// ------------------------------------------------------------------- Staging
// PC battle-block destinations, ROM ptr table FD/A80B (seats 0-2 = PCs; 0x5FAD+ = the enemy slots).
static const uint16_t kPcBlock[3] = { 0x5E2D, 0x5EAD, 0x5F2D };
#define ENEMY_BLOCK(slot) (0x5FADu + (unsigned)(slot) * 0x80u)

// FD/B033: an item id -> the byte offset of its stat record inside bank $CC. Returns -1 for an id
// with no record (FD/B0B5 `CMP #F2 / BCS ->B0D4` returns with X untouched).
static int battleItemRecOff(int id) {
  if (id < 0x5A) return (int)ROM_EQ_WEAPON + id * 5;
  if (id < 0x7B) return (int)ROM_EQ_ARMOR  + (id - 0x5A) * 3;
  if (id < 0x94) return (int)ROM_EQ_HELMET + (id - 0x7B) * 3;
  if (id < 0xBC) return (int)ROM_EQ_ACCESS + (id - 0x94) * 4;
  if (id < 0xF2) return (int)(ROM_ITEM_AMOUNT_TBL - 0x0C0000u) + (id - 0xBC) * 4;
  return -1;
}
// One C1/CF15 pass (a 3-seat loop over FD/A80B; the caller passes source offset $06, destination $08 and
// count $0A): block[dst .. dst+n-1] = $CC:0000[FD_B033(block[src]) .. +n-1] (1CF2D-1CF35).
static void battleEquipCopy(uint8_t* s, const uint8_t* rom, long romLen,
                            unsigned blk, int srcOff, int dstOff, int n) {
  if (!s || !rom) return;
  int off = battleItemRecOff(s[blk + srcOff]);
  if (off < 0) return;
  for (int i = 0; i < n; i++) {
    long a = 0x0C0000L + off + i;
    if (a >= romLen) break;
    s[blk + dstOff + i] = CtRomByte(rom, 0x400000L, (long)(a));
  }
}
// The PC attack record per character id: C1/BFF3 seat -> charId, C1/BFFF CC/2583 -> the action id, C1/D53A / D5CD
// CC/1BEB, C1/D5EF CC/213F -> $AEE6..$AEF1 (+5 = the formula type, +9 = the power); no weapon-class branch. `type` and
// `pow` are always written; returns the record index. battle_pc_damage_formulas.md sec. 1.
int battlePcAtkRecord(const uint8_t* s, const uint8_t* rom, int atkCmb, int* type, int* pow) {
  int rec = 0x3A;                                            // the ROM's own value for 4 of 7 charIds
  int cid = (s && atkCmb >= 0 && atkCmb < 3) ? s[0xAEFF + atkCmb] : 0xFF;
  if (rom && cid < 8) {
    int act = CtRomByte(rom, 0x400000L, (long)(ROM_PC_ACTION_SEL + cid));                  // C1/BFFF
    int r   = CtRomByte(rom, 0x400000L, (long)(ROM_PC_ACT_REC + act * 11 + 5));            // C1/D5CD ($B2C7 = 0: the first entry)
    if (!(r & 0x80)) rec = r;                                // C1/D5D4 BIT #80 = list terminator
  }
  if (type) *type = rom ? CtRomByte(rom, 0x400000L, (long)(ROM_PC_ATK_REC + rec * 12 + 5)) : 1;
  if (pow)  *pow  = rom ? CtRomByte(rom, 0x400000L, (long)(ROM_PC_ATK_REC + rec * 12 + 9)) : 8;
  return rec;
}

// C1/FC00-FC7B, the boot's equipment derive for one PC block: C1/CF15 copies the weapon / helmet / armor / accessory
// records over the sheet's FF placeholders, +0x3E = min(0xFF, +0x37 + +0x48 + +0x70). FD/B141 / FD/B14D apply one
// stat-bonus pair ([flags, amount] in bank CC, MSB first). battle_pc_damage_formulas.md sec. 3.
static void battleStatBonusPair(uint8_t* s, const uint8_t* rom, long romLen, unsigned blk, int idx) {
  long x = 0x0C0000L + 0x29D7L + (long)idx * 2;                  // B14D-B157: A*2 + $0E
  if (x + 1 >= romLen) return;
  int amt = CtRomByte(rom, 0x400000L, (long)(x + 1)), f = CtRomByte(rom, 0x400000L, (long)(x));                              // B159 $0A / B15F $04
  static const struct { int off, cap; } st[7] = { {0x36,0x63}, {0x38,0x10}, {0x37,0x63}, {0x3A,0x63},
                                                  {0x3B,-1}, {0x39,0x63}, {0x3C,0x63} };
  for (int k = 0; k < 7; k++, f = (f << 1) & 0xFF) {             // BPL / ASL $04, seven times
    if (!(f & 0x80)) continue;
    int v = s[blk + st[k].off] + amt;
    if (st[k].cap < 0) v = (v > 0xFF) ? 0xFF : v;                // B1CB BCC / LDA #FF
    else { v &= 0xFF; if (v >= st[k].cap) v = st[k].cap; }       // CMP #cap / BCC / LDA #cap
    s[blk + st[k].off] = (uint8_t)v;
  }
}
// C1/CF69 -- the record's +5 byte: low nibble = amount, high four bits = which of +3F/+40/+41/+42 get it
// (MSB first, plain 8-bit adds, no ceiling).
static void battleStatBonusRes(uint8_t* s, const uint8_t* rom, long romLen, unsigned blk, long rec) {
  if (rec + 5 >= romLen) return;
  int f = CtRomByte(rom, 0x400000L, (long)(rec + 5));                                          // CF6C LDA $CC0005,X / BNE
  if (!f) return;
  int amt = f & 0x0F;
  for (int k = 0; k < 4; k++, f = (f << 1) & 0xFF)
    if (f & 0x80) s[blk + 0x3F + k] = (uint8_t)(s[blk + 0x3F + k] + amt);
}
static void battlePcEquipDerive(uint8_t* s, const uint8_t* rom, long romLen, unsigned blk, int aeff) {
  if (!s || !rom) return;
  // C1/CE40 `LDA $AEFF,X / CMP #FF / BNE / JMP C1/CF14`: the base-stat copy and the equipment bonuses skip a seat
  // C1/FB06 emptied ($A09B), whose block keeps the sheet's own +36..+42; the C1/CF15 copies and C1/FC5D-FCEC below run
  // on all three seats.
  if (aeff != 0xFF) {
    // C1/CE3A (the three seats, C1/FBF3-FBFD): the sheet's +0B..+11 become the battle stats +36..+3C, then the weapon,
    // armor and helmet records add their bonuses (FD/B141, C1/CF69). battle_pc_damage_formulas.md, "Source notes".
    s[blk + 0x36] = s[blk + 0x0B]; s[blk + 0x38] = s[blk + 0x0D]; s[blk + 0x37] = s[blk + 0x0C];   // CE59-CE68
    s[blk + 0x3A] = s[blk + 0x0F]; s[blk + 0x3B] = s[blk + 0x10];                                   // CE6B-CE74
    s[blk + 0x39] = s[blk + 0x0E]; s[blk + 0x3C] = s[blk + 0x11];                                   // CE77-CE80
    static const struct { int field, sub, base; } eq[3] = { {0x29, 0x00, 0x06A4}, {0x28, 0x5A, 0x08C0},
                                                            {0x27, 0x7B, 0x0986} };
    for (int k = 0; k < 3; k++) {                                  // CE83 / CEB0 / CEE2
      int id = (s[blk + eq[k].field] - eq[k].sub) & 0xFF;          // `SEC / SBC #sub` in 8 bits (TDC above)
      long rec = 0x0C0000L + eq[k].base + (long)id * 6;            // C1/C90B: id * 6, `ADC #base`
      if (rec + 5 >= romLen) continue;
      if (CtRomByte(rom, 0x400000L, (long)(rec + 4))) battleStatBonusPair(s, rom, romLen, blk, CtRomByte(rom, 0x400000L, (long)(rec + 4)));   // JSL FD/B141 ($0E = $29D7)
      battleStatBonusRes(s, rom, romLen, blk, rec);                                // JSR C1/CF69
    }
  }
  battleEquipCopy(s, rom, romLen, blk, 0x29, 0x43, 6);         // 1FC08: weapon
  battleEquipCopy(s, rom, romLen, blk, 0x27, 0x70, 3);         // 1FC17: helmet
  battleEquipCopy(s, rom, romLen, blk, 0x28, 0x48, 3);         // 1FC26: armor
  battleEquipCopy(s, rom, romLen, blk, 0x2A, 0x4B, 4);         // 1FC35: accessory
  int def = (int)s[blk + 0x37] + (int)s[blk + 0x48] + (int)s[blk + 0x70];   // 1FC5D-1FC7B
  s[blk + 0x3E] = (uint8_t)(def > 0xFF ? 0xFF : def);          // 1FC71 CMP #00FF / BCC
  // 1FC7F: the accessory's stat pair -- `LDA $004C,Y / BIT #40 / BEQ / LDA $004D,Y / BEQ`, then JSL FD/B14D
  // with that byte in A ($0E = $29D7): the same walk as the equipment's.
  if ((s[blk + 0x4C] & 0x40) && s[blk + 0x4D]) battleStatBonusPair(s, rom, romLen, blk, s[blk + 0x4D]);
  // 1FC98-1FCEC: +3D, the attack. `LDA $AEFF,Y / CMP #01|#02` picks +3A (Marle, Lucca) else +36 as the stat.
  // Note: the other term is `LDA $CC0000,X` read after 1FCC8/1FCD1 `LDX $12` reloaded X with the block
  // address, so it is the ROM byte at CC:[block]; the weapon-record index 1FCB1 put in X is discarded. The
  // 16-bit `ADC / BCC` cannot carry for two bytes, so the low byte is stored.
  { int cid = aeff;                                              // 1FCBD LDA $AEFF,Y (FF once C1/FB06 emptied it)
    int stat = (cid == 1 || cid == 2) ? s[blk + 0x3A] : s[blk + 0x36];
    long rb = 0x0C0000L + (long)blk;
    if (rb < romLen) s[blk + 0x3D] = (uint8_t)(stat + CtRomByte(rom, 0x400000L, (long)(rb))); }
}

static CtBattleSoundSink gBattleSnd;
static int gBattleSndOn = 0;
void CtBattleSetSoundSink(const CtBattleSoundSink* sink) {
  if (sink && sink->post) { gBattleSnd = *sink; gBattleSndOn = 1; }
  else { gBattleSndOn = 0; }
}
// This frame's NMI as the main thread finds it (CtBattleSoundSink.postRule): the line the service's last raster wait
// releases (CD/09AA's `LDA #40 / JSR CD/3B82`, or op C1, CD/1D93) and whether it ran the pad latch (D1/E7DA `JSL
// CD/0C95`). oracle_logical_frames.md, "Source notes".
static int gBattleNmiLine = 0, gBattleNmiPad = 0;
void battleNmiWaitLine(int b) { gBattleNmiLine = b > gBattleNmiLine + 1 ? b : gBattleNmiLine + 1; }
static void battleSndPostJsl(CtBattleHost* h, uint8_t* s) {
  if (!gBattleSnd.postRule) { gBattleSnd.post(gBattleSnd.ctx, s); return; }
  // Under the timing rule (docs/DECISIONS.md) the JSL costs its own SPC time from where this frame's NMI left
  // the beam; the frames it crosses stall the main thread (battleTickBody's sndStall gate). An SFX post
  // normally crosses none: the driver answers within one of its loops.
  int n = gBattleSnd.postRule(gBattleSnd.ctx, s, gBattleNmiLine, gBattleNmiPad);
  if (n > 0) {
    h->sndStall += n;
    if (getenv("CT_SNDTRACE"))
      fprintf(stderr, "[snd] battle f%d cmd=%02X p1=%02X: the JSL crossed %d vblank(s) -- the main thread stalls\n",
              h->frames, s[0x1E00], s[0x1E01], n);
  }
}
// One panned SFX post, in the ROM's order (C1/619F-61B5): $1E01 (id), the command $1E00, $1E02 (pan), then
// `JSL C7/0004`. $1E03 is left alone: no handler in the family writes it.
static int battleSfxPost(CtBattleHost* h, uint8_t cmd, uint8_t id, uint8_t pan) {
  if (!gBattleSndOn) return 0;                    // no host wire -> stage nothing (byte-identical headless)
  uint8_t* s = h->mem;
  s[0x1E01] = id; s[0x1E00] = cmd; s[0x1E02] = pan;
  int v0 = (gBattleSnd.voices) ? gBattleSnd.voices(gBattleSnd.ctx) : -1;
  battleSndPostJsl(h, s);
  // Did a sound come out? (the staging is traced elsewhere)
  if (getenv("CT_BATTLE_SFXVOICES")) {
    int v1 = (gBattleSnd.voices) ? gBattleSnd.voices(gBattleSnd.ctx) : -1;
    fprintf(stderr, "battlesfxout f%d cmd=%02X id=%02X pan=%02X voices %d -> %d\n",
            h->frames, cmd, id, pan, v0, v1);
  }
  return 1;
}
// ...and the same post made by the ACTION SCRIPT's sound ops (78-7D, C1/619E / 61C1 / 61EB / 61F5): the ROM runs them
// after the menu pass C1/10FA and its blip C1/1B55, so on an action's frames they wait here for the pass
// (battleTickBody, the `wasFrozen` branch). audio_commands.md.
static int battleSfxPostNoPan(CtBattleHost* h, uint8_t cmd, uint8_t id);   // (below)
static struct { uint8_t cmd, id, pan, nopan; } gScriptSfxQ[8];
static int gScriptSfxN, gScriptSfxDefer;
static int battleSfxPostScript(CtBattleHost* h, uint8_t cmd, uint8_t id, uint8_t pan) {
  if (!gBattleSndOn) return 0;
  if (gScriptSfxDefer && gScriptSfxN < 8) {
    gScriptSfxQ[gScriptSfxN].cmd = cmd; gScriptSfxQ[gScriptSfxN].id = id; gScriptSfxQ[gScriptSfxN].pan = pan;
    gScriptSfxQ[gScriptSfxN].nopan = 0; gScriptSfxN++;
    return 1;
  }
  return battleSfxPost(h, cmd, id, pan);
}
static void battleScriptSfxFlush(CtBattleHost* h) {
  gScriptSfxDefer = 0;
  for (int k = 0; k < gScriptSfxN; k++)
    if (gScriptSfxQ[k].nopan) battleSfxPostNoPan(h, gScriptSfxQ[k].cmd, gScriptSfxQ[k].id);
    else battleSfxPost(h, gScriptSfxQ[k].cmd, gScriptSfxQ[k].id, gScriptSfxQ[k].pan);
  gScriptSfxN = 0;
}
// ...and a corpse's death sound the same way: CD/0043's wait CD/3E75 runs the menu pass (CD/3E78 `JSL C1/0012`), so the
// `LDA #95 / JSR CD/3B71` that follows comes after that frame's blip. audio_commands.md, "Source notes".
static struct { uint8_t pan; } gDeathSfxQ[8];
static int gDeathSfxN;
static void battleDeathSfxFlush(CtBattleHost* h) {
  for (int k = 0; k < gDeathSfxN; k++) battleSfxPost(h, 0x18, 0x95, gDeathSfxQ[k].pan);
  gDeathSfxN = 0;
}
// The same post without a pan write. C1/40D3-40DD is `LDA #FF / STA $1E01 / LDA #18 / STA $1E00 /
// JSL $C7:0004` with no $1E02 store, so the driver sees whatever pan the previous post left.
static int battleSfxPostNoPan(CtBattleHost* h, uint8_t cmd, uint8_t id) {
  if (!gBattleSndOn) return 0;
  uint8_t* s = h->mem;
  s[0x1E01] = id; s[0x1E00] = cmd;
  battleSndPostJsl(h, s);
  return 1;
}
// ...and C1/40D3's own: the action loop's exit is the script's thread too, so on an action's frame it comes after the
// frame's menu pass and its blip. MEASURED on the rule's cartridge, route leg 116 (the Ocean Palace, f52728): `$1E00` = 19
// by C1/1B5D, then `$1E01` = FF / `$1E00` = 18 by C1/40D8 / 40DD; the port posted the FF first.)
static int battleSfxPostScriptNoPan(CtBattleHost* h, uint8_t cmd, uint8_t id) {
  if (!gBattleSndOn) return 0;
  if (gScriptSfxDefer && gScriptSfxN < 8) {
    gScriptSfxQ[gScriptSfxN].cmd = cmd; gScriptSfxQ[gScriptSfxN].id = id; gScriptSfxQ[gScriptSfxN].pan = 0;
    gScriptSfxQ[gScriptSfxN].nopan = 1; gScriptSfxN++;
    return 1;
  }
  return battleSfxPostNoPan(h, cmd, id);
}
// ---- Battle UI blip (battle_ui_sfx_sites.md). `C1/1B55: STZ $1E01 / LDA #19 / STA $1E00 / LDA #80 /
// STA $1E02 / JSL C7/0004` -- id 00, cmd $19, pan $80. It is the whole cursor/confirm/cancel sound of the
// battle menu (29 `JSR $1B55` sites, no other caller); bank C1 has no separate confirm, cancel or buzz id.
static void battleUiBlip(CtBattleHost* h, const char* romSite, const char* pass) {
  if (battleSfxPost(h, 0x19, 0x00, 0x80) || !gBattleSndOn)
    if (getenv("CT_BATTLE_TRACE"))
      // `pass=` names the menu pass that posted it: `live` = the idle loop's C1/10C6, `frozen` = an action
      // loop's C1/10FA (battleMenuPass). $A013 alone cannot tell them apart.
      fprintf(stderr, "battlesfx f%d cursor-blip id=00 pan=80 (C1/%s) pass=%s A013=%d\n",
              h->frames, romSite, pass, h->mem[0xA013]);
}
// The blip dispatch, C1/115F: each of the 29 sites is a `JSR C1/1B55` right before the dispatcher's `JMP <handler>`, so
// the blip is on the button edge. Order: `$9609` -> C1/1561, `$95DB` -> C1/1320 tech / C1/143D item, else C1/118F.
// Called from battleMenuInput. battle_ui_sfx_sites.md.
static void battleUiBlipDispatch(CtBattleHost* h, int aE, int bE, int upE, int dnE, int lE, int rE,
                                 const char* pass) {
  uint8_t* s = h->mem;
  const char* site = 0;
  if (s[0x9609] != 0) {                              // --- target-select (C1/1561), dispatched first
    if      (aE)        site = "15EE";               //   A/X confirm   ($EE & C0)
    else if (bE)        site = "1574";               //   B cancel      ($EE & 08)
    else if (dnE || rE) site = "1602";               //   Right/Down -> next ($EF & 05)
    else if (upE || lE) site = "1611";               //   Left/Up    -> prev ($EF & 0A)
  } else if (h->techOpen) {                          // --- tech list (C1/1320)
    if      (aE)        site = "1334";               //   A confirm
    else if (bE)        site = "1340";               //   B cancel
    else if (upE || lE) site = "1350";               //   Up/Left  -> prev
    else if (dnE || rE) site = "1360";               //   Down/Right -> next
  } else if (h->itemOpen) {                          // --- item list (C1/143D)
    if      (aE)        site = "1443";
    else if (bE)        site = "144F";
    else if (upE)       site = "145F";               //   (Up and Left come in as up, Down and Right as down)
    else if (dnE)       site = "146F";
    else if (lE)        site = "147B";               //   L -> C1/151C
    else if (rE)        site = "1487";               //   R -> C1/1537
  } else {                                           // --- command level (C1/118F)
    if      (aE)        site = "11D8";               //   A -> C1/127B (the $A0A7 Tech/Item veto comes after)
    else if (upE)       site = "11B7";               //   Up   -> C1/1250
    else if (dnE)       site = "11C3";               //   Down -> C1/1264
    // The ready-PC switch is silent with a single enqueued PC: C1/11E1 / C1/1218 `LDA $A6DE / DEC A /
    // BEQ ->skip` skip only the JSR; the $A6DD head still cycles.
    else if (lE || rE) {
      site = (s[0xA6DE] > 1) ? (lE ? "11E7" : "121E") : 0;
      // The gate's decision is traced, so a check can see the silent case (regress.py matches substrings).
      if (getenv("CT_BATTLE_TRACE"))
        fprintf(stderr, "battlesfx f%d ready-switch A6DE=%d blip=%d pass=%s (C1/11E1)\n",
                h->frames, s[0xA6DE], site ? 1 : 0, pass);
    }
  }
  if (site) battleUiBlip(h, site, pass);
}
// ---- The strip's enemy-name list (CC/ECB2-CED86) ----
// Built once at staging: CC/ECB2 walks the 8 slots (`$96F8,X` present, `$9FFA,X` hidden), dedupes the ids into $98FF,
// counts into $98CC[k] and copies CC:6500 + id*11 to $7EACBC + k*24. battle_hud_enemy_names.md.
static void battleStageEnemyNames(CtBattleHost* h) {
  uint8_t* s = h->mem;
  int ids[3] = { -1, -1, -1 }, cnt[3] = { 0, 0, 0 };
  for (int slot = 0; slot < 8; slot++) {
    const uint8_t* rec = s + 0x29BF + slot * 12;
    if (rec[6] & 0x80) continue;                       // CC/ECC0 `LDA $96F8,X / BEQ`  -- slot empty
    if (rec[7] & 0x80) continue;                       // CC/ECC5 `LDA $9FFA,X / BMI`  -- slot hidden
    int id = rec[5], k = 0;
    while (k < 3 && ids[k] >= 0 && ids[k] != id) k++;  // CC/ECCE-ECDB: already in the list?
    if (k >= 3) continue;                              // (a 4th distinct type: the ROM runs its cursor off
    if (ids[k] < 0) ids[k] = id;                       //  the end of the 3-entry list -- see the dossier)
    cnt[k]++;                                          // CC/ECE6 `INC $80,X`
  }
  for (int k = 0; k < 3; k++) {
    s[0x98FF + k * 2] = (uint8_t)(ids[k] < 0 ? 0xFF : ids[k]);      // the distinct-id list  (CC/ECDF)
    s[0x9900 + k * 2] = (uint8_t)(ids[k] < 0 ? 0xFF : 0x00);        //   high byte 0xFF = unused (CC/ED09)
    s[0x98CC + k] = (uint8_t)cnt[k];                                // per-type count (CC/ECF4-ED00)
    if (ids[k] < 0) continue;                                       // CC/ED0C BMI: no row written
    uint8_t* dst = s + 0xACBC + k * 24;                             // CC/ED53: dest = $ACBC + $80*12,
    memset(dst, 0xFF, 24);                                          //   $80 = k*2 -> 24-byte stride
    if (gRom && gRomLen >= (long)(ROM_ENEMY_NAMES + 256 * 11))
      CtRomCopy(dst, gRom, gRomLen, ROM_ENEMY_NAMES + (long)ids[k] * 11, 11);   // CC/ED20-ED47 + the ED60 copy
  }
  // CT_BATTLE_STAGEDBG: the built list, one line per row.
  if (getenv("CT_BATTLE_STAGEDBG")) {
    for (int k = 0; k < 3; k++) {
      if (ids[k] < 0) continue;
      char nm[16] = ""; CtBattleEnemyName(ids[k], nm, sizeof nm);
      fprintf(stderr, "enemynames: row%d id=%02X x%d '%s'\n", k, ids[k], cnt[k], nm);
    }
  }
}
uint8_t gDeathScanPend[11];                              // a death with no routine whose CF/FE20 stores wait for C1/881C
static void stageAll(CtBattleHost* h) {
  uint8_t* s = h->mem;
  // (0) FD/B2DE, the demo battle's character sheets (C1/FA8F `JSL FDB2DE`, then C1/FA93 `JSL FDB22E`): with `$2989` bit
  // 5, FD/B33F copies CC:0000..022F -> $2600..$282F and FD/B2EC sets each sheet's level bytes and HP/MP from FD:[B99C +
  // $29AC*2]. battle_boot.md, "Source notes".
  if (s[0x2989] & 0x20 && gRom && gRomLen >= 0x3DBA4AL) {
    s[0xAF1D] = 0; s[0xAEC5] = 3;                                         // FD/B33F-B344
    CtRomCopy(s + 0x2600, gRom, gRomLen, 0x0C0000, 0x230);                           // FD/B347-B354
    for (int x = 0; x < 0x200; x++) s[0x2400 + x] = (uint8_t)x;           // FD/B356-B360
    int ti = s[0x29AC] * 2;                                               // FD/B2EC-B2F3
    long src = 0x3D0000L | (CtRomByte(gRom, 0x400000L, (long)(0x3DB99C + ti)) | (CtRomByte(gRom, 0x400000L, (long)(0x3DB99C + ti + 1)) << 8));
    for (int y = 0; y < 0x280 && src + 8 <= gRomLen; y += 0x50, src += 8) {
      s[0x260B + y] = 0x23; s[0x260E + y] = 0x23; s[0x260C + y] = 0x80;   // FD/B2FD-B307
      CtRomCopy(s + 0x2603 + y, gRom, gRomLen, src, 8);                              // FD/B30C-B32B (four LE words)
    }
  }
  // (0b) The command-block / confirm-FIFO state a battle starts from. CF/FB94 zero-fills the battle page
  // ($2D00..$ACEB), FD/A989 a second span, then FD/B7E1-B7E7 `STA $93F3 / $93FA / $9401` (A = FF: each
  // seat's command record +5) and CC/E30F-E318 `STA $99D4..$99D7` (A = FF: the confirm FIFO empty).
  // Note: only these bytes are written here; the engine keeps state of its own in the page CF/FB94 clears.
  memset(s + 0x93EE, 0, 21);                                               // CF/FB94 (this span)
  memset(s + 0x9708, 0, 0x16); memset(s + 0xA003, 0, 11);                  // CF/FB94: the offsets and the flag the enemy
                                                                           //   loader's CC/EB95-EBBE set (PEEK_POKE'd 55 at
                                                                           //   $A00A: 00 by CF/FB9A, then CC/EBA0's INC)
  s[0x93F3] = s[0x93FA] = s[0x9401] = 0xFF;                                // FD/B7E1-B7E7
  // FD/B758-B767 (A = X = 0, FD/B732's `TDC / TAX`): the TP pool $B2DB-$B2DD that FD/ABF6 sums each kill into, $B2AF,
  // and $B2B0..$B2B5 -- the per-seat result flags (bit 7 a level-up, 08 / 04 / 02 a single / dual / triple tech,
  // C1/F205) the results sequencer FD/AD8C reads.
  s[0xB2DB] = s[0xB2DC] = s[0xB2DD] = 0; s[0xB2AF] = 0;
  for (int k = 0; k < 6; k++) s[0xB2B0 + k] = 0;
  // FD/B732-B73F `STX $16 / $18 / $1A / $1C / $1E / $20` (X = 0, sixteen bits): the direct page $16..$21 the effect
  // routines use as scratch. The field leaves its own values there; C1/E77B's `LDA $B1F6 / ADC $1A` reads $1B as the
  // high byte, so a stale one sent Zombor's MP drain to $6036 (leg 63: 1 MP instead of Crono's 10).
  memset(s + 0x16, 0, 0x0C);
  // FD/B79C-B7B4 (A = 0): `$AEB2` and, for X = 0..7, the death bytes `$AEB3,X` and the killed list `$AE85,X`.
  s[0xAEB2] = 0;
  for (int k = 0; k < 8; k++) s[0xAEB3 + k] = s[0xAE85 + k] = 0;
  memset(gDeathScanPend, 0, sizeof gDeathScanPend);
  s[0x99D4] = s[0x99D5] = s[0x99D6] = s[0x99D7] = 0xFF; s[0x99D8] = 0;     // CC/E30F-E318 / CF/FB94
  // CC/E321, the same run of `STA` with A = FF: the bracket pulse's counter $A4EF, so the frame service's
  // first INC (CF/E5AA, on the band's arm frame) reads 00.
  s[0xA4EF] = 0xFF;
  // FD/A982: `TDC / LDX #AD89 / STA $0000,X / INX / CPX #B3F5 / BCC` -- the whole AI / command page,
  // $AD89..$B3F4, zeroed at staging. Note: stale bytes here matter, e.g. $AF15 bit 6 marks a slot hidden to
  // the alive test (C1/8158).
  memset(s + 0xAD89, 0, 0xB3F5 - 0xAD89);                                  // FD/A982-A98F
  // The span includes $AE91..$AE9B, the action-command bytes CC/F156 turns into the script's roles ($AE97/$AE98 stay 00
  // for an item). Then the ground shadow's attribute bytes: CF/FBAE -> $A5E3, CC/E37D `LDA #02 / STA $9F46`.
  // battle_boot.md, "Source notes".
  s[0xA5E3] = (uint8_t)((s[0x2989] & 0x10) | 0x20);                        // CF/FBAE-FBB5
  for (int k = 0; k < 11; k++) s[0x99B5 + k] = s[0x9F3B + k] = s[0xA5E3];  // CC/E3F9-E406: the OAM priorities' defaults
  for (int k = 0; k < 8; k++) s[0xAB5F + k] = s[0xAB57 + k] = s[0xA5E3];   // CC/E408-E412 (the effect objects')
  s[0x9F46] = 0x02;                                                        // CC/E37D-E37F
  // (i) party seats: $AEFF+seat <- $2980 (FD/B26C-B277). Bit 7 set = empty slot -> 0xFF.
  int pcs = 0;
  for (int k = 0; k < 3; k++) {
    uint8_t id = s[0x2980 + k];
    s[0xAEFF + k] = (id & 0x80) ? 0xFF : id;
    // ...and the staged roster $AF0A,Y, the gate C1/B279 reads before touching a combatant
    // (`LDA $AF0A,Y / CMP #FF`); C1/B28B/B28E copies it into $AEFF, so at staging the two are the same byte.
    s[0xAF0A + k] = s[0xAEFF + k];
    if (!(id & 0x80)) pcs++;
  }
  s[0xAEC5] = (uint8_t)pcs;                          // PC count (FD/B27x; battle-side actor loop bound)
  s[0x0024] = 0;                                     // FD/B280 STZ $24 (the all-fallen flag C1/8133 tests)
  // FD/B280-B2A1: the character -> seat map $B1BE,charId (`LDA #FF` into $B1BE..$B1C4, then for each present
  // seat X `LDA $AEFF,X / TAY / TXA / STA $B1BE,Y`). A tech names its participants by character (CC:249F)
  // and the executor turns them into seats through this map (C1/D605, C1/CC76).
  for (int c = 0; c < 7; c++) s[0xB1BE + c] = 0xFF;
  for (int k = 0; k < 3; k++) if (s[0xAEFF + k] != 0xFF && s[0xAEFF + k] < 7) s[0xB1BE + s[0xAEFF + k]] = (uint8_t)k;
  // (ii) enemy ids from the staged slot records $29BF+12k (FD/B2A9-B2D8: +5 = id, +6 bit 7 = empty,
  // +7 bit 7 = hidden -> not alive and $AF15 |= 0x80).
  for (int slot = 0; slot < 8; slot++) {
    const uint8_t* rec = s + 0x29BF + slot * 12;
    if (rec[6] & 0x80) { s[0xAF02 + slot] = 0xFF; s[0xAF0D + slot] = 0xFF; continue; }
    s[0xAF02 + slot] = rec[5];
    s[0xAF0D + slot] = rec[5];
    if (rec[7] & 0x80) { s[0xAF02 + slot] = 0xFF; s[0xAF15 + slot] |= 0x80; }   // hidden (FD/B2C1-C6)
  }
  // Note: $AEC6 is the slot count, not the enemy count. FD/B2C9 `INC $AEC6` is the branch target of both
  // the empty test (B2AC BMI) and the hidden test (B2BA BPL), so it runs on all 8 passes of the loop.
  s[0xAEC6] = 8;
  // (iii) PC battle blocks: 0x50-byte copy of the char sheet $7E2600 + charid*0x50 (FD/AE7D-AE8B).
  int copied[3] = { 0, 0, 0 };
  for (int seat = 0; seat < 3; seat++) {
    uint8_t id = s[0xAEFF + seat];
    if (id == 0xFF || id >= 8) continue;
    memcpy(s + kPcBlock[seat], s + 0x2600 + (size_t)id * 0x50, 0x50);
    copied[seat] = 1;
  }
  // C1/FB06-FB33: the seats again, `$AEFF,X = $AF0A,X = FF`, then the party's id only where `$A09B,X` is clear (the
  // per-character flag the boot staged from $7F00B4, CF/FBB8) -- `INC $AEC5` per seat kept, `$AEC7 = $AEC5 + $AEC6`.
  // A character the scene keeps out of the fight (the Blackbird's guards fight Ayla alone) is copied above, keeps
  // its block and its $96F5 / $B1BE entries, and takes no seat: no ATB (FD/B7F1), no base stats (C1/CE40).
  { int n = 0;
    for (int x = 0; x < 3; x++) {
      s[0xAEFF + x] = s[0xAF0A + x] = 0xFF;                                                // FB0B-FB10
      if (s[0xA09B + x] || (s[0x2980 + x] & 0x80)) continue;                               // FB13 / FB1B
      s[0xAEFF + x] = s[0xAF0A + x] = s[0x2980 + x]; n++;                                  // FB1D-FB23
    }
    s[0xAEC5] = (uint8_t)n;
    s[0xAEC7] = (uint8_t)(s[0xAEC5] + s[0xAEC6]); }                                       // FB2C-FB33
  // C1/FABE-FB03, after each seat's FD/AE52 copy: `LDA $5E2D(,seat) / CMP #05 / BNE` -- Ayla's weapon is her level's,
  // `LDA $5E3F / JSR C1/FDAE` (level / 0x18) `CLC / ADC #44` / `STA $5E56` (+0x29), before C1/FC08 derives the block.
  // battle_pc_damage_formulas.md.
  for (int seat = 0; seat < 3; seat++) {
    unsigned b = kPcBlock[seat];
    if (s[b] == 0x05) s[b + 0x29] = (uint8_t)(0x44 + s[b + 0x12] / 0x18);
  }
  for (int seat = 0; seat < 3; seat++) {
    if (!copied[seat]) continue;
    uint8_t id = s[0x2980 + seat];
    // FD/B3FE -- the four resistance bytes +3F..+42 (`LDA $AEFF,X / CMP #FF / BEQ`: a seated character only): `LDA #04`
    // into all four, then the sheet's +01 picks one of them for 05 (`BIT #80/#40/#20/#10` -> +3F/+40/+41/+42; none set
    // -> all stay 04). C1/CF69 later adds the equipment's nibbles on top.
    if (s[0xAEFF + seat] != 0xFF) {
      unsigned b = kPcBlock[seat]; uint8_t e = s[b + 0x01];
      for (int k = 0; k < 4; k++) s[b + 0x3F + k] = 0x04;                                  // FD/B405-B410
      int k = (e & 0x80) ? 0 : (e & 0x40) ? 1 : (e & 0x20) ? 2 : (e & 0x10) ? 3 : -1;     // FD/B413-B431
      if (k >= 0) s[b + 0x3F + k] = 0x05; }                                                // FD/B432
    battlePcEquipDerive(s, gRom, gRomLen, kPcBlock[seat], s[0xAEFF + seat]);   // C1/CE3A + C1/FC00-FCEC
    if (getenv("CT_BATTLE_TRACE")) {   // the derived block, per boot
      const uint8_t* b = s + kPcBlock[seat];
      fprintf(stderr, "pcblock seat=%d cid=%d eq=%02X/%02X/%02X/%02X +36=%02X +37=%02X +3A=%02X"
                      " +3E=%02X +43=%02X +45=%02X +48=%02X +70=%02X\n",
              seat, id, b[0x27], b[0x28], b[0x29], b[0x2A], b[0x36], b[0x37], b[0x3A],
              b[0x3E], b[0x43], b[0x45], b[0x48], b[0x70]);
    }
  }
  // (iii.a) FD/AE9E-AEC3: each seat's accessory id (block +0x2A) into $B3BA/$B3BB/$B3BC, counting the $A9s
  // into $B3BD. C1/CBF6 reads it to scale a tech's MP cost (A2 halves, A3 quarters).
  s[0xB3BD] = 0;                                     // (inside FD/A982's `STA $0000,X` clear of $AD89..$B3F4)
  for (int seat = 0; seat < 3; seat++) {
    s[0xB3BA + seat] = s[kPcBlock[seat] + 0x2A];
    if (s[0xB3BA + seat] == 0xA9) s[0xB3BD]++;
  }
  // (iii.b) The $1C48 equipped-weapon records (FD/AF04): 3 entries of stride 5; +0 = `LDA $0029,X` (the weapon id, `BEQ`
  // at 3DAF18 leaves the record blank), +2/+3 = #80 / #01 (3DAF5F/3DAF64). +4 (the 3DAF4D LSR loop) is not derived and
  // not written. battle_sfx_ops_inputs.md sec. 1.3.
  for (int seat = 0; seat < 3; seat++) {
    uint8_t* rec = s + 0x1C48 + (size_t)seat * 5;                // stride 5 (3DAF6C `ADC #0005`)
    uint8_t w = s[kPcBlock[seat] + 0x29];                        // 3DAF13 `LDA $0029,X`
    rec[0] = w;                                                   // 3DAF2E `STA $001C48,X`
    if (w) { rec[2] = 0x80; rec[3] = 0x01; }                     // 3DAF5F / 3DAF64 (skipped by 3DAF18 BEQ)
  }
  // (iv) enemy stat blocks from ROM CC/4700 + id*23 (FD/B438-B4D0, block = $5FAD + slot*0x80), eight of
  // them: FD/B438 derives Y = slot*0x80 with no bound of its own, and C1/8357's sweep runs `CPY #0400` =
  // 8 passes.
  for (int slot = 0; slot < 8; slot++) {
    uint8_t id = s[0xAF0D + slot];
    uint32_t b = ENEMY_BLOCK(slot);
    if (id == 0xFF) {                                // empty slot: id FF, HP 1/1 (battle_boot.md sec. 2)
      s[b + 0] = 0xFF;
      s[b + 3] = 1; s[b + 4] = 0; s[b + 5] = 1; s[b + 6] = 0;
      continue;
    }
    s[b + 0] = id;
    if (gRom && gRomLen >= (long)(ROM_ENEMY_STATS + 256 * 23)) {
      const uint8_t* rec = CtRomPtr(gRom, gRomLen, ROM_ENEMY_STATS + (long)id * 23, 23);
      s[b + 3] = rec[0]; s[b + 4] = rec[1];          // curHP  (FD/B460 writer; GATO $6130 = 0x004C)
      s[b + 5] = rec[0]; s[b + 6] = rec[1];          // maxHP  (FD/B475; the rec HP word duplicated)
      s[b + 0x12] = rec[2];                          // rec+2 -> $5FBF,Y
      memcpy(s + b + 0x22, rec + 3, 5);              // rec+3..7 -> $5FCF+,Y
      // FD/B438's tail is two copies: FD/B4AF-B4BE moves 12 bytes (`CMP #0C`) to block+0x37 and FD/B4C4-B4D3
      // moves 3 more (`CMP #03`) to `$5FC6,Y` = block+0x19 (+0x1B is read by the enemy attack-record law).
      memcpy(s + b + 0x37, rec + 8, 12);             // rec+8..19  -> block+0x37
      memcpy(s + b + 0x19, rec + 20, 3);             // rec+20..22 -> block+0x19 ($5FC6,Y)
    }
  }
  // C1/FAB9 `JSL FDB121`, right after the FD/B438 loop: `LDA $5E47,X / AND #03 / STA $A020,Y` eight times,
  // X += $80 -- block +0x1A & 3 into `$A01D,cmb` for the eight enemy slots. CD/0043's D0087 reads bit 0
  // (the boss death, CD/0E05 #38).
  for (int slot = 0; slot < 8; slot++) s[0xA020 + slot] = (uint8_t)(s[ENEMY_BLOCK(slot) + 0x1A] & 0x03);
  // (v) C1/EA9D zeroes the status region at combat reset: +0x1E is cleared here (stale bits would read as live sleep at
  // C1/8660 and C1/DCAD). +0x1F is left to the source and +0x22..+0x26 stay as staged in (iv). battle_status_pipeline.md
  // sec. 2/9 and "Source notes".
  for (int seat = 0; seat < 3; seat++) s[(0x5E2Du + (unsigned)seat * 0x80u) + 0x1E] = 0;
  for (int slot = 0; slot < 8; slot++) s[ENEMY_BLOCK(slot) + 0x1E] = 0;   // all eight blocks (iv)
  // (vi) the strip's enemy-name list, built once here (CC/ECB2, above).
  battleStageEnemyNames(h);
}

// C1/8357: the controller-2 debug instant-end -- zero every enemy curHP ($5FB0,Y), set $5FCA,Y = 0x80
// (Y = slot*0x80), then store outcome 0 (TDC/STA $7F01EC). Eight slots (C1/8372 `CPY #0400`).
static void debugEnd(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int slot = 0; slot < 8; slot++) {
    uint32_t b = ENEMY_BLOCK(slot);
    s[b + 3] = 0; s[b + 4] = 0;                      // curHP := 0 ($5FB0,Y)
    s[b + 0x1D] = 0x80;                              // $5FCA,Y := 0x80
  }
  h->glb[0x1EC] = 0;                                 // outcome 0 (victory/normal end)
}

// ============================================================================
// The ATB battle loop (battle_loop.md part 2 and its addenda).
//
// Combatant model (a single 11-slot index space over the two staged block arrays):
//   idx 0..2  = PC seats     block $5E2D + idx*0x80     ; alive iff party $2980+idx      != 0x80
//   idx 3..10 = enemy slots  block $5FAD + (idx-3)*0x80 ; alive iff $AF02+(idx-3)         != 0xFF
// Per-actor countdown timer $AFAB+idx (-1/tick, C1/8267); reload table $B158+idx (C1/BCEB); bar max
// $9F22+idx (the timer's last load value, battle_hud_render.md addendum 2 sec. A). PC ready queue $A6D9+,
// head $A6DD / tail $A6DE. Current actor $95D5 (0xFF = none, C1/1153); command sub-mode gates
// $95DB/$9609 (0/0 = idle, awaiting input); Att/Tech/Item cursor row $95DC.
// ============================================================================
// The pre-combat window (battle_loop.md sec. J): boot + HUD slide, then the `$993A` ramp, a static pause
// before the ATB starts counting; the combatants idle through it. battleBootIntro derives its length.
// During the intro every present timer is held equal to $9F22 at this value, so the bars draw empty
// (fill = 32 - ((timer*256/max) >> 3) is 0 whenever timer == max). The ROM's own sentinel is the 16-bit
// $AFAB = 0x011F, out of the byte timer's range; 0xFF stands in for it. battleCombatStart() overwrites the
// timers before any decrement, so the value never aliases the absent-slot 0xFF in logic.
#define CT_BATTLE_TMR_INTRO 0xFF

// ---- The main loop's iteration: two frames (oracle_logical_frames.md sec. 4 and "Source notes") ----
// C1/8120-8345: the idle tick C1/106E waits twice (C1/109D, C1/10BD), then the tail and the next head. $E5 is 1 through
// wait 1 and 0 through wait 2. Below: the menu-nav auto-repeat in logic ticks (battle_hud addendum 2 sec. B; not derived
// for the two-frame iteration).
#define CT_BATTLE_NAV_DELAY  6    // ticks before auto-repeat starts (~15 real frames)
#define CT_BATTLE_NAV_REPEAT 2    // ticks between auto-repeat moves (~5 real frames)

int battleBlock(int idx) {                                 // combatant idx -> $7E block base
  return idx < 3 ? (int)(0x5E2Du + (unsigned)idx * 0x80u) : (int)ENEMY_BLOCK(idx - 3);
}
int battleIsPc(int idx) { return idx < 3; }
int battlePresent(const uint8_t* s, int idx) {
  if (idx < 0 || idx >= 11) return 0;
  if (idx < 3) return !(s[0x2980 + idx] & 0x80);                  // party roster slot occupied
  return s[0xAF02 + (idx - 3)] != 0xFF;                           // enemy alive-list (FF = dead/absent)
}
// FD/B807-B850 reload builder: $B158[a] = 105 - 6*speed + CC2E31[(speed-1)+(bs&7)*16], speed clamped to 16.
// speed = block+0x38 (FD/B807 reads $0038,X), not +0x0D, the menu-display speed byte.
static int battleReload(const uint8_t* rom, int speed, int bs) {
  if (speed > 16) speed = 16;  if (speed < 1) speed = 1;
  int t = rom ? CtRomByte(rom, 0x400000L, (long)(ROM_RELOAD_TBL + (speed - 1) + (bs & 7) * 16)) : 0;
  return 105 - 6 * speed + t;
}
// C1/AF22 RNG: a draw from table $FD/BA61 indexed by $26 (inherited from WRAM), $26++ per nonzero-range
// draw (C1/AF42 skips the INC when the range is 0). Not ported: the hit-roll RNG at C1/E9F0 (always hit),
// so $26 advances only on the damage bonus.
// fwd: C1/C92A, the engine's only divide -- C1/AF22's modulo is that routine (see below).
static void battleStatusTimerStage(uint8_t* s);      // fwd: FD/B0D5 + FD/B4E7 + C1/B093 (the status timers' staging)
static void battleBootB555(uint8_t* s);              // fwd: FD/B555 (the Hero Medal, the equipment status grants)
static void battleBootFD27(uint8_t* s);              // fwd: C1/FD27-FD52 (the max HPs kept, FD/B363 per seat)
static void battleStatusActClose(CtBattleHost* h);   // fwd: C1/AC85 -> C1/EC7F after a status timer's action 7F
static void battleStatusActOpen(CtBattleHost* h);    // fwd: C1/40A6 for that action (with the run-off's opener)
static void battleStatusResume(CtBattleHost* h);     // fwd: the rest of the C1/8324 dispatch after that action
static void battleStatusFlagsPass(CtBattleHost* h);  // fwd: C1/8195-81C8 (C1/B093 + C1/B0B6 every iteration)
static void battleStatusDispatch(CtBattleHost* h, int from);   // fwd: C1/8313-8340, the handlers C1/B92D[0..12]
// Who called the dead-flag sweep C1/B223, i.e. what runs once a lifeline revive it stopped on is over:
enum { LL_CONT_BOOT = 0, LL_CONT_ITER = 1, LL_CONT_H12 = 2, LL_CONT_DISPATCH = 3 };
#define BATTLE_LL_HANDLER 13        /* stActHandler for the revive's action 7A (the status handlers are 0..12) */
static int battleH12Tail(CtBattleHost* h, int cont, int slot);  // fwd: C1/860D-883C, the ATB handler's tail (C1/B223, C1/881C)
static int battleDeadFlagSweep(CtBattleHost* h, int from, int cont);  // fwd: C1/B223, the dead-flag sweep
static int battleThinkPending(const CtBattleHost* h);                 // fwd: a turn is inside C1/4058
static void battleH12TailRest(CtBattleHost* h, int slot);       // fwd: ...its C1/881C part
static int battleLifelineMsgTick(CtBattleHost* h, int aHeld);   // fwd: CD/01B3 #9, the revive's message (inside C1/B223)
static void battleDisabledSweep883D(CtBattleHost* h);          // fwd: C1/883D, a disabled PC's pending turn cancelled
static int battleDisabledA8B0(const uint8_t* s, int seat);     // fwd: FD/A8B0, dead / berserk / stop-sleep-chaos
static void battleTurnCancelEx(CtBattleHost* h, int k, int dequeue, int poppedItem);   // fwd: FD/A8CE / FD/A8FE
static void battleCloseRecordsBCF8(CtBattleHost* h, int seat);                       // fwd: C1/BCF8
#define battleTurnCancel(h, k, dq) battleTurnCancelEx((h), (k), (dq), 0)

// C1/AF22, the battle RNG: returns a number in [X, A) with X the base, and leaves state behind; three of its
// early exits do not advance $26. The value is the remainder C1/C92A leaves in $32, whose 32-bit dividend
// keeps the previous divide's $2E. The ROM trace is in disasm/notes/battle_loop.md "The RNG routine C1/AF22";
// `ct.exe --sweeprng` checks it. `maxv` is one less than the ROM's A: battleRng(n) is rand(0..n), so count = n + 1.
int battleRngBase(uint8_t* s, const uint8_t* rom, int maxv, int base) {
  if (!rom || maxv < -1) return 0;   // maxv == -1 is the ROM's A = 0, which has state: AF24/AF35
  int count = maxv + 1;                              // the ROM's A at entry is a count, not a max
  uint8_t idx = s[0x26];
  int r = CtRomByte(rom, 0x400000L, (long)(ROM_RNG_TBL + idx));
  if (count > 0xFF) {                                // the ROM's A is one byte; a wider range has no ROM
    s[0x26] = (uint8_t)(idx + 1);                    //   shape to copy, so leave the state alone there
    return r % count;
  }
  int save2C = s[0x2C] | (s[0x2D] << 8);             // AF28 LDX $2C / AF2A PHX
  s[0x25] = (uint8_t)base;                           // AF24 STX $25
  int out;
  if (base == 0xFF) out = count;                     // AF2F / AF31 / AF33 -- A comes back untouched
  else {
    s[0xB31E] = (uint8_t)count;                      // AF35 STA $B31E
    if (s[0x2989] & 0x20) out = base;                // AF3B BIT #20 / AF3F TXA
    else if (count == 0) out = 0;                    // AF45 / AF47   (unreachable here: count >= 1)
    else if (count == base) out = count;             // AF49 CMP $25 / AF4B BEQ
    else {
      int div = (count - base) & 0xFF;               // AF4F SEC / AF50 SBC $25
      if (div == 0xFF) out = r;                      // AF52 / AF54 / AF56 -- raw byte, and no INC $26
      else {
        s[0x2A] = (uint8_t)div; s[0x2B] = 0x00;      // AF5C STA $2A / AF5E STZ $2B
        s[0x28] = (uint8_t)r;   s[0x29] = 0x00;      // AF60-AF67 the dividend, zero-extended
        // Note: carry 0. AF4F's `SEC / SBC $25` sets it, but AF52's `CMP #FF` clears it again, so the
        // divide's first `ROL $28` shifts in a zero.
        battleDiv32(s, 0);                           // AF69 JSR C1/C92A
        out = (s[0x32] + base) & 0xFF;               // AF6C LDA $32 / AF6E CLC / AF6F ADC $25
        s[0x26] = (uint8_t)(idx + 1);                // AF71 INC $26 -- only on this path
      }
    }
  }
  s[0x2C] = (uint8_t)save2C; s[0x2D] = (uint8_t)(save2C >> 8);   // AF75 PLX / AF76 STX $2C
  { static int rt = -1; if (rt < 0) { const char* e = getenv("CT_BATTLE_RNGTRACE"); rt = (e && *e) ? 1 : 0; }
    if (rt) fprintf(stderr, "battlerng idx=%02X raw=%02X count=%d base=%d -> %d\n", idx, r, count, base, out); }
  return out;
}
// Most call sites reach AF22 with X = 0 (C1/DC64's `TDC / TAX`); battleTargetRevalidate's D677 uses base 3.
int battleRng(uint8_t* s, const uint8_t* rom, int maxv) { return battleRngBase(s, rom, maxv, 0); }
// C1/AF79 crit RNG: the same table FD/BA61 as C1/AF22 but its own index $B3E6, which the $26 stream never
// touches (battle_crit.md sec. A.3). Advances once per PC physical (writer C1/AFCC).
int battleRngCrit(uint8_t* s, const uint8_t* rom, int maxv) {
  if (maxv <= 0 || !rom) return 0;
  uint8_t idx = s[0xB3E6];
  int r = CtRomByte(rom, 0x400000L, (long)(ROM_RNG_TBL + idx));
  s[0xB3E6] = (uint8_t)(idx + 1);
  return r % (maxv + 1);
}
static int battleFirstEnemy(const uint8_t* s) {    // first alive enemy combatant idx (the PC's target)
  for (int slot = 0; slot < 8; slot++) if (s[0xAF02 + slot] != 0xFF) return 3 + slot;
  return -1;
}
// ---- Multi-enemy target-select nav (battle_scenario2.md T3) ----
// The selector $9614 indexes the compacted list $99C0 that C1/20A9 -> C1/2045 rebuilds on every pass: X = 3..0A, present
// (`$96F5,X`), `$9FF7,X` bit 7, `$A0A8,X` (not for group 04) and `$A09B,X` clear; C1/27C5 compacts. Returns the count.
// battle_target_nav_order.md sec. 5.
static int battleEnemyList(const uint8_t* s, int* list) {
  int n = 0, g = s[0x960D] & 0x7F;
  for (int x = 3; x < 0x0B; x++) {
    if (!s[0x96F5 + x] || (s[0x9FF7 + x] & 0x80) || (s[0xA0A8 + x] && g != 0x04) || s[0xA09B + x]) continue;
    list[n++] = x;
  }
  return n;
}
// The enemy under the cursor: the list's entry `$99C0[$9614]` (C1/207E) -- -1 when the index is past the list's end
// (the ROM's FF entry: C1/1FD9 raises `$9613` and the pass cancels the select, C1/1564).
static int battleEnemyCursor(const uint8_t* s) {
  int list[8], n = battleEnemyList(s, list), i = s[0x9614];
  return i < n ? list[i] : -1;
}
int CtBattleEnemyCursor(const uint8_t* mem) { return battleEnemyCursor(mem); }
// C1/176C / C1/1786 (and C1/27FA / C1/2814 behind C1/282D): `INC / DEC $9614`, wrapping 0B -> 0 / FF -> 0A,
// until `$99C0,X` is not FF, over the list C1/1F79 has just rebuilt. No entry at all: no move (C1/282D).
static void battleTargetNav(uint8_t* s, int dir) {
  int list[8], n = battleEnemyList(s, list), i = s[0x9614];
  if (!dir || !n) return;
  do {
    i += dir;
    if (i == 0x0B) i = 0;
    else if (i < 0) i = 0x0A;
  } while (i >= n);
  s[0x9614] = (uint8_t)i;
}
// The PC dispatch target = the cursor's enemy (T3.3; C1/1703 takes `$A62D[0]`, which C1/207E / C1/176C set
// to the same entry). Falls back to the first eligible enemy if the index is past the list at dispatch time
// (a port guard, so a turn never lands on a dead target).
static int battleSelectedEnemy(const uint8_t* s) {
  int t = battleEnemyCursor(s);
  if (t >= 0) return t;
  int list[8];
  return battleEnemyList(s, list) ? list[0] : -1;
}
int battleLeadPc(const uint8_t* s) {         // lead living PC (the enemy-AI target; dossier S4)
  for (int seat = 0; seat < 3; seat++)
    if (!(s[0x2980 + seat] & 0x80) && !(s[0x5E2D + seat * 0x80 + 0x1D] & 0x80)) return seat;
  return -1;
}
int battleAlive(const uint8_t* s, int idx) {   // present and not dead (block+0x1D bit 7, C1/ED04)
  if (!battlePresent(s, idx)) return 0;
  return !(s[battleBlock(idx) + 0x1D] & 0x80);
}
// $B03A,X, the ATB's flag (C1/B947): 0 = stopped (C1/B2BB, C1/B0C9), 1 = runs, bit 7 = ran out (C1/826F-8274). Every
// reload re-arms it `LDA $B03A,X / BEQ / LDA #01 / STA $B03A,X` (C1/BCEE, BE2D, BEAA, BF27), so a stopped timer stays
// stopped; the enemy's own turn writes the 1 outright (C1/84E4). battle_boot_turns.md.
void battleAtbRearm(uint8_t* s, int idx) {
  if (s[0xB03A + idx]) s[0xB03A + idx] = 0x01;
}
// The reload, `LDA $B158,X / STA $AFAB,X / JSR C1/BD6F` (C1/84DE, C1/BCE8, C1/BDE9 / BE65 / BEE2, C1/E658). C1/BD6F:
// haste ($5E4D,Y | $5E52,Y bit 7) halves, slow ($5E4B,Y bit 5) doubles (carry -> FF), 0 -> 1, and a PC's $99DD,X =
// $9F22,X = $AFAB. battle_atb_reload.md, "Source notes".
void battleAtbLoad(uint8_t* s, int x) {
  int b = battleBlock(x);
  unsigned v = s[0xB158 + x];
  if ((s[b + 0x20] | s[b + 0x25]) & 0x80) v >>= 1;
  if (s[b + 0x1E] & 0x20) { v <<= 1; if (v > 0xFF) v = 0xFF; }
  if (!v) v = 1;
  if (v != s[0xB158 + x] && getenv("CT_BATTLE_TRACE"))       // only when haste / slow (or the 0 -> 1) changed it
    fprintf(stderr, "atbload cmb%d B158=%02X +20|25=%02X +1E=%02X -> AFAB=%02X (C1/BD6F)\n", x, s[0xB158 + x],
            s[b + 0x20] | s[b + 0x25], s[b + 0x1E], v);
  s[0xAFAB + x] = (uint8_t)v;
  if (x < 3) { s[0x99DD + x] = (uint8_t)v; s[0x9F22 + x] = (uint8_t)v; }
}

// ============================================================================
// Enemy AI interpreter (battle_interp_verify.md T1, part 2 P2.A). Pointer table CC/8B08[id*2] -> two
// $FF-delimited blocks (block 1 autonomous, block 2 when hit) -> alternating $FE-delimited sections
// (4-byte condition list / action list); the first satisfied condition wins and a persistent per-section
// cursor walks its action list, advancing by FD/BA4A[op] (ROM_AI_ACTION_LEN). The cursor skips move-only ops
// (op 00 -> C1/9810 arms $5E0D/$5E15 movement) until it lands on a substantive op (01 attack, 02 tech,
// 0F message, 10 revive), which is this turn's action, then advances past it (wrapping at $FE). Not derived:
// leading op 0x0A (Hetake block 2, C1/9978 = RTS), traced and skipped in battleOpenAction. Every byte is read
// from the loaded ROM at interpret time.
long aiFlat(int ptr16) { return 0x0C0000L | (ptr16 & 0xFFFF); }   // a decoded pointer value is

#undef AIFAIL
#undef AICOMMIT

// ---- PC ready queue, the ROM's fixed-slot model (C1/0560, C1/1224): $A6D9[k] = seat k when enqueued, else 0xFF;
// $A6DD = the head cursor ($95D5 = $A6D9[$A6DD]); $A6DE = the pending count. battle_hud_render.md addendum 3 sec. C/F,
// addendum 4 sec. G. The boot's CC/E30B-E336 (A = FF) fills the slots, $A6DD, $A6DF and $A6E0; $A6DE is CF/FB92's 00.
static void battleQueueClear(uint8_t* s) {            // battle-start: every slot empty, no head cursor, count 0
  s[0xA6D9] = 0xFF; s[0xA6DA] = 0xFF; s[0xA6DB] = 0xFF; s[0xA6DD] = 0xFF; s[0xA6DE] = 0;
  s[0xA6DC] = 0xFF; s[0x95D2] = 0xFF;                 // CC/E32D, CC/E31B: the same run's (the byte after the three slots; $95D2)
  s[0xA6DF] = 0xFF; s[0xA6E0] = 0xFF;
  s[0x95D6] = s[0x95D7] = s[0x95D8] = s[0x95D9] = 0xFF; s[0x95DA] = 0;   // the pending list, empty (CC/E33F, the setup)
}
static int battleQueued(const uint8_t* s, int seat) { return seat >= 0 && seat < 3 && s[0xA6D9 + seat] != 0xFF; }
static int battleQueueHead(const uint8_t* s) {        // the cursor's seat, -1 if the cursor's slot is empty
  int hd = s[0xA6DD];
  return (hd >= 0 && hd < 3 && s[0xA6D9 + hd] != 0xFF) ? s[0xA6D9 + hd] : -1;
}
// The enqueue is two steps (battle_menu_pass.md sec. 12). C1/1B19, at the ready moment: the seat goes on the pending
// list -- `$93EE + CC/FAF0[seat] |= 80`, `$95D6,$95DA := seat`, `$95DC,X := $9916,X`, `INC $95DA`, and the ready chime
// (C1/1B41, the caller's). Its box ($A6D9) is C1/1B67's, the first step of every menu pass (C1/10CE / 10ED / 1104):
// battleQueueBoxMove below.
static void battleEnqueue(uint8_t* s, int seat) {     // C1/1B19-1B3E
  if (seat < 0 || seat >= 3 || s[0xA6D9 + seat] != 0xFF) return;   // C1/1B1C `LDA $A6D9,X / BPL` (boxed already)
  s[0x93EE + seat * 7] |= 0x80;                         // C1/1B21-1B2B (CC/FAF0 = seat x 7)
  { int x = s[0x95DA]; if (x < 4) s[0x95D6 + x] = (uint8_t)seat; }   // C1/1B2E-1B34
  s[0x95DC + seat] = s[0x9916 + seat];                  // C1/1B37-1B3B: the seat's command cursor := its cursor memory
  s[0x95DA]++;                                          // C1/1B3E
}
// C1/1B67-1BA9, the menu pass's first step: the pending list's head gets its box -- `STZ $9F38,X`, the Tech list's row and
// top back from its memory ($95DF,X := $A863,X, $95EB,X := $A866,X), `$A6D9,X := seat`, `$A6DF := FE` (the pass head
// rebuilds), the list shifted (`$95D6 := $95D7`, `$95D7 := $95D8`, `$95D9 := $95D8` -- as written), `DEC $95DA`,
// `INC $A6DE`, and the head cursor `$A6DD := X` only while it is negative.
static void battleQueueBoxMove(uint8_t* s) {
  int x = s[0x95D6];
  if (x & 0x80) return;                                 // C1/1B6A BMI
  if (x > 2) return;
  s[0x9F38 + x] = 0;
  s[0x95DF + x] = s[0xA863 + x]; s[0x95EB + x] = s[0xA866 + x];
  s[0xA6D9 + x] = (uint8_t)x; s[0xA6DF] = 0xFE;
  s[0x95D6] = s[0x95D7]; s[0x95D7] = s[0x95D8]; s[0x95D9] = s[0x95D8];
  s[0x95DA]--; s[0xA6DE]++;
  if (s[0xA6DD] & 0x80) s[0xA6DD] = (uint8_t)x;
}
// L/R cursor cycle (C1/1224: INC/DEC $A6DD, wrap 3, skip empty). dir = +1 next (right) / -1 prev (left);
// no other enqueued seat -> cursor unchanged.
static void battleCursorCycle(uint8_t* s, int dir) {
  if (!dir) return;
  int hd = s[0xA6DD] < 3 ? s[0xA6DD] : 0;
  for (int g = 0; g < 3; g++) { hd = ((hd + dir) % 3 + 3) % 3; if (s[0xA6D9 + hd] != 0xFF) { s[0xA6DD] = (uint8_t)hd; return; } }
}
// Remove seat k (dispatch/death): clear its slot, count--, and if it was the cursor advance to the next
// enqueued seat (wrap-3 skip-empty; none left -> the cursor parks on an empty slot -> $95D5 becomes 0xFF).
static void battleQueueRemove(uint8_t* s, int seat) {
  if (seat < 0 || seat >= 3 || s[0xA6D9 + seat] == 0xFF) return;
  s[0xA6D9 + seat] = 0xFF; if (s[0xA6DE] > 0) s[0xA6DE]--;
  if (s[0xA6DD] == (uint8_t)seat)
    for (int g = 0; g < 3; g++) { int hd = (s[0xA6DD] + 1) % 3; s[0xA6DD] = (uint8_t)hd; if (s[0xA6D9 + hd] != 0xFF) return; }
}

// ---- Menu-nav auto-repeat (battle_hud_render.md addendum 2 sec. B). Cursor $95DC in {0,1,2}: Down +1 mod 3
// (C1/1268/1275), Up -1 mod 3 (C1/1254/125E). The first press moves once; held, it waits CT_BATTLE_NAV_DELAY
// ticks, then moves every CT_BATTLE_NAV_REPEAT ticks. Called on a logic tick while a PC command window is open;
// the state lives in the host, reset per battle. ----
static void battleNav(CtBattleHost* h, int seat, int upE, int dnE, int upH, int dnH) {
  uint8_t* s = h->mem;
  if (seat < 0 || seat >= 3) return;
  uint8_t* c = s + 0x95DC + seat;                       // C1/1250 / C1/1264: `$95DC,X` with X = $95D5, the chooser's own
  int edge = dnE ? 1 : (upE ? -1 : 0), held = dnH ? 1 : (upH ? -1 : 0);
  if (edge)      { *c = (uint8_t)(((*c + edge) % 3 + 3) % 3); h->navDir = edge; h->navRepeat = CT_BATTLE_NAV_DELAY; }
  else if (held && held == h->navDir) {
    if (--h->navRepeat <= 0) { *c = (uint8_t)(((*c + held) % 3 + 3) % 3); h->navRepeat = CT_BATTLE_NAV_REPEAT; }
  } else         { h->navDir = 0; h->navRepeat = 0; }
}

// ---- PC death: scheduling cleanup. A dead combatant (block+0x1D bit 7, C1/ED04) leaves the PC ready queue:
// every dead and enqueued seat goes through battleQueueRemove, which also moves the cursor off a dead head.
// His timer already stops (the battleAlive gate in step C). Note: this rule is extrapolated from $95D5 = queue
// head and the per-seat $A6D9 array (battle_loop.md S5); no oracle death frame pins it. ----
static void battleRemoveDead(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int seat = 0; seat < 3; seat++) {
    if (!battleAlive(s, seat)) {
      if (s[0xA6D9 + seat] != 0xFF) battleQueueRemove(s, seat);
      // battle_queue_death.md Q2 (the FD/A914 twin: death zeroes the confirmed-action record): his turn latch goes.
      // His committed entry stays in the confirm FIFO $99D4: the executor pops it with nothing to run, a pass of its
      // own (battleDispatchScheduled, C1/85C2-85C8).
      h->pcInTurn[seat] = 0;
    }
  }
}

// ============================================================================
// Battle-end / empty-target-set UI teardown (battle_end_ui_teardown.md). The ROM tears the command UI down at
// two independent moments, by two routines, and gates the state, never the render: the hand OBJ is not emitted
// once $9609 == 0, and C1/1C3A repaints the command strip from $95D5 (via C1/0C2D).
//
// (1) The target hand closes on its own when the eligible-target set empties (not a battle-end rule). The
//     target-select handler C1/1561 re-runs the cursor builder C1/1F79, which rebuilds the compacted lists
//     $99C0/$A62D and raises $9613 = 0xFF (C1/1FD9) when every $A62D entry is FF; C1/1561 then takes the
//     B-cancel tail: STZ $9614 (11577) / STZ $960E (1157A) / DEC $9609 (1157D). The non-empty branch is
//     battle_queue_death.md C.1's re-resolve off a dead target.
//     Not ported: the builder's per-actor gates $96F5,X / $9FF7,X / $A0A8,X / $A09B,X (C1/2047-2062); the test
//     here is the alive list $AF02 plus the $AF15 bit 6 hidden skip, the same as step G's victory scan.
static int battleGroupPcSide(int grp);
static void battleTargetSetRevalidate(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (s[0x9609] != 1) return;                                  // only while target-select is held
  if (battleGroupPcSide(s[0x960D])) return;                    // the PC side's list is rebuilt by its own tick
                                                               //   (battlePcTargetTick) -- $9614 indexes that list
  int first = -1;
  for (int slot = 0; slot < 8; slot++)                         // == step G's own "any enemy" scan
    if (s[0xAF02 + slot] != 0xFF && !(s[0xAF15 + slot] & 0x40)) { first = slot; break; }
  if (first < 0) {                                             // $9613=0xFF (C1/1FD9) -> the C1/1561 tail:
    s[0x9614] = 0;                                             //   STZ $9614  (C1/11569 + 11577)
    s[0x960E] = 0;                                             //   STZ $960E  (C1/1157A)
    s[0x9609] = 0;                                             //   DEC $9609  (C1/1157D)
    battleTrace(h, "target-empty");
    return;
  }
  // C.1, the non-empty branch: nothing to do here. `$9614` indexes the list the pass's C1/1F79 rebuilds from live RAM,
  // so when the cursor's enemy drops out the same index lands on the next entry at the next pass, or past the end,
  // which cancels (C1/1FD9, C1/1564).
  (void)first;
}
// (2) The command menu, the ready queue and the current actor are torn down by C1/1BAA, called once per party
//     seat, on all three outcomes: victory via C1/356D (C1/358B/3593/359B, one frame apart through C1/007E, then
//     the $95D5 = 0xFF force at C1/35A1-35A3 and the C1/0C2D repaint), defeat via C1/8143 `JSR C1/B7F2` and flee
//     via C1/820A (C1/B7F2: `LDA #02 / JSR C1/0003` -> dispatch table[2] = C1/1BAA).
static void battleHudChromeBase(uint8_t* s);   // C1/1C3A (with the strip's images, below)
static void battleQueueRemoveTeardown(CtBattleHost* h, int seat) {   // == C1/1BAA
  uint8_t* s = h->mem;
  if (s[0xA6D9 + seat] == 0xFF) {                              // 11BB1 BPL: no box -- maybe still pending (C1/1BB6-1BD5):
    for (int x = 0; x < 3; x++) if (s[0x95D6 + x] == (uint8_t)seat) {   //   found -> the rest shifted down, DEC $95DA
      for (int y = x; y < 3; y++) s[0x95D6 + y] = s[0x95D7 + y];
      s[0x95DA]--; break;
    }
    return;
  }
  if (s[0xA6DE] > 0) s[0xA6DE]--;                              // DEC $A6DE            (C1/1BD6)
  if (seat != (int)s[0x95D5]) {                                // not the current chooser (11BDE-11BEB):
    s[0xA6D9 + seat] = 0xFF; s[0xA6DF] = 0xFE;                 //   dequeue only, then C1/1C33:
    battleHudChromeBase(s); s[0xA862] = 0; return;             //   `JSR C1/1C3A / STZ $A862`
  }
  s[0xA86B] = 0;                                               // STZ $A86B            (C1/1BF6)
  s[0x9609] = 0;                                               // STZ $9609            (C1/1BFC)
  s[0x960E] = 0;                                               // STZ $960E            (C1/1BFF)
  s[0x9614] = 0;                                               // STZ $9614            (C1/1C02)
  s[0x95DB] = 0;                                               // STZ $95DB            (C1/1C05)
  s[0x99E0] = 0;                                               // STZ $99E0            (C1/1C08)
  s[0xA6DF] = 0xFE;                                            // LDA #FE / STA $A6DF  (C1/1C0B)
  s[0xA6D9 + seat] = 0xFF;                                     // dequeue              (C1/1C15)
  // C1/1C18-1C2B: `TDC / TAX / LDA $A6D9,X / STA $A6DD / STA $95D5 / BPL / INX / CPX #3` -- the first queued slot
  // from slot 0, not the old cursor's (which the store above just emptied).
  { int nh = 0xFF;
    for (int x = 0; x < 3; x++) if (!(s[0xA6D9 + x] & 0x80)) { nh = s[0xA6D9 + x]; break; }
    s[0xA6DD] = s[0x95D5] = (uint8_t)nh; }                     //   ($A6DD C1/1C1D+1C20 / $95D5 C1/1C2D+1C30)
  battleHudChromeBase(s);                                      // C1/1C33 JSR C1/1C3A (the frames' base, not posted)
  s[0xA862] = 0;                                               // STZ $A862            (C1/1C36)
  h->techOpen = 0; h->itemOpen = 0;                            // our analog of the C1/11BED-11BF9 submenu clear
}
// ---- HUD strip band animator, CD/05B2 (battle_hud_band_anim.md) ----
// One step: `DEC $C86A,X / $C86D,X += 2 / DEC $C870,X` in each of the nine band tables at $7E:C867 (stride $2D); the NMI
// steps twice a frame (CD/08F5, CD/08F8). The tables are the battle's HDMA tables (CD/09F1 + CD/0AEE); CE/EE6E installs
// a preset from CE:F58E by nine `MVN $7E,$CE` of 0x1E bytes. battle_hud_band_anim.md, "Source notes".
static void battleHdmaPreset(uint8_t* s, int idx) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom || (long)(0x0EF24E + idx * 2 + 1) >= rl) return;
  #define CEW(a) (CtRomByte(rom, 0x400000L, (long)(a)) | (CtRomByte(rom, 0x400000L, (long)((a) + 1)) << 8))
  int x2 = CEW(0x0EF24E + (idx & 0xFF) * 2);                                   // CE/EE73
  static const uint16_t dst[9] = { 0xC867, 0xC894, 0xC8C1, 0xC8EE, 0xC91B, 0xC948, 0xC975, 0xC9A2, 0xC9CF };
  long src[9];
  src[0] = 0x0EF58E; src[1] = 0x0EF590; src[2] = (s[0x2A21] & 1) ? 0x0EF5A0 : 0x0EF592;   // CE/EE96-EEA8
  for (int k = 3; k < 9; k++) src[k] = 0x0EF594 + (k - 3) * 2;
  for (int k = 0; k < 9; k++) {
    long a = src[k] + x2; if (a + 1 >= rl) return;
    long from = 0x0E0000L | CEW(a);
    if (from + 0x1E > rl) return;
    CtRomCopy(s + dst[k], rom, 0x400000L, from, 0x1E);                                        // MVN $7E,$CE (A = 001D)
  }
  #undef CEW
}
// D1/F83D, JSL'd by the boot right after the preset (D1/F3FA): the HUD band's per-line COLDATA gradient at $C02F..$C14E,
// the blocks the presets' channel 5 points its band lines at. battle_boot_turns.md.
static void battleHudBandRamps(uint8_t* s) {
  memset(s + 0xC02F, 0, 0x120);                                                  // D1/F84D-F856
  unsigned a = 0xE8AB, b = 0xE055;                                               // $53/$54, $55/$56
  for (int X = 0; X < 0x60; X += 4) {                                            // D1/F858-F88A
    s[0xC031 + X] = (uint8_t)(a >> 8); s[0xC091 + X] = (uint8_t)(b >> 8);
    s[0xC090 + X] = 0x81; s[0xC030 + X] = 0x01;
    a = (a - 0x55) & 0xFFFF; b = (b + 0x55) & 0xFFFF;
  }
  a = 0xE856; b = 0xE0AA;                                                        // D1/F88C-F89A
  for (int X = 0; X < 0x30; X += 4) {                                            // D1/F89C-F8CE
    s[0xC0F1 + X] = (uint8_t)(a >> 8); s[0xC121 + X] = (uint8_t)(b >> 8);
    s[0xC120 + X] = 0x81; s[0xC0F0 + X] = 0x01;
    a = (a - 0xAA) & 0xFFFF; b = (b + 0xAA) & 0xFFFF;
  }
  s[0xC0ED] = s[0xC14D] = 0xE0;                                                  // D1/F8D0-F8E7
  s[0xC0EB] = s[0xC0EC] = s[0xC0EE] = 0; s[0xC14B] = s[0xC14C] = s[0xC14E] = 0;
}
// CD/053C (one open step of the HUD band, dir +1) and CD/0577 (one close step, dir -1), over the nine tables:
// `DEC/INC $C86A,X` the gap above, `$C86D,X +-= 2` the band, `DEC/INC $C870,X` the gap below, X += $2D up to $195;
// then the two 16-bit words $C94F and $C8F5 -= 4 (open) / += 4 (close).
static void battleHdmaBandStep(uint8_t* s, int dir) {
  for (int X = 0; X < 0x195; X += 0x2D) {
    s[0xC86A + X] = (uint8_t)(s[0xC86A + X] - dir);
    s[0xC86D + X] = (uint8_t)(s[0xC86D + X] + 2 * dir);
    s[0xC870 + X] = (uint8_t)(s[0xC870 + X] - dir);
  }
  for (int k = 0; k < 2; k++) {
    int a = k ? 0xC8F5 : 0xC94F;
    int v = ((s[a] | (s[a + 1] << 8)) - 4 * dir) & 0xFFFF;
    s[a] = (uint8_t)v; s[a + 1] = (uint8_t)(v >> 8);
  }
}
static void battleHudAnimTick(CtBattleHost* h) {
  uint8_t* s = h->mem;
  uint8_t mode = s[0xCA1E];
  if (mode == 0) return;                                       // CD/05B5 BEQ -> idle
  if (mode & 0x80) {                                           // CD/05B7 BMI
    if (mode == 0xFF) {                                        // CD/05D0 CMP #FF: the open arm
      s[0xCA25] = 0;                                           // CD/05D4 STZ $CA25 (+ JSL CE:EE6E installs
      battleHdmaPreset(s, s[0xCA22]);                          //   CD/05D7 `LDA $CA22 / JSL CE:EE6E`
      s[0xCA1E] = 1;                                           //   the animating preset at once, not a request)
      return;                                                  // CD/05DE LDA #01 -> stepping; no step here
    }
    battleHdmaBandStep(s, -1);                                 // CD/05E5 JSR CD/0577
    if (--s[0xCA1F] == 0) {                                    // CD/05E5 JSR CD/0577 (one close step) / DEC
      s[0xCA25] = 0; s[0xCA24]++;                              // CD/05ED STZ $CA25 / INC $CA24
      s[0xCA1E] = 0;                                           // CD/05F3 BMI -> 05FB STZ $CA1E (mode is $80,
    }                                                          //   so $CE16 is not cleared on this arm)
    return;
  }
  if (s[0xCA1F] == 0) { s[0xCA1E] = 0; return; }               // CD/05BC BEQ -> 05F3: the open is over
  battleHdmaBandStep(s, +1);                                   // CD/05BE JSR CD/053C
  if (--s[0xCA1F] == 0) { s[0xCA25] = 2; s[0xCA24]++; }        // CD/05BE one open step; CD/05C6 on the last:
}                                                              //   request preset 2 (the settled tables)

// ---- The strip's frame rows, $7E:0B40 (battle_hud_command_windows.md) ----
// BG1 rows 16..21 of the tilemap at VRAM $7800. C1/1C3A copies the base $D1:5800; C1/081E -> C1/0929 lays each enqueued
// seat's command window $D1:59FC over it. The battle writes $0B40 only where the ROM does (C1/1C3A, C1/0929, C1/0EA4,
// C1/1308, C1/1597).
static void battleHudChromeBase(uint8_t* s) {                    // C1/1C3A: `LDA $D15800,X / STA $0B40,X`, X < $180
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (rom && rl >= 0x115800L + 0x180) CtRomCopy(s + 0x0B40, rom, rl, 0x115800, 0x180);
}
static void battleHudChromeWindow(uint8_t* s, int dst, int skip) { // C1/0929: 6 rows of $D1:59FC at $0B40 + $82
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom || rl < 0x1159FCL + 6 * 14) return;
  for (int r = 0; r < 6; r++)                                    // $84 != 0: `INX / INX` -- the first cell dropped
    CtRomCopy(s + 0x0B40 + r * 0x40 + dst, rom, rl, 0x1159FC + r * 14 + 2 * skip, 14 - 2 * skip);
}


// One host frame of the animator, the NMI's two calls. (The preset service D1/FE4C is not the NMI's: battleIrqFrame.)
static void battleHudBandFrame(CtBattleHost* h) {
  if (h->mem[0xCA1E] == 0xFF) h->hudLiveOpen = 1;                       // CE:EE6E puts the animator's tables up
  battleHudAnimTick(h); battleHudAnimTick(h);                           // CD/08F5 + CD/08F8
}
// The fight's V-IRQ, D1/FE97 (re-armed by D1/E792): on an EVEN `$7C` it runs the preset service D1/FE4C, on an odd one
// FD's service (`JSL FD/FFFD`, not under the Start pause). D1/FE4C installs the preset (`JSL CE:EE6E`) on a changed side
// `$CA21` or a request `$CA24`, at the bottom of the picture: the tables show from the next frame.
// battle_hud_band_anim.md.
static int battleFightNmiOn(const CtBattleHost* h);
static void battleIrqFrame(CtBattleHost* h) {
  if (!h || !h->mem || !battleFightNmiOn(h)) return;                    // (D1's NMI is what arms it)
  uint8_t* m = h->mem;
  if (m[0x7C] & 1) return;                                              // D1/FEC4-FEC8
  if (m[0xCA21] == m[0xCA22] && !m[0xCA24]) return;                     // D1/FE4C-FE52, D1/FE59-FE5C
  battlePresetKeepOld(h);                                               // (this frame's picture is above the IRQ's line)
  m[0xCA22] = m[0xCA21];                                                // D1/FE54 (the changed side; as it was on the `$CA24` arm)
  battleHdmaPreset(m, (m[0xCA25] + m[0xCA22] + m[0xCCEC]) & 0xFF);      // D1/FE5E-FE69
  m[0xCA24] = 0;                                                        // D1/FE6D
  h->hudLiveOpen = 0;                                                   // (the settled tables are up)
}

// ---- Status-icon machine (battle_status_render.md sec. 3) ----
// All state is the ROM's RAM: $A441,X the scanned icon state (C1/2F97: FF = none), $A44C,X the dispatch latch,
// $A48E,X armed, $A4D0,X the record group, $A4C5,X the period, $A4BA,X the frame timer, $A4DB,X the 4-step cursor.
static void battleIconTrace(CtBattleHost* h, int cmb, const char* ev) {
  static int on = -1; if (on < 0) { const char* t = getenv("CT_BATTLE_TRACE"); on = (t && *t) ? 1 : 0; }
  if (!on) return;
  const uint8_t* s = h->mem;
  fprintf(stderr, "icon f%d cmb%d %s state=%02X latch=%02X on=%d grp=%02X per=%d tmr=%d cur=%02X" CT_BATTLE_NL,
          h->frames, cmb, ev, s[0xA441 + cmb], s[0xA44C + cmb], s[0xA48E + cmb], s[0xA4D0 + cmb], s[0xA4C5 + cmb],
          s[0xA4BA + cmb], s[0xA4DB + cmb]);
}
// C1/2F97, the status scan of one combatant ($94), whole: $A440 := the pose class, $A441,Y := the icon state, and
// `$A0A8,X` / `$968C,X` for a doomed or fallen one (2FBD); an icon that is not the latched one ($A44C,Y) restarts the
// window ($968C,Y = FF). Callers C1/2E28 and C1/305C. Returns $A440. battle_status_render.md.
static int battleStatusScan2F97(CtBattleHost* h, int cmb) {
  uint8_t* s = h->mem;
  if (cmb < 0 || cmb >= 11) return s[0xA440];
  if (!gRom || (long)(ROM_STATUS_SCAN_TBL + 4) > gRomLen) {      // (no ROM: the stores of the old evaluation)
    int cls = 3, icon = -1, low = 0;
    CtBattleStatusScanEx(s, cmb, &cls, &icon, &low);
    s[0xA440] = (uint8_t)cls; s[0xA441 + cmb] = low ? 0x80 : (icon < 0) ? 0xFF : (uint8_t)icon;
    return cls;
  }
  s[0x84] = s[0xA09B + cmb] ? 0x00 : 0x03;                        // 2F99-2FA4
  s[0xA441 + cmb] = 0xFF;                                         // 2FA6-2FA8
  int b = CtRomByte(gRom, 0x400000L, (long)(0x0CF8ED + cmb * 2)) | (CtRomByte(gRom, 0x400000L, (long)(0x0CF8EE + cmb * 2)) << 8);
  s[0xA2] = (uint8_t)b; s[0xA3] = (uint8_t)(b >> 8);              // 2FAB-2FB6 LDA CC:F8ED,X / TAY / STY $A2
  s[0x80] = 0; s[0x81] = 0;                                       // 2FB8 TDC / STA $80 (sixteen bits)
  if (s[0xA119 + cmb] || (s[(0x5E4A + b) & 0xFFFF] & 0x80)) {     // 2FBD-2FC7
    s[0xA0A8 + cmb] = 1; s[0x968C + cmb] = 0xFF;                  // 2FC9-2FD0
  }
  for (uint32_t r = ROM_STATUS_SCAN_TBL; (long)(r + 4) <= gRomLen; r += 4) {   // 2FD3 TDC / TAX ... 3026 INX x4
    int off = CtRomByte(gRom, 0x400000L, (long)(r));
    if (off & 0x80) {                                             // 2FD9 BMI -> 302C
      if ((s[(0x5E2F + b) & 0xFFFF] & 0x01) && !s[0xA09B + cmb]) {   // 302C-303A
        s[0xA441 + cmb] = 0x80;                                   // 303C-303E
        if (s[0xA44C + cmb] != 0x12 && cmb < 3) s[0x968C + cmb] = 0xFF;   // 3041-304F
        s[0xA440] = 0x12;                                         // 3052-3058
        return 0x12;
      }
      break;                                                      // -> 3056
    }
    if (!(s[(0x5E4A + b + off) & 0xFFFF] & CtRomByte(gRom, 0x400000L, (long)(r + 1)))) {   // 2FDB-2FEA
      if (r != ROM_STATUS_SCAN_TBL || !s[0xA119 + cmb]) continue; // 2FEC-2FFC: record 0 holds for a doomed one too
    }
    int cl = CtRomByte(gRom, 0x400000L, (long)(r + 3));           // 2FFE LDA $CCF782,X
    if (cl == 0xFF) { if (s[0xA0A7]) continue; cl = 0x03; }       // 3002-300B
    s[0x84] = (uint8_t)cl;                                        // 300D
    int ic = CtRomByte(gRom, 0x400000L, (long)(r + 2));           // 3011 LDA $CCF781,X / BMI
    if (!(ic & 0x80)) {
      s[0xA441 + cmb] = (uint8_t)ic;                              // 3017
      if (ic != s[0xA44C + cmb]) s[0x968C + cmb] = 0xFF;          // 301A-3021
    }
    break;                                                        // 3024 -> 3056
  }
  s[0xA440] = s[0x84];                                            // 3056-3058
  return s[0x84];
}
// C1/30B6: the arm's clears (every handler but C1/3191 opens with it).
// ...and for a seat (C1/30C7 `CPX #0003 / BCS`) it puts the seat's OBJ palette row back: `LDA $993C,X / JSR C1/0111 (x16) /
// TAY / LDX #001A / LDA $2100,Y / STA $2300,Y` -- colours 0-12 from the base page, which undoes the status colour cycle
// (CF/E7D7) whenever the icon state is re-dispatched; the cycle's ramp then starts over.
static void battleIconClear(CtBattleHost* h, int cmb) {
  uint8_t* s = h->mem;
  s[0xA483 + cmb] = 0; s[0xA48E + cmb] = 0; s[0xA457 + cmb] = 0; s[0xA46D + cmb] = 0; s[0xA478 + cmb] = 0;
  if (cmb < 3) {                                                   // C1/30C7-30CA
    int row = (BT_OBJPAL(h, cmb) << 4) & 0xFF;                        // C1/30CC-30D2 ($993C,X)
    for (int i = 0; i < 0x1A; i++) s[0x2300 + row + i] = s[0x2100 + row + i];   // C1/30D3-30DE
  }
}
// C1/308C, per combatant: present ($96F5) and the icon state differs from the latch -> the latch, four clears, and the
// handler at C1/3216[state] (a negative state dispatches as 0; 15 = C1/419C `BRL C1/4BC8`, a no-op here). An arm parks
// the cursor $A4DB,X at FF and the timer $A4BA,X at 1. battle_status_render.md, "Source notes".
static void battleIconDispatch(CtBattleHost* h, int cmb) {
  uint8_t* s = h->mem;
  if (!s[0x96F5 + cmb]) return;                                // 1308E
  uint8_t st = s[0xA441 + cmb];
  if (st == s[0xA44C + cmb]) return;                           // 13093-13099
  s[0xA44C + cmb] = st;                                        // 1309B
  s[0xA48E + cmb] = 0; s[0xA499 + cmb] = 0; s[0xA0A8 + cmb] = 0; s[0xA46D + cmb] = 0;   // 1309E-130A7
  int state = (st & 0x80) ? 0 : st;                            // 130AA-130B0
  int grp = -1, per = -1;
  switch (state) {
    case 0:  battleIconClear(h, cmb); battleIconTrace(h, cmb, "clear"); return;                       // C1/30B6
    case 6: case 7: case 11: case 12: case 13:
      battleIconClear(h, cmb); s[0xA46D + cmb]++; s[0xA499 + cmb] = 0; battleIconTrace(h, cmb, "mark"); return;   // C1/3185
    case 15: battleIconTrace(h, cmb, "state15"); return;                                                // C1/419C
    case 1: case 2: case 10: grp = 0x10; per = 0; break;                                              // C1/3191 (no clear)
    case 3:  battleIconClear(h, cmb); grp = 0x20; per = 1; s[0xA478 + cmb]++; break;                  // C1/30E1
    case 4:  battleIconClear(h, cmb); grp = 0x30; per = 2; break;                                     // C1/31B0
    case 5:  battleIconClear(h, cmb); grp = 0x40; per = 3; break;                                     // C1/31D2
    case 8:  battleIconClear(h, cmb); grp = 0x50; per = 4; break;                                     // C1/31F4
    case 9:  battleIconClear(h, cmb); grp = 0x60; per = 5; break;                                     // C1/3163
    case 14: battleIconClear(h, cmb); grp = 0x70; per = 6; break;                                     // C1/3141
    default: return;
  }
  s[0xA48E + cmb]++; s[0xA499 + cmb] = 0; s[0xA4DB + cmb] = 0xFF; s[0xA4D0 + cmb] = (uint8_t)grp; s[0xA4BA + cmb] = 1;
  s[0xA4C5 + cmb] = (gRom && (long)(ROM_STATUS_ICON_PERIOD + per) < gRomLen) ? CtRomByte(gRom, 0x400000L, (long)(ROM_STATUS_ICON_PERIOD + per)) : 1;
  battleIconTrace(h, cmb, "arm");
}
// CC/F102, called from C1/409C at every action open, one instruction before `INC $A013` (C1/40A6): $A44C[0..10] := $55
// -- every latch mismatches its state, so the next dispatch re-runs every handler (a live icon restarts at cursor 0).
static void battleIconLatchClobber(CtBattleHost* h) {
  for (int c = 0; c < 11; c++) h->mem[0xA44C + c] = 0x55;
}
// C1/4064-409C, the second frame of C1/4058: the CF/FFFD-FFFF bytes (00 00 00), then `LDA $AE94 / AND #40 / TAX / STX
// $A0B3` -- the script loader's choice of mask word (C1/4566, C1/458F, C1/474E) -- then CC/F102. battle_ai_interp.md,
// "Source notes".
void battleOpen409C(CtBattleHost* h) {
  h->mem[0xA0B3] = (uint8_t)(h->mem[0xAE94] & 0x40);              // C1/4093-4099
  battleIconLatchClobber(h);                                       // C1/409C JSL CC/F102
}
// C1/40FB-4114, at every action's close, before C1/4116's wait and the CC/F06B wipe that resets the roles: `LDA $A014,X /
// BMI done / CMP #03 / BCC next / TAY / LDA $1D0C,Y / STA $98AC,Y / LDA $1D23,Y / STA $98B4,Y` -- every enemy role up to the
// list's first negative entry has its mover base ($98AF / $98B7 + slot) put on its live foot, so a segment that was in
// flight when the action began goes on from where the action's script left the enemy.
static void battleCloseRebase40FB(CtBattleHost* h) {
  const uint8_t* s = h->mem;
  for (int x = 0; x < 11; x++) {
    int r = s[0xA014 + x];
    if (r & 0x80) break;                                           // C1/4100 BMI
    if (r < 3 || r >= 11) continue;                                // C1/4102-4104 CMP #03 / BCC
    int slot = r - 3;
    BT_MVBASEX(h, slot) = BT_LIVEX(h, r); BT_MVBASEY(h, slot) = BT_LIVEY(h, r);   // C1/4107-4110
  }
}
// C1/411D-4131, at every action close (after the CC/F06B wipe at C1/4119): `LDA $99D9 / PHA / STZ $99D9 / STZ $A102 /
// loop: JSR C1/305C / LDA $A102 / BEQ loop / PLA / STA $99D9`. C1/305C scans one combatant ($99D9, present only), steps
// the cursor and on the wrap 11 -> 3 raises $A102, then runs C1/308C for all eleven -- so a close scans every
// combatant 0..10 and dispatches after each. This is where a status landed mid-action reaches its icon.
static void battleStatusCloseService(CtBattleHost* h) {
  uint8_t* s = h->mem;
  uint8_t saved = s[0x99D9];
  s[0x99D9] = 0; s[0xA102] = 0;
  for (int guard = 0; guard < 16 && !s[0xA102]; guard++) {       // C1/305C
    int cmb = s[0x99D9];
    s[0x94] = (uint8_t)cmb; s[0x95] = 0;                         // 1305F-13060 TAX / STX $94
    if (cmb < 11 && s[0x96F5 + cmb]) battleStatusScan2F97(h, cmb);   // 13062-13067 JSR C1/2F97, whole
    s[0x99D9]++;                                                 // 1306A
    if (s[0x99D9] == 0x0B) { s[0xA102]++; s[0x99D9] = 3; }       // 13070-13079
    for (int c = 0; c < 11; c++) battleIconDispatch(h, c);       // 1307C-1308B
  }
  s[0x99D9] = saved;                                             // 1412F-4131
}
// CF/EDC0 -> CF/EE2C, the OAM build pass, once per combatant per frame: skipped whole while $A013 or $A0FE is set;
// for an armed icon `DEC $A4BA,X / BNE draw / LDA $A4C5,X / STA $A4BA,X / INC $A4DB,X / CMP #04 / BNE / STZ` -- the
// cursor advances every `period` frames and wraps at 4.
static void battleIconBuildFrame(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (s[0xA013] || s[0xA0FE]) return;                            // FEDC0-FEDCA
  for (int c = 0; c < 11; c++) {
    if (!s[0xA48E + c]) continue;                                // FEE38
    if (--s[0xA4BA + c] != 0) continue;                          // FEE47
    s[0xA4BA + c] = s[0xA4C5 + c];                               // FEE4C
    s[0xA4DB + c] = (uint8_t)((s[0xA4DB + c] + 1) & 0xFF);       // FEE52
    if (s[0xA4DB + c] == 4) s[0xA4DB + c] = 0;                   // FEE58-FEE5D
    { static int on = -1; if (on < 0) { const char* t = getenv("CT_BATTLE_TRACE"); on = (t && *t) ? 1 : 0; }
      if (on) fprintf(stderr, "icontick f%d cmb%d cur=%d per=%d" CT_BATTLE_NL, h->frames, c, s[0xA4DB + c], s[0xA4C5 + c]); }
  }
}

// ---- The run-away counter and its two consumers (battle_flee.md) ----
static void battleFleeTrace(CtBattleHost* h, const char* ev) {
  // Recorded like battleTrace's events, so a shot can be anchored on a flee moment (CT_BATTLESHOT_ON=ranaway-open+23).
  { size_t n = 0; while (n + 1 < sizeof h->lastEvent && ev[n]) { h->lastEvent[n] = ev[n]; n++; }
    h->lastEvent[n] = 0; h->lastEventFrame = h->frames; h->eventSeq++; }
  if (h->watchEv[0] && !strcmp(ev, h->watchEv)) { h->watchSeen++; h->watchFrame = h->frames; }
  static int on = -1; if (on < 0) { const char* t = getenv("CT_BATTLE_TRACE"); on = (t && *t) ? 1 : 0; }
  if (!on) return;
  const uint8_t* s = h->mem;
  fprintf(stderr, "flee f%d %s ctr=%d cd=%d flags=%02X msg=%02X box=%02X dwell=%d" CT_BATTLE_NL, h->frames, ev,
          s[0x99CF] | (s[0x99D0] << 8), s[0x99CD] | (s[0x99CE] << 8), s[0x2989], s[0xCD06], s[0xCD05],
          s[0xCCED] ? s[0xCCEB] : 0);
}
// CF/E706-E73A, the run-away counter of the bank-CF frame service: L and R held (`$4218 & 30`) count $99CF up, and past
// 0x78 in a fleeable fight (`$2989` bit 7 clear) INC $99CD; a release clears $99D1 / $99CF / $99D0. Nothing during an
// action ($A013). battle_flee.md. CT_HOLDBTN ("mask@from:len,..", battle frames) is the headless pad here too.
static unsigned battleHoldBtnMask(const CtBattleHost* h) {
  static int parsed = -1; static unsigned mk[32], f0[32], ln[32]; static int n = 0;
  if (parsed < 0) { parsed = 0; const char* q = getenv("CT_HOLDBTN");
    while (q && *q && n < 32) { unsigned a = 0, b = 0, c = 0;
      if (sscanf(q, "%x@%u:%u", &a, &b, &c) == 3) { mk[n] = a; f0[n] = b; ln[n] = c; n++; }
      while (*q && *q != ',') q++;  if (*q == ',') q++; } }
  unsigned m = 0;
  for (int i = 0; i < n; i++) if ((unsigned)h->frames >= f0[i] && (unsigned)h->frames < f0[i] + ln[i]) m |= mk[i];
  return m;
}
// CF/E6D9-E705, the demo battle's button (`$2989` bit 5): any bit of `$4218 | $4219` latches $A097, then $BB00 walks
// down one step a frame and at zero `LDA #80 / STA $BB80 / JML C0:FF00` resets. The pad is the auto-read's
// (h->joyAutoRead; headless, CT_HOLDBTN). `live`: the pass runs. battle_flee.md, "Source notes".
static void battleDemoAbortFrame(CtBattleHost* h, int live) {
  uint8_t* s = h->mem;
  if (!(s[0x2989] & 0x20)) return;                             // FE6D9
  unsigned held = h->joyAutoRead | h->demoMaskPrev;            // FE6E0-FE6E8
  h->demoMaskPrev = battleHoldBtnMask(h);
  if (!live) return;
  if (held) s[0xA097] = 0x01;                                  // FE6EA
  if (!s[0xA097]) return;                                      // FE6EF
  s[0xBB00] = (uint8_t)(s[0xBB00] - 1);                        // FE6F4-FE6F8
  if (s[0xBB00]) return;                                       // FE6FB
  s[0xBB80] = 0x80;                                            // FE6FD
  h->resetReq = 1;                                             // FE702 JML C0:FF00
}
static void battleFleeCounterFrame(CtBattleHost* h, int input, int live) {
  uint8_t* s = h->mem;
  // $4218 is the auto-read joypad, the pad as it stood the frame before: CF/E70B reads the register itself
  // (h->joyAutoRead). The hold / release trace follows this frame's pad level; the count follows the register.
  // battle_flee.md, "Source notes".
  unsigned maskNow = battleHoldBtnMask(h);
  int held = (h->joyAutoRead & 0x0030) == 0x0030 || (h->fleeMaskPrev & 0x30) == 0x30;
  h->fleeMaskPrev = maskNow;
  int padNow = (input & CT_BIN_LRH) != 0 || (maskNow & 0x30) == 0x30;
  if (padNow != h->fleeHeldPrev) { h->fleeHeldPrev = padNow; battleFleeTrace(h, padNow ? "hold" : "release"); }
  if (!live) return;                                           // the pass has not started (see battleDemoAbortFrame)
  if (s[0xA013]) return;                                       // FE706
  if (held) {
    uint16_t c = (uint16_t)((s[0x99CF] | (s[0x99D0] << 8)) + 1);   // FE715-FE717 (16-bit INC)
    s[0x99CF] = (uint8_t)c; s[0x99D0] = (uint8_t)(c >> 8);
    if (c >= 0x78 && !(s[0x2989] & 0x80)) {                     // FE71D-FE728
      uint16_t t = (uint16_t)((s[0x99CD] | (s[0x99CE] << 8)) + 1);   // FE72A INC $99CD (16-bit)
      s[0x99CD] = (uint8_t)t; s[0x99CE] = (uint8_t)(t >> 8);
      if (t == 1) battleFleeTrace(h, "threshold");
    }
  } else { s[0x99D1] = 0; s[0x99CF] = 0; s[0x99D0] = 0; }      // FE732-FE738
}
// ---- The selection bracket's clocks (battle_bracket.md). Both run in the same bank-CF frame-service pass, from the
// band's arm frame on (CD/0512). ----
// CF/E73B-E745, right after the run-away counter: `INC $9931 / LDA $9931 / AND #03 / BNE / INC $993A` -- a request
// to rebuild the menu's sprites every fourth frame (CC/F0E6 restarts the count at every action).
static void battleRebuildReqFrame(CtBattleHost* h) {
  uint8_t* s = h->mem;
  s[0x9931]++;                                                 // FE73B
  if (!(s[0x9931] & 3)) s[0x993A]++;                           // FE73E-FE745
}
// CF/E5AA-E5DB: `INC $A4EF`, back to 0 at 3E, then colour 14 of OBJ palette 1 ($233C) -- of palette 5 ($23BC) when
// bit 3 of `$9F46` (EOR 08 while $A101 is set) is -- := D1:5980[$A4EF*2], the 62-step grey triangle. The NMI has
// uploaded the page before this runs, so the picture shows the previous step.
#define ROM_BRACKET_PULSE_TBL 0x115980u   /* D1:5980, 62 BGR555 words */
// CF/E602: the palette rotation op 6B arms (`$AB4E` on, every `$AB4B` frames): OBJ palette 4's colours 1..12 ($2382..$2398)
// rotate up by one (new C1 = old C12); with `$A08B` set also the arena's rows from `$99D3`
// (battle_asc_ops_orbit_shake_offsets.md sec. 4).
static void battleFxPalRotateFrame(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (!s[0xAB4E]) return;
  if (--s[0xAB4A]) return;
  s[0xAB4A] = s[0xAB4B];
  { uint8_t lo = s[0x2398], hi = s[0x2399];                          // colour 12 -> colour 1, the rest up by one
    for (int a = 0x2398; a > 0x2382; a -= 2) { s[a] = s[a - 2]; s[a + 1] = s[a - 1]; }
    s[0x2382] = lo; s[0x2383] = hi; }
  if (s[0xA08B]) {                                                   // the arena's rows ($99D3): not reached by GATO's fight
    int lo = s[0x99D3] & 0x0F, first = s[0x99D3], last = s[0x99D3] | 0x0F;
    (void)lo;
    { int a0 = 0x2200 + 2 * first, a1 = 0x2200 + 2 * last; uint8_t l = s[a1], h8 = s[a1 + 1];
      for (int a = a1; a > a0; a -= 2) { s[a] = s[a - 2]; s[a + 1] = s[a - 1]; }
      s[a0] = l; s[a0 + 1] = h8; }
    for (int row = ((last + 0x10) & 0xF0); row < 0x80; row += 0x10) {
      int a0 = 0x2200 + 2 * (row + 1), a1 = 0x2200 + 2 * (row + 15); uint8_t l = s[a1], h8 = s[a1 + 1];
      for (int a = a1; a > a0; a -= 2) { s[a] = s[a - 2]; s[a + 1] = s[a - 1]; }
      s[a0] = l; s[a0 + 1] = h8;
    }
  }
}
// CF/E7D7 (CF/E5A7): the status colour cycle of the three seats. While $A46D,Y (C1/3185's mark) and not $A101, colours 1
// and 12 of the seat's OBJ palette row ($993C,Y << 4) take CE/0100[CC/F754[state] + $A499,Y], $A499,Y += 2 a frame,
// wrapping at 7C. battle_status_render.md, "Source notes".
#define ROM_STATUS_PALCYC_BASE 0x0CF754u   /* CC/F754[state]: the state's ramp offset into CE/0100 */
#define ROM_STATUS_PALCYC_RAMP 0x0E0100u   /* CE/0100: the ramps, BGR555 words */
static void battleStatusPalCycle(CtBattleHost* h) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  for (int y = 2; y >= 0; y--) {                                   // FE7D7-FE7DE / FE833-FE835
    if (!s[0xA46D + y] || s[0xA101]) continue;                     // FE7E0-FE7E8
    int st = (s[0xA441 + y] << 1) & 0xFF;                          // FE7EC-FE7F0 LDA / ASL (8-bit) / TAX
    int x = ((CtRomByte(rom, 0x400000L, (long)(ROM_STATUS_PALCYC_BASE + st)) | (CtRomByte(rom, 0x400000L, (long)(ROM_STATUS_PALCYC_BASE + st + 1)) << 8)) + s[0xA499 + y]) & 0xFFFF;   // FE7F1-FE7FB
    uint8_t pal = BT_OBJPAL(h, y);                                    // $993C,Y
    if (pal == 0x08) continue;                                     // FE7FF-FE804
    int row = (pal << 4) & 0xFF;                                   // FE806-FE80A
    if ((long)ROM_STATUS_PALCYC_RAMP + x + 1 >= rl) continue;
    s[0x2302 + row] = s[0x2318 + row] = CtRomByte(rom, 0x400000L, (long)(ROM_STATUS_PALCYC_RAMP + x));       // FE80B-FE812
    s[0x2303 + row] = s[0x2319 + row] = CtRomByte(rom, 0x400000L, (long)(ROM_STATUS_PALCYC_RAMP + x + 1));   // FE815-FE81C
    s[0xA499 + y] = (uint8_t)(s[0xA499 + y] + 2);                  // FE821-FE824
    if (s[0xA499 + y] == 0x7C) s[0xA499 + y] = 0;                  // FE827-FE82E
  }
}
static void battlePulseFrame(CtBattleHost* h) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  // CF/E58A-E599, the service's head: `DEC $A112 / BNE / LDA #0C / STA $A112 / LDA $A110 / EOR #01 / STA $A110` -- the
  // low-HP blink the strip's routines read (C1/0299 / C1/05A7: a seat at or under max HP / 8 takes attribute 2D while it
  // is up), every 12 frames from the boot's 08 (CC/E378).
  if (--s[0xA112] == 0) { s[0xA112] = 0x0C; s[0xA110] ^= 0x01; }
  battleStatusPalCycle(h);                                     // FE5A7 JSR CF/E7D7, the instruction before
  uint8_t a = (uint8_t)(s[0xA4EF] + 1);                       // FE5AA-FE5B0
  if (a == 0x3E) a = 0;                                        // FE5B2-FE5B5
  s[0xA4EF] = a;
  if (!rom || (long)ROM_BRACKET_PULSE_TBL + 2 * 0x3E > rl) return;
  int m = s[0xA101] ? (s[0x9F46] ^ 0x08) : s[0x9F46];          // FE5BA-FE5C6
  int dst = (m & 0x08) ? 0x23BC : 0x233C;                      // FE5C9-FE5CB
  s[dst] = CtRomByte(rom, 0x400000L, (long)(ROM_BRACKET_PULSE_TBL + a * 2));                 // FE5CD-FE5D8 / FE5DD-FE5E8
  s[dst + 1] = CtRomByte(rom, 0x400000L, (long)(ROM_BRACKET_PULSE_TBL + a * 2 + 1));
}
// C1/1115: OAM entries 0-3 = CC:F604[k] = [dx, dy, name, attribute] at the chooser's foot $1D0C/$1D23,$95D5, attribute
// (CC:F607[k] & F1) | $9F46, $0900 = AA. C1/17DD then decides what entries 0-3 carry (C1/1AFE, C1/1979, C1/180F,
// C1/18B0). battle_bracket.md.
#define ROM_BRACKET_OAM_TBL 0x0CF604u     /* CC:F604: 4 x [dx, dy, name, attribute] */
// C1/1115 itself, no gate (its callers' gates are CtBattleBracketBuild's and battleMenuPass's): 0 when nothing is placed.
static int battleBracketPlace(const CtBattleHost* h, const uint8_t* w, CtBattleOamEntry out[4]) {
  if (!w || !gRom || (long)ROM_BRACKET_OAM_TBL + 16 > gRomLen) return 0;
  int seat = w[0x95D5];
  if (seat >= 11) return 0;
  int fx = (h && h->mvInited) ? BT_LIVEX(h, seat) & 0xFF : w[0x1D0C + seat];
  int fy = (h && h->mvInited) ? BT_LIVEY(h, seat) & 0xFF : w[0x1D23 + seat];
  for (int k = 0; k < 4; k++) {                                // C1/111B-1148
    const uint8_t* e = CtRomPtr(gRom, gRomLen, ROM_BRACKET_OAM_TBL + (long)k * 4, 4);
    out[k].x = (uint8_t)(e[0] + fx);
    out[k].y = (uint8_t)(e[1] + fy);
    out[k].name = e[2];
    out[k].attr = (uint8_t)((e[3] & 0xF1) | w[0x9F46]);
  }
  return 1;
}
int CtBattleBracketBuild(const CtBattleHost* h, const uint8_t* w, CtBattleOamEntry out[4]) {
  if (!w || (w[0x95D5] & 0x80)) return 0;                      // C1/1157 BPL / C1/17E0 -> C1/1AFE
  if (w[0x9609]) return 0;                                     // C1/1164 -> C1/1561 / C1/17E8 -> C1/1979
  if (!battleBracketPlace(h, w, out)) return 0;
  if (w[0x95DB] == 1 && w[0x9EE3] >= 0x39 && w[0x9EE7] != 0xFF) return 0;   // C1/17FE-180F: the partners' hands
  return 1;
}
// The menu pass's two ends around C1/1153's key (battleMenuPass): C1/0C2D before it, C1/17DD after. The pass itself --
// C1/10C6 in the idle loop's frame B, C1/10FA in the action loops, each consuming the $993A request -- is placed in
// battleTickBody.
static void battleSysMsgPost(CtBattleHost* h, uint8_t id);
static void battleTargetMsgPost(CtBattleHost* h, uint8_t key, uint8_t msg);
static void battleTechGreyPass(CtBattleHost* h, int seat, int* rowGrey, int strip);
static void battleStripNmiUpload(CtBattleHost* h);   // (with the boot, below)
static void battleStripBoot(CtBattleHost* h);
static void battleTechResolve(CtBattleHost* h, int seat);

// =====================================================================================================================
// The strip's WRAM images (battle_hud_upload_pipeline.md sec. 2 and 4.2, battle_hud_command_windows.md).
// The bottom strip reaches the screen as four WRAM tilemap images the menu pass writes and posts, and the next NMI DMAs:
//   $0CC0-$0E3F  BG3 rows 1..6, the command level: the names, the party rows, the command windows, the hand
//   $A6E1-$A860  BG3 rows 1..6, the Tech list (its characters from $99E3, which C1/0A88 builds from the $94D0 list)
//   $0E80-$0FFF  BG3 rows 1..6, the item list
//   $0B40-$0CBF  BG1 rows 16..21, the window frames
// The text rows go up through a one-slot record ($9EEA.., written only by CF/FD02 / FD36 / FD6A with `TDC / TAX`, gated by
// `$A0`), the frame rows through `$99E2`. The pass head C1/0C2D draws the state the previous pass left before the key
// C1/1153, so a key's effect reaches the screen a whole pass later; a seat's HP/MP/ATB is refreshed one seat a pass
// (`$A6E0`). Each routine below runs at the ROM's own step of the pass; the NMI's copy is battleStripNmiUpload
// (with the tick), and field.c draws the picture from the copy.
// (DB = $7E for all of them; the direct-page scratch the ROM keeps in $80-$9B and $AD-$B7 is not mirrored -- nothing
//  reads it across the pass -- but the WRAM scratch that is ($9499, $949C-$949F, $94A0-$94CF, $A10F, $A2) is.)
// =====================================================================================================================
#define BS_W(s, a, v) ((s)[(unsigned)(a) & 0xFFFFu] = (uint8_t)(v))
#define BS_R(s, a)    ((s)[(unsigned)(a) & 0xFFFFu])
#define BS_R16(s, a)  (BS_R(s, a) | (BS_R(s, (a) + 1) << 8))
#define ROM_BS_CC(a)  (0x0C0000L + (long)(a))
#define ROM_BS_D1(a)  (0x110000L + (long)(a))
static int bsRom8(long a) { long rl = 0; const uint8_t* r = CtBattleRom(&rl); return (r && a >= 0 && a < rl) ? CtRomByte(r, rl, a) : 0; }
static int bsRom16(long a) { return bsRom8(a) | (bsRom8(a + 1) << 8); }
static uint8_t bsX12(uint8_t a) { uint8_t a4 = (uint8_t)(a << 2); return (uint8_t)((uint8_t)(a4 << 1) + a4); }   // `ASL / ASL / STA $80 / ASL / CLC / ADC $80` (8-bit)

// CF/FD02 ($0CC0) / CF/FD36 ($A6E1) / CF/FD6A ($0E80): the post -- `TDC / TAX`, the record's slot 0 (DMAP 01, BBAD 18, the
// source, $0180 bytes, VRAM $7820), then `LDA #80 / STA $A0`. The last post before the NMI wins (one slot).
static void bsPost(uint8_t* s, int src) {
  s[0x9EEA] = 0x01; s[0x9EF0] = 0x18;
  s[0x9EF6] = (uint8_t)src; s[0x9EFC] = (uint8_t)(src >> 8); s[0x9F02] = (src == 0xA6E1) ? 0x7E : 0x00;
  s[0x9F08] = 0x80; s[0x9F0E] = 0x01; s[0x9F14] = 0x20; s[0x9F1A] = 0x78;
  s[0x00A0] = 0x80;
}
// C1/011F: the three digits of the 16-bit $9499 -- `SBC #0064 / STA` until the borrow, the last one added back (stored),
// the same with #000A (the last add not stored) -- as CC/F903 tiles: $949D hundreds, $949E tens, $949F ones; $949C := FF.
static void bsDigits3(uint8_t* s) {
  unsigned v = BS_R16(s, 0x9499); int hu = 0, te = 0;
  for (;;) { int nb = v >= 100; v = (v - 100) & 0xFFFF; hu++; if (!nb) break; }   // C1/0122-012D
  v = (v + 100) & 0xFFFF; hu--;                                                    // C1/012F-0139
  for (;;) { int nb = v >= 10; v = (v - 10) & 0xFFFF; te++; if (!nb) break; }     // C1/013D-0148
  int on = (int)((v + 10) & 0xFFFF); te--;                                         // C1/014A-0151
  BS_W(s, 0x9499, v); BS_W(s, 0x949A, v >> 8);
  BS_W(s, 0x949F, bsRom8(ROM_BS_CC(0xF903) + on));                                 // C1/0153-016F
  BS_W(s, 0x949E, bsRom8(ROM_BS_CC(0xF903) + te));
  BS_W(s, 0x949D, bsRom8(ROM_BS_CC(0xF903) + hu));
  BS_W(s, 0x949C, 0xFF);
}
// C1/0174: the two digits -- $949E tens, $949F ones; $949D = $949C = FF.
static void bsDigits2(uint8_t* s) {
  unsigned v = BS_R16(s, 0x9499); int te = 0;
  for (;;) { int nb = v >= 10; v = (v - 10) & 0xFFFF; te++; if (!nb) break; }     // C1/0177-0182
  int on = (int)((v + 10) & 0xFFFF); te--;                                         // C1/0184-018B
  BS_W(s, 0x9499, v); BS_W(s, 0x949A, v >> 8);
  BS_W(s, 0x949F, bsRom8(ROM_BS_CC(0xF903) + on));                                 // C1/018D-01A4
  BS_W(s, 0x949E, bsRom8(ROM_BS_CC(0xF903) + te));
  BS_W(s, 0x949D, 0xFF); BS_W(s, 0x949C, 0xFF);
}
static void bsBlankZeros(uint8_t* s) {                               // C1/104E: a leading '0' (tile 73) becomes FF
  if (BS_R(s, 0x949D) == 0x73) BS_W(s, 0x949D, 0xFF);
  if (BS_R(s, 0x949E) == 0x73 && BS_R(s, 0x949D) == 0xFF) BS_W(s, 0x949E, 0xFF);
}
static void bsSet9499(uint8_t* s, unsigned v) { BS_W(s, 0x9499, v); BS_W(s, 0x949A, v >> 8); }
// C1/034E-037B / C1/05FB-0628: `$A2 := CC/F8ED[seat*2]` (the seat's block), `$9499 := curHP`, and the grey `$A10F`: 1 for
// a fallen seat, and while the blink `$A110` (16-bit) is up for one at or under maxHP / 8 (`LSR` x3, `CMP` / `BEQ` / `BCC`).
static int bsSeatHp(uint8_t* s, int seat) {
  int blk = bsRom16(ROM_BS_CC(0xF8ED) + ((seat << 1) & 0xFFFF));
  BS_W(s, 0x00A2, blk); BS_W(s, 0x00A3, blk >> 8);
  BS_W(s, 0xA10F, 0);
  unsigned hp = BS_R16(s, 0x5E30 + blk);
  bsSet9499(s, hp);
  if (!hp) BS_W(s, 0xA10F, 1);
  else if ((BS_R16(s, 0x5E32 + blk) >> 3) >= hp && BS_R16(s, 0xA110)) BS_W(s, 0xA10F, 1);
  return blk;
}
static uint8_t bsHpAttr(const uint8_t* s) { return BS_R(s, 0xA10F) ? 0x2D : 0x29; }   // `LDX #0029 / LDA $A10F / BEQ / LDX #002D`
// C1/06F0: seat $80's ATB gauge -- Y = CC/FA35[seat] + $1A; the fill 0x20 - ((timer << 8) / max >> 3) (C1/00D7: the
// hardware divide, $4204 / $4206; by zero the quotient is FFFF), its eighths: four cells 67, attribute 29 when the timer
// $99DD is out (ready) else 2D, `$83` full cells 6F, then the partial cell 67 + the rest.
static void bsAtbBar(uint8_t* s, int seat) {
  int Y = (bsRom16(ROM_BS_CC(0xFA35) + seat * 2) + 0x1A) & 0xFFFF;
  unsigned t = BS_R(s, 0x99DD + seat), m = BS_R(s, 0x9F22 + seat);
  unsigned num = (t << 8) & 0xFFFF, q = m ? num / m : 0xFFFF;         // C1/0703-071D
  q = (q >> 3) & 0xFFFF;                                              // C1/0720-0727
  uint8_t r82 = (uint8_t)(0x20 - (q & 0xFF)), r83 = (uint8_t)(r82 >> 3);   // C1/072C-0736
  r82 = (uint8_t)(r82 - (uint8_t)(r83 << 3));                         // C1/0738-0742
  for (int i = 0; i < 4; i++) BS_W(s, 0x0CC0 + Y + 2 * i, 0x67);      // C1/0744-074F
  uint8_t at = BS_R(s, 0x99DD + seat) ? 0x2D : 0x29;                  // C1/0752-075D
  for (int i = 0; i < 4; i++) BS_W(s, 0x0CC1 + Y + 2 * i, at);        // C1/075F-0768
  for (; r83; r83--, Y += 2) BS_W(s, 0x0CC0 + Y, 0x6F);              // C1/076B-0778
  if (r82) BS_W(s, 0x0CC0 + Y, (uint8_t)(r82 + 0x67));              // C1/077A-0781
}
static void bsAllBars(uint8_t* s) {                                  // C1/06D4-06EF: every present seat's gauge
  if (!s[0x9F20]) return;
  for (int seat = 0; seat < 3; seat++) if (s[0x96F5 + seat]) bsAtbBar(s, seat);
}
// C1/08E8 (A = a seat): its name lit -- 29 over the attributes of five cells on two rows at CC/FA29[seat] (CC/FA23 in layout 1).
static void bsNameLit(uint8_t* s, uint8_t seat) {
  int X = (seat << 1) & 0xFF;                                         // `ASL A / TAX`
  int lay = BS_R16(s, 0x9F20);                                        // `REP #20 / LDA $9F20`
  int Y = bsRom16((lay == 1 ? ROM_BS_CC(0xFA23) : ROM_BS_CC(0xFA29)) + X);
  for (int i = 0; i < 10; i += 2) { BS_W(s, 0x0CC0 + Y + i, 0x29); BS_W(s, 0x0D00 + Y + i, 0x29); }
}
// C1/0872: the command hand -- the chooser's columns 6s, 6s+1 cleared on rows 1..6 (8-bit STZ: the tile bytes), and with
// `$A43F` the hand 60 61 / 62 63 at CC/FADD[the head seat's `$95DC`] + 12 x `$A6DD`, unless a target is being picked.
static void bsCmdHand(uint8_t* s) {
  static const int rowA[6] = { 0x0CC0, 0x0D00, 0x0D40, 0x0D80, 0x0DC0, 0x0E00 };
  int X = bsX12(s[0x95D5]);                                           // C1/0872-087D
  for (int r = 0; r < 6; r++) BS_W(s, rowA[r] + X, 0);                // C1/087E-088D
  for (int r = 0; r < 6; r++) BS_W(s, rowA[r] + 2 + X, 0);            // C1/0890-089F
  if (s[0xA43F]) {                                                    // C1/08A2
    int hd = s[0xA6DD], Y = bsX12((uint8_t)hd);                       // C1/08A7-08B4
    int row = BS_R(s, 0x95DC + BS_R(s, 0xA6D9 + hd));                 // C1/08B6-08BA
    X = (bsRom16(ROM_BS_CC(0xFADD) + ((row << 1) & 0xFF)) + Y) & 0xFFFF;   // C1/08BD-08C7
    if (!s[0x9609]) {                                                 // C1/08CB
      BS_W(s, 0x0CC0 + X, 0x60); BS_W(s, 0x0CC2 + X, 0x61);           // C1/08D0-08E1
      BS_W(s, 0x0D00 + X, 0x62); BS_W(s, 0x0D02 + X, 0x63);
    }
  }
  s[0xA43F] = 0;                                                      // C1/08E4
}
// C1/0785 (A = a seat): its command window, 7 cells x 6 rows of CC/FA41 at text column 6 x seat, attribute 29 -- the Combo
// variant CC/FA6B (Comb in place of Tech) when more than one is queued, the seat has a dual or a triple ($9F25 / $9F28),
// and either the Magus switch is off ($A117 = 0), all three are queued, or the Magus seat $A115 is another seat not queued.
static void bsCmdWindow(uint8_t* s, uint8_t a) {
  int X = bsX12(a), combo = 0;                                        // C1/0785-0790
  if (s[0x95F1] && (BS_R(s, 0x9F25 + a) | BS_R(s, 0x9F28 + a))) {     // C1/0792-07A0
    if (!s[0xA117] || s[0xA6DE] == 3) combo = 1;                      // C1/07A2-07AC
    else if (a != s[0xA115] && (BS_R(s, 0xA6D9 + BS_R16(s, 0xA115)) & 0x80)) combo = 1;   // C1/07AE-07BB
  }
  long tb = combo ? ROM_BS_CC(0xFA6B) : ROM_BS_CC(0xFA41);
  for (int r = 0, k = 0; r < 6; r++)                                  // C1/07BD-07EC / C1/07EE-081B
    for (int c = 0; c < 7; c++, k++) {
      BS_W(s, 0x0CC0 + X + r * 0x40 + 2 * c, bsRom8(tb + k)); BS_W(s, 0x0CC1 + X + r * 0x40 + 2 * c, 0x29);
    }
}
// C1/081E: the enqueued seats' frames (C1/0929 over the base), the head seat's name lit (C1/08E8), `INC $A43F`, and on
// into the hand C1/0872.
static void bsCmdFrames(uint8_t* s) {
  if (!(s[0xA6D9] & 0x80)) battleHudChromeWindow(s, 0x00, 0);        // C1/0820-082A
  if (!(s[0xA6DA] & 0x80)) {                                          // C1/082D-0848
    if (!(s[0xA6D9] & 0x80)) battleHudChromeWindow(s, 0x0E, 1); else battleHudChromeWindow(s, 0x0C, 0);
  }
  if (!(s[0xA6DB] & 0x80)) {                                          // C1/084A-0862
    if (!(s[0xA6DA] & 0x80)) battleHudChromeWindow(s, 0x1A, 1); else battleHudChromeWindow(s, 0x18, 0);
  }
  bsNameLit(s, BS_R(s, 0xA6D9 + s[0xA6DD]));                          // C1/0865-086C
  s[0xA43F]++;                                                        // C1/086F
  bsCmdHand(s);
}
// C1/0560 (reached with `$A6DE != 0`, `$A86B == 0`, `$95DB == 0`): `$95F1 := $A6DE - 1`, the chooser `$95D5 := $A6D9,$A6DD`
// -- the first queued slot when the cursor's is empty (C1/057A-0586, `$A6DD` moved with it) -- each queued seat's window
// (C1/0785), then C1/081E.
static void bsCmdLayer(uint8_t* s) {
  s[0x95F1] = (uint8_t)(s[0xA6DE] - 1);                               // C1/056A-056E
  int X = s[0xA6DD]; uint8_t a = BS_R(s, 0xA6D9 + X);                 // C1/0571-0575
  if (a & 0x80) {
    for (X = 0; X < 0x100 && (BS_R(s, 0xA6D9 + X) & 0x80); X++) {}   // C1/057A-0582
    a = BS_R(s, 0xA6D9 + X); s[0xA6DD] = (uint8_t)X;                  // C1/0584-0589
  }
  s[0x95D5] = a;                                                      // C1/058A
  for (int k = 0; k < 3; k++) if (!(s[0xA6D9 + k] & 0x80)) bsCmdWindow(s, s[0xA6D9 + k]);   // C1/058D-05A1
  bsCmdFrames(s);                                                     // C1/05A3
}
// C1/0299, the rebuild of the command level: rows 1..6 cleared to 2900, the HP / MP headers (layout `$9F20`), every present
// seat's row -- its name in two rows from `$9412` (attribute 2D), HP (C1/011F), ':' (5F; E0 and the max HP in layout 0), MP
// (C1/0174), the gauge's ends 5D / 5E and the gauge (C1/06F0) -- then the enemy names (C1/04DC: `$ACBC` + 24k, 11 codes
// and the row above from +12, rows packed from 2 for every `$98CC` slot in use), then C1/0547-0564 and C1/0560.
static void bsRebuild(uint8_t* s) {
  for (int i = 0; i < 0xC0; i++) { s[0x0CC0 + 2 * i] = 0x00; s[0x0CC1 + 2 * i] = 0x29; }   // C1/0299-02AB
  int lay = s[0x9F20];
  if (lay == 0)      { s[0x0CE8] = 0x64; s[0x0CEA] = 0x66; s[0x0CFC] = 0x66; s[0x0CFA] = 0x65; }   // C1/02AD-02C4
  else if (lay == 1) { s[0x0CDA] = 0x64; s[0x0CDC] = 0x66; s[0x0CE4] = 0x66; s[0x0CE2] = 0x65; }   // C1/02C6-02DB
  else               { s[0x0CE6] = 0x64; s[0x0CE8] = 0x66; s[0x0CF0] = 0x66; s[0x0CEE] = 0x65; }   // C1/02DD-02EC
  int b84 = (lay == 1) ? 0x68 : 0x5A;                                 // C1/02EF-02FF
  for (int seat = 0; seat < 3; seat++, b84 += 0x80) {                 // C1/0305-04D9
    if (!s[0x96F5 + seat]) continue;                                  // C1/0309-030E
    int X = bsRom8(ROM_BS_CC(0xF837) + seat), Y = b84;                // C1/0311-0315
    for (int i = 0; i < 5; i++, X++, Y += 2) { BS_W(s, 0x0CC0 + Y, BS_R(s, 0x9412 + X)); BS_W(s, 0x0CC1 + Y, 0x2D); }
    Y = (b84 - 0x40) & 0xFFFF;                                        // C1/032C-0334
    for (int i = 0; i < 5; i++, X++, Y += 2) { BS_W(s, 0x0CC0 + Y, BS_R(s, 0x9412 + X)); BS_W(s, 0x0CC1 + Y, 0x2D); }
    int blk = bsSeatHp(s, seat);                                      // C1/034E-037B
    Y = (b84 + (lay == 0 ? 0x0E : lay == 1 ? -0x0E : 0x0C)) & 0xFFFF; // C1/037B-0399
    bsDigits3(s); bsBlankZeros(s);                                    // C1/039A-039D
    BS_W(s, 0x0CC0 + Y, BS_R(s, 0x949D)); BS_W(s, 0x0CC2 + Y, BS_R(s, 0x949E)); BS_W(s, 0x0CC4 + Y, BS_R(s, 0x949F));
    { uint8_t at = bsHpAttr(s);                                       // C1/03B2-03C7
      BS_W(s, 0x0CC1 + Y, at); BS_W(s, 0x0CC3 + Y, at); BS_W(s, 0x0CC5 + Y, at); BS_W(s, 0x0CC7 + Y, at); }
    if (lay == 0) {
      BS_W(s, 0x0CC6 + Y, 0xE0);                                      // C1/03CF-03D4
      bsSet9499(s, BS_R16(s, 0x5E32 + blk));                          // C1/03DD-03E4 the max HP
      Y = (b84 + 0x16) & 0xFFFF; bsDigits3(s); bsBlankZeros(s);       // C1/03E7-03F1
      BS_W(s, 0x0CC0 + Y, BS_R(s, 0x949D)); BS_W(s, 0x0CC2 + Y, BS_R(s, 0x949E)); BS_W(s, 0x0CC4 + Y, BS_R(s, 0x949F));
      uint8_t at = bsHpAttr(s);                                       // C1/0406-041A
      BS_W(s, 0x0CC1 + Y, at); BS_W(s, 0x0CC3 + Y, at); BS_W(s, 0x0CC5 + Y, at);
    } else BS_W(s, 0x0CC6 + Y, 0x5F);                                 // C1/03D6-03D9
    bsSet9499(s, BS_R16(s, 0x5E34 + blk));                            // C1/041B-0422 the MP
    Y = (b84 + (lay == 0 ? 0x1E : lay == 1 ? -6 : 0x14)) & 0xFFFF;    // C1/0425-0443
    bsDigits2(s); bsBlankZeros(s);                                    // C1/0444-0451
    { uint8_t at = bsHpAttr(s);
      if (lay) { BS_W(s, 0x0CC0 + Y, BS_R(s, 0x949E)); BS_W(s, 0x0CC2 + Y, BS_R(s, 0x949F));   // C1/0454-0470
                 BS_W(s, 0x0CC1 + Y, at); BS_W(s, 0x0CC3 + Y, at); }
      else     { BS_W(s, 0x0CC2 + Y, BS_R(s, 0x949E)); BS_W(s, 0x0CC4 + Y, BS_R(s, 0x949F));   // C1/0474-048F
                 BS_W(s, 0x0CC3 + Y, at); BS_W(s, 0x0CC5 + Y, at); } }
    if (lay) {                                                        // C1/0492-04C3
      Y = (b84 + (lay == 1 ? 0x0A : 0x18)) & 0xFFFF;
      BS_W(s, 0x0CC0 + Y, 0x5D); BS_W(s, 0x0CCA + Y, 0x5E); BS_W(s, 0x0CC1 + Y, 0x29); BS_W(s, 0x0CCB + Y, 0x29);
      bsAtbBar(s, seat);
    }
  }
  { int b = 0x42;                                                     // C1/04DC-0545: the enemy names
    for (int k = 0; k < 3; k++) {
      if (!s[0x98CC + k]) continue;                                   // C1/04E5-04EA
      int X = (uint8_t)(k * 24), Y = b;                               // C1/04EC-04F7 (8-bit x24)
      for (int i = 0; i < 11; i++, X++, Y += 2) { BS_W(s, 0x0CC0 + Y, BS_R(s, 0xACBC + X)); BS_W(s, 0x0CC1 + Y, 0x29); }
      Y = (b - 0x40) & 0xFFFF; X++;                                   // C1/0510-051C
      for (int i = 0; i < 11; i++, X++, Y += 2) { BS_W(s, 0x0CC0 + Y, BS_R(s, 0xACBC + X)); BS_W(s, 0x0CC1 + Y, 0x29); }
      b += 0x80;                                                      // C1/0533-053A (only for a slot in use)
    } }
  if (!s[0xA6DE]) return;                                             // C1/0547
  if (s[0xA86B]) {                                                    // C1/054C: a stashed target select
    if (s[0xA62D] == s[0xA0D7]) return;                               // C1/0551-0557
    s[0xA6DF] = 0xFE; bsNameLit(s, s[0xA62D]); return;                // C1/0559-0561 (JMP C1/08E8): the target's row lit
  }
  if (s[0x95DB]) return;                                              // C1/0564
  bsCmdLayer(s);                                                      // C1/0560's body
}
// C1/05A7, the one-seat refresh: `$A6E0` rotates 0..2 and that seat (present) gets its HP digits, ':' attribute (and in
// layout 0 the max HP's attributes), MP digits and, in layouts 1/2, every present seat's gauge (C1/06D4). Layout 1 with
// seat 2 queued and `$A09A` = 0 skips to the gauges at once.
static void bsSeatRefresh(uint8_t* s) {
  int lay = s[0x9F20];
  if (!(s[0xA6DB] & 0x80) && !s[0xA09A] && lay == 1) { bsAllBars(s); return; }   // C1/05A7-05B9
  s[0xA6E0]++; if (s[0xA6E0] >= 3) s[0xA6E0] = 0;                     // C1/05BC-05C6
  int seat = s[0xA6E0];
  if (!s[0x96F5 + seat]) return;                                      // C1/05CF-05D4 -> C1/06EF
  int b86 = bsRom16((lay == 0 ? ROM_BS_CC(0xFA2F) : lay == 1 ? ROM_BS_CC(0xFA35) : ROM_BS_CC(0xFA3B)) + seat * 2);   // C1/05D7-05F6
  int Y = b86, blk = bsSeatHp(s, seat);                               // C1/05FB-0628
  bsDigits3(s); bsBlankZeros(s);                                      // C1/0628-062B
  BS_W(s, 0x0CC0 + Y, BS_R(s, 0x949D)); BS_W(s, 0x0CC2 + Y, BS_R(s, 0x949E)); BS_W(s, 0x0CC4 + Y, BS_R(s, 0x949F));
  uint8_t at = bsHpAttr(s);                                           // C1/0640-0655
  BS_W(s, 0x0CC1 + Y, at); BS_W(s, 0x0CC3 + Y, at); BS_W(s, 0x0CC5 + Y, at); BS_W(s, 0x0CC7 + Y, at);
  if (lay == 0) { BS_W(s, 0x0CC9 + Y, at); BS_W(s, 0x0CCB + Y, at); BS_W(s, 0x0CCD + Y, at); }   // C1/0658-0664
  bsSet9499(s, BS_R16(s, 0x5E34 + blk));                              // C1/0667-066E
  Y = (b86 + (lay == 0 ? 0x10 : 0x08)) & 0xFFFF;                      // C1/0671-0685
  bsDigits2(s); bsBlankZeros(s);                                      // C1/0686-0693
  at = bsHpAttr(s);
  if (lay) { BS_W(s, 0x0CC0 + Y, BS_R(s, 0x949E)); BS_W(s, 0x0CC2 + Y, BS_R(s, 0x949F));   // C1/0696-06B4
             BS_W(s, 0x0CC1 + Y, at); BS_W(s, 0x0CC3 + Y, at); }
  else     { BS_W(s, 0x0CC2 + Y, BS_R(s, 0x949E)); BS_W(s, 0x0CC4 + Y, BS_R(s, 0x949F));   // C1/06B6-06D1
             BS_W(s, 0x0CC3 + Y, at); BS_W(s, 0x0CC5 + Y, at); }
  bsAllBars(s);                                                       // C1/06D4
}
// C1/0EBA: the Tech list's hand cells (columns 1-2 of rows 1..6 of $A6E1) := FF.
static void bsTechHandClear(uint8_t* s) {
  static const int a[12] = { 0xA6E3, 0xA6E5, 0xA723, 0xA725, 0xA763, 0xA765, 0xA7A3, 0xA7A5, 0xA7E3, 0xA7E5, 0xA823, 0xA825 };
  for (int i = 0; i < 12; i++) s[a[i]] = 0xFF;
}
// C1/01A9: a name's codes (the 16 bytes at $94A0, 00-terminated) laid on two rows -- $94A0 the characters, $94B0 the row
// above (FF; 71 over a code 40-68, which becomes +40; 72 over 69-72, which becomes +17).
static void bsNameRows(uint8_t* s) {
  memmove(s + 0x94C0, s + 0x94A0, 0x10);                              // C1/01A9-01B4 MVN $7E,$7E
  memset(s + 0x94A0, 0xFF, 0x20);                                     // C1/01B7-01BF (A = FFFF after the MVN)
  for (int x = 0; x < 0x10; x++) {                                    // C1/01C5-01F6
    uint8_t c = s[0x94C0 + x];
    if (!c) break;
    if (c >= 0x73 || c < 0x40) { s[0x94A0 + x] = c; s[0x94B0 + x] = 0xFF; }
    else if (c >= 0x69)        { s[0x94A0 + x] = (uint8_t)(c + 0x17); s[0x94B0 + x] = 0x72; }
    else                       { s[0x94A0 + x] = (uint8_t)(c + 0x40); s[0x94B0 + x] = 0x71; }
  }
}
// C1/0BD3: three blank cells (FF / 2D) at columns 3..5 of both rows of entry `b82` in $99E3; C1/0C00: four at 17..20.
static void bsEntryCells(uint8_t* s, int b82, int o1, int o2, int n) {
  for (int i = 0; i < n; i++) { BS_W(s, o1 + b82 + 2 * i, 0xFF); BS_W(s, o1 + 1 + b82 + 2 * i, 0x2D); }
  for (int i = 0; i < n; i++) { BS_W(s, o2 + b82 + 2 * i, 0xFF); BS_W(s, o2 + 1 + b82 + 2 * i, 0x2D); }
}
// C1/0B0B: one list entry into $99E3 + `b82` (two rows): an empty entry (FF / FE) or a header (FC "[Double Technique]",
// FD "[Triple Technique]", 18 codes from CC/FB4B) on the lower row from column 3 (C1/0BB6); a tech's name (CC:15C4 + 11 x
// id, C1/01A9) at columns 6..16 of both rows, an FB nothing, between blanks (C1/0BD3, C1/0C00). An upper row a header does
// not write keeps what was there.
static void bsTechEntry(uint8_t* s, int e, int b82) {
  memset(s + 0x94A0, 0xFF, 0x20);                                     // C1/0B0B-0B18
  uint8_t v = s[0x94D0 + e];
  if (v == 0xFF || v == 0xFE || v == 0xFD || v == 0xFC) {
    if (v == 0xFD || v == 0xFC)                                       // C1/0B3A-0B50
      for (int i = 0; i < 0x12; i++) s[0x94A0 + i] = (uint8_t)bsRom8(ROM_BS_CC(0xFB4B) + (v == 0xFD ? 0x12 : 0) + i);
    bsEntryCells(s, b82, 0x9A29, 0x99E9, 3);                          // C1/0BB6 -> C1/0BD3
    for (int i = 0; i < 0x12; i++) { BS_W(s, 0x9A29 + b82 + 2 * i, s[0x94A0 + i]); BS_W(s, 0x9A2A + b82 + 2 * i, 0x2D); }   // C1/0BBB-0BD0
    return;
  }
  if (v != 0xFB) {                                                    // C1/0B57-0B7C
    for (int i = 0; i < 11; i++) s[0x94A0 + i] = (uint8_t)bsRom8(ROM_BS_CC(0x15C4) + v * 11 + i);   // MVN $7E,$CC
    s[0x94AB] = 0;
    bsNameRows(s);
  }
  bsEntryCells(s, b82, 0x9A29, 0x99E9, 3);                            // C1/0B81 -> C1/0BD3
  for (int i = 0; i < 11; i++) { BS_W(s, 0x9A2F + b82 + 2 * i, s[0x94A0 + i]); BS_W(s, 0x9A30 + b82 + 2 * i, 0x2D); }   // C1/0B84-0B99
  for (int i = 0; i < 11; i++) { BS_W(s, 0x99EF + b82 + 2 * i, s[0x94B0 + i]); BS_W(s, 0x99F0 + b82 + 2 * i, 0x2D); }   // C1/0B9B-0BB0
  bsEntryCells(s, b82, 0x9A45, 0x9A05, 4);                            // C1/0BB2 -> C1/0C00
}
// C1/0A88: the chooser's four list entries from its window top (CC/F38C[seat] + `$95EB,seat`, 8-bit) into $99E3, two rows
// ($80 bytes) each.
static void bsTechBuild(uint8_t* s) {
  int seat = s[0x95D5];
  int e = (uint8_t)(s[0x95EB + seat] + bsRom8(ROM_BS_CC(0xF38C) + seat));   // C1/0A88-0AA4
  for (int n = 0, b82 = 0; n < 4; n++, b82 += 0x80, e = (e + 1) & 0xFF) bsTechEntry(s, e, b82);   // C1/0AAD-0AD0
}
// C1/0C83-0EB7, the Tech list's image: $99E3 rebuilt (C1/0A88) and copied into $A6E1, the MP window's column CC/FA95,
// the resolver C1/0D4D ($9EE3..), the hand (C1/0EBA, CC/FAE3), the description, the post, and once per open (`$A86A`)
// the frames $D1:5A50. battle_hud_upload_pipeline.md.
static void bsTechHead(CtBattleHost* h) {
  uint8_t* s = h->mem; int seat = s[0x95D5];
  bsTechBuild(s);                                                     // C1/0C83
  for (int i = 0; i < 0x180; i += 2) s[0xA6E1 + i] = s[0x99E3 + i];   // C1/0C86-0C96
  for (int r = 0, k = 0; r < 6; r++)                                  // C1/0C98-0CC1
    for (int i = 0; i < 9; i++, k++) s[0xA70B + r * 0x40 + 2 * i] = (uint8_t)bsRom8(ROM_BS_CC(0xFA95) + k);
  for (int k = 0; k < 3; k++) {                                       // C1/0CC3-0D4C
    int b = 0xA751 + k * 0x80;
    if (s[0x96F5 + k]) {
      bsSet9499(s, BS_R16(s, 0x5E34 + k * 0x80)); bsDigits2(s); bsBlankZeros(s);
      s[b] = s[0x949E]; s[b + 2] = s[0x949F]; s[b + 0x0A] = 0xFF; s[b + 0x0C] = 0xFF;
    } else s[b + 6] = 0xFF;
  }
  { int X = (uint8_t)((uint8_t)(s[0x95EB + seat] + s[0x95DF + seat]) + bsRom8(ROM_BS_CC(0xF38C) + seat));   // C1/0D4D-0D61
    uint8_t slot = s[0x9551 + X];
    if (slot == 0xFF) {                                               // C1/0D65-0D84
      s[0xA7DB] = s[0xA7DD] = 0xFF;
      for (int i = 0; i < 7; i++) s[0x9EE3 + i] = 0xFF;
    } else {
      int rec = (bsRom16(ROM_BS_CC(0xF395) + ((seat << 1) & 0xFF)) + bsRom8(ROM_BS_CC(0xF3A1) + slot)) & 0xFFFF;   // C1/0D87-0DAE
      for (int i = 0; i < 7; i++) s[0x9EE3 + i] = BS_R(s, 0x1A80 + rec + i);   // C1/0DB0-0DD9
      static const int cost[3] = { 0x9EE6, 0x9EE8, 0x9EE9 }, cell[3] = { 0xA75B, 0xA7DB, 0xA85B };
      for (int k = 0; k < 3; k++) {                                   // C1/0DDC-0E57
        if (s[cost[k]] & 0x80) continue;
        bsSet9499(s, s[cost[k]]); bsDigits2(s);
        if (s[0x949E] == 0x73) { s[cell[k] + 2] = 0xFF; s[cell[k]] = s[0x949F]; }
        else                   { s[cell[k]] = s[0x949E]; s[cell[k] + 2] = s[0x949F]; }
      }
    } }
  int cur = s[0x95DF + seat];                                         // C1/0E5A-0E61
  bsTechHandClear(s);                                                 // C1/0E63
  if (!s[0x9609]) {                                                   // C1/0E66-0E8A
    int Y = bsRom16(ROM_BS_CC(0xFAE3) + ((cur << 1) & 0xFF));
    BS_W(s, 0xA6E1 + Y, 0x60); BS_W(s, 0xA6E3 + Y, 0x61); BS_W(s, 0xA721 + Y, 0x62); BS_W(s, 0xA723 + Y, 0x63);
  }
  if (s[0xA0DB] & 0x80) battleSysMsgPost(h, s[0x9EE3]);              // C1/0E8D-0E95: the description (top box)
  bsPost(s, 0xA6E1);                                                  // C1/0E99 JSL CF/FD36
  if (s[0xA86A]) {                                                    // C1/0E9D-0EB4
    for (int i = 0; i < 0x180; i++) s[0x0B40 + i] = (uint8_t)bsRom8(ROM_BS_D1(0x5A50) + i);
    s[0x99E2]++; s[0xA86A] = 0;
  }
}
// C1/09B0: item row k -- record X = ($95E6 + k) x 5 -- drawn only with a count and an id: the name (CC:0B5E + 11 x id + 1:
// the `SEC / SBC $84` before the `ADC #0B5E` leaves the carry set, so the record's icon byte is skipped), C1/01A9, its ten
// codes at columns 3..12 and ':' at 14, the row above, the count (C1/0174) at 15-16 and A8 CD BE C6 ("Item") at 22-25 --
// attribute 2D when the record's +2 bit 7 is set and the chooser's bit (CC/F9FB[seat]) is clear in +4, else 29.
static void bsItemRow(uint8_t* s, int rec, int b82) {
  if (!BS_R(s, 0x1583 + rec) || !BS_R(s, 0x1580 + rec)) return;      // C1/09B2-09BC
  int id = BS_R(s, 0x1580 + rec);
  for (int i = 0; i < 11; i++) s[0x94A0 + i] = (uint8_t)bsRom8(ROM_BS_CC(0x0B5E) + id * 11 + 1 + i);   // C1/09BF-09D9
  s[0x94AB] = 0;
  bsNameRows(s);                                                      // C1/09E2
  uint8_t at = 0x29;                                                  // C1/09E5-09FD
  if ((BS_R(s, 0x1582 + rec) & 0x80) && !(BS_R(s, 0x1584 + rec) & bsRom8(ROM_BS_CC(0xF9FB) + s[0x95D5]))) at = 0x2D;
  int X = b82;
  for (int y = 0; y < 10; y++, X += 2) { BS_W(s, 0x0EC6 + X, s[0x94A0 + y]); BS_W(s, 0x0EC7 + X, at); }   // C1/09FF-0A14
  BS_W(s, 0x0EC8 + X, 0x5F); BS_W(s, 0x0EC9 + X, at);                 // C1/0A16-0A1D
  X = b82;
  for (int y = 0; y < 11; y++, X += 2) { BS_W(s, 0x0E86 + X, s[0x94B0 + y]); BS_W(s, 0x0E87 + X, at); }   // C1/0A20-0A35
  bsSet9499(s, BS_R(s, 0x1583 + rec)); bsDigits2(s); bsBlankZeros(s); // C1/0A37-0A44
  X = b82;
  BS_W(s, 0x0EDE + X, s[0x949E]); BS_W(s, 0x0EDF + X, at); BS_W(s, 0x0EE0 + X, s[0x949F]); BS_W(s, 0x0EE1 + X, at);
  BS_W(s, 0x0EEC + X, 0xA8); BS_W(s, 0x0EED + X, at); BS_W(s, 0x0EEE + X, 0xCD); BS_W(s, 0x0EEF + X, at);   // C1/0A5F-0A84
  BS_W(s, 0x0EF0 + X, 0xBE); BS_W(s, 0x0EF1 + X, at); BS_W(s, 0x0EF2 + X, 0xC6); BS_W(s, 0x0EF3 + X, at);
}
// C1/095D (A = $80 = the window's top record): the item list's image $0E80 cleared to 0000, then three rows (C1/09B0).
static void bsItemList(uint8_t* s, uint8_t top) {
  memset(s + 0x0E80, 0, 0x180);                                       // C1/0963-0971
  for (int k = 0, rec = top * 5; k < 3; k++, rec += 5) bsItemRow(s, rec, k * 0x80);   // C1/0973-09AD
}
// C1/18B0-1976, the item list's tail: the arrows when the top changed against `$9920` (up `$0EFC` unless the top is 0, down
// `$0FFC` -- the same glyph 7F, attribute A9 = V-flipped -- unless it is FA), the hand when the row or the top changed (the
// old row's cells FF, the new CC/FAE9[`$95E5`] 60-63 / 29; `$9920` follows only when the row did not change), and the post
// when either did.
static void bsItemTail(uint8_t* s) {
  int ch = 0;
  if (s[0x95E6] != s[0x9920]) {                                       // C1/18B2-18B8
    if (s[0x95E6] == 0)         { s[0x0EFC] = 0xFF; s[0x0FFC] = 0x7F; s[0x0EFD] = 0xA9; s[0x0FFD] = 0xA9; }   // C1/18C2-18D1
    else if (s[0x95E6] == 0xFA) { s[0x0EFC] = 0x7F; s[0x0FFC] = 0xFF; s[0x0EFD] = 0x29; s[0x0FFD] = 0x29; }   // C1/18F1-1900
    else                        { s[0x0EFC] = 0x7F; s[0x0FFC] = 0x7F; s[0x0EFD] = 0x29; s[0x0FFD] = 0xA9; }   // C1/18DD-18EC
    ch++;                                                             // C1/1903
  }
  if (s[0x95E5] != s[0x991F] || s[0x95E6] != s[0x9920]) {             // C1/1905-1913
    if (s[0x95E5] == s[0x991F]) s[0x9920] = s[0x95E6];                // C1/1915
    int old = (s[0x991F] & 0x80) ? 0 : s[0x991F];                     // C1/1918-191D
    int X = bsRom16(ROM_BS_CC(0xFAE9) + ((old << 1) & 0xFF));
    BS_W(s, 0x0E80 + X, 0xFF); BS_W(s, 0x0E82 + X, 0xFF); BS_W(s, 0x0EC0 + X, 0xFF); BS_W(s, 0x0EC2 + X, 0xFF);   // C1/192A-1935
    s[0x991F] = s[0x95E5];                                            // C1/1938-193B
    X = bsRom16(ROM_BS_CC(0xFAE9) + ((s[0x95E5] << 1) & 0xFF));       // C1/193E-1946
    BS_W(s, 0x0E80 + X, 0x60); BS_W(s, 0x0E82 + X, 0x61); BS_W(s, 0x0EC0 + X, 0x62); BS_W(s, 0x0EC2 + X, 0x63);   // C1/194A-195B
    BS_W(s, 0x0E81 + X, 0x29); BS_W(s, 0x0E83 + X, 0x29); BS_W(s, 0x0EC1 + X, 0x29); BS_W(s, 0x0EC3 + X, 0x29);   // C1/195E-1969
    ch++;                                                             // C1/196C
  }
  if (ch) bsPost(s, 0x0E80);                                          // C1/196E-1972 JSL CF/FD6A
}
// C1/17A1 (Up on row 0) / C1/17BF (Down on row 2) / C1/17D1 (L) / C1/17B3 (R): the list redrawn at `$80` (C1/095D), then
// `$991F = $9920 = FF` so the tail redraws the arrows and the hand. (C1/17A1's first `BEQ` goes to the redraw: at the top
// the list is redrawn without a move; its second `BEQ` is never taken.)
static void bsItemScrollRedraw(uint8_t* s, uint8_t top) { bsItemList(s, top); s[0x991F] = 0xFF; s[0x9920] = 0xFF; }

// The pass head, C1/0C2D, before the key: `$95DB` = 0 the command row (C1/0C49-0C80), 1 the Tech list (C1/0C40 -> C1/0EE1,
// then C1/0C83-0EB7), 2 nothing (C1/0C46 JMP C1/103D).
static void battleMenuPassHead(CtBattleHost* h) {
  uint8_t* s = h->mem;
  // (C1/0C2D-0C30 `LDA $95D5 / JSL CF/FD9E` stores CC/F8ED[$95D5 x 2] in the direct page's $A2 with a 16-bit A whose high
  //  byte is the caller's; C1/0299 and C1/05A7 load $A2 again before they read it.)
  if (s[0x95DB] == 1) {
    // C1/0C40: the grey pass C1/0EE1 (with the rows' attributes), then C1/0C83: the list's image, the resolver C1/0D4D, the
    // hand and C1/0E8D `LDA $A0DB / BPL / LDA $9EE3 / JSL CD/0027` -- the tech's description into the top box, deduped by
    // $CD06 (an empty row posts FF, which only resets the latch) -- on every pass the list is up, so a cursor move shows
    // one pass after the key that made it (battle_top_message_box.md sec. 2.1).
    battleTechGreyPass(h, s[0x95D5], NULL, 1);
    bsTechHead(h);
    return;
  }
  if (s[0x95DB]) return;                                              // C1/0C46 / C1/0C4C: the item list
  // C1/0C4E-0C5F: a head cursor that moved since the last rebuild (`$A6DD != $A6DF`) takes `$A6DF := $A6DD`, the frames'
  // base C1/1C3A and the rebuild C1/0299 (C1/0560 sets the chooser, so `$95D5` follows an L/R one pass late). Otherwise
  // C1/05A7 refreshes one seat and C1/0872 redraws the hand (`$A43F`). battle_hud_upload_pipeline.md, "Source notes".
  if (s[0xA6DD] != s[0xA6DF]) {
    s[0xA6DF] = s[0xA6DD];                                            // C1/0C56
    battleHudChromeBase(s);                                           // C1/0C59 JSR C1/1C3A
    bsRebuild(s);                                                     // C1/0C5C JSR C1/0299
  } else {
    bsSeatRefresh(s);                                                 // C1/0C61
    if (s[0xA43F] && !(s[0xA6DD] & 0x80)) bsCmdHand(s);               // C1/0C64-0C6E
  }
  if (s[0x95D5] & 0x80) battleHudChromeBase(s);                       // C1/0C71-0C76
  bsPost(s, 0x0CC0);                                                  // C1/0C79 JSL CF/FD02
  s[0x99E2]++;                                                        // C1/0C7D
}
// For a render host that patches a captured WRAM's queue (CT_BATTLE_RENDER_SETACT): what the ROM does in answer on its next
// pass with the command row up -- C1/0C4E's rebuild (`$A6DF := $A6DD`, C1/1C3A, C1/0299: the windows, the frames, the
// chooser, the hand) and the post C1/0C79 / C1/0C7D -- so the images the strip is drawn from are the ROM's for that queue.
void CtBattleHudChromeRebuild(uint8_t* mem) {
  if (!mem || mem[0x95DB]) return;
  mem[0xA6DF] = mem[0xA6DD];
  battleHudChromeBase(mem); bsRebuild(mem);
  if (mem[0x95D5] & 0x80) battleHudChromeBase(mem);
  bsPost(mem, 0x0CC0); mem[0x99E2]++;
}
// C1/1979 -> C1/19C0-19D4 / C1/1A82-1A9F / C1/1ABA-1ADA: hand sprite `sp` on combatant `cmb` --
//     OAM.x = $1D0C,A + $9708,A - 10     OAM.y = $1D23,A + $9713,A     ($0900 &= CC:FB8D[sp] = FE FB EF BF: shown)
static void battleTargetHandSprite(CtBattleHost* h, int sp, int cmb) {
  int ofx, ofy;
  if (!CtBattleCursorOfs(h, cmb, &ofx, &ofy)) return;           // no ROM record: not placed (the absent-render boundary)
  int fx = h->mvInited ? BT_LIVEX(h, cmb) : h->mem[0x1D0C + cmb];
  int fy = h->mvInited ? BT_LIVEY(h, cmb) : h->mem[0x1D23 + cmb];
  h->handOam[sp].x = (uint8_t)((fx + ofx - 0x10) & 0xFF);
  h->handOam[sp].y = (uint8_t)((fy + ofy) & 0xFF);
  h->handOam[sp].cmb = (uint8_t)cmb;
  h->handVis |= (uint8_t)(1u << sp);
}
// C1/1979 past its `$9613` gate: the target hand in OAM entries 0-3. `$0900 |= 55` parks all four (C1/198A); a second
// lit actor (C1/19AC `LDA $A62E / BMI`) takes the multi arm C1/1A7B, a page of $A62D from `$960B` (only C1/1AF8 stores
// it); else the single arm C1/19B4. battle_multitarget_cursor.md secs. 2-3, 10-11; tools/target_hand_page_cmp.py.
static void battleTargetHandBuild(CtBattleHost* h) {
  uint8_t* s = h->mem;
  int set[11], n = CtBattleTargetHandSet(h, s, set, 11);
  h->handVis = 0;                                                // C1/198A-198F: all four parked
  for (int k = 0; k < 4; k++) h->handOam[k].attr = 0x32;         // C1/1992-199D LDA #32 / STA $0703,$0707,$070B,$070F
  h->handPage = 0xFF;
  if (n >= 2) {                                                  // C1/1A7B
    battleTargetHandSprite(h, 0, set[0]);
    uint8_t p = s[0x960B], sp = 1;                               // C1/1AA2-1AAB
    h->handPage = p;
    for (;;) {
      if (p < n) battleTargetHandSprite(h, sp, set[p]);          // C1/1AAD-1ADA (an FF entry: no sprite, the slot used)
      p++;
      if (p == 3 || p == 6) break;
      if (++sp == 4) break;
    }
    s[0x960B] = (p == 6) ? 0 : p;                                // C1/1AF1-1AF8
  } else if (n == 1) {
    battleTargetHandSprite(h, 0, set[0]);                        // C1/19B4-19D4 ... C1/1A4B `AND #FE`
    // C1/1A53-1A76, the single arm's tail: a hand just placed or moved (`$A4EE`) in a one-hand list (`$960A`) moves the
    // battle windows out of its way -- `$EC` 0 and `$0701` < 2D: INC $EC; `$EC` set and `$0701` >= 9C: STZ $EC. The
    // NMI's CD/093A takes the new `$EC`. battle_hud_strip_position.md.
    if (s[0xA4EE]) {                                             // C1/1A53 LDA $A4EE / BEQ
      s[0xA4EE] = 0;                                             // C1/1A58
      if (s[0x960A] && (h->handVis & 1)) {                       // C1/1A5B LDA $960A / BEQ
        int y = h->handOam[0].y;                                 // $0701
        if (!s[0x00EC]) { if (y < 0x2D) s[0x00EC]++; }           // C1/1A60-1A6B
        else if (y >= 0x9C) s[0x00EC] = 0;                       // C1/1A6F-1A76
      }
    }
  }
}
// C1/17DD, after the key (`b1115` = C1/1153's own bracket write C1/1115, NULL when C1/1153 took another arm): `$95D5`
// bit 7 -> C1/1AFE (parked); `$9609` -> C1/1979 (the hand); `$95DB` = 1 -> C1/17FE; 2 -> C1/18B0 and 0 -> C1/1B14 write
// no entry. battle_multitarget_cursor.md; tools/target_hand_page_cmp.py.
static void battleMenuPassTail(CtBattleHost* h, const CtBattleOamEntry* b1115) {
  uint8_t* s = h->mem;
  CtBattleOamEntry e[4];
  int wasOn = h->brkOn, wasX = h->brkOam[0].x, wasY = h->brkOam[0].y;
  if (b1115) {                                                   // C1/1167 JSR C1/1115
    h->brkOn = 1; h->handVis = 0;
    for (int k = 0; k < 4; k++) { h->brkOam[k].x = b1115[k].x; h->brkOam[k].y = b1115[k].y; h->brkOam[k].name = b1115[k].name; h->brkOam[k].attr = b1115[k].attr; }
  }
  // C1/17DD -> C1/1979 -> C1/19D7-1A47 (after the input): the attack's picker ($9609 set, $95DB == 0 -- the tech picker
  // keeps 1) on one enemy posts its name into the top box: `$0200 := the enemy id`; with a SightScope/Relic seat ($9F34)
  // and the enemy's $9F2C bit, `$0201-04 := its HP cur / max` and message 0B (name + HP), else 0C (name); the key is FF
  // for the ids E1:DE80 marks (no box), else the combatant (battle_top_message_box.md sec. 2.3).
  if (s[0x9609] && !(s[0x9613] & 0x80) && s[0x95DB] == 0 && s[0x960D] == 7) {
    int t = battleSelectedEnemy(s);
    if (t >= 3 && t < 11) {
      long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
      int tb = battleBlock(t), id = s[tb + 0];
      s[0x0200] = (uint8_t)id;
      uint8_t key = (rom && rl > 0x21DE80L + id && CtRomByte(rom, 0x400000L, (long)(0x21DE80L + id))) ? 0xFF : (uint8_t)t;
      if (s[0x9F34] && s[0x9F29 + t]) {
        for (int i = 0; i < 4; i++) s[0x0201 + i] = s[tb + 3 + i];   // C1/1A1C: $5E30-33,X
        battleTargetMsgPost(h, key, 0x0B);
      } else battleTargetMsgPost(h, key, 0x0C);
    }
  }
  // The tail's part of the strip's images (C1/17DD): a target being picked over the Tech list clears the list's hand
  // (C1/1979 -> C1/1987 `JSR C1/0EBA`, unless the list emptied, `$9613` bit 7) -- not posted: the head's post of the same
  // pass carries it, the DMA reads the buffer at the NMI; the item list's arrows and hand (C1/18B0-1976), posted.
  if (!(s[0x95D5] & 0x80)) {                                     // C1/17DD-17E2
    if (s[0x9609]) {
      if (!(s[0x9613] & 0x80) && s[0x95DB] == 1) bsTechHandClear(s);
      if (!(s[0x9613] & 0x80)) { h->brkOn = 0; battleTargetHandBuild(h); }   // C1/1979 (else C1/1AFB: untouched)
    }
    else if (s[0x95DB] == 1) {                                   // C1/17FE: C1/1115 again (C1/18AA) or the partners' hands
      h->handVis = 0;
      h->brkOn = (uint8_t)CtBattleBracketBuild(h, s, e);
      if (h->brkOn) for (int k = 0; k < 4; k++) { h->brkOam[k].x = e[k].x; h->brkOam[k].y = e[k].y; h->brkOam[k].name = e[k].name; h->brkOam[k].attr = e[k].attr; }
      // C1/17FE-180D `LDA $9EE3 / CMP #39 / BCS` and `LDA $9EE7 / CMP #FF / BEQ`: a combo tech with its partners present
      // -> C1/180F, the partners' hands: entries 0-2 (name 00, attribute 32) on `$95D5`, `$9EE7 & 0F` and `$9EE7 >> 4`
      // (unless F), each at `$1D0C,X + $9708,X - 10` / `$1D23,X + $9713,X`. battle_multitarget_cursor.md.
      else if (s[0x9EE3] >= 0x39 && s[0x9EE7] != 0xFF) {
        h->handPage = 0xFF;
        // C1/1825-182D `LDA #32 / STA $0703 / $0707 / $070B`: the three take palette 1 on every rebuild, so with `$9F46` = 0A
        // (CF/E6AA's palette 5 on the other three frames) the hands blink. MEASURED on the rule's cartridge, playthrough
        // leg 119 (Ice Sword, Crono's combo with Marle): `$0703` 32 on f23024, 3A on f23025; the port kept 3A (140 px).
        for (int k = 0; k < 3; k++) h->handOam[k].attr = 0x32;
        battleTargetHandSprite(h, 0, s[0x95D5]);                   // C1/1839-1851
        battleTargetHandSprite(h, 1, s[0x9EE7] & 0x0F);            // C1/1854-186E
        if ((s[0x9EE7] & 0xF0) != 0xF0) battleTargetHandSprite(h, 2, s[0x9EE7] >> 4);   // C1/187B-18A4
      }
    }
    else if (s[0x95DB] == 2) bsItemTail(s);
  } else { h->brkOn = 0; h->handVis = 0; }                       // C1/1AFE: `$0900 |= 55`, Y = F0
  // CT_BATTLE_TRACE: `bracket f<N> seat<S> oam=XX YY NN AA ...` (or `bracket f<N> off`) whenever a rebuild changes it --
  // the cartridge's `--monitor 7E0700:16 --diff --writer` (C1:1144 writes, C1:1B14 hides).
  if (getenv("CT_BATTLE_TRACE") && (h->brkOn != wasOn || (h->brkOn && (h->brkOam[0].x != wasX || h->brkOam[0].y != wasY)))) {
    if (!h->brkOn) fprintf(stderr, "bracket f%d off\n", h->frames);
    else fprintf(stderr, "bracket f%d seat%d oam=%02X %02X %02X %02X  %02X %02X %02X %02X  %02X %02X %02X %02X  %02X %02X %02X %02X\n",
                 h->frames, s[0x95D5], h->brkOam[0].x, h->brkOam[0].y, h->brkOam[0].name, h->brkOam[0].attr,
                 h->brkOam[1].x, h->brkOam[1].y, h->brkOam[1].name, h->brkOam[1].attr, h->brkOam[2].x, h->brkOam[2].y,
                 h->brkOam[2].name, h->brkOam[2].attr, h->brkOam[3].x, h->brkOam[3].y, h->brkOam[3].name, h->brkOam[3].attr);
  }
}
// CD/0027 -> CD/0310, the system message post (table CC:3A09): refused while `$CD1D`, deduped on `$CD06` (FF resets it),
// then CD/025E (`STA $020C`, the tile buffer $B400-$B7FF cleared, `JSL C2/0003`) and `LDA #10 / STA $CCEC / INC $CA24 /
// LDA #01 / STA $CD05`. C2/0003 / C2/0009 are vwf.c; g_btMsg7F keeps $7F:0200. battle_message_window.md.
static uint8_t g_btMsg7F[0x201];
static void battleMsgVwfBegin(CtBattleHost* h) {                // `JSL C2/0003`
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (rom) CtVwfBeginBanks(h->mem, g_btMsg7F, (long)sizeof g_btMsg7F, rom, rl);
}
static void battleMsgVwfRun(CtBattleHost* h, uint8_t quota) {   // `STA $0213 / JSL C2/0009`
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  h->mem[0x0213] = quota;
  if (rom) CtVwfRunBanks(h->mem, g_btMsg7F, (long)sizeof g_btMsg7F, rom, rl);
}
static void battleMsgPostTail(CtBattleHost* h, uint8_t id) {
  uint8_t* s = h->mem;
  s[0x020C] = id; s[0xCCED] = 0; s[0x02A1] = 0;
  s[0x0210] = 0x00; s[0x0211] = 0xB4; s[0x0212] = 0x7E;
  s[0x0214] = 0;
  memset(s + 0xB400, 0, 0x400);                                // CD/0239
  battleMsgVwfBegin(h);                                        // CD/0278 JSL C2/0003
  h->sysMsgOpenT = 0;                                          // (the typewriter's count: nothing typed yet)
}
// The message window's tilemap rows, CC/E4FC-E563 (the boot): a WRAM image of twelve rows at $7E:7FFD, rows 24.. of the
// tilemap at VRAM $7800. The frame's rows (D1:5D50) are written by the field window's rule (C0/29F7). The image is the
// boot's alone, so the picture reads CtBattleMsgWindowRows. battle_message_window.md.
static void battleMsgWindowImageAt(uint8_t* b) {                 // b = the image's first byte ($7E:7FFD)
  for (int x = 0; x < 0x100; x += 2) { b[x] = 0xFF; b[x + 1] = 0x29; }
  for (int k = 0; k < 16; k++) {
    b[0x40 + 2 * k] = (uint8_t)(0x00 + k); b[0x60 + 2 * k] = (uint8_t)(0x30 + k);
    b[0x80 + 2 * k] = (uint8_t)(0x10 + k); b[0xA0 + 2 * k] = (uint8_t)(0x40 + k);
  }
  uint8_t* f = b + 0x100;
  #define MW(row, col, w) do { f[(row) * 0x40 + (col) * 2] = (uint8_t)(w); f[(row) * 0x40 + (col) * 2 + 1] = (uint8_t)((w) >> 8); } while (0)
  MW(0, 0, 0x00F0); MW(1, 0, 0x00F4); MW(2, 0, 0x00F8);
  for (int k = 0; k < 15; k++) { MW(0, 1 + 2 * k, 0x00F1); MW(0, 2 + 2 * k, 0x00F2); MW(2, 1 + 2 * k, 0x00F9); MW(2, 2 + 2 * k, 0x00FA); }
  for (int k = 0; k < 7; k++) { MW(1, 1 + 4 * k, 0x00FC); MW(1, 2 + 4 * k, 0x00FD); MW(1, 3 + 4 * k, 0x03FC); MW(1, 4 + 4 * k, 0x03FD); }
  MW(1, 29, 0x00FC); MW(1, 30, 0x00FD);
  MW(0, 31, 0x00F3); MW(1, 31, 0x00F5); MW(2, 31, 0x00FB);
  #undef MW
  for (int x = 0xC0; x < 0x200; x += 2) { f[x] = 0xFF; f[x + 1] = 0x29; }
}
static void battleMsgWindowImage(uint8_t* s) { battleMsgWindowImageAt(s + 0x7FFD); }
const uint8_t* CtBattleMsgWindowRows(void) {
  static uint8_t rows[0x300]; static int made = 0;
  if (!made) { battleMsgWindowImageAt(rows); made = 1; }
  return rows;
}
static void battleSysMsgPost(CtBattleHost* h, uint8_t id) {
  uint8_t* s = h->mem;
  if (s[0xCD1D] | s[0xCD1E]) return;                           // D0310 (16-bit X: an enemy name box is up -> refused)
  if (id == s[0xCD06]) return;                                 // D0316
  s[0xCD06] = id;                                              // D031B
  if (id == 0xFF) return;                                      // D031E
  s[0x020D] = 0x09; s[0x020E] = 0x3A; s[0x020F] = 0xCC;        // D0322-D032B
  battleMsgPostTail(h, id);                                    // CD/025E
  s[0xCCEC] = 0x10; s[0xCA24]++; s[0xCD05] = 1;                // D0332-D033C
}
// CD/02D8 (CD/002D, message 0B = the target's name and HP) / CD/02CB (CD/0030, message 0C = the name): the value passed
// is only a dedup key into the shared latch $CD06 -- the message is fixed -- over table CE:EF11 (battle_top_message_box.md
// sec. 1): `LDX $CD1D / BEQ / RTL`, `CMP $CD06 / BEQ / STA $CD06 / CMP #FF / BEQ`, `$020D-F := 11 EF CE`, CD/025E with
// `$020C := msg`, `$CCEC := 10 / INC $CA24 / $CD05 := 1`.
static void battleTargetMsgPost(CtBattleHost* h, uint8_t key, uint8_t msg) {
  uint8_t* s = h->mem;
  if (s[0xCD1D] | s[0xCD1E]) return;                           // D02D8 / D02CB
  if (key == s[0xCD06]) return;                                // D02E4
  s[0xCD06] = key;
  if (key == 0xFF) return;                                     // D02EC
  s[0x020D] = 0x11; s[0x020E] = 0xEF; s[0x020F] = 0xCE;        // D02F0-D02F9
  battleMsgPostTail(h, msg);                                   // D02FB-D02FF (A = $53 = 0B / 0C)
  s[0xCCEC] = 0x10; s[0xCA24]++; s[0xCD05] = 1;                // D0302-D030C
}
// How many characters C2/0009 types for the posted string -- one per CD/04DF step: a character, a dictionary substring
// (21-9F, DE:FA00) expanded, code 12 01 the 11 bytes of the enemy name the cursor [$0200] names (C2/5AD0, EF padding
// included), code 0E the digits of the 16-bit number at the cursor ($0201, then $0203; C2/5985), 00 the end
// (battle_top_message_box.md sec. 3).
int CtBattleMsgLen(const uint8_t* s) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom || !s || s[0x020F] < 0xC0) return 0;
  long bank = (long)(s[0x020F] - 0xC0) << 16;
  long tp = bank + (s[0x020D] | (s[0x020E] << 8)) + 2L * s[0x020C];
  if (tp + 1 >= rl) return 0;
  long a = bank + (CtRomByte(rom, 0x400000L, (long)(tp)) | (CtRomByte(rom, 0x400000L, (long)(tp + 1)) << 8));
  int n = 0, cur = 0x0201;
  for (int guard = 0; guard < 256 && a < rl; guard++) {
    uint8_t v = CtRomByte(rom, 0x400000L, (long)(a++));
    if (v == 0x00) break;
    if (v == 0x12) { if (a < rl && CtRomByte(rom, 0x400000L, (long)(a++)) == 0x01) n += 11; continue; }
    if (v == 0x0E) { char b[8]; n += snprintf(b, sizeof b, "%d", s[cur] | (s[cur + 1] << 8)); cur += 2; continue; }
    if (v >= 0x21 && v <= 0x9F) {
      long dp = 0x1EFA00L + (long)(v - 0x21) * 2;
      if (dp + 1 >= rl) continue;
      long ds = 0x1EFA00L + ((CtRomByte(rom, 0x400000L, (long)(dp)) | (CtRomByte(rom, 0x400000L, (long)(dp + 1)) << 8)) - 0xFA00);
      if (ds >= 0 && ds < rl) n += CtRomByte(rom, 0x400000L, (long)(ds));
      continue;
    }
    n++;
  }
  return n;
}
// The two frame services that carry a posted box: D1/E7EC-E80C (the dwell `$CCEB`, the close) and CD/04DF-04FC (the box
// tick: `JSL C2/0009`, `$CD05`, the dwell armed by CD/01A5). CD/04DF's callers are CD/3E89 and CD/04DB; a C1/007E that
// hands back to neither types nothing. Returns which (0: the step runs). battle_message_window.md sec. 6.
static int battleTypewriterHeld(const CtBattleHost* h, int opened) {
  // (`opened`: C1/4058 ran in the last frame's main thread. A path of the port that makes that INC at the action's own
  // open has the wait two frames behind it already.)
  if (opened && !(h->actActive && h->frames - h->actStart >= 1)) return 1;      // C1/405F
  if (h->victoryHold >= 1 && h->victoryHold <= 3) return 4;                     // C1/358E, 3596, 359E (the count steps later in the frame)
  if (h->handoffLeft > 0) return 5;                                             // CF/FCFB (battleFbe5Begin .. battleFbe5Step's end)
  if (!h->actActive) return 0;
  int rel = h->frames - h->actStart;
  if (rel == 9) return 2;                                                       // C1/4841
  if ((h->actEndByScript || h->actScriptEnd) && h->actEndRel > 0) {
    int e2 = h->actEndRel + 1 + h->actEndHold;                                  // C1/40E1's last return (C1/40E4)
    if (rel > e2 && rel <= h->actSpan) return 3;                                // C1/4116 .. C1/41B7
  }
  return 0;
}
// ---- The step's place in the frame: before the menu pass, or after it ----
// CD/3E75 and C1/10C0 step, then pass; an action's loops C1/10FA pass, then step (`JSL CD0009`): a box the pass posts
// (C1/0E8D) gets its first character on the same frame there. gTypeStepDue: this frame's step waits for the action
// loop's pass (battleTickBody, the `wasFrozen` branch). battle_message_window.md.
static int gTypeStepDue;
// The step around the main loop's effect teardown: CD/0009 = CD/04AA runs CD/0453 (CD/04B5-04C4) before CD/04DB's step,
// and CD/0453 waits through CD/3E75 (its tail CD/3E89 steps). The frame CD/0453 is entered makes no step; the frame its
// last wait returns in makes two. battle_message_window.md, "Source notes".
static int gTdSkipStep;        // this tick entered CD/0453 from the main loop: its service makes no step
static int gTdExtraStep;       // 2: CD/0453's last frame (this tick); 1: the frame it returns in owes CD/3E89's step
static int battleWaitIsC110FA(CtBattleHost* h);                  // (below, with the action's frame counts)
static void battleTypeStepAfterPass(CtBattleHost* h) {          // 11110 `JSL CD0009` -> CD/04DB -> CD/04DF `LDA $CD05 / BEQ`
  if (!gTypeStepDue) return;
  gTypeStepDue = 0;
  if (h->mem[0xCD05]) battleTypewriterStep(h);
}
// C1/4058's third frame: C1/40A0's wait returns into C1/40A3 `JSR C1/10FA` (the menu pass on `$993A`, then C1/1110 `JSL
// CD0009`) and only then C1/40A6 `INC $A013`. gOpenStepF: the frame whose service leaves its step to this pass;
// battleOpenPass40A3 is called at every C1/40A6 of the port. battle_message_window.md, "Source notes".
static int gOpenStepF = -1;
static void battleOpenPass40A3Pass(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (s[0x993A]) { s[0x993A] = 0; s[0x00E5] = 0; battleMenuPass(h, 0, "frozen"); }   // C1/10FA-110D
}
void battleOpenPass40A3(CtBattleHost* h) {
  battleOpenPass40A3Pass(h);
  battleTypeStepAfterPass(h);                                  // C1/1110 JSL CD0009 -> CD/04DB -> CD/04DF
}
static void battleSysMsgFrame(CtBattleHost* h) {
  uint8_t* s = h->mem;
  // C1/4058's INC since this service last ran: any change of `$A0FD` but the head's STZ (C1/1073). Behind another action's
  // close the head has not run, so the INC takes it 01 -> 02 (leg 65: the close's C1/4116 returns into C1/41BA and a
  // counter's C1/4058 in one stretch).
  int opened = s[0xA0FD] && s[0xA0FD] != h->typeA0fd;
  h->typeA0fd = s[0xA0FD];
  int held = battleTypewriterHeld(h, opened);
  if (held && getenv("CT_BATTLE_TRACE"))
    fprintf(stderr, "typeheld f%d wait %d (rel %d, $CD05 %02X)\n", h->frames, held, h->frames - h->actStart, s[0xCD05]);
  if (s[0xCCED]) {                                             // D1/E7EC
    if (--s[0xCCEB] == 0) {
      if (s[0xCD1D]) s[0xCE17] = 0xFF;                           // D1/E7F6-E7FD: a name box's close forgets its id
      s[0xCD1D] = 0; s[0xCCEC] = 0; s[0xCCED] = 0; s[0xCA24]++; battleFleeTrace(h, "box-close"); }
  }
  gTypeStepDue = 0;
  if (gTdSkipStep) { gTdSkipStep = 0; return; }                // CD/0453 entered: CD/04DB is not reached this frame
  if (gTdExtraStep == 2) gTdExtraStep = 1;                     // (the teardown's last frame: its own step below)
  else if (gTdExtraStep == 1) { gTdExtraStep = 0; if (s[0xCD05]) battleTypewriterStep(h); }   // CD/3E89, then CD/04DB below
  // C1/405F's return (held 1) with the INC still to come: the next frame is C1/40A0's, whose step is C1/40A3's (above).
  if (opened && !s[0xA013]) gOpenStepF = (int)h->frames + 1;
  if (!held && h->frames == gOpenStepF) { gOpenStepF = -1; gTypeStepDue = 1; return; }   // (battleOpenPass40A3)
  if (!held && battleWaitIsC110FA(h)) { gTypeStepDue = 1; return; }   // (after this frame's pass: C1/10FA)
  if (s[0xCD05] && !held) battleTypewriterStep(h);
}
void battleTypewriterStep(CtBattleHost* h) {
  uint8_t* s = h->mem;
  {                                                            // CD/04DF-04FC, one typewriter step:
    // `LDA #01 / STA $0213 / JSL C2/0009` types one decoded character; `LDA $0215 / STA $CD05` = 10 while the string
    // goes on, 00 on the call that reads the terminator; then on every step `JSR CD/01A5 / STA $CCEB / INC $CCED` (the
    // dwell reloaded, so it only runs out after the last one). battle_top_message_box.md sec. 4.1/4.5.
    long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
    int idx = (s[0x2991] >> 3) & 7;                            // CD/01A5
    h->sysMsgOpenT++;                                          // characters typed
    if (rom) {
      battleMsgVwfRun(h, 1);                                   // CD/04E4-04E9
      if (getenv("CT_BATTLE_TRACE") && (s[0x0215] != 0) != (h->sysMsgOpenT <= CtBattleMsgLen(s)))
        fprintf(stderr, "msgtype f%d step %d: the engine's $0215 = %02X, the count says %s (id %02X table %02X:%02X%02X)\n", h->frames,
                h->sysMsgOpenT, s[0x0215], h->sysMsgOpenT <= CtBattleMsgLen(s) ? "more" : "end", s[0x020C], s[0x020F], s[0x020E], s[0x020D]);
      s[0xCD05] = s[0x0215];                                   // CD/04ED-04F0
    } else { s[0x0213] = 1; s[0xCD05] = (h->sysMsgOpenT <= CtBattleMsgLen(s)) ? 0x10 : 0x00; }   // (no text tables)
    s[0xCCEB] = (rom && rl > (long)(ROM_MSG_DWELL_TBL + idx)) ? CtRomByte(rom, 0x400000L, (long)(ROM_MSG_DWELL_TBL + idx)) : 0xA0;
    s[0xCCED]++;
    if (!s[0xCD05]) battleFleeTrace(h, "box-open");
  }
}
// C1/106E-1099, the main-loop head: with a count (`$99CF | $99D0`) in a fight that cannot be fled (`$2989` bit 7) it
// clears the count and, once per hold (`$99D1`), posts `LDA #FF / JSL CD/0027 / LDA #75 / JSL CD/0027` ("Can't run
// away", CC:3A09[$75] -> CC:4386). `$A10E` skips it; `STZ $A0FD` is not modelled. battle_flee.md.
static void battleFleeConsumer(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (s[0xA10E]) return;                                       // 1106E
  if (!(s[0x99CF] | s[0x99D0])) return;                        // 11076-1107C
  if (!(s[0x2989] & 0x80)) return;                             // 1107E-11081
  s[0x99CF] = 0; s[0x99D0] = 0;                                // 11083-11086
  if (s[0x99D1]) return;                                       // 11089-1108C
  s[0x99D1]++;                                                 // 1108E
  battleSysMsgPost(h, 0xFF); battleSysMsgPost(h, 0x75);        // 11091-11099
  battleFleeTrace(h, "cantflee-post");
}

// The death routines hold the whole loop (battle_death_dissolve_order.md addendum), and so does the frame the scan returns
// on: the head runs there (battleAdvanceDissolves), the idle tick's first frame is the next one.
static int battleDeathHold(const CtBattleHost* h) { return h->dissolveRunning >= 0 || h->deathHeadF == (int)h->frames; }
// The iteration's head, C1/8120-109C: `TDC / INC $0027 / STA $B2C7`, then the idle tick's C1/106E-109C (the flee
// consumer) up to its first wait. It runs on the combat start's frame, at the end of every frame B whose tail opened
// no action, and on the frame an action ends (the handler that ran it returns into the loop).
void battleIterHead(CtBattleHost* h) {
  // ...but not while a death routine runs: the action's handler reaches the head only once its post-action death scan
  // (C1/006D `JSL CF/FE20`, every corpse's CD/0043 inside the loop) returns, so the head -- and its `STZ $A0FD`, which
  // lets the NMI's stepper CF/F978 move the walkers again -- waits for the last corpse (battleAdvanceDissolves runs it),
  // so a living enemy's walk stays frozen through the dissolves.
  if (h->dissolveRunning >= 0) { h->headPend = 1; return; }
  h->mem[0x0027]++;                                         // C1/8121 INC $0027
  h->mem[0xB2C7] = 0;                                         // C1/8124 STA $B2C7 (A = 0, C1/8120 TDC): the effect index
                                                              //   an item's delta slot (C1/EBF8) is indexed by
  if (!h->mem[0xA10E]) h->mem[0xA0FD] = 0;                    // C1/106E-1073: STZ $A0FD (outside the defeat's sequence)
  battleFleeConsumer(h);                                      // C1/1076-1099
}
static void battleEndTeardown(CtBattleHost* h) {               // == C1/356D (victory) / C1/B7F2 (defeat/flee)
  if (h->endTeardownDone) return;                              // one-shot
  h->endTeardownDone = 1;
  for (int seat = 0; seat < 3; seat++) battleQueueRemoveTeardown(h, seat);
  h->mem[0x95D5] = 0xFF;                                       // C1/35A1-35A3, after the loop (C1/1BAA can
  battleTrace(h, "end-teardown");                              //   re-point $95D5 at another queued seat)
}
// C1/356D's teardown, one call per frame from the victory's frame V: C1/1BAA removes seats 0, 1, 2 in V, V+1, V+2
// (1358B-1359E); V+3 sets `$95D5 = FF`, repaints (C1/0C2D) and arms the pose ladder C1/35A9. `$2989` bit 0 (op D8's
// first operand, C0/3A91) returns at 35B0: no celebration. battle_end_ui_teardown.md, "Source notes".
static void battleVictoryTeardownFrame(CtBattleHost* h) {
  uint8_t* s = h->mem;
  int seat = h->victoryHold - 1;                               // 0, 1, 2 -- then 3 = the tail
  if (seat < 3) {
    s[0x00A1] = (uint8_t)seat;                                 // 13589 STZ $A1 / 13591, 13599 INC $A1
    battleQueueRemoveTeardown(h, seat);                        // 1358B / 13593 / 1359B JSR C1/1BAA
    return;                                                    // 1358E / 13596 / 1359E JSR C1/007E
  }
  h->endTeardownDone = 1;
  s[0x95D5] = 0xFF;                                            // 135A1-135A3
  battleTrace(h, "end-teardown");
  battleMenuPassHead(h);                                       // 135A6 JSR C1/0C2D: C1/0299's names and party rows, posted
  if (s[0x2989] & 0x01) return;                                // 135A9 LDA $2989 / AND #01 / BEQ, else 135B0 RTS
  CtBattlePcLadderArm(h, 0x28, 0);                             // 135B1-135DD, the copier's tail C1/367D
}

// ---- CT_BATTLE_SCRIPT test hook: "btn:frames,btn:frames,.." (btn in {a,u,d,n} = A/Up/Down/nothing;
// frames = hold ticks). Returns the button active at combat tick p (p = 0 is the first post-intro action
// tick), 'n' past the end or when unset. Headless test use only (like CT_BATTLE_MASHA).
static char battleScriptBtn(int p) {
  static int parsed = 0, nseg = 0; static char seg[512]; static int len[512];
  if (!parsed) {
    parsed = 1; const char* q = getenv("CT_BATTLE_SCRIPT");
    while (q && *q && nseg < 512) {
      char b = *q++; if (b == ',') continue;
      if (*q == ':') { q++; int n = 0; while (*q >= '0' && *q <= '9') n = n * 10 + (*q++ - '0');
                       seg[nseg] = b; len[nseg] = n > 0 ? n : 1; nseg++; }
      while (*q && *q != ',') q++;                      // skip malformed remainder to the next comma
    }
  }
  if (nseg == 0 || p < 0) return 'n';
  int acc = 0;
  for (int i = 0; i < nseg; i++) { acc += len[i]; if (p < acc) return seg[i]; }
  return 'n';
}

static void battleCombatStart(CtBattleHost* h) {
  uint8_t* s = h->mem;
  // (The entrance ladder is left alone here: CC/F06B's wipe belongs to the action open (CtBattlePcLadderWipe), and
  //  what $9907,X holds when the idle loop starts is what the ladder itself published, stepped by the copier's own
  //  64-frame loop before combat (CtBattlePcLadderArm).)
  int firstActor = s[0xB163];                           // $B163[0] = fastest present combatant (C1/808B)
  // ---- Boot RNG block (C1/8040-80E6): two sampling-with-retry shuffles, the head of the $26 stream. Shuffle 1
  // (C1/8072, rand(0..$AEC7)) writes the order $B163[k]; shuffle 2 (C1/80AD, rand(0..8)) fills $B23A with the present
  // slots (C1/80C6). battle_facing_engine.md session 9 and "Source notes".
  {
    const uint8_t* rom = CtBattleRom(NULL);
    // The RNG cursor is seeded from $29AD: C1/800A-8011 `LDA $29AD / STA $26 / STA $B3E6`, one load and two stores,
    // so the main and the crit stream start at the same persistent cursor. The fight's end hands the final $26
    // back (C1/8443 `LDA $26 / STA $29AD`). $29AD's only other accessors are the menu's C2/805E and C2/E6A8
    // (`LDA $0D00 / STA $29AD`); bank C0 never touches it, so it persists in WRAM between fights.
    s[0x26] = s[0x29AD];                                // C1/800A-800D
    // C1/FD5E-FDA3, the last arithmetic of the setup (C1:8012 `JSR C1/FA8B`): per enemy slot $AE5D,X = 0, then for a
    // present one bit 7 when CC/5E05 (+5, the charm) != 0 and bit 6 when CC/5E04 (+4, the drop) != 0 (offset id*7 by
    // C1/C90B). It leaves $2E = 0000 for the first shuffle draw's C1/C92A. battle_boot_turns.md, "Source notes".
    for (int x = 0; x < 8; x++) {
      s[0x00] = (uint8_t)x; s[0x01] = 0x00;             // C1/FD5E STX $00 / FD9D INC $00
      s[0xAE5D + x] = 0x00;                             // C1/FD60-FD63 TDC / STA $AE5D,X
      uint8_t id = s[0xAF02 + x];                       // C1/FD66
      if (id == 0xFF) continue;                         // C1/FD69-FD6B CMP #FF / BEQ
      s[0x28] = id; s[0x29] = 0x00;                     // C1/FD6D-FD6E TAX / STX $28
      s[0x2A] = 0x07; s[0x2B] = 0x00;                   // C1/FD70-FD73 LDX #0007 / STX $2A
      battleMul16(s, 0);                                // C1/FD75 JSR C1/C90B
      s[0x02] = s[0x2C]; s[0x03] = s[0x2D];             // C1/FD78-FD7A LDX $2C / STX $02
      if (rom) {
        long off = ROM_REWARD_TBL + (s[0x2C] | (s[0x2D] << 8));
        if (CtRomByte(rom, 0x400000L, (long)(off + 5))) s[0xAE5D + x] = 0x80;         // C1/FD7E-FD88
        if (CtRomByte(rom, 0x400000L, (long)(off + 4))) s[0xAE5D + x] |= 0x40;        // C1/FD8D-FD9A
      }
    }
    s[0x00] = 0x08;                                     // C1/FD9D-FDA3: the loop leaves $00 = 8
    // C1/FDA5 JSL FD/B223: $AE6D[i] = i over the eleven seats. Note: this must come after FD/A982's clear of
    // $AD89..$B3F4 (C1/8000's staging), which covers $AE6D.
    battleRedirectInit(s);
    // C1/FDA9 JSL FD/AEC4: a PC whose accessory (+2A, $5E57/$5ED7/$5F57) is AB gets +23 bit 2 ($5E50 |= 04) -- the bit
    // C1/B4AA's chaos swap masks out (`($5E4B ^ $5E50) & $5E4B & 04`).
    for (int k = 0; k < 3; k++)
      if (s[0x5E57 + k * 0x80] == 0xAB) s[0x5E50 + k * 0x80] |= 0x04;   // FD/AEC4-AEF1
    // C1/8019-8029: `STZ $B31F / LDA $2989 / AND #20 / STA $B31F / LDA $2989 / AND #DF / STA $2989` -- the demo bit is
    // saved and cleared before the two shuffles, because C1/AF22's `BIT #20 / TXA` would otherwise answer X (0) to
    // every draw without advancing $26. C1/80EB puts the bit back (below).
    s[0xB31F] = (uint8_t)(s[0x2989] & 0x20); s[0x2989] &= (uint8_t)~0x20;
    if (rom) {
      uint8_t pool[16]; int n = 0;
      // C1/8048-8060: `LDA $AEFF,X / BMI / TAX / LDA $B1BE,X / INC A / STA $B16E,Y` -- every seat the staging put in
      // $AEFF, dead or not (the dead are taken out of $AEFF only later, C1/B2C3).
      for (int seat = 0; seat < 3; seat++) {
        uint8_t ch = s[0xAEFF + seat];
        if (ch & 0x80) continue;                        // 1804D BMI
        pool[n++] = (uint8_t)(s[0xB1BE + ch] + 1);     // 18050-18056
      }
      for (int e = 8 + 3; e >= 4; e--) pool[n++] = (uint8_t)e;   // 0x0B..0x04 (C1/8063-8070)
      int total = n;                                    // $AEC7
      h->scanTotal = total;                             // the ready scanner's reload count (C1/847E)
      s[0xAEC7] = (uint8_t)total;                       // ...a WRAM byte: C1/847E reads it when the cursor is 0
      h->scanCur = 0;                                   // cursor $B185 seed (first tick DECs -> wraps to count-1)
      int filled = 0; int guard = 0;
      while (filled < total && guard++ < 4096) {
        int r = battleRng(s, rom, total - 1);           // table % $AEC7 (C1/807B; divisor = A)
        if (r >= total || pool[r] == 0xFF) continue;    // consumed -> redraw
        if (0xB163 + filled <= 0xB16D) s[0xB163 + filled] = (uint8_t)(pool[r] - 1);
        filled++; pool[r] = 0xFF;
      }
      // C1/8099-80A8: `LDA #FF / STA $B23A,X / LDA $AF0D,X / STA $B16E,X` -- the staged ids ($AF0D), not the present
      // ones ($AF02): a hidden slot (FD/B2B1: $AF02 = FF, $AF0D = its id, $AF15 bit 7) is shuffled too.
      for (int k = 0; k < 8; k++) { s[0xB23A + k] = 0xFF; pool[k] = s[0xAF0D + k]; }
      int y = 0; guard = 0;
      for (;;) {
        int remain = 0;
        for (int k = 0; k < 8; k++) if (pool[k] != 0xFF) { remain = 1; break; }
        if (!remain || guard++ >= 4096) break;
        int r = battleRng(s, rom, 7);                   // table % 8 (C1/80B1; divisor = #08)
        if (r >= 8 || pool[r] == 0xFF) continue;
        s[0xB23A + (y++)] = (uint8_t)r;
        pool[r] = 0xFF;
      }
    }
  }
  // The initial ATB, the ROM's normaliser FD/B8F8-B93A: `initial = $B158[i] - (MIN - 1)`, MIN the smallest $B158 over
  // the present, nonzero combatants (the scan starts from slot 0's unconditionally, FD/B8FD). $B158 is the reload
  // (FD/B7EF..B85B, battleReload). battle_atb_reload.md; check field-battle-atb-initial-load.
  int atbMin = 0x100;
  // "Present" is the normaliser's own test, `$AEFF,X != FF` (FD/B90B / B923), for the PCs too: a seat the fight leaves
  // out keeps C1/FBDD's FF and never fills. battle_atb_reload.md, "Source notes".
  for (int i = 0; i < 11; i++) {                          // MIN over present, nonzero $B158 (FD/B8FD scan)
    if (!battlePresent(s, i) || s[0xAEFF + i] == 0xFF) continue;
    int rel = s[0xB158 + i];
    if (rel != 0 && rel < atbMin) atbMin = rel;
  }
  int atbBase = (atbMin >= 0x100) ? 0 : atbMin - 1;       // (min-1); no present combatant -> nothing to load
  for (int i = 0; i < 11; i++) {
    if (!battlePresent(s, i)) continue;
    if (s[0xAEFF + i] == 0xFF) { s[0xAFAB + i] = 0xFF; if (battleIsPc(i)) s[0x9F22 + i] = 0xFF; continue; }   // (left out: C1/FBDD's FF)
    int rel  = s[0xB158 + i];
    int load = (rel > atbBase) ? rel - atbBase : 0;        // FD/B92F `SEC / SBC $00` -- clamp keeps it >= 0
    s[0xAFAB + i] = (uint8_t)load;
    if (battleIsPc(i)) s[0x9F22 + i] = (uint8_t)load;   // $9F22 = bar max (sec. A); enemies have no bar
  }                                                     //   (FD:B935 mirrors PCs only)
  // The AI's initial eval is C1/80E8 `JSR C1/8C09`, after the two shuffles and before C1/80EB puts the demo bit
  // back, so its draws run with bit 5 still clear and every one advances $26 (AF22's `BIT #20` exit is not taken).
  // C1/8C09 walks $B252 = 0..7: an enemy that is present ($AF02,X != FF, or $AF15,X bit 7) and not yet evaluated
  // ($B2B6,X = 0) goes through C1/AFD2.
  battleAiEvalAll(h);                                    // C1/80E8 JSR C1/8C09: conds with draws + target resolve +
                                                         //   movement arm ($5E0D/$5E15, C1/988E; the idle-tick walk
                                                         //   commits it)
  // C1/80EB-811D, the demo's arm: `LDA $2989 / ORA $B31F / STA $2989 / BIT #20 / BEQ` -- with bit 5,
  // `$AFAB/$AFAC/$AFAD = 01` (every PC one tick from ready) and `$AFAE..$AFB5 = FF` (no enemy ever acts). It runs
  // after the normaliser above and after the boot's entrance loop.
  s[0x2989] |= s[0xB31F];                                  // C1/80EB-80F1: the saved bit 5 back
  if (s[0x2989] & 0x20) {
    s[0xAFAB] = s[0xAFAC] = s[0xAFAD] = 0x01;              // C1/80FB-8103
    for (int i = 0; i < 8; i++) s[0xAFAE + i] = 0xFF;      // C1/8106-811D
  }
  if (getenv("CT_BATTLE_ATBTRACE")) {                   // the initial load, before any tick (FD/B935 image)
    fprintf(stderr, "atbload min=%02X base=%02X B158=", atbMin & 0xFF, atbBase & 0xFF);
    for (int i = 0; i < 11; i++) if (battlePresent(s, i)) fprintf(stderr, "%02X ", s[0xB158 + i]);
    fprintf(stderr, "AFAB=");
    for (int i = 0; i < 11; i++) if (battlePresent(s, i)) fprintf(stderr, "%02X ", s[0xAFAB + i]);
    fprintf(stderr, "\n");
  }
  // The same demo arm (C1/80EB-811D), applied over all eleven timers; $9F22 is left untouched.
  // Note: the ROM's tick then DECs a present enemy's FF to FE; this engine reads a timer of FF as "no ATB" and
  // leaves it. Both are hundreds of ticks from ready, and the demo's only action ends the fight.
  if (s[0x2989] & 0x20) {
    for (int i = 0; i < 3; i++)  s[0xAFAB + i] = 0x01;
    for (int i = 3; i < 11; i++) s[0xAFAB + i] = 0xFF;
  }
  battleQueueClear(s);                                  // ready-queue empty (per-seat $A6D9=FF, cursor/count 0)
  s[0x95D5] = 0xFF; s[0x95DB] = 0; s[0x9609] = 0;               // no current actor (S2/sec. B)
  s[0x95DC] = s[0x95DD] = s[0x95DE] = 0;                          // every seat's command row (CF/FB97's clear of $2D00..)
  h->iterPh = 0;                                         // this frame is the first head: C1/8120 INC $0027 and C1/106E
  s[0x00E5] = 0; BT_SCHEDA4(h) = 0; s[0x00A4] = 0;         // C1/3711 `STZ $E5 / STZ $A4`, the entrance loop's tail
  h->pendEdges = 0;                                      // clear any intro-window latched edge
}

// ---- Per-event trace (env CT_BATTLE_TRACE -> stderr, like a --monitor line). Does not affect the engine;
// used to check the loop headlessly. ----
void battleTrace(CtBattleHost* h, const char* ev) {
  // Record first, print second: the event name and its frame are the anchor CT_BATTLESHOT_ON uses to take a
  // snapshot at a moment rather than at a frame number, so they are kept whether or not CT_BATTLE_TRACE is on.
  { size_t n = 0; while (n + 1 < sizeof h->lastEvent && ev[n]) { h->lastEvent[n] = ev[n]; n++; }
    h->lastEvent[n] = 0; h->lastEventFrame = h->frames; h->eventSeq++; }
  if (h->watchEv[0] && !strcmp(ev, h->watchEv)) { h->watchSeen++; h->watchFrame = h->frames; }
  static int on = -1; if (on < 0) { const char* t = getenv("CT_BATTLE_TRACE"); on = (t && *t) ? 1 : 0; }
  if (!on) return;
  const uint8_t* s = h->mem;
  int crono = s[0x5E30] | (s[0x5E31] << 8);
  int marle = (s[0x2981] & 0x80) ? -1 : (s[0x5EB0] | (s[0x5EB1] << 8));
  int gato  = s[0x6130] | (s[0x6131] << 8);
  fprintf(stderr, "battletrace f%d %-13s cur=%d A013=%d 9609=%d 95DB=%d 99E0=%02X/99E1=%02X $95DC=%d q[%u..%u] "
                  "AFAB(c%u,m%u,g%u) 9F22(c%u,m%u) cronoHP=%d marleHP=%d gatoHP=%d pcAtk=%d enAtk=%d "
                  "9877=%02X AE93=%02X AEE3=%02X,%02X,%02X span=%d anim(ptr=CD/%04X parsed=%d strike=%d "
                  "showdmg=%d pause=%d play=%d) atkPose=%d atkOff=(%d,%d) knock=(t%d,%d,%d) vhold=%d hoff=%d "
                  "9614=%d AF02=%02X%02X%02X%02X\n",
          h->frames, ev, (int)(int8_t)s[0x95D5], s[0xA013], s[0x9609], s[0x95DB], s[0x99E0], s[0x99E1],
          s[0x95DC + (s[0x95D5] < 3 ? s[0x95D5] : 0)], s[0xA6DD], s[0xA6DE],   // the chooser's row ($95DC,X)
          s[0xAFAB], s[0xAFAC], s[0xAFB1], s[0x9F22], s[0x9F23],
          crono, marle, gato, h->pcAttacks, h->enemyAttacks,
          s[0x9877], s[0xAE93], s[0xAEE3], s[0xAEE4], s[0xAEE5],   // anim selector + the AI decode
          h->actSpan,
          h->animScriptPtr, h->animParsed, h->animHasStrike, h->animHasShowDmg, h->animPauseSum, h->animPlayAnims,
          h->fxAtkPose, h->fxAtkDX, h->fxAtkDY, h->fxKnockTarget, 0, 0, h->victoryHold, h->handoffLeft,
          s[0x9614], s[0xAF02], s[0xAF03], s[0xAF04], s[0xAF05]);   // selected slot + alive list
}

// ---- Tech-event trace (battle_tech_slice.md; env CT_BATTLE_TRACE -> stderr), a line of its own so the battletrace
// checks are unaffected: $95DB (submenu), $95DC (cursor), $9609/$960D (target-select + group), the 7-byte resolver
// record $9EE3-9, $9877/$AE93 (anim selector / tech id), $A013 (freeze), the seat's curMP, the enemy's curHP, the
// computed damage and span. ----
void battleTechTrace(CtBattleHost* h, const char* ev, int seat) {
  static int on = -1; if (on < 0) { const char* t = getenv("CT_BATTLE_TRACE"); on = (t && *t) ? 1 : 0; }
  if (!on) return;
  const uint8_t* s = h->mem;
  int mb = (seat >= 0 && seat < 3) ? (0x5E2D + seat * 0x80) : 0x5E2D;
  int curMp = s[mb + 0x07] | (s[mb + 0x08] << 8);          // seat curMP = block+0x07 ($5E34 seat0)
  int gato  = s[0x6130] | (s[0x6131] << 8);
  fprintf(stderr, "techtrace f%d %-13s 95DB=%d 95DC=%d 9609=%d 960D=%02X 9EE3=%02X%02X%02X%02X%02X%02X%02X "
                  "A02A=%d 9877=%02X AE93=%02X A013=%d curMP=%d gatoHP=%d dmg=%d span=%d techId=%d\n",
          h->frames, ev, s[0x95DB], s[0x95DC + (s[0x95D5] < 3 ? s[0x95D5] : 0)], s[0x9609], s[0x960D],
          s[0x9EE3], s[0x9EE4], s[0x9EE5], s[0x9EE6], s[0x9EE7], s[0x9EE8], s[0x9EE9],
          s[0xA02A], s[0x9877], s[0xAE93], s[0xA013], curMp, gato, h->actValue, h->actSpan, h->actTechId);
}

// ---- Item-command trace (battle_item_slice.md; env CT_BATTLE_TRACE -> stderr), a line of its own: $95DB, $95E5,
// $9609/$960D, $9F35, $9F36, $93EF/$93F4, the $1580 staging and $1583, $9877/$AE93, $A013, $5E30, the item span and the
// staged heal delta. ----
static void battleItemTrace(CtBattleHost* h, const char* ev) {
  static int on = -1; if (on < 0) { const char* t = getenv("CT_BATTLE_TRACE"); on = (t && *t) ? 1 : 0; }
  if (!on) return;
  const uint8_t* s = h->mem;
  int slot = (h->pendItemSlot >= 0 && h->pendItemSlot < 0x100) ? h->pendItemSlot : 0;
  int cnt  = s[0x1583 + slot * 5];                                  // the chosen slot's staging count ($1583,X)
  int cronoHP = s[0x5E30] | (s[0x5E31] << 8);                       // seat-0 battle curHP (block $5E2D + 3)
  fprintf(stderr, "itemtrace f%d %-13s 95DB=%d 95E5=%d 9609=%d 960D=%02X 9F35=%02X 9F36=%02X 93EF=%02X 93F4=%02X "
                  "1580=%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X cnt=%d 9877=%02X AE93=%02X A013=%d cronoHP=%d "
                  "span=%d heal=%d itemId=%d\n",
          h->frames, ev, s[0x95DB], s[0x95E5], s[0x9609], s[0x960D], s[0x9F35], s[0x9F36], s[0x93EF], s[0x93F4],
          s[0x1580], s[0x1581], s[0x1582], s[0x1583], s[0x1584], s[0x1585], s[0x1586], s[0x1587], s[0x1588], s[0x1589],
          cnt, s[0x9877], s[0xAE93], s[0xA013], cronoHP, h->actSpan, h->actValue, h->actItemId);
}

// ---- The target-select confirm is an immediate commit (C1/1626-1735, battle_confirm_queue.md sec. C.2). ----
// The demo battle's turn ($2989 bit 5, sequence_table.md 9.28): C1/8555 takes C1/B70E + C1/B725 instead of the menu
// enqueue C1/8562. Below, C1/C830-C8F6 for a PC actor ($B18B < 3): the target $B2AE if present, else the first present
// from 3 up (the demo, C883-C89B) or a random one (C861-C876); -1 for $AF23 = 1. battle_confirm_queue.md, "Source
// notes".
static int battleTechC82D(int group) {                                          // C1/C423-C437 / C1/C4E8-C506
  int g = group & 0x7F;
  return g == 0x07 || (g >= 0x0B && g <= 0x0F) || g == 0x12 || g == 0x1A;
}
static int battlePcRetarget(CtBattleHost* h, int tgt) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  int any = 0;
  for (int x = 3; x < 11; x++) if (s[0xAEFF + x] != 0xFF) { any = 1; break; }   // C83B-C849
  if (!any) { s[0xAF23] = 1; return -1; }                                       // C84B -> C8F1
  if (tgt >= 0 && tgt < 11 && s[0xAEFF + tgt] != 0xFF) { s[0xAF23] = 0; return tgt; }   // C84F-C858 -> C880
  int pick = -1;
  if (s[0x2989] & 0x20) {                                                       // C85A-C85F -> C883
    for (int x = 3; x < 11; x++) if (s[0xAEFF + x] != 0xFF) { pick = x; break; }   // C887-C895
  } else {
    for (int guard = 0; guard < 256 && pick < 0; guard++) {                    // C861-C870
      int x = battleRngBase(s, rom, 0x0B - 1, 3);
      if (x >= 0 && x < 11 && s[0xAEFF + x] != 0xFF) pick = x;
    }
  }
  if (pick >= 0) { s[0xB2AE] = (uint8_t)pick; s[0xAD8E] = (uint8_t)pick; s[0xAD8D] = 1; }   // C898-C8A0 / C873-C87B
  s[0xAF23] = 0;                                                                // C8EC
  return pick;
}
static void battleDemoTurn(CtBattleHost* h) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  s[0xB188] = s[0xB189] = s[0xB18A] = 0x81;                                     // C1/B70E-B716
  s[0x93EE] = s[0x93F5] = s[0x93FC] = 0x41;                                     // C1/B719-B721
  s[0x99D4] = 0x00; s[0x99D8] = 0x01;                                           // C1/B725-B72A
  s[0x99DD] = s[0x99DE] = s[0x99DF] = 0x00;                                     // C1/B72D-B735
  s[0x9F22] = s[0x9F23] = s[0x9F24] = 0x30;                                     // C1/B738-B740
  { int ti = s[0x29AC] * 2;                                                     // C1/B743-B74E
    long src = 0x3D0000L | (CtRomByte(rom, 0x400000L, (long)(0x3DB957 + ti)) | (CtRomByte(rom, 0x400000L, (long)(0x3DB957 + ti + 1)) << 8));
    for (int y = 0; y < 0x15 && src + y < rl; y++) s[0x93EE + y] = CtRomByte(rom, 0x400000L, (long)(src + y)); }   // C1/B752-B75F
  // C1/8592-85B1: pop the confirm FIFO ($99D4 BMI = empty).
  if (s[0x99D4] & 0x80) return;
  int seat = s[0x99D4];
  s[0xB18B] = (uint8_t)seat;
  s[0x99D4] = s[0x99D5]; s[0x99D5] = s[0x99D6]; s[0x99D6] = 0xFF; s[0x99D8]--;
  if (seat > 2) return;                                                         // C1/85C0 BRA ->860A
  if (!((s[0x93EE + seat * 7] ^ s[0xB188 + seat]) & 0x80)) return;             // C1/85C2-85C8 EOR / BPL
  // C1/B967: $AF22 = 1, then the first record from $B18B on (wrapping) whose byte 0 has bit 6 set.
  s[0xAF22] = 1;
  int who = -1;
  for (int k = 0; k < 3 && who < 0; k++) {
    int q = (seat + k) % 3;
    if (s[0x93EE + q * 7] & 0x40) who = q;
  }
  if (who < 0) return;                                                          // (the ROM spins here forever)
  s[0x93EE + who * 7] &= (uint8_t)~0x40;                                        // C1/B983-B988 AND #BF
  s[0xB18B] = (uint8_t)who;
  s[0xB3E7] = s[0xB3E8] = s[0xB3E9] = 0; s[0xB3F4] = (uint8_t)who;              // C1/B9B8-B9C4
  s[0xB3E7 + who]++;                                                            // C1/B9C8
  { int n5 = s[0x93F3 + who * 7];                                               // C1/B9D7 the record's +5
    if ((n5 & 0x0F) != 0x0F && (n5 & 0x0F) < 3)        s[0xB3E7 + (n5 & 0x0F)] = 1;          // C1/B9DC-B9E5
    if (((n5 >> 4) & 0x0F) != 0x0F && ((n5 >> 4) & 0x0F) < 3) s[0xB3E7 + ((n5 >> 4) & 0x0F)] = 1; }   // B9E8-B9F7
  // (Not ported: C1/B9FA-BA2A, which runs FD/A8A5 on every marked seat and cancels through C1/BD6B if one cannot
  //  act; the status blocks are all clear in the only fight that takes this path.)
  // C1/BA33: the record is FD:A849[seat] = $93EE + seat*7; byte +1 is the command class ($B3C9).
  const uint8_t* rec = s + 0x93EE + who * 7;
  s[0xAE4C] = 0; s[0xB3C9] = rec[1];
  int cls = rec[1];
  if ((cls & 0x80) || (cls & 0x40) || !(cls & 0x20)) {                          // C1/BA51-BA65: only the tech
    battleTrace(h, "demo-command-class-unported");                              //   arm (bit 5, C1/BB49) is
    return;                                                                     //   ported
  }
  // C1/BB49: (+1 bit 4 -> C1/BC60 not taken by this record) +2 must be 01 or 03, else C1/BCE1.
  if (rec[2] != 0x01 && rec[2] != 0x03) return;
  s[0xB1FC] &= (uint8_t)~0x02; s[0xAD8D] = 1;                                   // C1/BB66-BB71
  s[0xAD8E] = rec[3]; s[0xB18C] = rec[6]; s[0xB2AE] = rec[3];                   // C1/BB74-BB85
  int tgt = battlePcRetarget(h, rec[3]);                                        // C1/BB88 JSR C1/C1DD -> C1/C830
  // Note: C1/B967 does not return until the action it decodes has run to its end (the executor, the action loop
  // C1/4090 and the span all sit inside that call), so C1/85D1-85D5's `STA $B188 / STA $93EE` (seat 0's pair)
  // lands at the action's end and is made there (battleDemoPassEnd), not here.
  h->demoSeat = seat;
  if (tgt < 0) return;                                                          // $AF23 -> C1/BC5A
  h->demoPass = 1;
  for (int k = 0; k < 3; k++) h->pcInTurn[k] = 1;   // every seat's record is non-zero: C1/854F skips them all
  battleCommitDemoTech(h, who, rec[6], tgt);
}

// A target group whose handler walks the PC side (C1/1FF8[grp & 7F]: 00 -> C1/203A one alive PC, the caster first;
// 01 -> C1/209A every alive PC; 03 -> C1/20E0 one fallen PC -- battle_tech_effects_census.md sec. 6). Bit 7 only
// moves the cursor's first side (C1/1F9D); the set is the handler's.
static int battleGroupPcSide(int grp) { int g = grp & 0x7F; return g == 0x00 || g == 0x01 || g == 0x03 || g == 0x04; }
static int battleGroupAll(int grp) { int g = grp & 0x7F; return g == 0x01 || g == 0x04; }   // $960C = 80: no cursor
// The select's side, C1/1F79 -> C1/1FF8[grp & 7F]: the radius handlers [11] C1/224B, [13] / [14] C1/22A4, [1B] C1/22D3
// (C1/2701, C1/27E8 `$960C = 80`, `$A62D := $99C0`); C1/1F80 / C1/1FCC-1FD9 `$9613`; and `$960A`, the one-hand flag
// (C1/1F86 `STZ`, `INC` in the lists one hand walks). battle_target_select_pc_side.md, "Source notes".
static void battleSelectOneHand(uint8_t* s) {
  static const uint8_t none[] = { 0x01, 0x02, 0x04, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0F, 0x11, 0x12, 0x13, 0x14, 0x18, 0x1A, 0x1B };
  int g = s[0x960D] & 0x7F, one = 1;
  if (g >= 0x21) g = 0x20;                                       // C1/1FC1-1FC5
  for (unsigned i = 0; i < sizeof none; i++) if (g == none[i]) one = 0;
  s[0x960A] = (uint8_t)one;
}
static void battleTargetLitFlag(uint8_t* s) {
  battleSelectOneHand(s);
  s[0x9613] = 0;
  for (int x = 0; x < 0x0B && (s[0xA62D + x] & 0x80); x++)
    if (x == 0x0A) s[0x9613] = 0xFF;
}
static int battleGroupCasterRadius(int grp) { int g = grp & 0x7F; return g == 0x11 || g == 0x13 || g == 0x14 || g == 0x1B; }
int CtBattleGroupCasterRadius(int grp) { return battleGroupCasterRadius(grp); }
static int battleCasterRadiusBuild(CtBattleHost* h, int chooser) {
  uint8_t* s = h->mem;
  int g = s[0x960D] & 0x7F, c = chooser;
  s[0x960C] = 0;                                                        // C1/1F83
  for (int i = 0; i < 12; i++) { s[0x99C0 + i] = 0xFF; s[0xA62D + i] = 0xFF; }   // C1/1F8F-1F9B
  if (g != 0x11) {                                                      // C1/22A4-22B6 / C1/22D3-22E5
    int want = (g == 0x1B) ? 0x06 : 0x03;
    for (c = 0; c < 3 && s[0x2980 + c] != want; c++) {}
    if (c >= 3) { battleTargetLitFlag(s); return 0; }
  }
  if (c < 0 || c >= 3) { battleTargetLitFlag(s); return 0; }
  s[0x9604] = 0; s[0x9605] = (uint8_t)c;
  s[0x9607] = (uint8_t)((g == 0x11 || g == 0x13) ? 0x10 : 0x19);      // C1/2254 / C1/22C2-22C8 / C1/22EA
  battleAreaRadius2701(h);                                              // JSR C1/2701
  s[0x960C] = 0x80;                                                     // C1/27E8-27F7
  for (int x = 0; x <= 0x0A; x++) s[0xA62D + x] = s[0x99C0 + x];
  int n = 0;
  for (int x = 0; x < 0x0B; x++) if (!(s[0xA62D + x] & 0x80)) n++;     // C1/1FCC-1FD9
  battleTargetLitFlag(s);
  return n;
}
// The PC-side target list (C1/1F79 -> C1/1FF8[grp & 7F]): 00/80 C1/203A, 01/81 C1/209A (04 too, without the $A0A8 test)
// = the caster first, then the eligible seats ($96F5, $9FF7 bit 7, $A0A8, $A09B); 03 C1/20E0 = the fallen seats. Returns
// the count; the cursor $9614 indexes it. battle_target_select_pc_side.md sec. 0.
static int battlePcTargetList(const uint8_t* s, int grp, int caster, int* out) {
  int g = grp & 0x7F, n = 0;
  if (g == 0x03) {
    for (int k = 0; k < 3; k++)
      if (s[0x96F5 + k] && !s[0xA09B + k] && (s[battleBlock(k) + 0x1D] & 0x80)) out[n++] = k;
    return n;
  }
  int chk = (g != 0x04);
  #define PCT_OK(k) (s[0x96F5 + (k)] && !(s[0x9FF7 + (k)] & 0x80) && (!chk || !s[0xA0A8 + (k)]) && !s[0xA09B + (k)])
  if (caster >= 0 && caster < 3 && PCT_OK(caster)) out[n++] = caster;
  for (int k = 0; k < 3; k++) if (k != caster && PCT_OK(k)) out[n++] = k;
  #undef PCT_OK
  return n;
}
// The PC-side select's cancel tail C1/1577-158C (B at C1/156E, or the emptied list at C1/1564-156C): `STZ $9614 /
// $960E`, `DEC $9609`, the stashed submenu and its strip come back (C1/1580-15CD), and C1/15D0-15E3 parks OAM
// entries 0-3. battle_target_select_pc_side.md, "Source notes".
static void battleTargetCancel(CtBattleHost* h) {
  uint8_t* s = h->mem;
  s[0x9614] = 0; s[0x960E] = 0; s[0x9609] = 0;
  if (s[0xA86B]) {
    s[0x95DB] = (uint8_t)(s[0xA86B] - 1); s[0xA09A] = 0; s[0xA86B] = 0;
    if (s[0x95DB] != 1) {
      for (int i = 0; i < 0x180; i++) s[0x0B40 + i] = (uint8_t)bsRom8(ROM_BS_D1(0x5BD0) + i);
      s[0x9920] = 0xFF; s[0x99E2]++;
    } else { s[0xA869] = 0; s[0xA86A]++; }
  }
  if (!s[0x95DB]) s[0xA43F]++;
  h->handVis = 0; h->brkOn = 0;                                  // C1/15D0-15E3
}
// C1/1F8F-1F9B + the group handler: `$99C0` (the eligible list) and `$A62D` (the lit targets) FF-filled, then the list,
// and `$A62D[0] := $99C0[$9614]` for a single group (C1/1FF8's arity, law 6), the whole list for an all-targets group.
static void battlePcTargetPublish(uint8_t* s, const int* list, int n, int idx) {
  s[0x960F] = s[0x95D5]; s[0x9610] = 0;                                 // C1/1F79 LDA $95D5 / TAX / STX $960F (16-bit X)
  s[0x960C] = 0;                                                        // C1/1F83 (a radius select may have left 80)
  // ...and the every-PC handler sets it again: C1/209A (groups 01 and 04) `LDA #80 / STA $960C`, so C1/15F4 `LDA
  // $960C / BMI` skips the navigation and its blip (C1/1602 / C1/1611). battle_target_select_pc_side.md,
  // "Source notes".
  { int g = s[0x960D] & 0x7F; if (g == 0x01 || g == 0x04) s[0x960C] = 0x80; }
  for (int i = 0; i < 12; i++) { s[0x99C0 + i] = 0xFF; s[0xA62D + i] = 0xFF; }
  for (int i = 0; i < n; i++) s[0x99C0 + i] = (uint8_t)list[i];
  if (battleGroupAll(s[0x960D])) { for (int i = 0; i < n; i++) s[0xA62D + i] = (uint8_t)list[i]; }
  else if (idx < n) s[0xA62D] = (uint8_t)list[idx];
  battleTargetLitFlag(s);                                               // C1/1F80 + C1/1FCC-1FD9
}
static int battlePcTargetTick(CtBattleHost* h, int caster, int dir) {
  uint8_t* s = h->mem;
  int list[3], n = battlePcTargetList(s, s[0x960D], caster, list);
  int idx = s[0x9614];
  battlePcTargetPublish(s, list, n, idx);
  if (n == 0 || idx >= n) { battleTargetCancel(h); battleTrace(h, "target-autocancel"); return 0; }
  if (dir && !battleGroupAll(s[0x960D])) { s[0xA4EE]++; idx = ((idx + dir) % n + n) % n; s[0x9614] = (uint8_t)idx; }   // C1/15FF / C1/160E
  battlePcTargetPublish(s, list, n, idx);
  h->itemTgtSel = list[idx];
  return 1;
}
// The opener's veto (C1/1379 techs / C1/14C5 items, after C1/1F79): an empty list leaves $9609 at 0 -- target-select
// never opens, the submenu stays, nothing is spent. Else the cursor starts at index 0 (the caster, or the lowest
// fallen seat for 03). Returns 1 when it opened.
static int battlePcTargetOpen(CtBattleHost* h, int caster) {
  uint8_t* s = h->mem;
  int list[3], n = battlePcTargetList(s, s[0x960D], caster, list);
  // C1/1F9D-1FB9, the builder's head on its first build: a group with bit 7 (Tonic and Aura 80, Lapis 81) swaps the
  // bottom window to the party's -- `$A86B := $95DB + 1` (the submenu to come back to), `STZ $95DB`, `$A6DF := FE`,
  // `INC $A09A`, C1/1C3A's frame base; the list is the same as without the bit. It runs before the veto (law 8).
  if ((s[0x960D] & 0x80) && !s[0xA86B]) {
    s[0xA86B] = (uint8_t)(s[0x95DB] + 1); s[0x95DB] = 0; s[0xA6DF] = 0xFE; s[0xA09A]++;
    battleHudChromeBase(s);                                     // C1/1FB9 JSR C1/1C3A
  }
  s[0x9614] = 0;
  battlePcTargetPublish(s, list, n, 0);
  if (n == 0) { battleTrace(h, "target-veto"); return 0; }
  s[0xA4EE]++;                                                  // C1/1386 (tech) / C1/14D2 (item) INC $A4EE, with the open
  s[0x9609] = 1; h->itemTgtSel = list[0];
  return 1;
}
static void battleCommitPcAction(CtBattleHost* h, int atk) {
  uint8_t* s = h->mem;
  // The action kind follows the target-select the confirm came from: a Tech/Item submenu ($95DB = 1/2) owns its
  // target-select, so its pend counts only while that submenu is open; a plain physical confirm has both flags
  // clear. This keeps a stale pend (a tech/item chosen, then B out of the select and the list) off a later attack.
  int techId = h->techOpen ? h->pendTechId : 0;          // battle_tech_slice.md sec. 2.6: the chosen tech (0 = physical)
  int itemId = h->itemOpen ? h->pendItemId : 0;          // battle_item_slice.md sec. 2.5: the chosen item (0 = none)
  int itemSlot = h->itemOpen ? h->pendItemSlot : -1;     //   the staging slot (for the consume DEC $1583, C1/1688)
  int tgt, slot, itemTgt = -1;
  if (itemId == 0 && techId > 0 && battleGroupPcSide(s[0x960D])) {   // --- a tech aimed at the PC side (Aura, Life ..)
    itemTgt = (h->itemTgtSel >= 0 && h->itemTgtSel < 3 && !(s[0x2980 + h->itemTgtSel] & 0x80)) ? h->itemTgtSel : atk;
    tgt = itemTgt; slot = -1;
  } else if (itemId > 0) {                                // --- item confirm: the target is a PC (heal), not an enemy
    // battle_items_nonhp.md sec. 0.5: the item heals/revives the PC chosen in the target-select (h->itemTgtSel),
    // not just the chooser; falls back to the chooser if the selection is gone. Not ported: all-party items
    // (Lapis 0x81). itemTgt = the PC combatant idx (== seat for PCs).
    itemTgt = (h->itemTgtSel >= 0 && h->itemTgtSel < 3 && !(s[0x2980 + h->itemTgtSel] & 0x80)) ? h->itemTgtSel : atk;
    tgt = itemTgt; slot = -1;
  } else if (techId > 0 && battleGroupCasterRadius(s[0x960D]) && s[0xA62D] >= 3 && s[0xA62D] < 11) {
    tgt  = s[0xA62D];                                     // C1/1703 `LDA $A62D / STA $93F1,X`: the set's first
    slot = tgt - 3;
  } else {
    tgt  = battleSelectedEnemy(s);                        // the cursor's target combatant at confirm ($9614, T3.3)
    slot = (tgt >= 3) ? (tgt - 3) : -1;                  // enemy slot (or -1 = degenerate no-enemy confirm)
  }
  if (s[0xA86B]) { s[0x95DB] = (uint8_t)(s[0xA86B] - 1); s[0xA86B] = 0; }   // C1/161A-1623: a stashed submenu back
  s[0x9609] = 0;                                          // close target-select (DEC $9609, C1/1626)
  if (h->techOpen) { h->techOpen = 0; s[0x95DB] = 0; }   // sec. 2.6: the target confirm closes the Tech submenu
  if (h->itemOpen) { h->itemOpen = 0; s[0x95DB] = 0; }   // sec. 2.5: ...or the Item submenu ($95DB 2->0 at commit)
  // battle_item_slice.md sec. 2.5 (C1/1685-1688): the item is consumed at the confirm, on the battle staging copy
  // (DEC $1583,X), not at animate (unlike a tech's MP). The field's $2400/$2500 stay untouched all fight; the
  // merge-back at battle end (C1/B500) is handled elsewhere.
  if (itemId > 0 && itemSlot >= 0 && itemSlot < 0x100) {   // (any of the 256 records: C1/1685 has no bound. A `< 8` here left
                                                           //  the ninth item on -- the HyperEther of the ending route's e17 f40635 --
                                                           //  unspent and unmarked: 19 on the list where the cartridge showed 17)
    { int x = s[0x9F36] | (s[0x9F37] << 8);              //   C1/1685-1688 `LDX $9F36 / DEC $1583,X`
      if (x < 0x500) s[0x1583 + x]--; }
    s[0x9920] = 0xFF;                                     //   C1/168B-168D: the list's next open redraws its arrows
    // C1/1690-169B `$80 = 40 / $84 = $9F35 / $82 = FF`, then C1/16E6-1710 into the chooser's record (X = CC/FAF0[$95D5],
    // seat x 7): +1 = $80 | $9F38,Y (the item marker), +5 = $82, +6 = $84 (the id) -- not seat 0's: a Revive chosen by
    // another seat left seat 0's marker for the victory's C1/B6D1 to refund (leg 135).
    { int r = 0x93EE + atk * 7;
      s[r + 1] = (uint8_t)(0x40 | s[0x9F38 + atk]); s[r + 5] = 0xFF; s[r + 6] = (uint8_t)itemId; }
    if (!s[0xA0D5]) {                                    //   C1/169D-16A5: with the item cursor memory off ($A0D5 =
      s[0x95E5] = 0; s[0x95E6] = 0;                      //   0) STZ $95E5 / STZ $95E6; with it on the list reopens
                                                         //   where it was
    }
  }
  h->pendTechId = 0; h->pendItemId = 0; h->pendItemSlot = -1;   // consume the pend (both submenus)
  if (techId > 0) {                                       // C1/163B-1683, the Tech branch of the confirm:
    // The hit set the selection showed. While the target select is open the group handler rebuilds $99C0 (and the
    // highlight $A62D) as the enemies move; the confirm closes the select and the table keeps its last build, written
    // here for the radius groups. The dispatch does not read it: its area pass C1/C586 rebuilds $99C0 from the
    // action's target (battleAreaC586, C1/C7A7 + C1/2701).
    { int grp = battleTechGroup(techId), set[11];
      if ((grp == 0x12 || grp == 0x1A) && tgt >= 3) {
        int n = battleBuildHitSet(h, grp, tgt, set, 11);
        for (int x = 0; x < 11; x++) s[0x99C0 + x] = (uint8_t)(x < n ? set[x] : 0xFF);
      } }
    if (s[0xA0D5]) {                                      //   C1/1644-1656: the cursor memory, per seat
      s[0xA866 + atk] = s[0x95EB + atk]; s[0xA863 + atk] = s[0x95DF + atk]; s[0xA0D8 + atk] = s[0x9EE3];
    }
    int pb = s[0x9EE7];                                   //   C1/165C-1683: the partners leave the queue with the
    if (pb != 0xFF) {                                     //   chooser (C1/174E for the low nibble, and the high one
      int ps[2] = { pb & 0x0F, (pb >> 4) & 0x0F };        //   unless it is F): `DEC $A6DE` if queued, `$A6D9 := FF`,
      for (int i = 0; i < 2; i++) {                       //   their queue record's bit 7 cleared ($93EE + CC/FAF0[p])
        int pp = ps[i];
        if (i == 1 && pp == 0x0F) break;
        if (pp > 2) continue;
        if (s[0xA6D9 + pp] != 0xFF && s[0xA6DE] > 0) s[0xA6DE]--;
        s[0xA6D9 + pp] = 0xFF;
        s[0x93EE + pp * 7] &= 0x7F;
      }
    }
  }
  // C1/16A8-16D4: unless the X shortcut chose ($A114), the chooser's command row goes into its cursor memory
  // (`$9916,X := $95DC,X`, X = $95D5) -- and with the cursor memory off ($A0D4 = 0, CC/E3A1) every seat's row and
  // memory are zeroed; then `STZ $A114 / $960E / $9614` (the next target select starts on the list's first entry).
  if (!s[0xA114]) {
    if (s[0x95D5] < 3) s[0x9916 + s[0x95D5]] = s[0x95DC + s[0x95D5]];
    if (!s[0xA0D4]) for (int k = 0; k < 3; k++) { s[0x95DC + k] = 0; s[0x9916 + k] = 0; }
  }
  s[0xA114] = 0; s[0x960E] = 0; s[0x9614] = 0;
  s[0xA6DF] = 0xFE;                                       // C1/1716-171B: `STZ $95DB`, the next pass rebuilds
  battleQueueRemove(s, atk);                              // dequeue the confirming PC ($A6D9[atk]=FF, C1/1727)
  // C1/172A-1742: the new head is the lowest ready seat (a scan of $A6D9[0..2] from 0), else FF -- not the next one
  // after the chooser (battle_dual_triple_techs.md sec. 5).
  { int nh = -1; for (int k = 0; k < 3; k++) if (s[0xA6D9 + k] != 0xFF) { nh = k; break; }
    s[0xA6DD] = (nh >= 0) ? (uint8_t)nh : 0xFF;
    s[0x95D5] = (nh >= 0) ? (uint8_t)nh : 0xFF; }         // advance head/current ($A6DD/$95D5, C1/1732/1735)
  s[0xA862] = 0; s[0x99E0] = 0;                           // C1/1745 STZ $A862 / C1/1748 STZ $99E0 (the Wait gate drops)
  if (h->schedN < 3) { h->schedAtk[h->schedN] = atk; h->schedTgtSlot[h->schedN] = slot;
                       h->schedTech[h->schedN] = techId; h->schedItem[h->schedN] = itemId;
                       h->schedItemTgt[h->schedN] = itemTgt; h->schedVoid[h->schedN] = 0; h->schedN++; }   // sec. 2.6: carry tech/item id + PC target
  const char* ev = itemId ? "pc-commit-item" : techId ? "pc-commit-tech" : "pc-commit";
  battleTrace(h, ev);                                    // confirm registered (the action animates later)
  if (itemId) battleItemTrace(h, ev); else battleTechTrace(h, ev, atk);
}

// ---- Tech command (disasm/notes/battle_tech_slice.md) ----
// A tech's target group ($9EE4 -> $960D at confirm) and base flags ($9EE5, bit 7 = grey): CC:1ACB, two bytes per tech
// (0x75 techs; C1/C990, C1/C9BC `LDA $CC1ACC,X / AND #3F`, C1/C9C9 `LDA $CC1ACB,X` fill the record at $9EE3).
// Not ported: C1/C264 reads CC:1BB5[id] & 7F when the actor record's bit 6 is set. Unknown groups stay single-target.
#define ROM_TECH_TARGET_TBL 0x0C1ACBu   /* CC:1ACB[id*2] = group, [id*2+1] = flags (& 3F) */
static int battleTechGroup(int techId) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom || techId <= 0 || techId >= 0x75 || (long)ROM_TECH_TARGET_TBL + techId * 2 >= rl) return 0x01;
  return CtRomByte(rom, 0x400000L, (long)(ROM_TECH_TARGET_TBL + techId * 2));                  // C1/C9C9
}

// The band around a party member (C1/2191-21AC 0B, C1/21E4-2200 0D, C1/2228-2248 0C): `$9604 = 0`, `$9605 = caster`,
// `$9606 = primary`, `$9607 = 02`, `$9608 = sh`, JSR C1/25A3; the bytes are put back after (see the band groups below).
static int battleBandSet(CtBattleHost* h, int caster, int primary, int sh, int* out, int cap) {
  uint8_t* s = h->mem;
  uint8_t keep[5 + 12 + 12];
  memcpy(keep, s + 0x9604, 5); memcpy(keep + 5, s + 0x99C0, 12); memcpy(keep + 17, s + 0xA62D, 12);
  s[0x9604] = 0; s[0x9605] = (uint8_t)caster; s[0x9606] = (uint8_t)primary;
  s[0x9607] = 2; s[0x9608] = (uint8_t)sh;
  battleAreaBand25A3(h);
  int n = 0;
  for (int x = 0; x < 11 && n < cap; x++)
    if (s[0x99C0 + x] != 0xFF) out[n++] = s[0x99C0 + x];
  memcpy(s + 0x9604, keep, 5); memcpy(s + 0x99C0, keep + 5, 12); memcpy(s + 0xA62D, keep + 17, 12);
  return n;
}
// The hit set of a dispatched action from its target group and primary victim (battle_multitarget.md sec. 2, 4b).
// Groups 0x12 / 0x1A are the radius set (C1/225F -> C1/2701, squared distance <= $9607 by CC/FB6F); the primary goes
// first (C1/27C0) and the loop skips it (C1/274D). Returns the count (>= 1, <= cap).
static int battleBuildHitSet(CtBattleHost* h, int group, int primary, int* out, int cap) {
  uint8_t* s = h->mem;
  out[0] = primary;                                              // $99C0[0] = the centre/primary (C1/27C0)
  // All-enemies groups 0x08 / 0x0A (C1/1FF8 -> C1/20B6, range [3, 0x0B), $960C = 0x80): every alive enemy in
  // slot order (C1/2071 STA $99C1,Y). battle_multitarget_cursor.md sec. 2.
  if ((group == 0x08 || group == 0x0A) && cap > 0) {
    int n = 0;
    for (int slot = 0; slot < 8 && n < cap; slot++)
      if (s[0xAF02 + slot] != 0xFF) out[n++] = 3 + slot;         // alive gate ($96F5/$9FF7, C1/2047-204F)
    if (n > 0) return n;
    out[0] = primary; return 1;                                  // degenerate (none alive): keep the primary
  }
  // Band groups 0B (Slash, C1/2169) and 0C (Flame Toss, C1/2203): a single-enemy cursor, then C1/25A3 and C1/27E8
  // (`$960C = 80`, $99C0 -> $A62D) light every enemy in the band. The renderer calls this every frame, so the band's
  // bytes are put back; the dispatch's own area pass (C1/C586, battleAreaC586) stages them. battle_multitarget.md.
  if ((group == 0x0B || group == 0x0C) && primary >= 3 && primary < 11 && s[0x95D5] < 3 && cap > 0) {
    // 2191-2238 ($960F = the chooser), 223B-2242 / 21A1-21A6, 2245 / 21A9 JSR C1/25A3
    int n = battleBandSet(h, s[0x95D5], primary, group == 0x0C, out, cap);
    if (n > 0) return n;
    out[0] = primary; return 1;
  }
  if ((group & 0x7F) == 0x01 && cap > 0) {                      // C1/C1DD group 01: every seat whose $AEFF is not FF,
    int n = 0;                                                   //   in seat order (not the cursor's caster-first list)
    for (int seat = 0; seat < 3 && n < cap; seat++)
      if (s[0xAEFF + seat] != 0xFF) out[n++] = seat;
    if (n > 0) return n;
    out[0] = primary; return 1;
  }
  if ((group != 0x12 && group != 0x1A) || primary < 3 || primary >= 11 || !h->mvInited) return 1;  // single-target
  int rad2 = (group == 0x1A) ? 0x19 : 0x09;                     // $9607 radius^2 (C1/2291-229B: 0x1A->0x19 else 0x09)
  int cx = BT_LIVEX(h, primary) >> 4, cy = BT_LIVEY(h, primary) >> 4;   // centre coords, scaled >>4 (C1/2705 -> C1/011A)
  int n = 1;
  for (int slot = 0; slot < 8; slot++) {                        // ROM scans the enemy side [3, 0x0B) (C1/271A-2722)
    int cmb = 3 + slot;
    if (cmb == primary) continue;                               // exclude the centre (C1/274D CPX $92 BEQ skip)
    if (s[0xAF02 + slot] == 0xFF) continue;                     // alive only ($9FF7/$96F5 gates, C1/2739-2741)
    int dx = (BT_LIVEX(h, cmb) >> 4) - cx, dy = (BT_LIVEY(h, cmb) >> 4) - cy;
    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;                                       // 16-bit abs of each delta (C1/276E / C1/277B)
    if (dx > 15 || dy > 15) continue;                           // CC/FB6F valid index range 0..15 (squares table)
    if (dx * dx + dy * dy <= rad2 && n < cap) out[n++] = cmb;   // FB6F[dx]+FB6F[dy] <= radius^2 (C1/2787-279C)
  }
  return n;
}
// The target cursor's renderer builds the same set as the dispatch: the ROM's highlight table $A62D is the $99C0
// the group handler built.
int CtBattleHitSet(CtBattleHost* h, int group, int primary, int* out, int cap) {
  if (!h || !out || cap <= 0) return 0;
  return battleBuildHitSet(h, group, primary, out, cap);
}
int CtBattleGroupPcSide(int grp) { return battleGroupPcSide(grp); }
// The target hand's actors, C1/1979's `$A62D` (battle_multitarget_cursor.md sec. 2), shared by the menu pass's rebuild
// (battleMenuPassTail) and the renderer (battle_draw.c battleTargetCursorRender): a PC-side group (C1/1FF8) and a
// radius around a party member use the published $A62D; any other group the hit set (`$960C = 80`) or the cursor entry.
int CtBattleTargetHandSet(CtBattleHost* h, const uint8_t* mem, int* set, int cap) {
  if (!h || !mem || !set || cap <= 0) return 0;
  int group = mem[0x960D], n = 0;
  if (battleGroupPcSide(group)) {
    for (int i = 0; i < 3 && i < cap && mem[0xA62D + i] < 3; i++) set[n++] = mem[0xA62D + i];
  } else if (battleGroupCasterRadius(group)) {
    for (int i = 0; i < 11 && i < cap && mem[0xA62D + i] >= 3 && mem[0xA62D + i] < 11; i++) set[n++] = mem[0xA62D + i];
  } else {
    int cur = CtBattleEnemyCursor(mem);                          // `$99C0[$9614]`: $9614 indexes the select's list
    if (cur < 0) return 0;                                        // past the list's end -> nothing
    n = CtBattleHitSet(h, group & 0x7F, cur, set, cap);
  }
  return n;
}
// The per-actor cursor offset $9708,cmb / $9713,cmb (battle_multitarget_cursor.md sec. 1): PCs load (0x00, 0xF0) at
// CC/E3C7 / CC/E3CA, an enemy bytes +1/+2 of its graphics record E4/F604 + id*10 (CC/EBB0 / CC/EBB7).
// Returns 0 if the ROM record is unavailable (the caller draws nothing).
#define ROM_ENEMY_GFXREC 0x24F604u   /* E4/F604 + id*10 (flat file offset) */
int CtBattleCursorOfs(const CtBattleHost* h, int cmb, int* dx, int* dy) {
  if (!h || cmb < 0 || cmb >= 11 || !dx || !dy) return 0;
  if (cmb < 3) { *dx = 0; *dy = -16; return 1; }                 // PC: CC/E3C7 STZ / CC/E3CA #F0 = (0,-16)
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  int id = h->mem[battleBlock(cmb) + 0];
  long off = (long)ROM_ENEMY_GFXREC + (long)id * 10;
  if (!rom || off + 2 >= romLen) return 0;                       // no ROM -> documented absent-render boundary
  *dx = battleS8(CtRomByte(rom, 0x400000L, (long)(off + 1))); *dy = battleS8(CtRomByte(rom, 0x400000L, (long)(off + 2)));
  return 1;
}

// ---- Tech records, list and menu: singles, duals, the triple (disasm/notes/battle_dual_triple_techs.md) ----
// The ROM builds every seat's records once at the battle's boot (C1/FB5D, areas FD/A84F = $1A80 / $1B0C / $1B98, 20
// slots x 7 bytes) and the display lists from them (CC/E755: $94D0 / $9551, counts $A02A[seat]); the menu only moves a
// cursor over a seat's list, greys the three visible rows and copies the record under the cursor into $9EE3-9.
#define ROM_TECH_LISTBASE 0x0CF38Cu   /* CC/F38C[seat] = 00 14 28 */
#define ROM_TECH_RECOFS   0x0CF395u   /* CC/F395[seat] words = 0000 008C 0118 */
#define ROM_TECH_SINGLES  0x3DA89Du   /* FD/A89D[char] = 01 09 11 19 21 29 31 39 (the singles' first id) */
static int battleTechListBase(const uint8_t* rom, int seat) { return rom ? CtRomByte(rom, 0x400000L, (long)(ROM_TECH_LISTBASE + seat)) : seat * 0x14; }
static int battleTechRecBase(const uint8_t* rom, int seat) {
  int o = rom ? (CtRomByte(rom, 0x400000L, (long)(ROM_TECH_RECOFS + seat * 2)) | (CtRomByte(rom, 0x400000L, (long)(ROM_TECH_RECOFS + seat * 2 + 1)) << 8)) : seat * 0x8C;
  return 0x1A80 + o;
}
// C1/CBF6: the accessory's cost scaling -- A2 ceil(c/2), A3 ceil(ceil(c/2)/2) (`LSR / ADC #00` twice).
int battleTechCostScale(int acc, int c) {
  if (acc == 0xA2) return (c >> 1) + (c & 1);
  if (acc == 0xA3) { int t = (c >> 1) + (c & 1); return (t >> 1) + (t & 1); }
  return c;
}
// C1/CB93: the participants $B2EA/$B2EB/$B2EC = CC/249F[(CC/1BEB[id*11] & 7F) * 3 + 0/1/2] (char ids, FF none).
void battleTechParticipants(uint8_t* s, const uint8_t* rom, int id) {
  int grp = CtRomByte(rom, 0x400000L, (long)(ROM_TECH_META + (unsigned)id * 11)) & 0x7F;
  for (int k = 0; k < 3; k++) s[0xB2EA + k] = CtRomByte(rom, 0x400000L, (long)(0x0C249F + grp * 3 + k));
}
// C1/CB48 / CB61 / CB7A: participant k's cost CC/253B[CC/1BF0[id*11 + k] & 7F].
int battleTechCostK(const uint8_t* rom, int id, int k) {
  return CtRomByte(rom, 0x400000L, (long)(ROM_TECH_MP_TBL + (CtRomByte(rom, 0x400000L, (long)(ROM_TECH_META + (unsigned)id * 11 + 5 + k)) & 0x7F)));
}
// C1/CBC3 / CC0B / CC3E: the cost stored by the participant's seat ($B1BE[char]: 0 -> +3 with $B3BA, 1 -> +5 with
// $B3BB, else +6 with $B3BC), scaled by that seat's accessory.
static void battleTechRecMp(uint8_t* s, int rec, int ch, int cost) {
  int seat = s[0xB1BE + ch];
  if (seat == 0)      s[rec + 3] = (uint8_t)battleTechCostScale(s[0xB3BA], cost);
  else if (seat == 1) s[rec + 5] = (uint8_t)battleTechCostScale(s[0xB3BB], cost);
  else                s[rec + 6] = (uint8_t)battleTechCostScale(s[0xB3BC], cost);
}
static void battleTechRecHead(uint8_t* s, const uint8_t* rom, int rec, int id) {
  s[rec + 2] = (uint8_t)(CtRomByte(rom, 0x400000L, (long)(ROM_TECH_TARGET_TBL + id * 2 + 1)) & 0x3F);   // C1/C9BC CC/1ACC & 3F
  s[rec + 1] = CtRomByte(rom, 0x400000L, (long)(ROM_TECH_TARGET_TBL + id * 2));                        // C1/C9C9 CC/1ACB
  s[rec + 0] = (uint8_t)id;
  s[rec + 3] = s[rec + 5] = s[rec + 6] = 0xFF;
}
static int battleTechSeatOf(const uint8_t* s, int ch) { return (ch == 0xFF) ? 0xFF : s[0xB1BE + (ch & 0x7F)]; }
// C1/FB5D (C1/C96A singles, C1/CA1A duals, C1/CCCB the triple) after FD/AD09's FF fill, then CC/E755's lists.
static void battleTechBootRecords(CtBattleHost* h) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  if (!rom) return;
  memset(s + 0x1A80, 0xFF, 0x1A4);                                // FD/AD09: $1A80..$1C23 := FF
  for (int seat = 0; seat < 3; seat++) {
    if (s[0xAEFF + seat] == 0xFF) continue;                       // C96A / CA29 / CCDA: an absent seat, no records
    int ch = s[0xAEFF + seat], base = battleTechRecBase(rom, seat);
    // C1/C96A singles: ids FD/A89D[char] .. FD/A89E[char]; the learned bits $2837+char MSB first; the record pointer
    // moves 7 for every id, learned or not.
    { int id = CtRomByte(rom, 0x400000L, (long)(ROM_TECH_SINGLES + ch)), end = CtRomByte(rom, 0x400000L, (long)(ROM_TECH_SINGLES + ch + 1)), bits = s[0x2837 + ch], rec = base;
      for (; id < end; id++, rec += 7, bits = (bits << 1) & 0xFF) {
        if (!(bits & 0x80)) continue;                             // C9AE-C9B2
        battleTechParticipants(s, rom, id);                       // C9B6
        battleTechRecHead(s, rom, rec, id);                       // C9B9-C9E3
        battleTechRecMp(s, rec, s[0xB2EA], battleTechCostK(rom, id, 0));   // C9E7-C9F1
        s[rec + 4] = 0xFF;                                        // C9F4-C9F8
      } }
    // C1/CA1A duals: ids 39..65, the learned bits $283E + pair, bits 7/6/5; a record when both participants are
    // present ($B1BE bit 7 clear) and this seat is one of them; packed from +0x46, six at most (CAFD-CB03).
    { int rec = base + 0x46, n = 0, pair = 0, sub = 0, bits = s[0x283E];
      for (int id = 0x39; id < 0x66; id++) {
        if (bits & 0x80) {
          battleTechParticipants(s, rom, id);
          int sa = battleTechSeatOf(s, s[0xB2EA]), sb = battleTechSeatOf(s, s[0xB2EB]);
          if (s[0xB2EA] != 0xFF && !(sa & 0x80) && s[0xB2EB] != 0xFF && !(sb & 0x80) && (sa == seat || sb == seat)) {
            battleTechRecHead(s, rom, rec, id);                   // CA9B-CAC5
            battleTechRecMp(s, rec, s[0xB2EA], battleTechCostK(rom, id, 0));   // CAC9-CAD3
            battleTechRecMp(s, rec, s[0xB2EB], battleTechCostK(rom, id, 1));   // CAD7-CAE1
            s[rec + 4] = (uint8_t)(0xF0 | ((sb == seat) ? sa : sb));           // CAE4-CAFA
            if (++n >= 6) break;                                  // CAFD-CB03 (the loop's RTS)
            rec += 7;
          }
        }
        bits = (bits << 1) & 0xFF;                                // CB12-CB15
        if (++sub >= 3) { sub = 0; bits = s[0x283E + (++pair)]; } // CB19-CB2B
      } }
    // C1/CCCB the triple: ids 66..74, learned = bit 7 of $284D + (id - 66); all three present (this seat need not be
    // one of them); the first that qualifies, at +0x7E, and no other (CDCE BRA RTS).
    { int rec = base + 0x7E;
      for (int id = 0x66; id < 0x75; id++) {
        if (!(s[0x284D + (id - 0x66)] & 0x80)) continue;
        battleTechParticipants(s, rom, id);
        int sa = battleTechSeatOf(s, s[0xB2EA]), sb = battleTechSeatOf(s, s[0xB2EB]), sc = battleTechSeatOf(s, s[0xB2EC]);
        if (s[0xB2EA] == 0xFF || (sa & 0x80) || s[0xB2EB] == 0xFF || (sb & 0x80) || s[0xB2EC] == 0xFF || (sc & 0x80)) continue;
        battleTechRecHead(s, rom, rec, id);                       // CD47-CD70
        battleTechRecMp(s, rec, s[0xB2EA], battleTechCostK(rom, id, 0));
        battleTechRecMp(s, rec, s[0xB2EB], battleTechCostK(rom, id, 1));
        battleTechRecMp(s, rec, s[0xB2EC], battleTechCostK(rom, id, 2));
        int hi = (sc == seat) ? sa : sc, lo = (sb == seat) ? sa : sb;   // CD9D-CDC7
        s[rec + 4] = (uint8_t)((hi << 4) | lo);
        break;
      } }
  }
  // CC/E755: the flags, then the three passes (singles, FC + duals, FD + the triple) into each seat's 20 entries.
  // $94D0..$95D1 were FF-filled by CC/E345; $9F25/$9F28 only ever get a 1 here (the battle boot's clears zero them).
  memset(s + 0x94D0, 0xFF, 0x102);                                // CC/E342-E349
  for (int seat = 0; seat < 3; seat++) { s[0x9F25 + seat] = 0; s[0x9F28 + seat] = 0; }
  for (int seat = 2; seat >= 0; seat--) {                         // CE755-CE77E
    int base = battleTechRecBase(rom, seat);
    if (!(s[base + 0x46] & 0x80)) s[0x9F25 + seat] = 1;
    if (!(s[base + 0x7E] & 0x80)) s[0x9F28 + seat] = 1;
  }
  int y[3];
  for (int seat = 0; seat < 3; seat++) {                          // CE786-CE7EA: singles, then FC
    int base = battleTechRecBase(rom, seat); y[seat] = battleTechListBase(rom, seat);
    for (int slot = 0; slot < 8; slot++)
      if (s[base + slot * 7] != 0xFF) { s[0x94D0 + y[seat]] = s[base + slot * 7]; s[0x9551 + y[seat]] = (uint8_t)slot; y[seat]++; }
    if (s[0x9F25 + seat]) s[0x94D0 + y[seat]++] = 0xFC;
  }
  for (int seat = 0; seat < 3; seat++) {                          // CE7F2-CE860: the duals, then FD
    int base = battleTechRecBase(rom, seat);
    for (int slot = 0x0A; slot < 0x10; slot++)
      if (s[base + slot * 7] != 0xFF) { s[0x94D0 + y[seat]] = s[base + slot * 7]; s[0x9551 + y[seat]] = (uint8_t)slot; y[seat]++; }
    if (s[0x9F28 + seat]) s[0x94D0 + y[seat]++] = 0xFD;
  }
  for (int seat = 0; seat < 3; seat++) {                          // CE869-CE8A8: the triple
    if (!s[0x9F28 + seat]) continue;
    int base = battleTechRecBase(rom, seat);
    s[0x94D0 + y[seat]] = s[base + 0x7E];
    if (!(s[base + 0x7E] & 0x80)) s[0x9551 + y[seat]] = 0x12;
  }
  for (int seat = 2; seat >= 0; seat--) {                         // CE8AA-CE8D0: $A02A, headers included, 0x14 at most
    int b = battleTechListBase(rom, seat), n = 0;
    while (n < 0x14 && s[0x94D0 + b + n] != 0xFF) n++;
    s[0xA02A + seat] = (uint8_t)n;
  }
  s[0x9916] = s[0x9917] = s[0x9918] = 0;                          // (CF/FB92-FB9C cleared $2D00..$ACEB before the setup)
  for (int seat = 2; seat >= 0; seat--) {                         // CE8D2-CE920: the cursor memory per character
    if (s[0x2980 + seat] & 0x80) continue;
    int yy = (s[0x2980 + seat] & 0x7F) * 4;
    if (s[0xA0D4]) s[0x9916 + seat] = s[0x2C7C + yy];
    if (!s[0xA0D5]) continue;
    s[0xA0D8 + seat] = s[0x2C7F + yy];
    s[0xA863 + seat] = s[0x2C7E + yy];
    s[0xA866 + seat] = s[0x2C7D + yy];
    int x = (s[0xA866 + seat] + s[0xA863 + seat] + battleTechListBase(rom, seat)) & 0xFF;
    if (s[0x2C7F + yy] != s[0x94D0 + x]) { s[0xA863 + seat] = 0; s[0xA866 + seat] = 0; }   // CE90E-CE91B
  }
  if (s[0xA0D5]) { s[0x95E6] = s[0x2C98]; s[0x95E5] = s[0x2C99]; }  // CE922-CE930
  for (int i = 0; i < 15; i++) s[0x96A4 + i] = s[0x29B0 + i];     // CE933-CE93C
  // CE941-CE978 (Y = 0..2, X += 5), every seat, present or not: $1D0C,Y / $1D23,Y from $96A4-$96A7,X (CE944-CE95D),
  // $1D7F,Y := 0F (CE960), $A4DC,Y := $96A8,X (CE965), $96DB,Y := 0 (CE96B). $1D0C..$1D7F are not written here: the
  // port keeps a combatant's $1D0C/$1D23 in h->mvLiveX/Y (battleMoveInit). battle_boot.md, "Source notes".
  for (int y = 0, x = 0; y < 3; y++, x += 5) {
    s[0xA4DC + y] = s[0x96A8 + x];                                 // CE965-CE968
    s[0x96DB + y] = 0;                                             // CE96B-CE96C
  }
}
// C1/12BC -- open the list: `$9EE7 = FF`, `STZ $A09A / $A099`, C1/0AD3's validity mask $1CDB[0..19] (0 for a header
// or an empty entry FB..FF, 1 for a tech) of the chooser's list, `$9615 = 1`, `$95DB = 1`, `STZ $A869`, `INC $A86A`.
// The cursor $95DF,seat and the scroll $95EB,seat are not reset.
static void battleTechOpen(CtBattleHost* h, int seat) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  s[0x9EE7] = 0xFF; s[0xA09A] = 0; s[0xA099] = 0;
  int b = battleTechListBase(rom, seat);
  for (int i = 0; i < 20; i++) { int v = s[0x94D0 + b + i]; s[0x1CDB + i] = (uint8_t)((v >= 0xFB) ? 0 : 1); }
  s[0x9615] = 1; s[0x95DB] = 1; s[0xA869] = 0; s[0xA86A]++;
  h->techOpen = 1;
}
// C1/103E -- a partner seat is unavailable when it is not in the ready queue ($A6D9 bit 7) or its queue entry's $A0D1
// (the tech lock) is set.
static int battleTechPartnerOff(const uint8_t* s, int p) {
  if (p < 0 || p > 2) return 1;
  int q = s[0xA6D9 + p];
  if (q & 0x80) return 1;
  return s[0xA0D1 + q] != 0;
}
// C1/0EE1 -- the grey pass over the chooser's three visible rows: sets (C1:100B) or clears (C1:0FFB) each record's +2
// bit 7, then `$A099 = 1` (C1:103D); returns the rows' greys in *rowGrey. With `strip` (the pass head's run, C1/0C40)
// each row's attribute `$94` also goes into the list's image (C1/100F-1029). battle_dual_triple_techs.md.
static void battleTechGreyPass(CtBattleHost* h, int seat, int* rowGrey, int strip) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  int mp[3];
  for (int k = 0; k < 3; k++) mp[k] = s[0x5E34 + k * 0x80] | (s[0x5E35 + k * 0x80] << 8);
  int base = battleTechListBase(rom, seat) + s[0x95EB + seat];
  for (int r = 0; r < 3; r++) {
    int grey = 0, e = s[0x94D0 + ((base + r) & 0xFF)];
    if ((e & 0xF0) == 0xF0) {                                     // a header
      if (e == 0xFC) grey = s[0xA6DE] < 2;
      else if (e == 0xFD) grey = s[0xA6DE] < 3;
    } else {
      int slot = s[0x9551 + ((base + r) & 0xFF)];
      if (slot != 0xFF) {
        int rec = battleTechRecBase(rom, seat) + slot * 7;
        if (s[rec + 3] != 0xFF && mp[0] < s[rec + 3]) grey = 1;   // C1/0F7E
        if (s[rec + 5] != 0xFF && mp[1] < s[rec + 5]) grey = 1;
        if (s[rec + 6] != 0xFF && mp[2] < s[rec + 6]) grey = 1;
        if (s[rec + 4] != 0xFF) {
          if (battleTechPartnerOff(s, s[rec + 4] & 0x0F)) grey = 1;
          if ((s[rec + 4] & 0xF0) != 0xF0 && battleTechPartnerOff(s, s[rec + 4] >> 4)) grey = 1;
        }
        if (s[0xA0D1 + seat]) grey = 1;
        if (s[rec] == 0x74 && s[0x1C48 + s[0xA0FF]] != 0x42) grey = 1;   // C1/0FE3-0FEF
        if (grey) s[rec + 2] |= 0x80; else s[rec + 2] &= 0x7F;    // C1:100B / C1:0FFB
      }
    }
    if (rowGrey) rowGrey[r] = grey;
    if (strip) {                                                  // C1/100F-1029: `LDX $84 / LDY #0012 / STA $A6E2,X`, the same
      int o = bsRom16(ROM_BS_CC(0xF39B) + r * 2);                 //   at $A722,X; $84 = CC/F39B[r] (C1/0F28-0F36)
      uint8_t at = grey ? 0x2D : 0x29;                            //   ($94: 29 at C1/0F38, 2D for a grey row C1/0F62 / 100B)
      for (int i = 0; i < 0x12; i++) { BS_W(s, 0xA6E2 + o + 2 * i, at); BS_W(s, 0xA722 + o + 2 * i, at); }
    }
  }
  s[0xA099] = 1;                                                  // C1:103D
}
// C1/0D4D -- the resolver: the entry under the cursor (CC/F38C[seat] + $95EB,seat + $95DF,seat); a header or an empty
// entry makes $9EE3-9 FF, a tech copies its 7-byte record.
static void battleTechResolve(CtBattleHost* h, int seat) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  int x = (battleTechListBase(rom, seat) + s[0x95EB + seat] + s[0x95DF + seat]) & 0xFF;
  int slot = s[0x9551 + x];
  if (slot == 0xFF) { for (int i = 0; i < 7; i++) s[0x9EE3 + i] = 0xFF; s[0xA7DB] = s[0xA7DD] = 0xFF; return; }
  int rec = battleTechRecBase(rom, seat) + slot * 7;
  for (int i = 0; i < 7; i++) s[0x9EE3 + i] = s[rec + i];
}
// C1/13F4 Down / C1/13AD Up over the list: `$80 = $95EB + $95DF` steps past the headers ($1CDB = 0) and stops at the
// count $A02A (down) or below 0 (up) without moving; the cursor never passes row 2 -- the window scrolls instead.
static void battleTechNav(CtBattleHost* h, int seat, int dir) {
  uint8_t* s = h->mem;
  int cur = s[0x95DF + seat], scr = s[0x95EB + seat], at = scr + cur, steps = 0;
  if (dir > 0) {
    do { steps++; at++; if (at >= s[0xA02A + seat]) return; } while (!s[0x1CDB + at]);   // C1/13F4-1417
    int c = cur + steps;
    while (c >= 3) { scr++; c--; }                                // C1/1418-1433
    s[0x95DF + seat] = (uint8_t)c; s[0x95EB + seat] = (uint8_t)scr;
  } else if (dir < 0) {
    do { steps++; at--; if (at < 0) return; } while (!s[0x1CDB + at]);                    // C1/13AD-13C4
    int c = cur - steps;
    if (c < 0 && scr == 0) return;
    while (c < 0) { scr--; c++; }
    s[0x95DF + seat] = (uint8_t)c; s[0x95EB + seat] = (uint8_t)scr;
  }
}

// The enemy side of C1/1F79, the target select's group handler (disasm/notes/battle_target_nav_order.md sec. 2): run at
// the select's open (C1/12B0 Att, C1/1369 tech) and first on every pass (C1/1561). `$9614` indexes the list
// (battleEnemyList), not an enemy slot; no entry lit (C1/1FCC-1FD9) -> `$9613 = FF`.
static int battleEnemyGroupStep(const uint8_t* s, uint8_t ef, const char** site) {
  int g = s[0x960D] & 0x7F;
  if (g >= 0x21) g = 0x20;                                       // C1/1FC1-1FC5
  int fwd = (ef & 0x09) != 0, back = !fwd && (ef & 0x06);
  if (!fwd && !back) return 0;
  switch (g) {
    case 0x0B: *site = fwd ? "217A" : "2188"; return 1;          // C1/2174-218B: both C1/27FA
    case 0x0D: *site = fwd ? "21C0" : "21CE"; return 1;          // C1/21BA-21D1
    case 0x0C: *site = fwd ? "2214" : "2222"; return 1;          // C1/220E-2225
    case 0x12: case 0x1A: *site = fwd ? "226B" : "2279"; return fwd ? 1 : -1;   // C1/2265-227C: 27FA / 2814
    case 0x0F: *site = fwd ? "2301" : "230F"; return fwd ? 1 : -1;              // C1/22FB-2312
  }
  return 0;
}
static int battleEnemyGroupHandled(int grp) {
  int g = grp & 0x7F;
  return g == 0x07 || g == 0x08 || g == 0x0A || (g >= 0x0B && g <= 0x0D) || g == 0x0F || g == 0x12 || g == 0x1A;
}
static void battleEnemyTargetPass(CtBattleHost* h, int step) {
  uint8_t* s = h->mem;
  int g = s[0x960D] & 0x7F;
  if (!battleEnemyGroupHandled(g)) { battleSelectOneHand(s); return; }   // (C1/1F86 and the handler's own count)
  int list[8], n = battleEnemyList(s, list);                     // C1/20A9 -> C1/2045 + C1/27C5
  if (step) battleTargetNav(s, step);                            // C1/27FA / C1/2814 (C1/282D: an entry at all)
  int cur = s[0x9614] < n ? list[s[0x9614]] : 0xFF;              // `$99C0[$9614]` (FF past the list's end)
  int set[11], m = 0, all = 1;
  if (g == 0x07) { all = 0; }
  else if (g == 0x08 || g == 0x0A) { for (int i = 0; i < n; i++) set[m++] = list[i]; }
  else if (cur == 0xFF) { m = 0; }
  else if (g == 0x0B || g == 0x0C) m = battleBandSet(h, s[0x95D5], cur, g == 0x0C, set, 11);   // C1/2191 / C1/222B
  else if (g == 0x0D) {                                          // C1/21D4-21E3: the seat holding char 03
    int c = 0;
    while (c < 3 && s[0x2980 + c] != 0x03) c++;
    if (c < 3) m = battleBandSet(h, c, cur, 0, set, 11); else all = 0;
  } else if (g == 0x12 || g == 0x1A) {                           // C1/227F-22A1
    s[0x9604] = 0; s[0x9605] = (uint8_t)cur; s[0x9607] = (uint8_t)(g == 0x1A ? 0x19 : 0x09);
    m = battleBuildHitSet(h, g, cur, set, 11);
  } else if (g == 0x0F && h->mvInited) {                         // C1/2315-2325 -> C1/2332
    s[0x9604] = 0; s[0x9605] = (uint8_t)cur;
    int y = BT_LIVEY(h, cur) & 0xFF, lo = y >= 0x20 ? y - 0x20 : 0, hi = y + 0x20 <= 0xFF ? y + 0x20 : 0xFF;
    set[m++] = cur;                                              // C1/239E `LDA $88 / STA $99C0`
    for (int i = 0; i < n; i++) {
      int yy = BT_LIVEY(h, list[i]) & 0xFF;
      if (list[i] != cur && yy >= lo && yy <= hi) set[m++] = list[i];   // C1/236B-2392
    }
  }
  s[0x960C] = (uint8_t)((g == 0x07) ? 0 : 0x80);                 // C1/1F83; C1/20BE / C1/216F / C1/27E8
  for (int i = 0; i < 12; i++) { s[0x99C0 + i] = 0xFF; s[0xA62D + i] = 0xFF; }   // C1/1F8F-1F9B
  if (!all) {                                                    // the list, and the cursor's entry lit (C1/207E)
    for (int i = 0; i < n; i++) s[0x99C0 + i] = (uint8_t)list[i];
    s[0xA62D] = (uint8_t)cur;
  } else {                                                       // the set, all of it lit (C1/27E8)
    for (int i = 0; i < m && i < 11; i++) { s[0x99C0 + i] = (uint8_t)set[i]; s[0xA62D + i] = (uint8_t)set[i]; }
  }
  battleTargetLitFlag(s);                                        // C1/1F80 + C1/1FCC-1FD9
}
// The pass's own walk (C1/15F9 -> C1/176C / C1/1786) also lights the entry it lands on: `STA $A62D`. A group whose
// handler set `$960C = 80` takes no walk (C1/15F4); the groups the port has no handler for (02 / 05 / 06 one entry,
// 09 / 18 `$960C = 80`) have none to take either.
static void battleEnemyTargetWalk(CtBattleHost* h, int dir) {
  uint8_t* s = h->mem;
  if (!battleEnemyGroupHandled(s[0x960D]) || (s[0x960C] & 0x80)) return;
  battleTargetNav(s, dir);
  int t = battleEnemyCursor(s);
  if (t >= 0) s[0xA62D] = (uint8_t)t;
}
// C1/1564: the pass's handler found nothing to light (`$9613` FF) -> C1/1569 `STZ $9614` and C1/1577's cancel tail,
// before B, A or the walk. Returns 1 when it cancelled.
static int battleEnemyTargetEmpty(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (!battleEnemyGroupHandled(s[0x960D]) || !(s[0x9613] & 0x80)) return 0;
  battleTargetCancel(h);
  battleTrace(h, "target-autocancel");
  return 1;
}
// The Tech submenu (battle_tech_slice.md sec. 2.3-2.6), shared by step F (tick edges) and the frozen menu pass (raw
// edges), like battleNav. `cur` = the choosing seat; $9609 = 0 while the list is up, 1 in target select.
static void battleTechSubmenu(CtBattleHost* h, int cur, int aE, int bE, int upE, int dnE, int lE, int rE, int step) {
  uint8_t* s = h->mem;
  if (!s[0xA86B]) s[0x95DB] = 1;                          // submenu open ($95DB = 1, sec. 2.2; 0 while stashed)
  // C1/10C6's order: the grey pass (C1/0EE1) and the resolver (C1/0D4D) run before the input (C1/1320), so a cursor
  // move reaches $9EE3-9 on the next pass (disasm/notes/battle_dual_triple_techs.md sec. 3). This runs inside the menu
  // pass (battleMenuPass, every 4th frame on the $993A request), after its head has run the same two.
  battleTechGreyPass(h, cur, NULL, 0);
  battleTechResolve(h, cur);
  h->techListN = s[0xA02A + cur]; h->techSel = s[0x95EB + cur] + s[0x95DF + cur];   // (host mirrors for the traces)
  if (s[0x9609] == 0) {                                    // --- navigating the tech list (C1/1320)
    if (aE) {                                             // A on a tech -> confirm (C1/1369)
      if (s[0xA099] && !(s[0x9EE5] & 0x80)) {             // grey (bit 7; a header's FF too) -> blocked
        h->pendTechId = s[0x9EE3];                        //   remember the tech through target select (-> commit)
        s[0x960D] = s[0x9EE4];                            //   sec. 2.5: target group = $9EE4 (0x12) -> open target select
        if (battleGroupPcSide(s[0x960D])) battlePcTargetOpen(h, cur);   // the PC side: its list, or the veto (C1/1379)
        else if (battleGroupCasterRadius(s[0x960D])) {          // the radius around a party member: its set, or the veto
          if (battleCasterRadiusBuild(h, cur)) { s[0xA4EE]++; s[0x9609] = 1; }   //   (C1/137C `LDA $9613 / BPL` -> C1/1381
                                                                //    STZ $9614; else C1/1386 INC $A4EE / INC $9609)
          else { s[0x9614] = 0; battleTrace(h, "target-veto"); }
        } else {
          battleEnemyTargetPass(h, 0);                          //   C1/1379: C1/1F79, the group's handler
          if (battleEnemyGroupHandled(s[0x960D]) && (s[0x9613] & 0x80)) {   //   C1/137C `LDA $9613 / BPL`
            s[0x9614] = 0; battleTrace(h, "target-veto");      //   C1/1381 STZ $9614: the select never opens
          } else { s[0xA4EE]++; s[0x9609] = 1; }                //   C1/1386 INC $A4EE / C1/1389 INC $9609
        }
        battleTechTrace(h, "tech-confirm", cur);
      } else battleTechTrace(h, "tech-grey-block", cur);   // A on a greyed tech = no-op (confirm blocked)
    } else if (bE) {                                      // C1/138F cancel: `$A6DF = FF`, the remembered cursor back
      battleHudChromeBase(s);                             //   C1/138F JSR C1/1C3A (not posted: the next head's post)
      h->techOpen = 0; s[0x95DB] = 0; s[0xA6DF] = 0xFF;
      s[0x95DF + cur] = s[0xA863 + cur]; s[0x95EB + cur] = s[0xA866 + cur];
      battleTechTrace(h, "tech-cancel", cur);
    } else if (upE || dnE) {                              // C1/13AD Up / C1/13F4 Down (headers skipped, 3-row window)
      battleTechNav(h, cur, dnE ? 1 : -1); battleTechTrace(h, "tech-nav", cur);
    }
  } else {                                                 // --- target select for the tech ($9609 == 1)
    int dir = (dnE || rE) ? 1 : (upE || lE) ? -1 : 0;
    if (battleGroupPcSide(s[0x960D])) {                    // the PC side: rebuilt every tick (C1/1561 -> C1/1F79)
      if (!battlePcTargetTick(h, cur, (aE || bE) ? 0 : dir)) return;   //   emptied / shrank -> silent cancel (C1/1564)
      if (dir && !aE && !bE) battleTrace(h, "target-nav");
    } else if (battleGroupCasterRadius(s[0x960D])) {        // C1/1561 JSR C1/1F79: rebuilt every pass, no cursor
      if (!battleCasterRadiusBuild(h, cur)) {                //   ($960C = 80); emptied -> C1/1569 the silent cancel
        battleTargetCancel(h); battleTrace(h, "target-autocancel"); return;
      }
    } else {                                               // C1/1561 JSR C1/1F79: the handler first, its own pad
      battleEnemyTargetPass(h, step);
      if (battleEnemyTargetEmpty(h)) return;                 //   C1/1564
      if (step) battleTrace(h, "target-nav");
      if (dir) { s[0xA4EE]++; battleEnemyTargetWalk(h, dir); battleTrace(h, "target-nav"); }   //   C1/15F9 (`$960C` clear):
                                                             //   C1/15FF / C1/160E INC $A4EE, then the walk
    }
    if (aE)      battleCommitPcAction(h, cur);             // sec. 2.6 confirm -> commit (carries pendTechId, closes submenu)
    else if (bE) { battleTargetCancel(h); battleTechTrace(h, "target-cancel", cur); }   // B -> back to the tech list
  }
}

// ---- Item command (disasm/notes/battle_item_slice.md) ----
// An item goes through the same confirm/dispatch split as an attack or a tech, with queue marker 0x40.
// The battle item staging $1580 (C1/CDFF-CE35 with FD/AF80 and FD/B01C; sec. 2.0): built once at battle entry, 256
// five-byte records that keep the inventory's gaps and order; the confirm's DEC $1583 changes this copy.
static void battleItemBuildList(CtBattleHost* h) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  memset(s + 0x1580, 0, 0x500);                                // C1/CDFF-CE09
  if (!rom) return;
  int rec = 0;                                                 // $04, the record's byte offset
  for (int fi = 0; fi < 0x100; fi++) {                         // $00 / $08
    int id = s[0x2400 + fi];
    if (!id) { rec += 5; continue; }                           // C1/CE1A -> FD/B01C
    s[0xAF23] = 0;                                             // FD/AF80
    int sub = id - 0xBC, b0 = (id >= 0xBC) ? CtRomByte(rom, 0x400000L, (long)(ROM_ITEM_BATTLE_TBL + sub * 3)) : 0;
    if (id < 0xBC || !(b0 & 0x80)) { s[0xAF23]++; continue; }  // FD/AFD9 / FD/AFF2 -> FD/B02B
    uint8_t* r = s + 0x1580 + rec;                             // FD/AFF6-B019
    r[0] = (uint8_t)id; r[1] = CtRomByte(rom, 0x400000L, (long)(ROM_ITEM_TGTGRP_TBL + sub)); r[2] = (uint8_t)(b0 & 0x7F); r[3] = s[0x2500 + fi];
    rec += 5;                                                  // FD/B01C
  }
}

// The Item submenu (battle_item_slice.md sec. 2.2-2.5), shared by step F and the frozen menu pass, like
// battleTechSubmenu. `cur` = the choosing seat; the list's cursor is the global $95E5; A confirms an item with count
// != 0 ($9F35 id, $960D group $1581, $9F36 slot*5) and opens target select.
static void battleItemSubmenu(CtBattleHost* h, int cur, int aE, int bE, int upE, int dnE, int lE, int rE) {
  uint8_t* s = h->mem;
  if (!s[0xA86B]) s[0x95DB] = 2;                            // submenu open ($95DB = 2, sec. 2.2; 0 while stashed)
  // C1/143D, one key per pass in this order: A (C1/1498), B (C1/14DB), Up|Left (C1/14EC), Down|Right (C1/1502), L
  // (C1/151C) and R (C1/1537) -- `lE` / `rE` here are the shoulder buttons. The cursor is $95E5, the row in the three-row
  // window (0..2), over $95E6, the window's top record (0..FA): Up on row 0 scrolls the window up one (C1/17A1), Down on
  // row 2 down one (C1/17BF, not past FA), L pages it down three (to FA at most), R up three (to 0).
  if (s[0x9609] == 0) {                                      // --- navigating the item list
    if (!aE && !bE && (upE || dnE || lE || rE)) {
      if (upE) {                                             // C1/14EC-14FF
        if (!s[0x95E5]) {                                    //   row 0: C1/17A1 -- up one unless at the top, and the
          if (s[0x95E6]) s[0x95E6]--;                        //   list redrawn (C1/095D) either way
          bsItemScrollRedraw(s, s[0x95E6]);
        }
        if (s[0x95E5]) s[0x95E5]--;
      } else if (dnE) {                                      // C1/1502-1519
        if (s[0x95E5] == 2) {                                //   row 2: C1/17BF -- down one (redrawn) below FA; the
          if (s[0x95E6] < 0xFA) { s[0x95E6]++; bsItemList(s, s[0x95E6]); }   //   `$991F / $9920 := FF` either way
          s[0x991F] = 0xFF; s[0x9920] = 0xFF;
        }
        if (s[0x95E5] < 2) s[0x95E5]++;
      } else if (lE) {                                       // C1/151C-152C (8-bit: FA at or past FA, or a wrap to 00)
        uint8_t t = (uint8_t)(s[0x95E6] + 3); if (t >= 0xFA || t == 0) t = 0xFA;
        s[0x95E6] = t; bsItemScrollRedraw(s, t);             //   C1/1531 JSR C1/17D1
      } else {                                               // C1/1537-1540
        s[0x95E6] = (uint8_t)(s[0x95E6] >= 3 ? s[0x95E6] - 3 : 0);
        bsItemScrollRedraw(s, s[0x95E6]);                    //   C1/1545 JSR C1/17B3
      }
      battleItemTrace(h, "item-nav");
    }
    if (aE) {                                               // A on an item -> confirm (resolver C1/1498)
      int x = ((s[0x95E6] + s[0x95E5]) & 0xFF) * 5;          //   C1/1498-14AA: record $95E6 + $95E5 (8-bit), x5 (C1/0089)
      if (!(s[0x1582 + x] & 0x80) && s[0x1583 + x]) {        //   C1/14AC-14B4: `$1582,X BMI` / `$1583,X BEQ` -> nothing
        h->pendItemId = s[0x1580 + x]; h->pendItemSlot = x / 5;   // remember through target select -> commit
        s[0x9F35] = s[0x1580 + x];                           //   C1/14B6: $9F35 = item id ($1580,X)
        s[0x960D] = s[0x1581 + x];                           //   C1/14BC: $960D = target group ($1581,X; Tonic 0x80)
        s[0x9F36] = (uint8_t)x; s[0x9F37] = (uint8_t)(x >> 8);   //   C1/14C2 `STX $9F36`: the record's offset
        if (battleGroupPcSide(s[0x960D])) battlePcTargetOpen(h, cur);   //   the PC list, or the veto (C1/14C5): Revive
        else { s[0xA4EE]++; s[0x9609] = 1; h->itemTgtSel = cur; }   //   with nobody fallen never opens -- nothing is spent
                                                             //   (C1/14D2 INC $A4EE / C1/14D5 INC $9609)
        battleItemTrace(h, "item-confirm");
      } else battleItemTrace(h, "item-count-block");         // an empty record or a spent stack: nothing (sec. 2.4)
    } else if (bE) {                                         // sec. 2.5 cancel (C1/14DB-14E9): C1/1C3A, `$9920 := FF`
      battleHudChromeBase(s);
      h->itemOpen = 0; s[0x95DB] = 0; s[0xA6DF] = 0xFF; s[0x9920] = 0xFF; battleItemTrace(h, "item-cancel");
    } else if (!upE && !dnE && !lE && !rE && s[0xA0D0]) {     // C1/148D -> C1/154B: the list redrawn on request
      bsItemScrollRedraw(s, s[0x95E6]); s[0xA0D0] = 0;
    }
  } else {                                                   // --- target select for the item ($9609 == 1)
    // battle_items_nonhp.md sec. 0.5: outside the PC-side groups the cursor walks the present seats ($2980 bit 7
    // clear), Down/Right +1, Up/Left -1. Not ported: the group -> selectable set rule (alive only, or fallen only for
    // Revive); the cursor walks every present seat.
    int dir = (dnE || rE) ? 1 : (upE || lE) ? -1 : 0;
    if (battleGroupPcSide(s[0x960D])) {                      // C1/1561: the list rebuilt, the cursor an index into it
      if (!battlePcTargetTick(h, cur, (aE || bE) ? 0 : dir)) return;   //   (disasm/notes/battle_target_select_pc_side.md)
      if (dir && !aE && !bE) battleItemTrace(h, "target-nav");
    } else if (dir) {
      s[0xA4EE]++;                                           //   C1/15FF / C1/160E INC $A4EE
      for (int i = 0; i < 3; i++) { int n = (((h->itemTgtSel + dir * (i + 1)) % 3) + 3) % 3;
        if (!(s[0x2980 + n] & 0x80)) { h->itemTgtSel = n; break; } }   // first present seat in the nav direction
      battleItemTrace(h, "target-nav");
    }
    if (aE)      battleCommitPcAction(h, cur);               // sec. 2.5 confirm -> commit (consume $1583, queue 0x40)
    else if (bE) { battleTargetCancel(h); battleItemTrace(h, "target-cancel"); }   // B -> back to the item list
  }
}

// ---- Pad latch and menu pass (disasm/notes/battle_menu_pass.md) ----
// The NMI, every frame: C2/84D2 decodes the held word $F8 (the previous frame's auto-read, h->joyAutoRead), then
// CD/0340 (battlePadLatch) ORs the presses into $EE/$EF. The menu pass, every fourth frame ($993A): C1/1153's handlers
// take one key per pass (battleMenuPassKey) and all leave through C1/179C `STZ $EE / STZ $EF`.
static int battleBootIntro(const CtBattleHost* h);
static void battleOpenAction(CtBattleHost* h, int atk, int reactive);
// C1/ACF2 -- the action header of an enemy's command: `$AE90 = 0`, `$AE91 = $B18B`, `$AE92 = $AEE3`, `$AE93 = $AEE4`.
// The turn (C1/8DA4) calls it once the op's handler has returned, after an enemy tech's name box (C1/9B2A-9B35, whose
// CD/0295 waits run inside the handler), so on the frame C1/4058 starts, not at the decode (C1/99BE / C1/9A3D write
// $AEE4 only). disasm/notes/battle_ai_interp.md sec. 21.
void battleAiActionHeader(uint8_t* s) {
  s[0xAE90] = 0; s[0xAE91] = s[0xB18B]; s[0xAE92] = s[0xAEE3]; s[0xAE93] = s[0xAEE4];   // C1/ACF2-AD05
}
static uint16_t battlePadWord(CtBattleHost* h, int script, int absMode) {
  uint16_t hw = h->joyAutoRead;
  if (script) {
    char b = battleScriptBtn((absMode ? h->frames : h->frames - battleBootIntro(h) - 1) - 1);
    hw |= (uint16_t)((b == 'a') ? 0x0080 : (b == 'b') ? 0x8000 : (b == 'u') ? 0x0800 : (b == 'd') ? 0x0400
                   : (b == 'l') ? 0x0200 : (b == 'r') ? 0x0100
                   : (b == 'L') ? 0x0020 : (b == 'R') ? 0x0010 : 0);          // L / R: the shoulders ($EE 20 / 10)
  }
  unsigned m = h->holdBtnPrev; h->holdBtnPrev = battleHoldBtnMask(h);
  hw |= (uint16_t)((m & 0xF0) | ((m & 0x0F) << 12));
  return hw;
}
// CD/0340-0398 (16-bit A from D0342 to D038C).
static void battlePadLatch(CtBattleHost* h, uint16_t f8) {
  uint8_t* s = h->mem;
  uint16_t prev = (uint16_t)(s[0xCC99] | (s[0xCC9A] << 8));      // D0342 LDA $CC99 / STA $CC97
  uint16_t out;
  s[0xCC99] = (uint8_t)f8; s[0xCC9A] = (uint8_t)(f8 >> 8);       // D0348 LDA $F8 / STA $CC99
  if (!(prev | f8)) {                                            // D034D ORA $CC97 / BNE ->D035D
    out = 0; s[0xCC9B] = 0x0F; s[0xCC9C] = 0x00;                 // D0352 STA $CC97 / LDA #000F / STA $CC9B
  } else if (!(prev & f8)) {                                     // D035D LDA $CC97 / AND $CC99 / BNE ->D0373
    out = (uint16_t)(~prev & f8);                                // D0365 EOR #FFFF / AND $CC99 / STA $CC97
  } else {
    uint16_t c = (uint16_t)((s[0xCC9B] | (s[0xCC9C] << 8)) - 1); // D0373 DEC $CC9B
    s[0xCC9B] = (uint8_t)c; s[0xCC9C] = (uint8_t)(c >> 8);
    if (c) out = (uint16_t)(~prev & f8);                          //   BNE ->D0365
    else { s[0xCC9B] = 1; s[0xCC9C] = 0; out = f8; }              // D0378 LDA #0001 / STA $CC9B / LDA $CC99 / STA $CC97
  }
  s[0xCC97] = (uint8_t)out; s[0xCC98] = (uint8_t)(out >> 8);
  s[0x00EE] |= (uint8_t)out; s[0x00EF] |= (uint8_t)(out >> 8);  // D0384 LDA $CC97 / ORA $EE / STA $EE
  if (out & 0x80) s[0xCC9B] = 0x18;                              // D038E LDA $CC97 (8-bit) / BPL / LDA #18 / STA $CC9B
}
// C1/1153's handlers: the key each one acts on, in its own order, then C1/179C. $EE = A 80, X 40, L 20, R 10, B 08|02,
// Y 01, Select 04; $EF = Up 08, Down 04, Left 02, Right 01 (the default config, battle_ui_sfx_sites.md 2.4).
typedef struct { int a, b, up, dn, l, r, step; const char* stepSite; } BattleMenuKey;
static BattleMenuKey battleMenuPassKey(CtBattleHost* h, int cur) {
  uint8_t* s = h->mem;
  BattleMenuKey k = { 0, 0, 0, 0, 0, 0, 0, 0 };
  uint8_t ee = s[0x00EE], ef = s[0x00EF];
  if (cur < 0) {                                                 // C1/1157 `LDA $95D5 / BPL` else C1/179C
  } else if (s[0x9609]) {                                        // C1/1561, the target
    k.step = battleEnemyGroupStep(s, ef, &k.stepSite);           //   JSR C1/1F79 first: a handler's own pad
    if (ee & 0x08) k.b = 1;                                      //   C1/156E cancel
    else if (ee & 0xC0) k.a = 1;                                 //   C1/15E8 A or X -> C1/161A
    else if (!(s[0x960C] & 0x80)) {                              //   C1/15F4
      if (ef & 0x05) k.dn = 1;                                   //   C1/15F9 Down|Right -> C1/176C
      else if (ef & 0x0A) k.up = 1;                              //   C1/1608 Up|Left -> C1/1786
    }
  } else if (h->techOpen || h->itemOpen) {                       // C1/1320 (tech) / C1/143D (item)
    if (ee & 0x80) k.a = 1;                                      //   C1/132E / C1/143D
    else if (ee & 0x08) k.b = 1;                                 //   C1/133A / C1/1449
    else if (ef & 0x0A) k.up = 1;                                //   C1/1346 `BIT #08 / BNE / AND #02`
    else if (ef & 0x05) k.dn = 1;                                //   C1/1356 `BIT #04 / BNE / AND #01`
    else if (h->itemOpen && (ee & 0x20)) k.l = 1;                //   C1/1475 -> C1/151C (the item list only: L)
    else if (h->itemOpen && (ee & 0x10)) k.r = 1;                //   C1/1481 -> C1/1537 (R)
    // (C1/148D's `$A0D0` arm, C1/154B, only redraws the window: the port draws it from $95E6 every frame)
  } else {                                                       // C1/1184, the command row
    if (s[0xA0D4] && (ee & 0x40)) {                              //   C1/118F-11A5: X = Att at once (INC $A114,
      s[0xA114]++; s[0x95DC + cur] = 0; k.a = 1;                 //   $95DC,X := 0, JMP C1/127B)
    }
    else if (ef & 0x02) k.l = 1;                                 //   C1/11A8 -> C1/11E1
    else if (ef & 0x08) k.up = 1;                                //   C1/11B1 -> C1/1250
    else if (ef & 0x04) k.dn = 1;                                //   C1/11BD -> C1/1264
    else if (ef & 0x01) k.r = 1;                                 //   C1/11C9 -> C1/1218
    else if (ee & 0x80) k.a = 1;                                 //   C1/11D2 -> C1/127B
  }
  s[0x00EE] = 0; s[0x00EF] = 0;                                  // C1/179C
  return k;
}
// C1/1153's handlers on that key. `cur` = the chooser (the queue head, $95D5).
static void battleMenuInput(CtBattleHost* h, int cur, BattleMenuKey k, const char* pass) {
  uint8_t* s = h->mem;
  if (cur < 0) return;
  // The Wait gate is set by the pass from the $95DB it finds, before any key is handled: `LDA $9609 / BEQ ->1167 /
  // JMP C1/1561` (target select: $99E0 untouched), then C1/1167 `LDA $95DB / BEQ ->1184`: 1 or 2 (a list open)
  // `LDA $99E1 / STA $99E0`, 0 (the command row) C1/1187 `STZ $99E0`. So the pass that opens a list still clears it,
  // and the gate rises on the next pass.
  if (s[0x9609] == 0) s[0x99E0] = s[0x95DB] ? s[0x99E1] : 0;    // C1/116A-1187
  if (k.step) battleUiBlip(h, k.stepSite, pass);                // C1/1561 -> C1/1F79: the group handler's C1/1B55
  battleUiBlipDispatch(h, k.a, k.b, k.up, k.dn, k.l, k.r, pass);   // C1/1B55 inside each handler, before its work
  if (!h->techOpen && !h->itemOpen && s[0x9609] == 0 && (k.l || k.r)) {   // C1/11E1 / C1/1218: the ready-PC switch
    battleCursorCycle(s, k.r ? 1 : -1);                          //   (DEC / INC $A6DD, cyclic, skipping the empty)
    int old = s[0x95D5]; cur = battleQueueHead(s);
    if (cur >= 0 && old < 3) {                                   // C1/11FE-1215 (X = the new seat, Y = $95D5): with no
      if (!s[0xA0D4]) s[0x95DC + cur] = s[0x95DC + old];         //   cursor memory the new seat takes the old one's row,
      else s[0x95DC + old] = s[0x9916 + old];                    //   with it the old seat's row goes back to its memory
    }
    // (`$95D5` is not written here: the next pass's C1/0C4E rebuild does it -- battleMenuPassHead)
    battleTrace(h, "ready-switch");
    return;                                                      //   JMP C1/179C
  }
  if (h->techOpen) {                                             // C1/1320 + its target select
    battleTechSubmenu(h, cur, k.a, k.b, k.up, k.dn, k.l, k.r, k.step);
  } else if (h->itemOpen) {                                      // C1/143D + its target select
    battleItemSubmenu(h, cur, k.a, k.b, k.up, k.dn, k.l, k.r);
  } else if (s[0x9609] == 0) {                                   // C1/1184, the command row
    s[0x95DB] = 0;
    int oldCur = s[0x95DC + cur];
    battleNav(h, cur, k.up, k.dn, 0, 0);                         // C1/1250 / C1/1264 (the repeat is CD/0340's)
    if (k.up || k.dn) s[0xA43F]++;                               // C1/125E / C1/1275 `INC $A43F`: the next head's C1/0872
    if (s[0x95DC + cur] != oldCur) battleTrace(h, "cursor");
    if (k.a) s[0xA0D7] = 0xFF;                                   // C1/127B `LDA #FF / STA $A0D7`
    if (k.a && s[0x95DC + cur] == 0) {                                 // C1/127B -> C1/129C: Att opens the target select
      s[0xA43F] += 2;                                            //   C1/12A2 / C1/12A5 `INC $A43F` twice (the hand goes)
      int tgt = battleFirstEnemy(s);
      if (tgt >= 0) {
        battleTargetMsgPost(h, 0xFF, 0x0B);                      //   C1/129C `LDA #FF / JSL CD/002D`: the latch reset
        s[0x9609] = 1;                                           //   C1/12B6 INC $9609
        s[0x960D] = 7;                                           //   C1/12A8 `LDA #07 / STA $960D`
        battleEnemyTargetPass(h, 0);                             //   C1/12B0 JSR C1/1F79 (C1/1F83 `STZ $960C`, C1/20A9)
        s[0xA4EE]++;                                             //   C1/12B3 INC $A4EE: the hand has a new place
        battleTrace(h, "target-select");
      } else battleOpenAction(h, cur, 0);                        //   (no enemy at all: never in a measured fight)
    } else if (k.a && s[0x95DC + cur] == 1) {                    // C1/12BC: the Tech list, behind $A0A7 bit 0
      if (!(s[0xA0A7] & 1)) {
        bsTechBuild(s);                                          //   C1/12D1 JSR C1/0A88: $99E3 (the next head posts the list)
        // C1/12C3-12E7 and no more: `$9EE7` = FF, `STZ $A09A / STZ $A099`, C1/0A88, C1/0AD3, `$9615` = `$95DB` = 1,
        // `STZ $A869 / INC $A86A`. The grey pass C1/0EE1 and the resolver C1/0D4D are the NEXT pass head's (C1/0C40 /
        // C1/0C83). battle_dual_triple_techs.md, "Source notes".
        battleTechOpen(h, cur);
        battleTechTrace(h, "tech-open", cur);
      }
    } else if (k.a && s[0x95DC + cur] == 2) {                    // C1/12ED: the Item list
      if (!s[0xA0A7]) {                                          //   `LDA $A0A7 / BNE` (the whole byte, not bit 0)
        s[0xA09A] = 0;                                           //   C1/12F2
        h->itemOpen = 1; s[0x95DB] = 2;                          // the list opens at `$95E6` (C1/12FA,
        s[0x9615] = 2;                                           //   C1/095D): $95E5/$95E6 are not cleared here
        bsItemList(s, s[0x95E6]);                                //   C1/12FF JSR C1/095D: the list's image,
        bsPost(s, 0x0E80);                                       //   C1/1302 JSL CF/FD6A: posted by the key itself,
        for (int i = 0; i < 0x180; i++) s[0x0B40 + i] = (uint8_t)bsRom8(ROM_BS_D1(0x5BD0) + i);   // C1/1306-1313: its frames
        s[0x99E2]++;                                             //   C1/1315 `INC $99E2`
      }
      battleItemTrace(h, "item-open");
    }
  } else {                                                       // C1/1561, the Att's target select
    battleEnemyTargetPass(h, k.step);                            //   JSR C1/1F79 (07: C1/20A9, no pad of its own)
    if (battleEnemyTargetEmpty(h)) return;                       //   C1/1564: nothing lit -> the cancel tail
    int dir = k.dn ? 1 : k.up ? -1 : 0;                          //   C1/176C next / C1/1786 previous
    if (dir) { s[0xA4EE]++; battleEnemyTargetWalk(h, dir); battleTrace(h, "target-nav"); }   // C1/15FF / C1/160E INC $A4EE
    if (k.a) battleCommitPcAction(h, cur);                       //   C1/161A: the confirm (queued; the dispatch runs it)
    else if (k.b) { battleTargetCancel(h); battleTrace(h, "target-cancel"); }   // C1/1577
  }
}
static void battleMenuPassHead(CtBattleHost* h);
static void battleMenuPassTail(CtBattleHost* h, const CtBattleOamEntry* b1115);
// One pass: C1/0C2D (the tech list's grey pass, resolver and description), C1/1153 (the key), C1/17DD (the bracket and
// the target's name box). The waits' passes (C1/10E3, C1/10FA; pass "frozen" here) also `STZ $E5` after their
// `STZ $993A` (C1/10E8-10EB, C1/10FF-1102). battle_menu_pass.md, "Source notes".
void battleMenuPass(CtBattleHost* h, int masha, const char* pass) {
  uint8_t* s = h->mem;
  battleQueueBoxMove(s);                                         // C1/10CE / 10ED / 1104 JSR C1/1B67
  battleMenuPassHead(h);
  int cur = battleQueueHead(s);
  if (masha && cur >= 0) s[0x00EE] |= 0x80;
  CtBattleOamEntry b[4];                                         // C1/1157-1167: a chooser and no target select -> C1/1115,
  int w1115 = !(s[0x95D5] & 0x80) && !s[0x9609] && battleBracketPlace(h, s, b);   //   before the key
  BattleMenuKey k = battleMenuPassKey(h, cur);
  battleMenuInput(h, cur, k, pass);
  battleMenuPassTail(h, w1115 ? b : NULL);
}

// The min-1 damage floor (battle_gato_moveset.md sec. C.1/F.1): C1/DCF0-DCF9 in the variance wrapper C1/DCB9, which
// both physical and tech damage go through. After the variance + bonus add, a damage of 0 becomes 1 (`LDX $AD89 /
// BNE keep ; INX / STX $AD89`); GATO's power-0 song gets its 1 here. It applies before the crit doubling (C1/ED9A).
int battleDamageFloor(int dmg) { return dmg < 1 ? 1 : dmg; }   // C1/DCF0-DCF9
// C1/C02A, the enemy damage-bonus scale. Entered with A 8-bit = the stat (high byte 0); `REP #20 / XBA` makes it
// v = stat << 8, then Y = (v>>2) - (v>>5) - (v>>6) - (v>>9) - (v>>10), and `AND #FF00 / XBA / STA $30` keeps the integer
// part. That is about stat/5 (0.200195), but kept as the shift chain: the truncation differs from `stat/5`.
// No borrow is possible (the subtrahends sum to ~0.05*v).
int battleEnemyBonusScale(int stat) {
  unsigned v = ((unsigned)(stat & 0xFF) << 8) & 0xFFFFu;          // 1C02C XBA
  unsigned y = ((v >> 2) - (v >> 5) - (v >> 6) - (v >> 9) - (v >> 10)) & 0xFFFFu;
  return (int)((y & 0xFF00u) >> 8);                                // 1C059 AND #FF00 / 1C05C XBA -> $30
}
// The physical to-hit roll (disasm/notes/battle_miss_evade.md sec. 1): the D306 executor's D174 -> DE9E -> DEF0 ->
// DC64 chain, drawn on the main $26 stream every time (C1/DC92, C1/DC99).
// ---- Software multiply and divide (C1/C90B, C1/C92A; same note, "The software multiply and divide") ----
// Ported as routines, not C arithmetic: they change five direct-page words and C1/DC64 chains them.
// C1/C90B, 16-step shift-add multiply, $28 x $2A -> $2C (low) / $2E (high). It destroys $2A. Returns the carry out.
int battleMul16(uint8_t* s, int c) {
  int a28 = s[0x28] | (s[0x29] << 8);
  int a2A = s[0x2A] | (s[0x2B] << 8);
  int a2C = 0, a2E = 0;                                       // C910 / C912
  for (int i = 0; i < 16; i++) {                              // C90D LDX #0010
    { int b = a2A & 1; a2A = (a2A >> 1) | (c << 15); c = b; } // C914 ROR $2A
    if (c) {                                                  // C916 BCC ->C91F
      int sum = a28 + a2E;                                    // C918 CLC / LDA $28 / ADC $2E
      a2E = sum & 0xFFFF; c = (sum > 0xFFFF) ? 1 : 0;         // C91D STA $2E, carry out
    }
    { int b = a2E & 1; a2E = (a2E >> 1) | (c << 15); c = b; } // C91F ROR $2E
    { int b = a2C & 1; a2C = (a2C >> 1) | (c << 15); c = b; } // C921 ROR $2C
  }
  s[0x2A] = (uint8_t)a2A; s[0x2B] = (uint8_t)(a2A >> 8);
  s[0x2C] = (uint8_t)a2C; s[0x2D] = (uint8_t)(a2C >> 8);
  s[0x2E] = (uint8_t)a2E; s[0x2F] = (uint8_t)(a2E >> 8);
  return c;                                                   // C926 TDC / C927 SEP #20 / C929 RTS
}

// ---- Action feedback: the deferred action window (battle_actionfx.md item 1, part 2) ----
// On dispatch the damage is computed and a window opens ($95DB = 1); at the strike frame it applies; at the window end
// the actor's timer reloads (C1/BCEB) and $95DB clears. Offsets are render frames.
// ---- The arrival-anchored PC physical (disasm/notes/battle_pc_attack_sequencing.md sec. 4) ----
// Op 0x18 (walk to target) parks the CE script thread until the stop probe (C1/55FE -> C1/5603), so the constants
// below count from the arrival, except the first three (from dispatch). They are observed constants.
#define CT_PC_ACT_PREROLL     21  /* dispatch ($A013 <- 1) -> the first CE-script op advance (observed: 21, twice 22;
                                     the C1/4310 track-loader/sheet staging is the stage-1 streamer boundary) */
#define CT_ACT_PREROLL_ST3    33  /* ...and the pre-roll when the action's config asks for the third staging
                                     upload ($987C != #FF -> C1/4857 `JSL CD0018` runs). Observed (33, once 32).
                                     See battleActStage3. */
#define CT_PC_ATK_ARM         22  /* dispatch -> `02 06` run armed + `18 03` walk armed ($A15B=1)  [PREROLL+1] */
#define CT_PC_ATK_SWING_P0     3  /* arrival -> strike window entry 0 published (the `03 31` play-once arms at
                                     arrival+2, C1/4E22 $A124<-1) */
#define CT_PC_ATK_FLASH       19  /* arrival -> the victim block's `69 00` hurt flash on (CE/D428) */
#define CT_PC_ATK_POSE_RECOV  45  /* arrival -> recover window entry 1 published */
#define CT_PC_ATK_RET_STEP0   49  /* arrival -> the first `98 02 19` travel frame at +4 px/f (the op is first
                                     visited, and parks, at +47/48) */
#define CT_PC_ATK_SETTLE       2  /* retEnd -> recover window entry 0 */
#define CT_PC_ATK_IDLE        19  /* retEnd -> the idle window resumes (fxAtkPose = -1) */
#define CT_PC_ATK_SPANEND    102  /* arrival -> $A013 <- 0: spanEnd = popup + CT_FX_POPUP_LIFE (58) + CT_ACT_TAIL_PC (5),
                                     popup = arrival + 30 + play05(victim), play05 = the run length of the victim
                                     block's `03 05` play-once at CE/D433. 102 is the play05 = 9 case. Not ported:
                                     reading play05 from the victim's pose script (battle_animeng_script.md); other
                                     victims keep a +-4 f residual. */
#define CT_CRONO_ATK_IDX0  7    // ctCronoAttackTraj index at rel 0 (only the pre-init / no-host fixtures still use
                                //   the baked table)
#define CT_CRONO_STRIKE    29   // rel: swing start -> strike (A2.1 A4 onset). Crono's physical uses CT_PC_ATK_FLASH;
                                //   this is the fallback when no arrival is known (pre-init host / un-armed route).
#define CT_MARLE_STRIKE    67   // rel: dispatch -> strike (battle_actionfx.md ADD-MA.4: CT_MARLEATK_STRIKE_F -
                                //   CT_MARLEATK_TRAJ_F0)
#define CT_CRONO_WINDOW    79   // rel: swing start -> snap to idle (A2.1), the animation length; the action window
                                //   itself is the longer $A013 span (sec. I, h->actSpan / CT_SPAN_*).
// ---- The crit is arrival-anchored too (disasm/notes/battle_crit_timeline.md sec. 5) ----
// Crono's crit runs the bank-CE base script CE/03CC (role-0 track CE/03DC): the leap `1E 2B` (CE/D795), two slashes,
// the return `1E 2A` (CE/D776). Offsets count from the leap arrival A = CT_CRONO_CRIT_LEAP0 + dom/4; R = the last
// return-travel frame. Only arrival-clock quantities may be written as A+N (the pose publications ride an anim clock
// that re-syncs at CE/03EB).
#define CT_CRONO_CRIT_STRIKE 20 // A -> beat-A strike (the screen wash peaks at A+22: this + the 2-frame render lag).
                                //   Note: not the slash-1 pose at A+19; the event and the pose are on different clocks.
#define CT_CRONO_CRIT_LEAP0  23 // dispatch -> the leap's first travel frame (the windup pose onset); Crono holds
                                //   home through the pre-leap idle hold.
#define CT_CRONO_CRIT_RET_ARM  92 // A -> `98 02 19` armed (IP CE/D781)
#define CT_CRONO_CRIT_RET_GAP   2 // arm -> the first position change
#define CT_CRONO_CRIT_SNAP_HOLD 8 // R -> the `1B 19` snap
#define CT_CRONO_CRIT_SPANEND 146 // A -> $A013 <- 0; = A+83 (the `50` popup birth) + 58 + 5.
#define CT_CRONO_CRIT_STRIKE2 59 // A -> beat B (the second slash): the slash-2 strike pose. Flash only (no re-strike).
// GATO (A3.1, rear-up and claw swipe): the rear-up starts at dispatch (rel 0) and holds ~49 f; the flash lands on the
// target at rel 27; GATO returns to idle at rel 49. field.c draws the held rear-up. Not ported: the claw-swipe tile
// stream (0x80-0x9F), the anim-engine boundary (only kf8's frame is baked).
#define CT_GATO_STRIKE     27   // rel: rear-up start -> flash on Crono (A3.1)
// CT_GATO_WINDOW (rel: rear-up start -> return to idle, A3.1) is declared in battle.h: the shared length an enemy's
// action animates before it idles, also used by field.c's Hetake leap-arc render (battle_scenario2.md T1.4).
// ---- The $A013 action-freeze span (battle_loop.md sec. I; battle_span_emergence.md sec. 0.2) ----
// The `$9876`-gated loop C1/4090 runs the interpreter C1/4CA2 once a frame; span = WINDUP + POPUP (CT_FX_POPUP_LIFE) +
// TAIL (CT_ACT_TAIL_*). The windup is not ported, so the totals are pinned per `$9877` (set at dispatch: PC C1:43FF,
// GATO C1/44AF; battleActionSpan). The HP lands on the span's last frame (C1:ED1A).
#define CT_SPAN_PC_NORMAL  125  // $9877=0x00 (Crono melee, C1:4340 close) / 0x03 (Marle close melee,
                                //   battle_polish3.md sec. 3.1): the dist^2 <= 40^2 close variant.
#define CT_SPAN_PC_RANGED  137  // $9877=0x02 -> CD/5FF0[0x02]=CD/6E83: Marle's ranged crossbow (dist^2 > 40^2,
                                //   battle_polish3.md sec. 3.1; the same damage as her close 0x03, anim/span only).
#define CT_SPAN_PC_RANGED_CRIT 146 // $9877=0x0F -> CD/5FF0[0x0F]=CD/7164: Marle's crit crossbow (battle_crit.md sec. C,
                                //   battle_span_emergence.md sec. 4.5; range independent). 0x0F = CD/400E[1]; no
                                //   whole-screen flash (sec. C.3).
#define CT_SPAN_PC_CRIT    177  // $9877=0x01 -> CD/5FF0[0x01]=CD/6E4A: Crono's crit anim (battle_crit.md sec. C).
#define CT_SPAN_GATO_A     157  // $9877=0x31 (C1:44BB, $AE93==0, first turn), sec. I
#define CT_SPAN_GATO_B     224  // $9877=0x34 (C1:44E7, $AE93!=0, later turns). Note: the reconstruction is a range,
                                //   222-226 (windup 157..161, the flurry's pose/mover residual, + 58 + 7;
                                //   battle_span_emergence.md sec. 0.2 vs sec. 4.2). 224 is the midpoint, kept until
                                //   the windup emerges; the dossier does not support pinning 226.
#define CT_SPAN_GATO_SPEC  311  // $9877=0x10 (C1:469A, GATO's song / special), sec. I. Not reached in a mash fight.
#define CT_SPAN_ENEMY_AVG  202  // other enemies (no per-attack $9877 pin): the GATO spans' average (157+226+222)/3,
                                //   pinned as the copyFreeze spans are.
#define CT_SPAN_PC_TECH_CYCLONE 313 // battle_tech_slice.md sec. 3.3: Cyclone's span (windup 227 + popup 58 + tail 28,
                                //   the multi-target tail). Pinned per tech: the CD/45A6 -> CD/5EF0 -> bank-CE script's
                                //   playAnim playback is the sprite-streamer boundary (T3).
#define CT_SPAN_PC_TECH_ICE 434 // battle_tech_slice.md sec. T4: Marle's Ice span, pinned per tech like Cyclone.
#define CT_SPAN_PC_TECH_XSTRIKE 264 // sequence_table.md 9.28: X-Strike (tech $42, Crono + Frog) span in the attract's
                                //   demo battle. Pinned like the other PC techs until the bank-CE script runs its
                                //   two actors (the same boundary).
#define CT_SPAN_PC_ITEM_TONIC 166 // battle_item_slice.md sec. 5: Tonic's span (popup born at +99, HP applied at the
                                //   end). Pinned per item: the CD/5C26 config -> CD/63F0 base -> item-anim script's
                                //   playAnim playback is the sprite-streamer boundary (O3).
// battle_items_nonhp.md sec. 4: the non-HP consumables' own spans, each its own CD/5C26[sub] anim.
#define CT_SPAN_PC_ITEM_ETHER  142 // Ether  (0xC0): MP restore, span 142f
#define CT_SPAN_PC_ITEM_HEAL   125 // Heal   (0xC6): status cure, span 125f (cure at dispatch; anim still plays)
#define CT_SPAN_PC_ITEM_REVIVE 218 // Revive (0xC7): un-dead + HP 50, span 218f (HP applied at span-end)
#define ENEMY_ID_GATO      0x92 // GATO enemy id (block+0), the only enemy with a pinned per-attack $9877 table
// ---- Victory celebration (battle_loop.md sec. K) ----
// A fixed hold (CT_BATTLE_VICTORY_CELEBRATE, battle.h: the ~203 f non-skippable minimum, pinned at 200) before the
// A-skippable results hold, then the ~11 f field handoff (C0:18C1 -> C0:A730 -> C0:3AB1). Its internal split is not
// ported; field.c shows the results box after it.
#define CT_FX_FLASH_DUR    9    // hurt-flash render frames from the strike (P3: ~9 f)
// battle_polish3.md item 1: GATO's attack-B flurry flash belongs to the victim (the struck PC), which pulses pal4 6x,
// one pulse per fist. These mirror the flurry pose cadence in animeng_e4_gato.h (CT_ANIMENG_GATO_FLURRY_WINDUP 26 /
// _DWELL 8 / _CYCLES 6) and key on the same rel (frames - actStart); keep them in sync with that generated header.
#define CT_FLURRY_FLASH_WINDUP 26   // rel of the first fist (0..25 = idle-rest windup)
#define CT_FLURRY_FLASH_DWELL  8    // frames per pose (fist / retract half)
#define CT_FLURRY_FLASH_CYCLES 6    // fist<->retract cycles -> 6 flash pulses
#define CT_FLURRY_FLASH_DUR    7    // per-pulse flash frames (sec. 1.1: ~7 f on / ~9 f off over the 16 f period)
// (There is no knockback displacement: a struck PC is drawn at foot + its published pose record. fxKnockTarget
// remembers the struck combatant for the trace and the enemy hurt-pose arm.)
// battle_anim_polish2.md item 1: how long the struck enemy holds its hurt pose (GATO E3 0x0C). Observed ~15 f (one
// capture).
#define CT_ENEMY_HURT_POSE_F 15
// Completion model (battle_span_emergence.md sec. 0.2, sec. 5): span = WINDUP + POPUP (58) + TAIL, so the popup's
// birth = span_end - CT_FX_POPUP_LIFE - TAIL. Op 50 sets $A3D1 (C1:5AE3) and C1/5CE9 clears it 58 frames later; op 01
// (C1/4CF7) waits on it, then `INC $9876` (C1:4D00) ends C1/4090's wait: the tail, 5 f (PC) / 7 f (enemy). The drawn
// number ages over CT_FX_LIFETIME = 57 (rise 25 + hold 32), so it vanishes ~TAIL+1 frames before the HP write.
#define CT_FX_POPUP_LIFE  58   // the ShowDamage popup's $A3D1-nonzero lifetime (op-50 spawn -> C1/5CE9 reset)
#define CT_ACT_TAIL_PC     5   // EndTech($9876)->freeze-off($A013=0) handshake after the popup dies -- PC side
#define CT_ACT_TAIL_ENEMY  7   //   ...enemy side (sec. 0.2: tail 5 PC / 7 enemy)
// Per-target damage-number origin (battle_actionfx.md P1.3/P1.6): GATO leftX 128, restY 96; Crono leftX 126, restY 129.
// centerX = leftX + CT_FX_DIGIT_W (the 2-digit span's centre), so field.c's leftX = centerX - len(s)*CT_FX_DIGIT_W/2
// recentres any digit count.
#define CT_FX_GATO_CX  136
#define CT_FX_GATO_RY  96
#define CT_FX_CRONO_CX 134
#define CT_FX_CRONO_RY 129

static int battleFlashPal(int idx) {   // combatant -> its baked stance OBJ palette (battle_stance.md: pal5/6/1)
  return idx == 0 ? 5 : idx == 1 ? 6 : 1;   // Crono seat0 pal5 / Marle seat1 pal6 / enemy (GATO) pal1
}
// The target's popup origin: the combatant's live position (C1/5B4D-5B6E reads $1D0C/$1D23 for every combatant) less
// 15 lines. The GATO / Crono constants (P1.3) are only the fallback when there is no staged record.
static void battlePopupOrigin(const CtBattleHost* h, int tgt, int* cx, int* ry) {
  const uint8_t* s = h->mem;
  if (!battleIsPc(tgt)) {
    // Enemy target: the number centres on the enemy's sprite (battle_stance.md addendum 8: the formation foot =
    // 16*rel + fine from the staged slot record $29BF + 12*slot): centerX = footX, restY = footY - 15. slot = tgt - 3.
    int slot = tgt - 3;
    const uint8_t* r = (slot >= 0 && slot < 8) ? (s + 0x29BF + slot * 12) : NULL;
    // The live position (battle_enemy_move_target.md sec. A), so a hit on a walking enemy centres where it is; at rest
    // mvLiveX/Y is the foot, and battleMoveInit has always run by the time a popup can spawn.
    if (r && r[6] == 0 && h->mvInited) { *cx = BT_LIVEX(h, tgt); *ry = BT_LIVEY(h, tgt) - 15; }
    else if (r && r[6] == 0)           { *cx = 16 * r[0] + r[2]; *ry = 16 * r[1] + r[3] - 15; }  // pre-init fallback
    else                               { *cx = CT_FX_GATO_CX;    *ry = CT_FX_GATO_RY; }         // no staged rec
  } else {
    // PC target (battle_entry_camera.md D.2): the same rule on the PC's staged foot ($29B0 + 5*seat; tgt is the seat),
    // then its live position once the movers run: C1/5B4D-5B6E takes the origin from `LDA $1D0C,Y / STA $94 /
    // LDA $1D23,Y / STA $95` for every combatant alike, so a pushed PC's number rises where it now stands. (The ROM
    // also adds $9708/$9713 when $A003,Y is set; this does not.)
    const uint8_t* r = (tgt >= 0 && tgt < 3) ? (s + 0x29B0 + tgt * 5) : NULL;
    if (r && h->mvInited) { *cx = BT_LIVEX(h, tgt); *ry = BT_LIVEY(h, tgt) - 15; }
    else if (r) { *cx = 16 * r[0] + r[2]; *ry = 16 * r[1] + r[3] - 15; }
    else        { *cx = CT_FX_CRONO_CX;   *ry = CT_FX_CRONO_RY; }   // invalid seat (never hit in practice) -> fallback
  }
  // C1/5B4D `LDA $A003,Y / BNE`: a combatant whose graphics record flags it (bit 5 of E4/F604's byte, CC/EB95 -- only
  // an enemy's loader sets it) takes its origin at `$1D0C + $9708` / `$1D23 + $9713` (C1/5B5E-5B6E, 8-bit adds): the
  // Juggler's number stands 32 lines above its foot (E0). MEASURED, playthrough leg 94 f9561: `$A00A` 01, `$971A` E0.
  if (h->mvInited && tgt >= 0 && tgt < 11 && s[0xA003 + tgt]) {
    *cx = (BT_LIVEX(h, tgt) + s[0x9708 + tgt]) & 0xFF;
    *ry = ((BT_LIVEY(h, tgt) + s[0x9713 + tgt]) & 0xFF) - 15;
  }
}
// The rise, from the ROM: the popup animator CF/E781 adds one step a frame to every combatant's digit row,
// D1/5E10[$A3D2] or D1/5E49[$A3D2] while its `$A0DC` is set (CF/E794), until D1/5E10's 0x80 terminator (CF/E78A).
// `restY` is the first curve's rest (the birth Y minus its net 15); only CC/F06B's `STZ $A0DC,X` (CC/F097) clears the
// flag. battle_asc_inert_ops.md; battle_actionfx.md P1.4.
static int battlePopupStep(const CtBattleHost* h, int cmb, int i) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom || rl < 0x115E49L + 0x40 || i < 0 || i >= 0x39 || CtRomByte(rom, 0x400000L, (long)(0x115E10 + i)) == 0x80) return 0;
  int row2 = cmb >= 0 && cmb < 11 && h->mem[0xA0DC + cmb];
  return (int8_t)(row2 ? CtRomByte(rom, 0x400000L, (long)(0x115E49 + i)) : CtRomByte(rom, 0x400000L, (long)(0x115E10 + i)));
}
static void battlePopupRise(CtBattleHost* h, CtFxPopup* p, int cmb) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom || rl < 0x115E49L + 0x40) {                          // no ROM: the baked first curve
    p->rise = ctBattleFxRiseDY[p->age < CT_FX_RISE_N ? p->age : CT_FX_RISE_N - 1]; return; }
  if (p->age == 0) {                                            // the birth offset: the first curve's net rise, negated
    p->rise = 0;
    for (int i = 0; i < 0x39 && CtRomByte(rom, 0x400000L, (long)(0x115E10 + i)) != 0x80; i++) p->rise -= (int8_t)CtRomByte(rom, 0x400000L, (long)(0x115E10 + i));
  }
  p->rise += battlePopupStep(h, cmb, p->age);
}
static void battleSpawnPopup(CtBattleHost* h, int tgt, int value, int kind, int romKind) {
  int cx, ry; battlePopupOrigin(h, tgt, &cx, &ry);
  if (tgt < 0 || tgt >= CT_BATTLE_FX_POOL) return;              // the combatant's own record ($AD9C + 4 * idx): a
  int slot = tgt;                                                //   second number on it replaces the first
  h->popups[slot].active = 1; h->popups[slot].value = value; h->popups[slot].kind = kind;  // kind 1 = "MISS"
  h->popups[slot].romKind = romKind;                           // $AD9E: 1 HP-restore / 2 MP-restore / 3 damage / 5 miss
  h->popups[slot].centerX = cx; h->popups[slot].restY = ry; h->popups[slot].age = 0;
  battlePopupRise(h, &h->popups[slot], slot);                  // after C1/5BA1's $A0DC store (battleSpawnActionPopups)
}
// The action's ShowDamage numbers -- one per combatant the effect staged a kind for ($AD9E,X), which is what op 0x50
// (C1/5ADB) draws on its second visit (C1/5B49-5CD4 walks all eleven). Shared by the interpreter's op 0x50 and the
// span-derived fallback below, so the two never disagree about what is shown.
static void battleSpawnActionPopups(CtBattleHost* h, int set) {
    h->popupSpawned = 1;
    // C1/5B3B-5CD4, ShowDamage's second visit: one number per nonzero kind in the records of the op's set (CC/F829[set],
    // battleShowRecordPut) -- 5 = "MISS" (C1/5B7A, battle_miss_evade.md sec. 2), 1 and 2 = the restores in OAM attr 0x39
    // (C1/5B9D-5BAF), 3 = damage in attr 0x31; every kind but 1/3/5 sets $A0DC,Y (C1/5BA1). battle_asc_inert_ops.md.
    uint8_t* s = h->mem;
    static const uint8_t setOff[6] = { 0x00, 0x2C, 0x58, 0x84, 0xB0, 0xDC };   // CC/F829
    if (set < 0 || set > 3) return;                                            // 4/5 lie past FD/ACEE's 0xB0 bytes
    for (int c = 0; c < 11; c++) {
      int x = 0xAD9C + setOff[set] + c * 4, kind = s[x + 2];
      if (!kind) continue;                                                     // C1/5B72-5B77
      if (kind == 5) { battleSpawnPopup(h, c, 0, 1, 5); h->missPopupSpawned = 1; continue; }
      if (kind != 3 && kind != 1) s[0xA0DC + c] = 1;                           // C1/5BA1-5BA3
      battleSpawnPopup(h, c, s[x] | (s[x + 1] << 8), 0, kind);
    }
}
// CF/E781, the popup animator: the IRQ chain's, every frame an action is up (CF/E74B `LDA $A013 / BEQ`), ahead of the
// script. While `$AC5A`: each row's step `$A0E7,Y` (D1/5E49 where `$A0DC,Y` is set, else D1/5E10) is added to its
// four OAM Y bytes `$922E + 16 * cmb + 4k`, to the 0x80 terminator (CF/E7D3 `STZ $AC5A`). The numbers the port draws
// (`popups`) take the same steps (battlePopupRise). battle_asc_inert_ops.md.
static void battlePopupAnimator(CtBattleHost* h) {
  uint8_t* s = h->mem;
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!s[0xAC5A]) return;                                                      // CF/E781-E784
  int x = s[0xA3D2];
  if (!rom || rl < 0x115E49L + 0x100) {                                        // no ROM: end with the pool's numbers
    int live = 0;
    for (int i = 0; i < CT_BATTLE_FX_POOL; i++) if (h->popups[i].active) { live = 1; break; }
    if (!live) s[0xAC5A] = 0;
    return;
  }
  if (CtRomByte(rom, 0x400000L, (long)(0x115E10 + x)) == 0x80) { s[0xAC5A] = 0; return; }                    // CF/E78A-E790 -> CF/E7D3
  for (int y = 0; y < 11; y++) s[0xA0E7 + y] = s[0xA0DC + y] ? CtRomByte(rom, 0x400000L, (long)(0x115E49 + x)) : CtRomByte(rom, 0x400000L, (long)(0x115E10 + x));   // CF/E792-E7AD
  s[0xA3D2]++;                                                                 // CF/E7AF
  for (int y = 0; y < 11; y++)                                                 // CF/E7B2-E7CF
    for (int k = 0; k < 4; k++) s[0x922E + 16 * y + 4 * k] = (uint8_t)(s[0x922E + 16 * y + 4 * k] + s[0xA0E7 + y]);
}
// ---- PC attack route (battle_ai_interp.md sec. 11, 11b): the bank-CE engage choreography, on mvLive ----
// Op 0x18's walker (handler C1/542D -> shared tail C1/5437 -> arm C1/5480 / controller C1/54C1): the grid build and
// BFS flood C1/4A71 ($7CFD, backtrace C1/4B77), a segment's direction and track from the CC/F414.. tables, and the
// per-frame steps CF/EC78 from CC/F494/F594.
#define ROM_PCWALK_FORBID 0x0CF414u  /* [track] -> next segment's forbidden probe dir (no-backtrack) */
#define ROM_PCWALK_FACE   0x0CF434u  /* [track] -> the $96DB facing stamp (0 up/1 down/2 left/3 right) */
#define ROM_PCWALK_PROBE  0x0CF454u  /* [dir*8 +0/1/2] -> 2-ahead cell offsets: straight / diagL / diagR */
#define ROM_PCWALK_SIDE   0x0CF475u  /* [dir*8 +0/1] -> immediate side-cell offsets (variant choice) */
#define ROM_PCWALK_DX     0x0CF494u  /* [track*8+phase] -> per-frame X delta (signed) */
#define ROM_PCWALK_DY     0x0CF594u  /* [track*8+phase] -> per-frame Y delta (signed) */
// CC/F110, the walk grid: the arena image $7BFD copied to $7CFD (MVN), then 0x40 on the cell of every combatant whose
// `$96F5,Y` is set, Y = 0..10 -- or 3..13 when `$2989` bit 2 is set (CF121-CF12C): then the party's cells are not
// stamped and a PC walks through an ally's cell. The action loop rebuilds it every frame (C1/40C4, before the script
// C1/4BBE), and the physical verdict just before its anim choice (C1/4336 -> C1/49FF): both floods C1/4A71 start here.
static void battleGridF110(const uint8_t* s, uint8_t* g) {
  memcpy(g, s + 0x7BFD, 256);                                       // CF110-CF11E MVN $7BFD -> $7CFD
  int y0 = (s[0x2989] & 0x04) ? 3 : 0;                              // CF121-CF12C
  for (int y = y0; y < y0 + 11; y++)                                // CF12E-CF153, $82 = 0B
    if (s[0x96F5 + y]) g[(s[0x1D23 + y] & 0xF0) | (s[0x1D0C + y] >> 4)] = 0x40;
}
static int battlePcWalkCellOf(int x, int y) { return (y & 0xF0) | ((x >> 4) & 0x0F); }
// Build the walk grid + flood + backtrace (C1/4A71 + C1/4B77), then arm the walker (C1/5496-54BE).
static void battlePcWalkArm(CtBattleHost* h, int cmb, int gx, int gy) {
  uint8_t* g = h->pcWalkGrid;
  const uint8_t* s = h->mem;
  battleGridF110(s, g);                                           // the action loop's grid (C1/40C4, every frame)
  int self = battlePcWalkCellOf(BT_LIVEX(h, cmb), BT_LIVEY(h, cmb));
  int goal = battlePcWalkCellOf(gx, gy);
  if (goal == self) goal = (goal - 0x10) & 0xFF;                  // degenerate same-cell (C1/4AA5)
  g[self] = 0x20; g[goal] = 0xFF;
  uint8_t cur[256], nxt[256]; int nc = 0, wave = 1, touched = 0;  // $7DFD/$7EFD frontier lists
  cur[0] = (uint8_t)self; nc = 1;
  static const int NB[4] = { -0x10, +0x10, -1, +1 };              // probe order up/down/left/right
  // One pass per wave $94 = 1..1E (C1/4ABA-4B4A). C1/4B4D tests the goal (`$92`) before the dry-frontier exit C1/4B66
  // (`INC $94 / CMP #1F`); a flood that runs out leaves `$92` = 80 (C1/4B71): no path, no backtrace, and the self mark
  // 0x20 stays. The arm (C1/5479-54A5) copies the grid whatever came out. battle_ai_interp.md, "Source notes".
  while (wave < 0x1F) {
    int nn = 0;
    for (int i = 0; i < nc; i++) {
      for (int k = 0; k < 4; k++) {
        int cell = (cur[i] + NB[k]) & 0xFF;
        uint8_t v = g[cell];
        if (v == 0) { g[cell] = (uint8_t)wave; nxt[nn++] = (uint8_t)cell; }
        else if (v == 0xFF) touched++;
      }
    }
    if (touched) break;                                           // C1/4B4D `LDA $92 / BNE` -> C1/4B77
    memcpy(cur, nxt, (size_t)nn); nc = nn; wave++;                // C1/4B51-4B66 (a dry list stays dry)
  }
  if (touched) g[self] = 0;                                       // C1/4B79: clear the self mark pre-backtrace
  // C1/4B7C backtrace: goal -> self down the waves. $94 is the touched pass's wave and is DECed once before the
  // first probe, so the first probe value = wave - 1 (the goal's neighbour of the last written wave).
  if (touched) { int c2 = goal;
    for (int w = wave - 1; w >= 0; w--) {
      int pick = (c2 + 1) & 0xFF;                                 // default = the right cell (C1/4BA7 idiom)
      for (int k = 0; k < 4; k++) {
        int cell = (c2 + NB[k]) & 0xFF;
        if (g[cell] == (uint8_t)w) { pick = cell; break; }
      }
      g[pick] |= 0xE0; c2 = pick;
    } }
  h->pcWalkActive = 1; h->pcWalkCmb0 = cmb;
  h->pcWalkCell = self; h->pcWalkForbid = -1; h->pcWalkCounter = -1;  // $A548=FF / $A500=FF (segment boundary)
  h->pcWalkTrack = 0;
  { static int rtOn = -1; if (rtOn < 0) { const char* t = getenv("CT_BATTLE_ROUTETRACE"); rtOn = (t && *t) ? 1 : 0; }
    if (rtOn) {
      fprintf(stderr, "pcroute ARM cmb=%d self=%02X goal=(%d,%d)->%02X wave=%d touched=%d\n",
              cmb, self, gx, gy, goal, wave, touched);
      for (int r2 = 0; r2 < 16; r2++) { fprintf(stderr, "  ");
        for (int c2 = 0; c2 < 16; c2++) fprintf(stderr, "%02X ", g[r2 * 16 + c2]);
        fprintf(stderr, "\n"); } } }
}
// One walker frame: the CF/EC78 stepper, then the C1/54C1 segment controller (the ROM's order).
// Returns 1 while walking, 0 the frame the walker stops (arrival).
static int battlePcWalkTick(CtBattleHost* h) {
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  if (!h->pcWalkActive || !rom) { h->pcWalkActive = 0; return 0; }
  int cmb = h->pcWalkCmb0;
  if (h->pcWalkCounter >= 0) {                                    // stepper: live += delta[track*8 + phase]
    int ph = 7 - h->pcWalkCounter;
    long ix = ROM_PCWALK_DX + (long)h->pcWalkTrack * 8 + ph, iy = ROM_PCWALK_DY + (long)h->pcWalkTrack * 8 + ph;
    if (ix < romLen && iy < romLen) {
      BT_LIVEX(h, cmb) = (BT_LIVEX(h, cmb) + battleS8(CtRomByte(rom, 0x400000L, (long)(ix)))) & 0xFF;
      BT_LIVEY(h, cmb) = (BT_LIVEY(h, cmb) + battleS8(CtRomByte(rom, 0x400000L, (long)(iy)))) & 0xFF;
    }
    h->pcWalkCounter--;
    if (h->pcWalkCounter >= 0) return 1;                          // mid-segment: controller idles (C1/54C3 BMI)
  }
  if (h->pcWalkCounter >= 0) return 1;
  // segment controller (C1/54CB-155FC): reload + probe + choose (or stop)
  h->pcWalkCounter = 7;
  const uint8_t* g = h->pcWalkGrid;
  static const int NB[4] = { -0x10, +0x10, -1, +1 };
  int curc = h->pcWalkCell, dir = 3, adj = (curc + 1) & 0xFF;     // default = right (C1/15542 fall-through)
  for (int k = 0; k < 3; k++) {                                   // up/down/left tested; right is the default
    if (k == h->pcWalkForbid) continue;                           // $A548 no-backtrack skip
    int cell = (curc + NB[k]) & 0xFF;
    if ((g[cell] & 0xE0) == 0xE0) { dir = k; adj = cell; break; }
  }
  int stop = 0, variant = 0, newCell = adj;
  if (g[adj] == 0xFF) stop = 1;                                   // the chosen cell is the goal -> rest here
  else {
    int p1 = (curc + battleS8(CtRomByte(rom, 0x400000L, (long)(ROM_PCWALK_PROBE + dir * 8)))) & 0xFF;       // 2-ahead straight
    if (g[p1] == 0xFF) stop = 1;                                  // goal 2 ahead -> rest one clear cell away
    else if ((g[p1] & 0xE0) == 0xE0) variant = 0;                 // path continues straight
    else {
      int p2 = (curc + battleS8(CtRomByte(rom, 0x400000L, (long)(ROM_PCWALK_PROBE + dir * 8 + 1)))) & 0xFF; // 2-ahead diag-left
      if (g[p2] == 0xFF) stop = 1;
      else if ((g[p2] & 0xE0) == 0xE0) {
        int sd = (curc + battleS8(CtRomByte(rom, 0x400000L, (long)(ROM_PCWALK_SIDE + dir * 8)))) & 0xFF;    // the left side cell
        variant = (g[sd] & 0xE0) ? 3 : 1; newCell = p2;
      } else {
        int p3 = (curc + battleS8(CtRomByte(rom, 0x400000L, (long)(ROM_PCWALK_PROBE + dir * 8 + 2)))) & 0xFF; // 2-ahead diag-right
        if (g[p3] == 0xFF) stop = 1;
        else {
          int sd = (curc + battleS8(CtRomByte(rom, 0x400000L, (long)(ROM_PCWALK_SIDE + dir * 8 + 1)))) & 0xFF;
          variant = (g[sd] & 0xE0) ? 4 : 2; newCell = p3;         // C1/155AA fall-through (right-diag assumed)
        }
      }
    }
  }
  if (stop) { h->pcWalkActive = 0; return 0; }                    // C1/155FE: $A15B=0, the op completes
  h->pcWalkTrack = dir * 8 + variant;
  h->pcWalkForbid = CtRomByte(rom, 0x400000L, (long)(ROM_PCWALK_FORBID + h->pcWalkTrack));      // CC/F414 (0xFF pad -> effectively none)
  h->pcAtkApFac = CtRomByte(rom, 0x400000L, (long)(ROM_PCWALK_FACE + h->pcWalkTrack)) & 3;      // CC/F434 -> the $96DB facing stamp
  if (cmb < 3) BT_PCFACING(h, cmb) = h->pcAtkApFac;                 // CC/F434 -> $96DB,X of the walker (not seat 0)
  { static int ft = -1; if (ft < 0) { const char* t = getenv("CT_BATTLE_FACETRACE"); ft = (t && *t) ? 1 : 0; }
    if (ft) fprintf(stderr, "pcface WALK f%d fac=%d track=%d\n", h->frames, BT_PCFACING(h, 0), h->pcWalkTrack); }
  h->pcWalkCell = newCell;
  return 1;
}
static int battleSlideArmSteps(int lx, int ly, int gx, int gy, int speed, int* stepX, int* stepY);
void battlePcAtkArm(CtBattleHost* h) {
  h->pcAtkMvActive = 0; h->pcAtkMvArrived = 0; h->pcAtkMvReturning = 0; h->pcAtkMvCritLeap = 0;
  h->pcAtkMvCritAngle = 0; h->pcAtkMvCritPhase = 0; h->pcWalkActive = 0; h->pcAtkRetCount = 0;
  h->pcAtkApFac = -1; h->pcAtkAnchored = 0;
  h->pcAtkRetHold = 0; h->pcAtkSnapHold = 0;
  h->pcAtkArrRel = -1; h->pcAtkRetEndRel = -1;                     // sec. 4: no arrival yet (the anchor)
  h->pcAtkRunCur = -1; h->pcAtkRunDwell = 0;                       // C1/4D64-4D69 seed: dwell 0 / cursor 0xFF
                                                                   //   -> the first tick publishes entry 0
  // A PC physical runs its own script (C1/442C loads it from CD/5EC6 + bank CE as C1/4617 loads a tech's; C1/4CA2
  // interprets it): battle_pc_physical_script.md. The route below runs only without a ROM. C1/4349 stages the weapon
  // for op 7C/7D: $A4E7 = $1C48[CC/F83F[$AE91]] = $1C48[5 * seat].
  h->actPhysScript = 0;
  if (h->actAttacker >= 0 && h->actAttacker < 3 && !h->actTechId && !h->actItemId && CtBattleRom(NULL)) {
    h->actPhysScript = 1;
    h->mem[0xA4E7] = h->mem[0x1C48 + 5 * h->actAttacker];         // C1/4341-4349
    return;
  }
  if (!h->mvInited || h->actAttacker != 0 || h->actTarget < 3 || h->actTarget >= 11) return;  // Crono physical only
  int hx = BT_LIVEX(h, 0), hy = BT_LIVEY(h, 0);                     // live foot at arm (knock displacement included)
  int vx = BT_LIVEX(h, h->actTarget), vy = BT_LIVEY(h, h->actTarget);  // victim foot
  h->pcAtkStartX = hx; h->pcAtkStartY = hy;
  { const uint8_t* r = h->mem + 0x29B0;                           // the $99AF/$99B2 staged home (seat 0):
    h->pcAtkHomeX = 16 * r[0] + r[2]; h->pcAtkHomeY = 16 * r[1] + r[3]; }  // = the staging record foot
  h->pcAtkArrX = hx; h->pcAtkArrY = hy;
  if (h->actCrit) {
    // Crit: the `1E 2B` super CE/D795 slides (speed 4) to resolver mode 0x28 = C1/780B's weighted point
    // (2*self + 6*victim) >> 3 (CC/FB7F idx 4), by the law every move op uses (C1/6299 -> CF/F113, battleSlideArmSteps);
    // the mm operand `02` only picks the Z-hop height $A4AF (CF/F130-F193). battle_crit_timeline.md, "Source notes".
    int gx = hx, gy = hy;
    { long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
      if (rom && 0x0CFB7FL + 9 < rl) {                             // CC/FB7F[4] = (2, 6)
        int wA = CtRomByte(rom, 0x400000L, (long)(0x0CFB7F + 8)), wB = CtRomByte(rom, 0x400000L, (long)(0x0CFB7F + 9));
        gx = ((wA * hx + wB * vx) >> 3) & 0xFF; gy = ((wA * hy + wB * vy) >> 3) & 0xFF;
      } }
    int stepX = 0, stepY = 0;
    int n = battleSlideArmSteps(hx, hy, gx, gy, 4, &stepX, &stepY);   // `0C` = speed 4 (CC/F4BC[4])
    int ax = hx, ay = hy;
    { int accX = 0, accY = 0;                                      // CF/F113 accumulator, seeded 0 (C1/63C9)
      for (int k = 0; k < n; k++) { accX = (accX + stepX) & 0xFFFF; accY = (accY + stepY) & 0xFFFF; }
      ax = (hx + (accX >> 8)) & 0xFF; ay = (hy + (accY >> 8)) & 0xFF; }
    // battle_crit_timeline.md sec. 5: the ROM has no bail-out for a zero-distance leap -- a 0-distance op-98
    // retires with $ABFE=0 steps and pops at once, so the arrival collapses to its floor and the
    // `98 02 19` + `1B 19` still execute (as positional no-ops).
    h->pcAtkMvCritLeap = 1; h->pcAtkMvCritAngle = battleAtan2(hx, hy, gx, gy); h->pcAtkMvCritPhase = 0;
    h->pcAtkCritN = n; h->pcAtkCritStepX = stepX; h->pcAtkCritStepY = stepY;
    h->pcAtkCritAccX = 0; h->pcAtkCritAccY = 0;
    h->pcAtkArrX = ax; h->pcAtkArrY = ay;
    h->pcAtkArrRel = CT_CRONO_CRIT_LEAP0 + n;                       // the slide's last step = the arrival frame
    h->pcAtkSnapHold = CT_CRONO_CRIT_SNAP_HOLD;                    // `1B 19` lands R+8 (sec. 5.5)
    h->pcAtkMvActive = 1; h->pcAtkAnchored = 1;
    return;
  }
  // Melee: the op-18 walker is not armed here. The ROM arms it at dispatch + CT_PC_ATK_ARM (`$A15B` 0 -> 1) after the
  // 21-frame pre-roll; battlePcAtkTick arms it on that frame so the run pose and the travel start together, as the
  // engage block (`02 06` + `18 03`) does.
  h->pcAtkMvActive = 1; h->pcAtkAnchored = 1;
}
// Tick the route one render frame (called from battleAdvanceAction while a Crono physical animates).
static void battlePcAtkTick(CtBattleHost* h, int rel) {
  // CT_BATTLE_ROUTETRACE: per-frame live-foot trace of the PC attack route (walker/leap/return), to compare
  // against the oracle's $1D0C/$1D23 (sec. 11).
  static int rtOn = -1; if (rtOn < 0) { const char* t = getenv("CT_BATTLE_ROUTETRACE"); rtOn = (t && *t) ? 1 : 0; }
  if (rtOn && h->pcAtkMvActive)
    fprintf(stderr, "pcroute f%d rel=%d live=(%d,%d) walk=%d ctr=%d trk=%d cell=%02X arr=%d ret=%d cnt=%d\n",
            h->frames, rel, BT_LIVEX(h, 0), BT_LIVEY(h, 0), h->pcWalkActive, h->pcWalkCounter,
            h->pcWalkTrack, h->pcWalkCell & 0xFF, h->pcAtkMvArrived, h->pcAtkMvReturning, h->pcAtkRetCount);
  if (!h->pcAtkMvActive) return;
  if (h->pcAtkMvCritLeap && !h->pcAtkMvArrived) {                  // crit: the `98 02 28` slide (see the arm)
    if (rel < CT_CRONO_CRIT_LEAP0) return;                         //   hold home through the windup window
    h->pcAtkMvCritPhase++;
    if (h->pcAtkMvCritPhase <= h->pcAtkCritN) {                    //   one CF/F113 step per frame
      h->pcAtkCritAccX = (h->pcAtkCritAccX + h->pcAtkCritStepX) & 0xFFFF;
      h->pcAtkCritAccY = (h->pcAtkCritAccY + h->pcAtkCritStepY) & 0xFFFF;
    }
    BT_LIVEX(h, 0) = (h->pcAtkStartX + (h->pcAtkCritAccX >> 8)) & 0xFF;   // live = base + acc-hi (CF/F136)
    BT_LIVEY(h, 0) = (h->pcAtkStartY + (h->pcAtkCritAccY >> 8)) & 0xFF;
    if (abs(BT_LIVEX(h, 0) - h->pcAtkArrX) <= 2 && abs(BT_LIVEY(h, 0) - h->pcAtkArrY) <= 2) {
      BT_LIVEX(h, 0) = h->pcAtkArrX; BT_LIVEY(h, 0) = h->pcAtkArrY; h->pcAtkMvArrived = 1;
    }
    return;
  }
  if (!h->pcAtkMvArrived) {                                        // approach: the op-18 walker on the live foot
    // sec. 1.4/4: the engage block's `02 06` (run) + `18 03` (walk) arm at dispatch + CT_PC_ATK_ARM, after the
    // 21-frame pre-roll; before that frame Crono holds his idle at home ($A15B stays 0).
    if (rel < CT_PC_ATK_ARM) return;
    if (!h->pcWalkActive && rel == CT_PC_ATK_ARM) {                 //   arm frame: BFS + backtrace, no step yet
      battlePcWalkArm(h, 0, BT_LIVEX(h, h->actTarget), BT_LIVEY(h, h->actTarget));   // goal = the victim's live foot
      return;                                                      //   C1/54BE parks the arm frame (advance 0)
    }
    if (!h->pcWalkActive) return;                                  //   (defensive: never armed -> no travel)
    if (!battlePcWalkTick(h)) {                                    //   0 = the stop probe fired -> arrived
      h->pcAtkArrX = BT_LIVEX(h, 0); h->pcAtkArrY = BT_LIVEY(h, 0);
      h->pcAtkMvArrived = 1;
      h->pcAtkArrRel = rel;                                        //   the anchor (sec. 4: arrival = arm+1+8*segs)
      // the engage block's `72 0D` face-target after the walk (the strike aims at the victim)
      if (h->actTarget >= 0 && h->actTarget < 11)
        BT_PCFACING(h, 0) = ctBattleFaceTab[battleAtan2(BT_LIVEX(h, 0), BT_LIVEY(h, 0),
                                                     BT_LIVEX(h, h->actTarget), BT_LIVEY(h, h->actTarget)) & 0xFF];
      // sec. 6.5: the frozen span follows from the walk -- spanEnd = arrival + CT_PC_ATK_SPANEND. The walk length is
      // not known at dispatch, so the span is set here, on the arrival frame, before any rel >= spanRel test.
      h->actSpan = rel + CT_PC_ATK_SPANEND;
    }
    return;
  }
  // The return. Melee: `98 02 19` first travel frame at arrival + CT_PC_ATK_RET_STEP0 (the op is visited, and
  // parks, 2 frames earlier). Crit: the same op inside CE/D776, armed at A+92 with the first position change at
  // A+94 (battle_crit_timeline.md sec. 5.5), after the second slash at A+59.
  int arr = h->pcAtkArrRel >= 0 ? h->pcAtkArrRel : 0;
  int retRel = arr + (h->pcAtkMvCritLeap ? CT_CRONO_CRIT_RET_ARM : CT_PC_ATK_RET_STEP0);
  if (!h->pcAtkMvReturning && rel >= retRel) {                     // `98 02 19`: arm the home slide (op-98,
    h->pcAtkMvReturning = 1;                                      //   C1/6299 -> the C1/5135-family mover)
    h->pcAtkRetCount = battleSlideArmSteps(BT_LIVEX(h, 0), BT_LIVEY(h, 0),   // count = dominantDist/speed, and
                                           h->pcAtkHomeX, h->pcAtkHomeY,  //   step_axis = delta_axis/count
                                           4, &h->pcAtkRetStepX, &h->pcAtkRetStepY);   // (speed 4 from `0C`)
    h->pcAtkMvCritAngle = battleAtan2(BT_LIVEX(h, 0), BT_LIVEY(h, 0), h->pcAtkHomeX, h->pcAtkHomeY);
    h->pcAtkRetAccX = 0; h->pcAtkRetAccY = 0;                     // the F113 accumulators start at 0 (C1/63C9)
    h->pcAtkRetHold = h->pcAtkMvCritLeap ? CT_CRONO_CRIT_RET_GAP : 0;   // crit: arm A+92, first move A+94
    if (h->pcAtkRetCount <= 0) h->pcAtkRetEndRel = rel + h->pcAtkRetHold;  // zero-distance: R is the arm frame
  }
  if (h->pcAtkMvReturning) {
    if (h->pcAtkRetHold > 0) { h->pcAtkRetHold--; return; }        // the 2-frame arm->move gap (crit)
    if (h->pcAtkRetCount > 0) {                                    // the F113 apply: acc += speed*sin (full
      h->pcAtkRetCount--;                                          //   product), live += the hi-byte delta
      int ox = h->pcAtkRetAccX >> 8, oy = h->pcAtkRetAccY >> 8;
      h->pcAtkRetAccX = (h->pcAtkRetAccX + h->pcAtkRetStepX) & 0xFFFF;
      h->pcAtkRetAccY = (h->pcAtkRetAccY + h->pcAtkRetStepY) & 0xFFFF;
      BT_LIVEX(h, 0) = (BT_LIVEX(h, 0) + ((h->pcAtkRetAccX >> 8) - ox)) & 0xFF;
      BT_LIVEY(h, 0) = (BT_LIVEY(h, 0) + ((h->pcAtkRetAccY >> 8) - oy)) & 0xFF;
      if (h->pcAtkRetCount == 0) h->pcAtkRetEndRel = rel;           // R = the last travel frame (sec. 5.5)
    } else if (h->pcAtkRetEndRel >= 0 && rel < h->pcAtkRetEndRel + h->pcAtkSnapHold) {
      /* `1B 19` is held: the crit's snap lands R+8 (battle_crit_timeline.md sec. 5.5); melee snaps at once */
    } else {                                                       // `1B 19`: teleport-snap to the exact home
      BT_LIVEX(h, 0) = h->pcAtkHomeX; BT_LIVEY(h, 0) = h->pcAtkHomeY;
      h->pcAtkMvActive = 0;
    }
  }
}
// The run window's own pose tick while the walk is parked (C1/2E00 / C1/42D8-42EE): DEC the dwell; at 0
// advance the cursor, wrapping to 0 at the window terminator because op `02 06` set loop mode ($A124=2,
// C1/42DB-42E7), and reload the dwell with the raw ptrB byte (C1:42EE). Seeded cursor -1 / dwell 0 at the
// arm (C1/4D64-4D69: `TDC / STA $A12F,Y / DEC A / STA $A13A,Y`), so entry 0 publishes on the next frame.
#define CT_PC_ATK_WIN_RUN     0x18
#define CT_PC_ATK_WIN_STRIKE  0xC4
#define CT_PC_ATK_WIN_RECOVER 0x38
static void battlePcAtkRunTick(CtBattleHost* h) {
  if (--h->pcAtkRunDwell > 0) return;
  h->pcAtkRunCur++;
  if (CtBattlePcWinPose(0, CT_PC_ATK_WIN_RUN, h->pcAtkRunCur, 0) < 0) h->pcAtkRunCur = 0;   // 0xFF -> loop
  int d = CtBattlePcWinDwell(0, CT_PC_ATK_WIN_RUN, h->pcAtkRunCur);
  h->pcAtkRunDwell = (d > 0) ? d : 6;                           // ROM: 6 for every run entry (no ROM -> same)
}
#define ROM_CE_SUPER_TBL 0x0E0000u   /* CE/0000[ss*2] = the `1E ss` super table (C1/56CC)  */
// ---- The linear slide, shared by every move op (11/12/98/99/9A/9B; arm C1/6299 + C1/5135, apply CF/F113) ----
// C1/65BA normalises the unit step on the dominant axis ($A880/$A882), C1/630C count = dominant / speed (truncated,
// so a slide can stop short), C1/6331 steps *= speed, C1/63C9 seeds the accumulators 0. Returns the count; the steps
// are 16-bit two's complement. battle_tech_cyclone_choreography.md sec. 4.1/4.2 and "Source notes".
static int battleSlideArmSteps(int lx, int ly, int gx, int gy, int speed, int* stepX, int* stepY) {
  int dx = (gx & 0xFF) - (lx & 0xFF), dy = (gy & 0xFF) - (ly & 0xFF);
  int ax = abs(dx) & 0xFF, ay = abs(dy) & 0xFF, sp = speed & 0xFF, ux, uy, dom;
  if (ax >= ay) { dom = ax; ux = 0x100; uy = ax ? (ay << 8) / ax : 0xFFFF; }   // C1/65FA-661F
  else          { dom = ay; uy = 0x100; ux = (ax << 8) / ay; }                 // C1/6624-6647
  if (dx < 0) ux = -ux;                                                        // C1/664A-665A
  if (dy < 0) uy = -uy;                                                        // C1/665D-666D
  *stepX = (ux * sp) & 0xFFFF; *stepY = (uy * sp) & 0xFFFF;                   // C1/6331-635C
  return sp ? dom / sp : 0;                                                    // C1/630C-6316
}
// ---- The action pre-roll is the cost of the prologue's staging uploads (battle_enemy_anim_script.md) ----
// C1/4833: the uploads CD/0015 ($987A) and CD/002A ($987B) always, CD/0018 only with `$987C != FF` (C1/4850; FF from
// the dispatcher C1/431B unless a config record fills it). Pre-roll = 13 counted waits (C1/007E) + U, the sheets' DMA
// packets (CD/3ED2). Returns the ROM's $987C for the action in flight.
int battleActStage3(CtBattleHost* h) {
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  if (!rom || !h->mem || h->actAttacker < 0) return 0xFF;
  const uint8_t* s = h->mem;
  long a = -1;
  if (!battleIsPc(h->actAttacker)) {
    // Enemy. A physical goes through C1/4497, whose two tables (CD/4926 for $AE93==0, CD/4F26 otherwise,
    // 6-byte records indexed by the enemy's own id out of $9853) write $987A/$987B and never $987C -- so a
    // physical always leaves it at the dispatcher's #FF. A tech reads the 7-byte CD/5526 record.
    if (!h->actIsTech) return 0xFF;
    a = (long)ROM_ENEMY_ACT_CFG + (long)s[0xAE93] * 7 + 6;
  } else if (h->actItemId > 0) {
    a = (long)ROM_ITEM_ANIM_CFG + (long)(h->actItemId - 0xBC) * 7 + 6;   // C1/476F, sub*7
  } else if (h->actTechId > 0) {
    a = (long)ROM_PC_TEC_ANIM_CFG + (long)h->actTechId * 7 + 6;          // C1/45BB, id*7
  } else {
    // A PC physical stages the equipped weapon's sheet (C1/432C -> C1/49FF -> $CCF83F[$AE91] -> $1C48).
    // Not ported: that path; this reports FF, which every measured PC physical had (only the weapons of those
    // captures).
    return 0xFF;
  }
  // C1/4844-4855, the gate in front of the JSL CD/0018: `LDA $AE93 / CMP #37 / BEQ run / LDA $AE94 / BNE skip` -- the third
  // upload runs for action 37, or for a header whose $AE94 is 0 ($A0B3 = 40 then loads the header's word 2,
  // battleOpen409C).
  if (s[0xAE93] != 0x37 && s[0xAE94] != 0) return 0xFF;
  return (a >= 0 && a < romLen) ? CtRomByte(rom, 0x400000L, (long)(a)) : 0xFF;
}
// The run-off action $79 (battle_flee.md 5.2 and sec. 8): its config CD/45A6[$79] carries $987C = $86, an effect with
// no sheet and no wait (CD/0EF8 `JSR CD/0E9D / BCC ->CD/0F42`), so the pre-roll is the 13 counted frames + U = 8.
#define CT_FLEE_ACT_PREROLL   21
// ...and from its script's op 01 to `STZ $A013`: C1/40D3's #FF post on the loop-exit frame, then the five C1/007E
// waits at C1/40E1, C1/4116, C1/414B, C1/41B4 and C1/41B7.

#define CT_FLEE_FX_ARM        (CT_FLEE_ACT_PREROLL - CT_FX_LOAD_TO_FIRST_OP)
// U, counted (disasm/notes/sequence_table.md 11.10): CD/0015 -> CD/1323 = 5 frames, CD/002A -> CD/1314 = 3, and with
// `$987C != FF` (C1/4850) CD/0018 -> CD/0D28 -> CD/0EBD = 0 for the ids CD/0E9D clears (86, 7B..7F), else 8 + the wait.
// The effect load's palette wait (CD/0EFD-0F25): with sheets (CD/0E9D set), `$2A21` bit 0 -> CD/0E79 + `LDA #1F / JSR
// CD/3E3B` (31 frames), else `($2C66 | $2C67) & 04` -> CD/0E79 + `LDA #0F` (15), else neither (0F28). 0 = no CD/0E79.
int battleActLoadWait(CtBattleHost* h) {
  int st3 = battleActStage3(h);
  if (st3 == 0xFF || st3 == 0x86 || (st3 >= 0x7B && st3 <= 0x7F)) return 0;
  const uint8_t* s = h->mem;
  if (s[0x2A21] & 0x01) return 31;                                      // CD/0F04-0F09
  if ((s[0x2C66] | s[0x2C67]) & 0x04) return 15;                        // CD/0F16-0F25
  return 0;
}
int battleActPreroll(CtBattleHost* h) {
  if (h->actEndByScript) return CT_FLEE_ACT_PREROLL;
  int st3 = battleActStage3(h);
  int u = 5 + 3;                                                        // CD/0015 + CD/002A
  int noSheets = (st3 == 0x86 || (st3 >= 0x7B && st3 <= 0x7F));         // CD/0E9D clear -> CD/0F42..0F8E: no CD/3E75
  if (st3 != 0xFF && !noSheets) {
    u += 8;                                                             // 0F33, 0F3F, four sheets, the map's two: eight
                                                                        //   CD/3E75 waits
    u += battleActLoadWait(h);                                          // CD/0EFD-0F25: 31, 15 or none
  }
  return 13 + u;
}
// An action's frame whose wait is one of the C1/007E's that C1/10FA follows (C1/485B, 4864, 488D, the eight C1/4943,
// C1/40B0 and C1/40E1): from the first of the twelve waits to the first op (CT_FX_LOAD_TO_FIRST_OP) on, and not while
// a death routine runs (CD/0043's waits are CD/3E75). battle_menu_pass.md.
static int battleWaitIsC110FA(CtBattleHost* h) {
  if (!h->actActive || !h->mem[0xA013] || h->dissolveRunning >= 0) return 0;
  return h->frames - h->actStart >= battleActPreroll(h) - CT_FX_LOAD_TO_FIRST_OP + 1;
}
static void battleSkeleton(CtBattleHost* h, int rel) {
  h->fxAtkPal = -1; h->fxAtkDX = 0; h->fxAtkDY = 0; h->fxAtkPose = -1; h->critAnim = 0;
  h->fxAtkWin = -1; h->fxAtkEnt = 0;
  if (h->actAttacker != 0) return;                              // idx0 = Crono (PC seat0, pal5); only Crono is baked
  if (h->actTechId > 0) return;                                 // a PC tech: the interpreter publishes its poses
  if (h->actPhysScript) return;                                 // ...and a physical running its own script
  // ...and an item: its script publishes the user's poses like any other (C1/1C66 -> `$9907,X`). MEASURED on the
  // rule's cartridge, playthrough leg 92 (Flea's fight, seat 0 uses item BE: `$A013` 01 from row f42523): `$9907` 2C on row f42546
  // and 6C on f42561 -- the port's rows the same -- and the pictures show those poses, the arm raised facing the
  // screen, where the port drew the swing's run-up instead (398 px on f42600).
  if (h->actItemId > 0) return;
  // The arrival-anchored ladder (battle_pc_attack_sequencing.md sec. 6.4): op 18 parks the script for the whole walk,
  // so the run window loops until the stop probe fires and only then does the swing start. The fixed
  // `idx = rel + CT_CRONO_ATK_IDX0` table below serves only when no route was armed (pre-init host / Marle / crit).
  if (h->pcAtkAnchored && !h->actCrit) {
    h->fxAtkPal = 5;
    int arr = h->pcAtkArrRel, ret = h->pcAtkRetEndRel;
    if (arr < 0) {                                              // pre-roll + the whole walk
      if (rel < CT_PC_ATK_ARM + 1) { h->fxAtkPose = -1; return; }   // idle bob still owns him (no swing yet)
      battlePcAtkRunTick(h);
      h->fxAtkWin = CT_PC_ATK_WIN_RUN; h->fxAtkEnt = h->pcAtkRunCur; h->fxAtkPose = 0;   // facing class = approach
      return;
    }
    int a = rel - arr;
    if (a < CT_PC_ATK_SWING_P0) {                               // arrival..+2: the run entry still shows, but
      battlePcAtkRunTick(h);                                    //   the `72 0D` victim aim already landed ->
      h->fxAtkWin = CT_PC_ATK_WIN_RUN; h->fxAtkEnt = h->pcAtkRunCur; h->fxAtkPose = 2;   // facing class = strike
    } else if (a < CT_PC_ATK_POSE_RECOV) {                      // strike window: ROM dwells 15/10/10 (ptrB 0xC4)
      int d0 = CtBattlePcWinDwell(0, CT_PC_ATK_WIN_STRIKE, 0), d1 = CtBattlePcWinDwell(0, CT_PC_ATK_WIN_STRIKE, 1);
      if (d0 <= 0) d0 = 15;
      if (d1 <= 0) d1 = 10;
      int k = a - CT_PC_ATK_SWING_P0;
      h->fxAtkWin = CT_PC_ATK_WIN_STRIKE;
      h->fxAtkEnt = (k < d0) ? 0 : (k < d0 + d1) ? 1 : 2;
      h->fxAtkPose = 3;                                         // facing class = strike (the victim aim)
    } else if (ret < 0 || rel < ret + CT_PC_ATK_SETTLE) {       // recover entry 1 (arrival+45 .. retEnd+1)
      h->fxAtkWin = CT_PC_ATK_WIN_RECOVER; h->fxAtkEnt = 1; h->fxAtkPose = 4;   // facing class = return
    } else if (rel < ret + CT_PC_ATK_IDLE) {                    // recover entry 0 (retEnd+2 .. retEnd+18)
      h->fxAtkWin = CT_PC_ATK_WIN_RECOVER; h->fxAtkEnt = 0; h->fxAtkPose = 5;
    } else {
      h->fxAtkPal = -1; h->fxAtkPose = -1;                      // retEnd+19: the idle window/bob resumes
      if (h->actAttacker >= 0 && h->actAttacker < 3) {          //   the script's own re-arm of the idle window publishes
        int sa = h->actAttacker;                                 //   entry 0 into $9907,X (facing-0 win[0]);
        int pv = CtBattlePcWinPose(h->mem[0x2980 + sa] & 7, 0x0C, 0, BT_PCFACING(h, sa) & 3);   // the walk then holds it
        if (pv >= 0) BT_PCPUB(h, sa) = pv; }                        //   for a waiting seat (no idle re-publish, C1/2F09)
    }
    return;
  }
  int idx = rel + CT_CRONO_ATK_IDX0;                            // rel 0 -> table index 7 (the A1 start)
  if (idx < 0) idx = 0;
  if (idx >= CT_CRONO_ATK_N) idx = CT_CRONO_ATK_N - 1;
  h->fxAtkPal = 5;
  h->fxAtkPose = ctCronoAttackTraj[idx].poseId;                 // -1 idle / 0..5 pose (A1..A6)
  // battle_anim_polish2.md item 4: Crono's crit anim ($9877=0x01, span 177) plays its own 8-pose double-slash ladder
  // (battle_draw.c battleAttackRender, rel -> E3 idx). The flag keeps the "Crono is attacking" gates (battleStanceRender /
  // battleCronoIdleRender and battleAttackRender's draw) for the whole crit span: the normal swing table clamps
  // fxAtkPose to -1 past rel 79. The crit ladder is rel-driven, so fxAtkPose's value is unused for it.
  if (h->actCrit && h->mem[0x9877] == 0x01) h->critAnim = 1;
  // Anim-engine stage 3 (battle_anim_engine.md sec. B.3): the engine poses (animeng_e3_pc.h) are foot-relative and
  // carry no travel, and the live route (mvLive[0], sec. 11) owns all of it, so fxAtkDX/DY stay 0. This only selects
  // the pose (A1..A6) from ctCronoAttackTraj's timing; the pose cells come from the engine.
}

// ---- Anim-script interpreter: the action-timing layer (disasm/notes/battle_interp_verify.md T2, part 2 P2.B) ----
// $9877 indexes CD/5FF0 (attack, C1/4535) / CD/61F0 (tech, C1/46EF) -> a multi-track bytecode in bank CD (loader
// C1/4562). C1/4CA2 dispatches each opcode through C1/7A6B and advances by its length via C1/75BB (`E6 += A`). The
// total span stays pinned per $9877 (battle_span_emergence.md, "Source notes").
// Opcode length from the handler's canonical advance tail `A9 len 4C BB 75` (LDA #len / JMP C1/75BB); -1 when the
// handler advances another way (resolved by handler address in battleAnimOpLen).
static int battleAnimOpLenRom(const uint8_t* rom, long romLen, int op) {
  if (!rom || op < 0 || op > 0xDA) return -1;
  long jte = ROM_ANIM_OP_JT + (long)op * 2;
  if (jte + 1 >= romLen) return -1;
  int jt = CtRomByte(rom, 0x400000L, (long)(jte)) | (CtRomByte(rom, 0x400000L, (long)(jte + 1)) << 8);
  long hbase = 0x010000L | jt;                          // the handler lives in bank C1
  for (int i = 0; i < 0x60 && hbase + i + 4 < romLen; i++) {
    uint8_t b = CtRomByte(rom, 0x400000L, (long)(hbase + i));
    if (b == 0xA9 && CtRomByte(rom, 0x400000L, (long)(hbase + i + 2)) == 0x4C && CtRomByte(rom, 0x400000L, (long)(hbase + i + 3)) == 0xBB && CtRomByte(rom, 0x400000L, (long)(hbase + i + 4)) == 0x75)
      return CtRomByte(rom, 0x400000L, (long)(hbase + i + 1));                        // A9 len 4C BB 75 -> the operand+opcode length
    if (b == 0x4C || b == 0x60 || b == 0x6B) break;     // other JMP / RTS / RTL -> non-canonical advance
  }
  return -1;
}
static int battleAnimOpHandler(const uint8_t* rom, long romLen, int op) {   // handler addr = the op's class
  if (!rom || op < 0 || op > 0xDA) return -1;
  long jte = ROM_ANIM_OP_JT + (long)op * 2;
  if (jte + 1 >= romLen) return -1;
  return CtRomByte(rom, 0x400000L, (long)(jte)) | (CtRomByte(rom, 0x400000L, (long)(jte + 1)) << 8);
}
// Opcode length: the ROM tail, else the disassembly-resolved fallback for handlers that do not use the canonical
// `LDA #len / JMP $75BB` advance (a handler that reads its own operands via `INY / LDA [$E6],Y` and calls a shared
// routine, e.g. C1/762E for slide/teleport-to-target ops). Each was disassembled at m=1 (the `SEP #20` at C1/4CD2 before
// the dispatch at C1/4CD4), x=0, and checked against the L1.2 opcode table (battle_interp_verify.md T2.B). -1 =
// unresolved: the caller stops that track and traces it rather than guess a length.
static int battleAnimOpLen(const uint8_t* rom, long romLen, int op) {
  // Handlers that branch into a neighbour's body, where the tail scan reads the neighbour's advance: op 5E (C1/5D12,
  // true tail C1/5D0D `LDA #01`), 28 (C1/5840, tail C1/583B) and 2A (C1/5879, tail C1/5874).
  // disasm/notes/battle_asc_ops_orbit_shake_offsets.md sec. 5.1.
  switch (battleAnimOpHandler(rom, romLen, op)) {
    case 0x5D12: case 0x5840: case 0x5879: return 1;
  }
  int n = battleAnimOpLenRom(rom, romLen, op);
  // A scanned 0 is a park tail (`LDA #00 / JMP C1/75BB`: the op re-runs next frame) reached before the handler's
  // real advance -- op D6's C1/73A3 sits ahead of its C1/73A8 `LDA #01` -- so only a positive scan settles it; a 0
  // falls through to the handler-keyed table, and stands only when that table has no entry either.
  if (n > 0) return n;
  switch (battleAnimOpHandler(rom, romLen, op)) {
    case 0x4D04: return 2;   // 02 aa   play animation looped        (C1/4D04)
    case 0x4E22: return 2;   // 03 aa   play animation once          (C1/4E22)
    case 0x4EA2: return 2;   // 04/05/06 aa play first-frame only    (C1/4EA2)
    case 0x56CC: return 2;   // 1E ss   PerformSuperCommand (strike) (C1/56CC)
    case 0x5ADB: return 1;   // 50-55   ShowDamage                   (C1/5ADB)
    case 0x5D1D: return 2;   // 60 pp   switch palette               (C1/5D1D)
    case 0x5DD3: return 2;   // 69 pp   set object palette           (C1/5DD3)
    case 0x5FDE: return 2;   // 72 ff   set facing                   (C1/5FDE)
    case 0x5806: return 1;   // 27      (C1/5806)
    case 0x4F54: return 1;   // 08-0F speed slowest..fastest (L1.2): no operand read before its $A010-indexed
                              //   table lookup (C1/4F54)
    case 0x566C: return 1;   // 1A teleport-to-stored (L1.2): no operand read, JMP C1/561F (C1/566C)
    case 0x567D: return 2;   // 1B tt teleport-to-target (L1.2): INY+LDA[$E6],Y (1 operand) then JSR
                              //   C1/762E (the shared target-coord resolver) (C1/567D)
    case 0x5E87: return 1;   // 6A reset-palette (L1.2): no operand read (C1/5E87)
    case 0x4FE3: return 2;   // 12 tt slide-to-target (L1.2): INY+operand then JSR C1/762E (C1/4FE3)
    case 0x60E6: return 3;   // 76 angle-op (L1.2 "75/76/77/85"): TWO INY+operand pairs (C1/60E6)
    case 0x6258: return 2;   // 85 angle-op (L1.2 "75/76/77/85"): INY+operand (C1/6258)
    case 0x6FFC: return 1;   // D0 draw/hide-shadow (L1.2 "D0/D1"): no operand read (C1/6FFC)
    case 0x6AF0: return 2;   // A9 dd move-forward dd (L1.2 "A8/A9"): INY+operand (C1/6AF0)
    case 0x69C3: return 2;   // A8 dd move-forward dd (L1.2 "A8/A9"): INY+operand (C1/69C3)
    case 0x6751: return 1;   // A2    walk forward until the grid ahead blocks: no operand, C1/6916 `LDA #01` (and
                              //   C1/6911's `LDA #00` park arm)
    // battle_ai_interp.md sec. 11/13: the walk/teleport/slide family and the shadow/misc ops the PC-attack CE blocks
    // and the crit script CD/6E4A use -- each length from the handler's own operand fetches (INY+LDA [$E6],Y count).
    case 0x5409: return 3;   // 16 xx yy  walk-to-XY (grid pathfinder; $8E=3 at C1/5415)
    case 0x541B: return 1;   // 17        walk-to-stored ($5D9E/$5D9F; $8E=1)
    case 0x542D: return 2;   // 18 tt     walk-to-target via 762E (the sec. 11 engage walker; $8E=2)
    case 0x5611: return 3;   // 19 xx yy  teleport-to-XY (instant place C1/561F; $8E=3)
    case 0x6299: return 3;   // 98 mm tt  move-to-resolved-point (the crit leap `98 00 03` / return `98 02 19`)
    case 0x577D: return 3;   // 26 xx yy  (CE/D776's track pointer advances +3)
    case 0x702B: return 1;   // D1        show-shadow (STZ $A5D8,X -- D0's pair, no operand)
    case 0x7579: return 2;   // DA xx     (INY+operand at C1/7579: $9F3B->$99B5 copy gate)
    case 0x672E: return 2;   // 99 xx     move-to-stored-point ($5D9E/F dest, the 98 family body via
                              //   JMP C1/62AA); reads no operand, but its $8E=2 skips one: the advance is 2
    // ---- The PC-script set (bank CE, tables CD/5EC6 physicals + CD/5EF0 techs). Each length is the ROM's own advance
    // (A at the handler's `JMP C1/75BB`) = its `INY / LDA [$E6],Y` operand fetches + 1. Several escape the canonical
    // `A9 nn 4C BB 75` scan: an instruction sits between the LDA and the JMP, or the tail is reached by a branch.
    case 0x58DC: return 1;   // 2D        `LDA #01 / STA $CFFF / JMP C1/75BB` -- 0 operands
    case 0x61EB: return 1;   // 7C        the PC-physical sound op (CD/6D4C[$A4E7]) -- 0 operands
    case 0x74B4: return 4;   // D8 aa bb cc   3 operands ($80/$82/$84+1 at C1/74B4-74C2)
    case 0x705A: return 2;   // D2 tt     1 operand, then JSR C1/762E (the shared target resolver)
    case 0x6F53: return 5;   // C2 a b c d    4 operands; its other tail advances 0 = the park arm (a wait,
                              //   like op 0x24's) -- the 0 is not a length, it is "re-run me next frame"
    case 0x5F13: return 3;   // 6C xx yy  2 operands ($80/$92); the `LDA #03 / STA $8E` at entry is the mode
                              //   byte, not the advance
    case 0x6743: return 3;   // 9A xx yy  2 operands (+ a 0-advance park arm)
    case 0x6F9A: return 3;   // C4 xx yy  2 operands
    case 0x6F75: return 4;   // C3 a b c  3 operands ($80/$82/$84), $8E = 4 at C1/6F90 (the orbit on the stored point, mode 5)
    case 0x691B: return 3;   // A4 xx yy  2 operands
    case 0x521C: return 3;   // 15 xx yy  2 operands (+ a 0-advance park arm)
    case 0x720E: return 1;   // D3        0 operands
    case 0x740B: return 3;   // D7 nn tt  2 operands (INY / LDA [$E6],Y / PHA / INY / LDA [$E6],Y / JSR C1/762E), C1/7463 `LDA #03`
    case 0x6FEF: return 2;   // C5 xx     1 operand
    case 0x4FBF: return 3;   // 10 xx yy  2 operands (+ a 0-advance park arm)
    case 0x4FD1: return 1;   // 11        slide to the stored point: C1/4FD1 loads $5D9E/$5D9F into
                              //   $A2B0/$A2B2, sets mode $8E=1 and BRAs into op 0x12's own body (C1/4FED)
                              //   -- 0 operands (+ a 0-advance park arm, like the rest of the move family)
    case 0x674A: return 2;   // 9B        `LDA #01 / STA $8F / JMP C1/6730` = op 0x99's body -- 0 operands,
                              //   and the 99 family's canonical advance is 2 (its $8E skips one)
    case 0x69BA: return 1;   // A5        `LDA #01 / STA $8E / STZ $8F / JMP C1/692B` -- jumps into op 0xA4's
                              //   body past its operand fetches, so A5 itself reads none
    case 0x7349: case 0x73AD: case 0x7364: return 1;   // D4 / D5 / D6: wait for the move (C1/73A8 `LDA #01 / JMP C1/75BB`)
    case 0x6F31: return 4;   // C1 a b c      three operands ($80/$82/$84 at C1/6F31-6F3E), $8E = 4 (C1/6F4C): the orbit,
                              //   the same C1/6D10 body as C0, parked (C1/6F27 `LDA #00`) until the mover's done flag
                              //   ($A19D / $A1E0) lets C1/6F2C advance by $8E. See battleAscOrbitArm.
    case 0x6CF3: return 5;   // C0 tt a b c   four operands ($86/$80/$82/$84 at C1/6CF3-6D05). Note: the
                              //   `LDA #03 / STA $8F` at C1/6D10 is a mode byte, not the advance (as in op 0x6C).
                              //   The family exits through C1/6F2C `LDA $8E / JMP C1/75BB`, and this op set
                              //   $8E = 5 at C1/6D0C: CE/37D0 `C0 2B 18 80 07 71 ...` lands on op 71 with len 5.
                              //   (C1/6F27 `LDA #00` is the park arm.)
    // op 0x80 (C1/621B) is variable-length and is handled by battleAnimOpLenAt below, not here.
    default:     return n;   // -1: unresolved -> stop the track and trace; 0: a park
  }
}
// Opcode length at a site. Only op 80 (C1/621B) depends on its own operand: it copies n = operand & 0x0F bytes into
// $0053+, `JSL CD/001B`, and advances n + 1 (`LDA $81 / ADC #01 / JMP C1/75BB`). Every other opcode is fixed-width and
// defers to battleAnimOpLen. battle_tech_cyclone_choreography.md.
static int battleAnimOpLenAt(const uint8_t* rom, long romLen, long ip) {
  if (!rom || ip < 0 || ip + 1 >= romLen) return -1;
  int op = CtRomByte(rom, 0x400000L, (long)(ip));
  if (op == 0x80) return 1 + (CtRomByte(rom, 0x400000L, (long)(ip + 1)) & 0x0F);          // C1/621B `ADC #01` on the masked count
  return battleAnimOpLen(rom, romLen, op);
}
// Opcode class by handler address (opcodes sharing a handler share a class).
enum { ANIM_PASS = 0, ANIM_PAUSE, ANIM_WAIT, ANIM_PLAY, ANIM_SUPER, ANIM_SHOWDMG, ANIM_SYNC,
       ANIM_TRACKEND, ANIM_ENDACT };
static int battleAnimOpClass(const uint8_t* rom, long romLen, int op) {
  switch (battleAnimOpHandler(rom, romLen, op)) {
    case 0x4CF0: return ANIM_TRACKEND;                 // 00 Return (STZ $5DAC,X -> this track done)
    case 0x4CF7: return ANIM_ENDACT;                   // 01/2F/56-5C/... EndTech (INC $9876 -> action done)
    case 0x5714: return ANIM_PAUSE;                    // 20 dd pause dd frames (STA $5DFD,X, the frame cost)
    case 0x5756: return ANIM_WAIT;                     // 24 dd wait until sync $5D9D==dd
    case 0x56CC: return ANIM_SUPER;                    // 1E ss the strike (super-command into bank CE)
    case 0x5ADB: return ANIM_SHOWDMG;                  // 50-55 ShowDamage (the number popup)
    case 0x594B: return ANIM_SYNC;                     // 36 INC $5D9D (inter-track sync)
    case 0x4D04: case 0x4E22: case 0x4EA2: return ANIM_PLAY;  // 02/03/04/05/06 playAnim (duration: the boundary)
  }
  return ANIM_PASS;   // facing/sound/palette/priority/counter -> passthrough (no frame cost)
}

// ---- --asccensus (debug): the PC anim scripts' opcode census ----
// Every PC script the ROM can dispatch -- techs (CD/45A6[tid*7] -> $9877 -> CD/5EF0), consumables (CD/5C26[sub*7] ->
// CD/63F0), physical selectors (CD/5EC6) -- walked as the interpreter walks them, with battleAnimOpLenAt's lengths.
// tools/battle_asc_census.py classifies each op; the line format: battle_pc_physical_script.md, "Source notes".
static void ascCensusWalk(const uint8_t* rom, long romLen, long q, int depth, uint8_t* seen, char* order, int* on,
                          char* stop, int stopLen) {
  for (int guard = 0; guard < 512 && q >= 0 && q < romLen; guard++) {
    int op = CtRomByte(rom, 0x400000L, (long)(q));
    if (!seen[op]) { seen[op] = 1; if (*on < 1000) *on += snprintf(order + *on, (size_t)(1024 - *on), "%s%02X", *on ? "," : "", op); }
    int cls = battleAnimOpClass(rom, romLen, op);
    if (cls == ANIM_TRACKEND || cls == ANIM_ENDACT) return;
    if (op == 0x1F) return;                                          // C1/56FB: the super's return
    int len = battleAnimOpLenAt(rom, romLen, q);
    if (len < 0) {
      if (!stop[0]) snprintf(stop, (size_t)stopLen, "%02X@%02X/%04X", op, (int)(0xC0 + (q >> 16)), (int)(q & 0xFFFF));
      return;
    }
    if (op == 0x1E && depth < 3 && q + 1 < romLen) {                   // C1/56CC: CE/0000[ss*2]
      long tb = (long)ROM_CE_SUPER_TBL + (long)CtRomByte(rom, 0x400000L, (long)(q + 1)) * 2;
      if (tb + 1 < romLen) ascCensusWalk(rom, romLen, (long)ROM_CE_BASE | (CtRomByte(rom, 0x400000L, (long)(tb)) | (CtRomByte(rom, 0x400000L, (long)(tb + 1)) << 8)), depth + 1,
                                         seen, order, on, stop, stopLen);
    }
    q += len;
  }
}
void CtBattleAnimOpLens(int out[256]) {
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  for (int op = 0; op < 256; op++) out[op] = rom ? battleAnimOpLen(rom, romLen, op) : -1;
}
void CtBattleAscCensus(void) {
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  if (!rom) { printf("asccensus: no ROM\n"); return; }
  static long donePtr[512]; int nDone = 0;
  for (int kind = 0; kind < 3; kind++) {
    int lo = kind == 0 ? 1 : 0, hi = kind == 0 ? 0x74 : kind == 1 ? (0xCF - 0xBC) : 0x3F;
    for (int id = lo; id <= hi; id++) {
      int sel = kind == 0 ? CtRomByte(rom, 0x400000L, (long)(ROM_PC_TEC_ANIM_CFG + (long)id * 7))
              : kind == 1 ? CtRomByte(rom, 0x400000L, (long)(ROM_ITEM_ANIM_CFG + (long)id * 7)) : id;
      long pte = (kind == 0 ? ROM_PC_TEC_ANIM_TBL : kind == 1 ? ROM_PC_ITM_ANIM_TBL : ROM_PC_ATK_ANIM_TBL) + (long)sel * 2;
      if (pte + 1 >= romLen) continue;
      int ptr = CtRomByte(rom, 0x400000L, (long)(pte)) | (CtRomByte(rom, 0x400000L, (long)(pte + 1)) << 8);
      long hdr = ROM_PC_ANIM_BANK | ptr;
      if (hdr + 4 >= romLen) continue;
      int dup = 0; for (int k = 0; k < nDone; k++) if (donePtr[k] == hdr) dup = 1;
      const char* kn = kind == 0 ? "tech" : kind == 1 ? "item" : "phys";
      int kid = kind == 1 ? id + 0xBC : id;
      if (dup) { printf("asccensus %s %02X sel=%02X CE/%04X same-script\n", kn, kid, sel, ptr); continue; }
      if (nDone < 512) donePtr[nDone++] = hdr;
      int m1 = (CtRomByte(rom, 0x400000L, (long)(hdr)) << 8) | CtRomByte(rom, 0x400000L, (long)(hdr + 1));
      uint8_t seen[256]; memset(seen, 0, sizeof seen);
      char order[1024]; order[0] = 0; int on = 0; char stop[32]; stop[0] = 0;
      long tp = hdr + 4; int nt = 0;
      for (int b = 15; b >= 0; b--) {
        if (!(m1 & (1 << b))) continue;
        if (tp + 1 >= romLen) break;
        long trk = ROM_PC_ANIM_BANK | (CtRomByte(rom, 0x400000L, (long)(tp)) | (CtRomByte(rom, 0x400000L, (long)(tp + 1)) << 8)); tp += 2; nt++;
        ascCensusWalk(rom, romLen, trk, 0, seen, order, &on, stop, (int)sizeof stop);
      }
      printf("asccensus %s %02X sel=%02X CE/%04X tracks=%d ops=%s stop=%s\n", kn, kid, sel, ptr, nt, order,
             stop[0] ? stop : "-");
    }
  }
}
// Walk the anim script for selector `sel` = $9877 (isTech picks CD/61F0, else CD/5FF0) from the ROM and collect into
// h->anim* what the timing layer needs: hasStrike (a 1E), hasShowDmg (a 50), the 20-pause frames on the ShowDamage
// track, the playAnim count and the opcodes used. Returns 1 on a clean walk, 0 if an unknown-length opcode stopped a
// track (traced; the pinned span + the current strike/popup behaviour are the fallback).
static int battleAnimParse(CtBattleHost* h, int sel, int isTech) {
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  h->animParsed = 0; h->animHasStrike = 0; h->animHasShowDmg = 0;
  h->animPauseSum = 0; h->animPlayAnims = 0; h->animScriptPtr = 0; h->animKnockDist = 0;
  if (!rom) return 0;                                   // no ROM -> nothing derivable (never guess)
  long pte = (isTech ? ROM_TEC_ANIM_TBL : ROM_ATK_ANIM_TBL) + (long)(sel & 0xFF) * 2;
  if (pte + 1 >= romLen) return 0;
  int sp = CtRomByte(rom, 0x400000L, (long)(pte)) | (CtRomByte(rom, 0x400000L, (long)(pte + 1)) << 8);
  h->animScriptPtr = sp;
  long hdr = 0x0D0000L | sp;                            // script header, bank CD
  if (hdr + 4 >= romLen) return 0;
  int m1 = (CtRomByte(rom, 0x400000L, (long)(hdr)) << 8) | CtRomByte(rom, 0x400000L, (long)(hdr + 1));              // word 1 = (script[0]<<8)|script[1] (C1:4541-454B $81=hi/$80=lo)
  int m2 = (CtRomByte(rom, 0x400000L, (long)(hdr + 2)) << 8) | CtRomByte(rom, 0x400000L, (long)(hdr + 3));          // word 2 = the A0B3!=0 variant mask (script[2..3])
  // $A0B3 selects between the header's two masks; they are alternatives (loader C1/4562-459B: `LDA $A0B3 / BNE`
  // C1:4566, the tail C1:458F): the normal dispatch ($A0B3 == 0) uses word 1 alone, and word 2's pointers follow word
  // 1's. This walk runs ahead of C1/4099; the loader will see `$A0B3 = $AE94 & 40` (battleOpen409C).
  // battle_span_emergence.md sec. 1.3 and "Source notes".
  int a0b3 = h->mem[0xAE94] & 0x40;
  int useMask = (a0b3 == 0) ? m1 : m2;                  // the dispatched track mask (word 1 in the normal path)
  int pc1 = 0; for (int b = 0; b < 16; b++) if (m1 & (1 << b)) pc1++;   // word-1 popcount (word-2 ptrs follow it)
  int ntracks = 0; for (int b = 0; b < 16; b++) if (useMask & (1 << b)) ntracks++;
  if (ntracks < 1 || ntracks > 16) return 0;            // malformed header -> fallback
  uint8_t covered[256]; memset(covered, 0, sizeof covered);
  long tp = hdr + 4 + (long)((a0b3 == 0) ? 0 : pc1 * 2);   // word 2's pointers sit after word 1's (C1:4584 INX INX)
  int clean = 1, mainFound = 0, mainPause = 0;
  // Which role runs each track: the loader's `ASL $80` walk (C1/4562-458B) shifts the mask out from bit 15 and
  // steps X (the role) once per bit, so the k-th pointer belongs to role 15 - (its bit). Cyclone: mask 9880 ->
  // roles 0, 3, 4, 8 (CE/0917 094D 0960 0970, the choreography dossier's stamps); GATO's physical: 9000 -> roles
  // 0 and 3, the A9 04 on role 3 (CD/7A4E) = the victim's own walk.
  int roleOf[16]; { int k = 0; for (int b = 15; b >= 0 && k < 16; b--) if (useMask & (1 << b)) roleOf[k++] = 15 - b; }
  for (int t = 0; t < ntracks; t++) {
    if (tp + 1 >= romLen) { clean = 0; break; }
    int trkp = CtRomByte(rom, 0x400000L, (long)(tp)) | (CtRomByte(rom, 0x400000L, (long)(tp + 1)) << 8); tp += 2;
    int role = (t < 16) ? roleOf[t] : -1;
    long q = 0x0D0000L | trkp;
    int tPause = 0, tShow = 0;
    for (int guard = 0; guard < 128 && q < romLen; guard++) {
      int op = CtRomByte(rom, 0x400000L, (long)(q)); covered[op] = 1;
      int cls = battleAnimOpClass(rom, romLen, op);
      if (cls == ANIM_TRACKEND || cls == ANIM_ENDACT) break;
      int len = battleAnimOpLenAt(rom, romLen, q);        // at the site: op 80 is counted (C1/621B)
      if (len < 0) { clean = 0; battleAiTraceUnknown(h, "anim-op", (uint8_t)op); break; }
      if (cls == ANIM_PAUSE)    tPause += (len > 1 && q + 1 < romLen) ? CtRomByte(rom, 0x400000L, (long)(q + 1)) : 0;
      else if (cls == ANIM_SUPER)   h->animHasStrike = 1;
      else if (cls == ANIM_SHOWDMG) { h->animHasShowDmg = 1; tShow = 1; }
      else if (cls == ANIM_PLAY)    h->animPlayAnims++;
      // The live-knock op (battle_ai_interp.md sec. 10d-e): a move-forward (A9/A8 dd, arms C1/6AF0 / C1/69C3, writer
      // C1:6B1D) walks the live position of `$A014[$A010]`, the combatant of the role running the track, along the
      // pre-aimed bearing $A5AA. Only role 3 = the primary victim ($A014[3]) is the strike knock; roles >= 4 (C1/6A2A,
      // C1/6A99) move an effect object. battle_enemy_move_target.md.
      else if ((op == 0xA9 || op == 0xA8) && role == 3) {
        int hnd = battleAnimOpHandler(rom, romLen, op);
        if ((hnd == 0x6AF0 || hnd == 0x69C3) && len > 1 && q + 1 < romLen)
          h->animKnockDist = CtRomByte(rom, 0x400000L, (long)(q + 1));
      }
      q += len;
    }
    if (tShow && !mainFound) { mainFound = 1; mainPause = tPause; }   // main track = the ShowDamage one
  }
  h->animPauseSum = mainFound ? mainPause : 0;
  h->animParsed = clean;
  // V3 opcode-coverage report (env-gated CT_BATTLE_TRACE; inert otherwise): which opcodes this script uses.
  { static int on = -1; if (on < 0) { const char* t = getenv("CT_BATTLE_TRACE"); on = (t && *t) ? 1 : 0; }
    if (on) {
      char buf[512]; int n = 0;
      n += snprintf(buf + n, sizeof buf - n, "battletrace f%d anim-coverage $9877=%02X %s CD/%04X a0b3=%d "
                    "tracks=%d parsed=%d strike=%d showdmg=%d pause=%d playanims=%d ops:", h->frames, sel & 0xFF,
                    isTech ? "tech(CD/61F0)" : "atk(CD/5FF0)", sp, a0b3, ntracks, clean, h->animHasStrike,
                    h->animHasShowDmg, h->animPauseSum, h->animPlayAnims);
      for (int op = 0; op < 256 && n < (int)sizeof buf - 24; op++) if (covered[op]) {
        const char* k = "";
        switch (battleAnimOpClass(rom, romLen, op)) {                // annotate the substantive classes
          case ANIM_PAUSE: k="=pause"; break; case ANIM_WAIT: k="=wait"; break;
          case ANIM_PLAY: k="=play"; break;   case ANIM_SUPER: k="=STRIKE"; break;
          case ANIM_SHOWDMG: k="=showdmg"; break; case ANIM_SYNC: k="=sync"; break;
          case ANIM_TRACKEND: k="=ret"; break; case ANIM_ENDACT: k="=end"; break;
          default: if (op != 0x80 && battleAnimOpLen(rom, romLen, op) < 0) k="=UNK"; break;
        }
        n += snprintf(buf + n, sizeof buf - n, " %02X%s", op, k);
      }
      fprintf(stderr, "%s\n", buf);
    }
  }
  return clean;
}

// The PC action span is keyed on the resolved $9877 selector (battle_span_emergence.md sec. 2, battle_polish3.md
// sec. 3.1); unmeasured selectors take the melee 125.
// C1/4A71's verdict for the physical anim selector C1/49FF: can the attacker walk to the target? On CC/F110's grid
// ($7CFD, built at C1/4336) it floods from the attacker's cell (0x20) toward the target's (0xFF); no touch by wave
// $94 = 0x1F is `$92` = 80 (C1/4B71), which C1/4A62 turns into $9930 = 0. battle_pc_physical_script.md.
static int battleTargetWalkable(CtBattleHost* h, int atk, int tgt) {
  const uint8_t* s = h->mem;
  uint8_t g[256];
  battleGridF110(s, g);
  int self = (s[0x1D23 + atk] & 0xF0) | (s[0x1D0C + atk] >> 4);     // C1/4A79-4A89
  int goal = (s[0x1D23 + tgt] & 0xF0) | (s[0x1D0C + tgt] >> 4);     // C1/4A97-4AA4
  if (goal == self) goal = (goal - 0x10) & 0xFF;                    // C1/4AA5-4AAD
  g[self] = 0x20; g[goal] = 0xFF;
  static const int NB[4] = { 0xF0, 0x10, 0xFF, 0x01 };             // C1/4ACA / 4AEA / 4B0A / 4B2A
  uint8_t cur[257], nxt[257]; int nc = 1; cur[0] = (uint8_t)self;
  for (int wave = 1; wave < 0x1F; wave++) {                         // $94 = 1 .. 1E (4B66-4B6E)
    int nn = 0, touched = 0;
    for (int i = 0; i < nc; i++)
      for (int k = 0; k < 4; k++) {
        int cell = (cur[i] + NB[k]) & 0xFF;
        if (g[cell] == 0) { g[cell] = (uint8_t)wave; nxt[nn++] = (uint8_t)cell; }
        else if (g[cell] == 0xFF) touched = 1;
      }
    if (touched) return 1;                                          // 4B4D LDA $92 / BNE -> the path, $92 > 0
    memcpy(cur, nxt, (size_t)nn); nc = nn;                          // (an empty list only runs the waves out)
  }
  return 0;                                                         // 4B71 $92 = 80
}
static int battlePcAnimSpan(int sel) {
  switch (sel & 0xFF) {
    case 0x02: return CT_SPAN_PC_RANGED;        // Marle ranged crossbow (137)
    case 0x01: return CT_SPAN_PC_CRIT;          // Crono's crit (177 = the A=31 instance; the caller
                                                //   re-derives it as A + CT_CRONO_CRIT_SPANEND once the leap
                                                //   arrival A is known -- battle_crit_timeline.md sec. 5.6)
    case 0x0F: return CT_SPAN_PC_RANGED_CRIT;   // Marle crit crossbow (146, range-independent)
    default:   return CT_SPAN_PC_NORMAL;        // 0x00 Crono melee / 0x03 Marle close melee / not measured (125)
  }
}
// battle_tech_slice.md sec. 3.3: the PC tech span, keyed on the tech id and pinned per tech (T3). Not measured:
// techs other than Cyclone, Ice and X-Strike, which take Cyclone's span (sec. 3.3 / G7).
static int battlePcTechSpan(int techId) {
  switch (techId) {
    case 1:    return CT_SPAN_PC_TECH_CYCLONE;  // Cyclone: 313 f (windup 227 + popup 58 + tail 28)
    case 0x0B: return CT_SPAN_PC_TECH_ICE;      // Ice (Marle): 434 f (sec. T4)
    case 0x42: return CT_SPAN_PC_TECH_XSTRIKE;  // X-Strike (Crono+Frog): 264 f (the attract's demo)
    default:   return CT_SPAN_PC_TECH_CYCLONE;  // not measured -> Cyclone's span
  }
}
// battle_item_slice.md sec. 5: the PC item span as the real-time cartridge measured it, keyed on the item id. Not the
// close: an item's script ends its own action with op 01 (C1/40CE; battleAdvanceAction's item arm), which produces the
// logical oracle's spans (battle_asc_inert_ops.md sec. 5). This table is only the no-ROM fallback and the dispatch
// trace's `span=`, as battlePcTechSpan is for techs.
static int battlePcItemSpan(int itemId) {
  switch (itemId) {
    case 0xBD: return CT_SPAN_PC_ITEM_TONIC;    // Tonic: 166 f (sec. 5)
    case 0xC0: return CT_SPAN_PC_ITEM_ETHER;    // Ether (battle_items_nonhp.md sec. 4): 142 f
    case 0xC6: return CT_SPAN_PC_ITEM_HEAL;     // Heal:   125 f
    case 0xC7: return CT_SPAN_PC_ITEM_REVIVE;   // Revive: 218 f
    default:   return CT_SPAN_PC_ITEM_TONIC;    // not measured -> Tonic's span (sec. 5 / O3)
  }
}

// Sec. I, the span: the $9877 anim selector and the $A013 frozen-span length for `atk`'s action. Writes mem[$9877] at
// dispatch and returns the span in real render frames, pinned per (attacker, $9877) above (the selector's CD/5FF0
// anim lengths are the S4 boundary). Called once at dispatch (h->actSpan). `isTech` = the action was opcode 0x02
// (tech), not 0x01 (attack); battleAiTurn already wrote $AE93 (the action's p1, C1/AD02, T1.C) and this only reads it.
int battleActionSpan(CtBattleHost* h, int atk, int isTech) {
  uint8_t* s = h->mem;
  h->actIsTech = isTech;    // sec. 3: the action type, for the ShowDamage-flash gate (battleAdvanceAction)
  int span, resolved = 1;   // resolved = this dispatch wrote $9877 (else it is a prior action's, and parsing it
                             //   would report the wrong script, T2.A)
  // (1) Resolve the anim selector $9877 (T1.C / sec. I): PC -> 0x00; GATO attack A/B via $AE93; GATO song 0x10;
  //     other tech -> its config.
  if (battleIsPc(atk) && h->actItemId > 0) {
    // battle_item_slice.md sec. 5: a PC item's selector = CD/5C26[(itemId-0xBC)*7][0] (C1/475B), its script base
    // CD/63F0[sel*2]; $AE93 = the item id. The span is pinned per item (battlePcItemSpan); the script is not parsed as a
    // CD/5FF0 attack script (Tonic's 0x01 would match Crono's crit there).
    const uint8_t* rom = CtBattleRom(NULL);
    int sub = (h->actItemId >= 0xBC) ? h->actItemId - 0xBC : 0;
    s[0x9877] = rom ? CtRomByte(rom, 0x400000L, (long)(ROM_ITEM_ANIM_CFG + sub * 7)) : 0x01;          // $9877 = CD/5C26[sub*7][0] (Tonic -> 0x01)
    h->animParsed = 0; h->animHasStrike = 0; h->animHasShowDmg = 0;     // bank-CD/CE presentation = boundary (no parse)
    h->animPauseSum = 0; h->animPlayAnims = 0; h->animScriptPtr = 0;
    return battlePcItemSpan(h->actItemId);                              // pinned per item (Tonic -> 166 f, sec. 5)
  }
  if (battleIsPc(atk) && h->actTechId > 0) {
    // battle_tech_slice.md sec. 3.2: a PC tech's selector = CD/45A6[$AE93*7][0] (the PC-tech config table); Cyclone
    // -> 0x01 -> CD/5EF0[0x01*2] = 0x0909, the bank-CE script CE/0909 (sec. 0.6). Its playAnim playback is the
    // sprite-streamer boundary (T3), so the span is pinned per tech (battlePcTechSpan); it is not parsed as a CD/61F0
    // enemy-tech script. The presentation (the CE/D613 whirlwind and poses) is not derived here.
    const uint8_t* rom = CtBattleRom(NULL);
    s[0x9877] = rom ? CtRomByte(rom, 0x400000L, (long)(ROM_PC_TEC_ANIM_CFG + h->actTechId * 7)) : (uint8_t)h->actTechId;   // $9877 = config[+0]
    h->animParsed = 0; h->animHasStrike = 0; h->animHasShowDmg = 0;   // CE presentation = boundary (no CD parse)
    h->animPauseSum = 0; h->animPlayAnims = 0; h->animScriptPtr = 0;
    h->animKnockDist = 0;   // no parse -> no knock (a previous script's knock must not carry over; Cyclone's
                            // role-3 track CE/094D has no A8/A9 and moves the victim by nothing)
    return battlePcTechSpan(h->actTechId);                            // pinned per tech (Cyclone -> 313 f, sec. 3.3)
  }
  if (battleIsPc(atk)) {
    // The PC physical anim selector is distance-gated (battle_polish3.md item 3 / sec. 3): $AE92 = 1 -> C1/49FF sets
    // $9930 from dist^2 of the live feet (C1/2B49 -> $9872) against $9893 = 0x0640 (C1/2AE3); the weapon flag CC/F63C
    // decides what the walk test C1/4A71 adds (melee: its answer always; ranged: only when close). Selector C1/4340: crit
    // ($AE9B bit 7) -> CD/400E[cid]; else in range -> CD/4007[cid]; far -> CD/4000[cid].
    int cid = s[0x2980 + atk];
    const uint8_t* rom = CtBattleRom(NULL);
    int weapRanged = rom ? (CtRomByte(rom, 0x400000L, (long)(ROM_WEAPON_RANGED_TBL + (cid & 0xFF))) == 0) : (cid == 1);
    int melee = 1;                                              // $9930 default 1 (C1/49FF)
    if (h->actTarget >= 0 && h->actTarget < 11) {
      int tgt0 = h->actTarget;
      // C1/4A04-4A24: `$986F` = the actor ($AE91), `$9870` = the primary target ($A017), `$D3-$D6` = their live feet
      // ($1D0C / $1D23).
      s[0x986F] = (uint8_t)atk; s[0x9870] = (uint8_t)tgt0;
      int d3 = BT_LIVEX(h, atk), d4 = BT_LIVEY(h, atk), d5 = BT_LIVEX(h, tgt0), d6 = BT_LIVEY(h, tgt0);
      // C1/4A26 `JSR C1/2AE3`: `$9893` = 0640 (40 px, squared; A9 40 / A9 06), then C1/2B49's metric -- over the two's
      // MIRRORS $A039 / $A050 as they stand (C1/49FF refreshes neither), the sum in sixteen bits -- and `$9872` = FF beyond
      // it. C1/4A29 `LDA $9872 / BPL / STZ $9930`. (The 0x0900 stub is C1/2B2B, the cond-1F counter gate's, not this.)
      battlePosMetric(s, atk, tgt0, 0x0640);
      melee = !(s[0x9872] & 0x80);
      // C1/4A31-4A3D `LDA $AE91 / TAY / JSR C1/0222 / TAX / LDA $C0F700,X / STA $96DB,Y`: the actor turns to its target as
      // the action opens, whatever the verdict, a ranged weapon too. The byte outlives the action (the next re-aim C1/2F54,
      // the publish count `$9912`, the latch `$A098`): disasm/notes/battle_pc_physical_script.md sec. 6.
      BT_PCFACING(h, atk) = ctBattleFaceTab[battleAtan2Dp(s, d3, d4, d5, d6) & 0xFF];
      // C1/4A40-4A6D: a melee weapon (CC/F63C != 0), or a ranged one the distance kept close, then asks C1/4A71 whether
      // the attacker can walk to the target, and that answer is the verdict ($92 < 0 -> $9930 = 0, the far anim).
      if (!weapRanged || melee) melee = battleTargetWalkable(h, atk, tgt0);
    }
    s[0x9930] = (uint8_t)melee;                                // C1/49FF's verdict, read by C1/4394 to pick the config
    int normalSel = rom ? CtRomByte(rom, 0x400000L, (long)((melee ? ROM_NORMAL_ANIM_TBL : ROM_FAR_ANIM_TBL) + (cid & 0xFF))) : 0x00;
    if (h->actCrit) {
      // Crit (C1/435B: LDA $AE9B / BPL normal): $9877 = CD/400E[cid], range independent (Crono 0x01/177, Marle
      // 0x0F/146). The whole-screen white flash is a property of the crit anim (battle_crit.md sec. C.3): Crono's
      // 0x01 flashes, Marle's 0x0F does not, so 0x0F is excluded from the `csel != normalSel` proxy. Not measured:
      // Lucca, Frog and the others keep the proxy (a crit anim distinct from the normal is presumed to flash).
      int csel = rom ? CtRomByte(rom, 0x400000L, (long)(ROM_CRIT_ANIM_TBL + (cid & 0xFF))) : normalSel;
      s[0x9877] = (uint8_t)csel;
      h->actCritFlash = (csel != normalSel) && csel != 0x0F && !h->actPhysScript;   // (a scripted crit flashes by its own ops)
      span = battlePcAnimSpan(csel);
      // battle_crit_timeline.md sec. 5.6: Crono's crit span is A + 146 (battlePcAtkArm, which ran just before,
      // computed the leap arrival A).
      if (csel == 0x01 && h->pcAtkAnchored && h->pcAtkArrRel >= 0)
        span = h->pcAtkArrRel + CT_CRONO_CRIT_SPANEND;
    } else {
      s[0x9877] = (uint8_t)normalSel;                            // close CD/4007[cid] (Crono 0x00, Marle 0x03) / far CD/4000[cid] (Marle 0x02)
      span = battlePcAnimSpan(normalSel);
    }
  } else {
    int id = s[battleBlock(atk) + 0];    // enemy id (stageAll writes block+0 = id)
    int ae93 = s[0xAE93];
    if (id == ENEMY_ID_GATO && isTech && ae93 == 0x10) {  // GATO's song: tech `02 10 05 00` -> $AE93=0x10 ->
      s[0x9877] = 0x10;                                   //   the third anim-dispatch path C1/469A (T1.D).
      span = CT_SPAN_GATO_SPEC;                           //   311 f. Effect = anim/span only (see battleOpenAction).
    } else if (!isTech) {
      // Enemy attack: the $AE93 switch at C1/44AF, read from the ROM: `$AE93 == 0` -> CD/4926,X, else (C1/44E0) CD/4F26,X
      // -- a stride-6 record, $9877 then $987A/$987B/$987E/$9881/$9884; X = the enemy id * 6. The enemy path goes through
      // CD/5FF0 (writer C1:453C), the PC physical through CD/5EC6 into bank CE (battle_sfx_ops_inputs.md sec. 4.2).
      long arl = 0; const uint8_t* arom = CtBattleRom(&arl);
      unsigned selOff = (unsigned)((ae93 == 0) ? ROM_ENEMY_ATK_ANIM_A : ROM_ENEMY_ATK_ANIM_B) + (unsigned)id * 6;
      if (arom && selOff < (unsigned long)arl) s[0x9877] = CtRomByte(arom, 0x400000L, (long)(selOff));
      else resolved = 0;                                    // no ROM -> never guess a selector
      // The span returned here is only the parse-fail fallback: a parsed script closes the action at its own op 01
      // plus C1/40D3-41BA's tail (battleAdvanceAction, the enemy action's close). One script can give different
      // spans over different walks: its move ops park until the mover arrives.
      span = (id == ENEMY_ID_GATO) ? ((ae93 == 0) ? CT_SPAN_GATO_A : CT_SPAN_GATO_B) : CT_SPAN_ENEMY_AVG;
    } else {
      // Any other tech: C1/4682-4697 `LDA $AE93 / REP #20 / STA $80 / ASL x3 / SBC $80 / TAX / LDA $CD5526,X /
      // STA $9877` -- the config record's +0, not the id (they agree for every id below 71; 65 records differ:
      // 71 -> 7D, C1 -> B1, E8 -> 36, E9 -> B0 ..).
      { long crl = 0; const uint8_t* crom = CtBattleRom(&crl);
        unsigned co = ROM_ENEMY_ACT_CFG + (unsigned)ae93 * 7;
        s[0x9877] = (crom && (long)co < crl) ? CtRomByte(crom, 0x400000L, (long)(co)) : (uint8_t)ae93; }
      span = CT_SPAN_ENEMY_AVG;
    }
  }
  // (2) Parse the ROM anim script (CD/5FF0|61F0[$9877]): it drives the strike (1E) / ShowDamage (50) events and the
  //     V3 coverage report, and checks the pinned span (sec. I). Only when $9877 was resolved above (else
  //     animParsed stays 0, the fallback).
  if (resolved) battleAnimParse(h, s[0x9877], isTech);
  else { h->animParsed = 0; h->animHasStrike = 0; h->animHasShowDmg = 0; h->animPauseSum = 0;
         h->animPlayAnims = 0; h->animScriptPtr = 0; }
  return span;
}

// ---- PC pose-window ladder (C1/34DB, C1/369A; disasm/notes/battle_pc_pose_ladder.md) ----
// D1/5F42 + charId*4 + facing: the one-shot fallen pose. It equals each character's +0x20 window, which is
// why the defeat arm and a single death look the same.
#define ROM_PC_DOWN_TBL 0x115F42u

// C1/34DB / C1/356D / C1/354D -- the three stagers, which differ only in the window and $5DDE:
//   entrance  win 0x30, $5DDD=1 $5DDE=0     victory  win 0x28, 0/0     defeat  win 0x20, 0/1
// plus the shared tail C1/35DD: per seat, cursor = 0xFF, dwell = 1+seat (C1/3665's stagger 1/2/3).
void CtBattlePcLadderArm(CtBattleHost* h, int win, int defeatArm) {
  if (!h) return;
  for (int seat = 0; seat < 3; seat++) {
    // C1/34E4 (entrance) / C1/35B7 (victory): `LDA $A09B,X / BEQ -> the window ; else #00` -- a seat whose
    // character carries the $7F00B4 flag gets window 0. The defeat arm C1/354D has no such test.
    h->pcLadderWin[seat]    = (!defeatArm && h->mem[0xA09B + seat]) ? 0 : win;
    h->pcLadderCur[seat]    = -1;
    h->pcLadderDwell[seat]  = 1 + seat;
    h->pcLadderPose[seat]   = -1;
    h->pcLadderFacing[seat] = CtBattlePcFacing(h->mem, h, seat);   // the copier resolves facing once
  }
  // C1/367D-3699, the copier's tail: `STZ $E5 / STZ $A4 / LDA #40 / STA $5DC9 / loop: JSR C1/007E (wait one
  // frame) / JSL CD/0009 / JSR C1/369A / DEC $5DC9 / BNE loop / STZ $E5 / STZ $A4 / RTS`. This loop is the
  // stepper C1/369A's only caller: the ladder runs for 64 frames after the arm and never again, and the boot
  // waits inside it.
  h->pcLadderTick = 0;                                            // 1367D STZ $E5
  h->mem[0x00E5] = 0; h->mem[0x00A4] = 0; BT_SCHEDA4(h) = 0;        // 1367D STZ $E5 / 1367F STZ $A4 (the bytes)
  h->pcLadderLoop = 0x40;                                         // 13681 LDA #40 / STA $5DC9
  h->pcLadderDefeat = defeatArm;
  if (getenv("CT_BATTLE_TRACE")) {
    for (int seat = 0; seat < 3; seat++) {
      if (h->mem[0x2980 + seat] & 0x80) continue;
      int cid = h->mem[0x2980 + seat] & 7;
      char pb[64] = "", db[64] = "";
      for (int k = 0; k < 8; k++) {
        int pv = CtBattlePcWinPose(cid, h->pcLadderWin[seat], k, h->pcLadderFacing[seat]);
        int dv = CtBattlePcWinDwell(cid, h->pcLadderWin[seat], k);
        char t[8];
        snprintf(t, sizeof t, "%02X", pv < 0 ? 0xFF : pv); strncat(pb, t, sizeof pb - strlen(pb) - 1);
        snprintf(t, sizeof t, "%d", dv < 0 ? 0 : dv >> 1);  strncat(db, t, sizeof db - strlen(db) - 1);
        if (k < 7) { strncat(pb, ",", sizeof pb - strlen(pb) - 1); strncat(db, ",", sizeof db - strlen(db) - 1); }
      }
      fprintf(stderr, "pcladder f%d seat=%d cid=%d win=$%02X face=%d poses=%s dwells=%s" CT_BATTLE_NL,
              h->frames, seat, cid, h->pcLadderWin[seat], h->pcLadderFacing[seat], pb, db);
    }
  }
}
// D1/5F42's one-shot: published on the seat's death and held (the stepper below skips a dead seat in
// every arm but the defeat one, so nothing overwrites it).
void CtBattlePcLadderFallen(CtBattleHost* h, int seat) {
  if (!h || seat < 0 || seat >= 3 || !gRom) return;
  int cid = h->mem[0x2980 + seat] & 7;
  if (h->mem[0x2980 + seat] & 0x80) return;
  int face = CtBattlePcFacing(h->mem, h, seat) & 3;
  long a = (long)ROM_PC_DOWN_TBL + cid * 4 + face;
  if (a >= gRomLen) return;
  h->pcLadderPose[seat] = CtRomByte(gRom, 0x400000L, (long)(a));
  BT_PCPUB(h, seat) = CtRomByte(gRom, 0x400000L, (long)(a));                       // the same $9907,X the idle walk reads back (C1/1C66)
  h->pcLadderWin[seat]  = -1;                     // no ladder for a fallen seat: the pose holds
  if (getenv("CT_BATTLE_TRACE"))
    fprintf(stderr, "pcfallen f%d seat=%d cid=%d face=%d pose=%02X (D1/5F42)" CT_BATTLE_NL,
            h->frames, seat, cid, face, h->pcLadderPose[seat]);
}
// C1/369A + C1/36A1, the PC pose ladder: one tick every other render frame; per seat the dwell countdown $5DBD,X, the
// cursor $5DC1,X (caps at 8), the reload $922D,Y (0 = terminator, the pose holds), the publish $9245,Y through
// C1/1C4A. battle_pc_pose_ladder.md.
// A PC's cells are the tiles its seat has in VRAM: C1/1C4A only builds ($9907,X, $7E:64AD..), the NMI's CF/E3F8
// uploads group 0 (`$A4`, `$E5`), and the ladder's last pass (C1/3686's 64th call of C1/369A) is never uploaded.
// gPcTileHeld[seat] is the pose the seat's tiles still are (-1: the published one), dropped by the next group-0
// upload or when a script publishes for the seat (CF/E481 on `$A012`). battle_picture_lags.md.
static int gPcTileHeld[3] = { -1, -1, -1 };
int CtBattlePcTileHeld(int seat) { return (seat >= 0 && seat < 3) ? gPcTileHeld[seat] : -1; }
static void battlePcTileUploaded(void) { gPcTileHeld[0] = gPcTileHeld[1] = gPcTileHeld[2] = -1; }   // group 0 goes to VRAM
void CtBattlePcLadderTick(CtBattleHost* h) {
  if (!h) return;
  if (h->pcLadderLoop <= 0) return;                             // C1/368D is the stepper's only caller: 64 frames per arm
  h->pcLadderLoop--;                                            // 13690 DEC $5DC9
  uint8_t* s = h->mem;
  // C1/3693 BNE / C1/3695-3697 `STZ $E5 / STZ $A4` once $5DC9 reaches 0 -- after this frame's C1/369A.
  if (h->pcLadderTick == 0) {                                   // 1369A `LDA $E5 / BNE`: INC $E5 and nothing else
    h->pcLadderTick = 1; s[0x00E5]++;
    if (!s[0x00A4] && !s[0xA013]) battlePcTileUploaded();       // (this frame's NMI: CF/E3F8 on group `$A4` = 0)
    if (h->pcLadderLoop == 0) { s[0x00E5] = 0; s[0x00A4] = 0; BT_SCHEDA4(h) = 0; }
    return;
  }
  h->pcLadderTick = 0;
  s[0x00E5] = 0;                                                // 136A1 STZ $E5 (then the seat loop on $A4)
  // A dead seat's fallen pose sits in $9907 (pcPub, written by CtBattlePcLadderFallen), which the stance draws.
  for (int seat = 0; seat < 3; seat++) {
    if (h->pcLadderWin[seat] < 0) continue;                      // disarmed (or holding a fallen pose)
    if (s[0x2980 + seat] & 0x80) continue;                       // 136BF absent seat
    if (!h->pcLadderDefeat && (s[0x5E2D + seat * 0x80 + 0x1D] & 0x80)) continue;   // 136B4 dead
    if (--h->pcLadderDwell[seat] > 0) continue;                  // 136C7
    if (h->pcLadderCur[seat] >= 7) { h->pcLadderCur[seat] = 8; continue; }         // 136CC cap at 8
    h->pcLadderCur[seat]++;
    int cid = s[0x2980 + seat] & 7, cur = h->pcLadderCur[seat];
    int dw = CtBattlePcWinDwell(cid, h->pcLadderWin[seat], cur);
    if (dw <= 0) { h->pcLadderDwell[seat] = 0x100; continue; }   // 136E7: the terminator -> hold
    h->pcLadderDwell[seat] = dw >> 1;                            // 13639 LSR (the copier's own shift)
    int pv = CtBattlePcWinPose(cid, h->pcLadderWin[seat], cur, h->pcLadderFacing[seat]);
    if (pv >= 0 && h->pcLadderLoop == 0 && gPcTileHeld[seat] < 0) {   // the loop's last call: built, not uploaded
      int was = h->pcLadderPose[seat] >= 0 ? h->pcLadderPose[seat] : BT_PCPUB(h, seat);
      if (was != pv && was != 0xFF) gPcTileHeld[seat] = was;
    }
    if (pv >= 0) { h->pcLadderPose[seat] = pv; BT_PCPUB(h, seat) = pv; }   // 136F6 publish -> $9907,X (C1/1C66)
    { static int wt = -1; if (wt < 0) { const char* t = getenv("CT_BATTLE_WALKTRACE"); wt = (t && *t) ? 1 : 0; }
      if (wt && pv >= 0) fprintf(stderr, "pcladderpub f%d seat=%d win=%02X cur=%d pose=%02X" CT_BATTLE_NL, h->frames, seat, h->pcLadderWin[seat], cur, pv); }
  }
  s[0x00A4] = 0; BT_SCHEDA4(h) = 0; s[0x00E5] = 0;                 // 1370F STZ $A4 / 13711 STZ $E5 (and, at the loop's end,
}                                                               //   C1/3695-3697 the same two)
int CtBattlePcLadderPose(const CtBattleHost* h, int seat) {
  return (h && seat >= 0 && seat < 3) ? h->pcLadderPose[seat] : -1;
}
// CC/F06B, called only at an action's open (C1/405B) and close (C1/4119), zeroes $5D80..$5E0C: the ladder's
// dwells, cursors, loop count, $5DDD/$5DDE and windows. $9907 is outside that range, so the last published pose
// stays on screen (pcPub keeps it; only the port's hand-off arbiter pcLadderPose is dropped, so the acting PC's
// swing/crossbow layers take over).
void CtBattlePcLadderWipe(CtBattleHost* h) {
  if (!h) return;
  { static int wt = -1; if (wt < 0) { const char* t = getenv("CT_BATTLE_WALKTRACE"); wt = (t && *t) ? 1 : 0; }
    if (wt && (h->pcLadderWin[0] >= 0 || h->pcLadderWin[1] >= 0 || h->pcLadderWin[2] >= 0 || h->pcLadderLoop > 0))
      fprintf(stderr, "pcladderwipe f%d win=%d,%d,%d loop=%d" CT_BATTLE_NL, h->frames,
              h->pcLadderWin[0], h->pcLadderWin[1], h->pcLadderWin[2], h->pcLadderLoop); }
  for (int seat = 0; seat < 3; seat++) {
    h->pcLadderWin[seat] = -1; h->pcLadderCur[seat] = -1; h->pcLadderDwell[seat] = 0; h->pcLadderPose[seat] = -1;
  }
  h->pcLadderLoop = 0; h->pcLadderTick = 0; h->pcLadderDefeat = 0;
  // The WRAM the same routine clears (CC/F06B): $5D80..$5E0C (`LDX #8C / STZ $5D80,X`), the eleven roles $A014,X to FF,
  // $A3D4,X / $A4A4,X / $A4AF,X / $A0DC,X to 0 ($A4A4/$A4AF/$A0DC are cleared below, $A3D4 is host state here), and
  // `STZ $9876`. battle_action_state_leak.md.
  memset(h->mem + 0x5D80, 0, 0x8D);                                 // CC/F06B-F073
  memset(h->mem + 0xA240, 0, 0x40);                                 // CC/F074-F07B: the effect objects' points and offsets
  memset(h->mem + 0xA124, 0, 0x84);                                 // CC/F07D-F084 (the blink counters $A17C/$A187 among them)
  memset(h->mem + 0xA1A8, 0, 0x40);                                 // CC/F09D-F0A4: the effect objects' animation state
  memset(h->mem + 0xA3B9, 0, 8);                                    // CC/F0AF-F0B5: the palette cycles
  memset(h->mem + 0xA3DF, 0, 0x58);                                 // CC/F0C4-F0CB: the before/after matrix
  memset(h->mem + 0xA437, 0xFF, 8);                                 // CC/F0CD-F0D6: no object follows anything
  for (int k = 0; k < 11; k++) { h->ascHopY[k] = 0; h->mem[0xA4A4 + k] = 0; h->mem[0xA4AF + k] = 0; }   // CC/F091 / F094
  memset(h->mem + 0xA0DC, 0, 11);                                   // CC/F097: the digit rows' second-curve flags (C1/5BA1's)
  h->mem[0xA3D1] = 0; h->mem[0xAC5A] = 0;                           // CC/F0E3 / CC/F0FB
  h->mem[0x9931] = 0;                                               // CC/F0E6: the rebuild counter restarts
  memset(h->mem + 0xA4E8, 0, 6);                                    // CC/F0B8 `STZ $A4E8,X` x4, CC/F0BE-F0C1 $A4EC $A4ED
  for (int k = 0; k < 11; k++) h->mem[0xA014 + k] = 0xFF;           // CC/F086-F09B
  h->mem[0x9876] = 0;                                               // CC/F0E9
}

// C1/4058 `INC $A0FD / JSL CC/F06B / JSR C1/007E`: the turn's action state wipes on its own frame, two waits (C1/405F,
// C1/40A0) before C1/40A6's `INC $A013`, where the port arms those waits (pcThinkDelay, enThinkDelay at 2). The wipe
// restarts `$9931` (CC/F0E6), so the action's C1/10FA passes take their phase from here.
static void battleOpenWipe(CtBattleHost* h) {
  h->mem[0xA0FD]++;                                                // C1/4058 INC $A0FD (CF/EFB4: the walkers stop)
  CtBattlePcLadderWipe(h);
  h->actOpenWiped = 1;
}
int CtBattlePcFacing(const uint8_t* mem, const CtBattleHost* h, int seat) {
  if (seat < 0 || seat > 2 || !mem) return 1;
  if (h && h->mvInited) return BT_PCFACING(h, seat) & 3;              // staged (+ attack-phase re-stamps)
  // No staged host (e.g. the RENDERWRAM synthetic host): compute from the staged feet directly.
  int lx[11], ly[11];
  for (int c = 0; c < 11; c++) { lx[c] = 0; ly[c] = 0; }
  for (int s2 = 0; s2 < 3; s2++) {
    const uint8_t* r = mem + 0x29B0 + s2 * 5;
    lx[s2] = 16 * r[0] + r[2]; ly[s2] = 16 * r[1] + r[3];
  }
  for (int slot = 0; slot < 8; slot++) {
    const uint8_t* r = mem + 0x29BF + slot * 12;
    if (r[6] != 0) continue;
    lx[3 + slot] = 16 * r[0] + r[2]; ly[3 + slot] = 16 * r[1] + r[3];
  }
  return battlePcAimFacing(mem, lx[seat], ly[seat], lx, ly);
}
// Stage the live positions at battle begin: $1D0C+cmb / $1D23+cmb = 16*rel + fine (the staged foot) for every present
// combatant and every PC seat, from the PC records $29B0+5*seat and the enemy records $29BF+12*slot. Also computes the
// per-combatant box half-extent and clears the mover state. Called once by CtBattleBegin after stageAll.
static void battleMoveInit(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int i = 0; i < 8; i++) {
    BT_MVMODE(h, i) = 0xFF; BT_MVTARGET(h, i) = -1;   // $974A = FF at the boot (CC/E34E) until the walk's first commit
    BT_MVSAVEMODE(h, i) = 0; BT_MVRECX(h, i) = 0; BT_MVRECY(h, i) = 0;   // the settle/re-acquire pair
    BT_MVPHASE(h, i) = 0; BT_MVACTIVE(h, i) = 0; BT_MVWALKING(h, i) = 0;
    BT_MVSEGPERIOD(h, i) = 4; BT_MVPHASESTEP(h, i) = 1;      // overwritten below from the E4/F609 record byte (CC/EBCC-EBE0)
    BT_MVSEGCAD(h, i) = 4; BT_MVMODECAD(h, i) = 0x20;       // $9897 = 0x20 for every slot (CC/E3F6), re-staged per enemy below
    BT_MVMODERELOAD(h, i) = 0x20;                         //   with its own reload $989F (CC/EBF0-EBFA)
    h->aiTurnAdv[i] = 0;                                          // no action's step pending (C1/8E4A)
    BT_MVREQ(h, i) = 0; BT_ENFACINGPUB(h, i) = 0;                       // $5E0D / $96E9 zeroed by the boot wipe (CF/FB9A)
    for (int k = 0; k < 8; k++) { BT_IDLEPOSE(h, i, k) = 0; BT_IDLEDWELL(h, i, k) = 0; }   // $97D9/$9799: empty until
    BT_IDLETIMER(h, i) = (i < 4) ? 1 : 2;                            //   the first commit builds them (C1/33E1/33FD)
    BT_IDLECUR(h, i) = 0; BT_IDLEDEFER(h, i) = 0; h->idleDeathPose[i] = 0xFF;   // $9694 boot: CC/E2E8-E2FB (1,1,1,1,2,2,2,2)
    if (i < 3) {                                                  // the PC group's boot (C1/34CD-34D7 + the wipe)
      BT_PCTIMER(h, i) = 1 + i; BT_PCIDX(h, i) = 0; BT_PCPUB(h, i) = 0xFF; BT_PCWINLAST(h, i) = 0;
      BT_PCDEFER(h, i) = 0;
    }
    { const uint8_t* r = s + 0x29BF + i * 12;                     // $9907 boot publish = $A4DC = record +4
      BT_IDLEPUB(h, i) = (r[6] & 0x80) ? 0xFF : r[4]; gGatherGen[3 + i]++; }              //   (CC/EA9E -> C1/34BA -> C1/1C66); FF = empty (CC/E366)
    BT_ENFACING(h, i) = 0;     // raw $96DE = zeroed at battle boot (CF:FB9A); only the aim sites stamp it
    h->mvFacing[i] = 1;   // $96DE default 1 = down/front, faces the party (battle_facing_engine.md sec. 2.6)
  }
  h->mvPendAtk = -1; h->mvPendTgt = -1; h->mvPendTech = 0; h->mvPendDecoded = 0;
  BT_PCAIMLATCH(h) = 0;                                               // $A098 (the boot wipe)
  // The other mover bytes ($9786, $98AF/$98B7, $99CF/$99D0, $9FF7, $A5CD, $A5F4, $A5FC/$A5FD, $A605..$A625, $9875) lie in
  // CF/FB92's range and are zeroed by battleBootWipe before stageAll, the ROM's order: wipe, then the loaders. The boot
  // never writes $9786/$98AF/$98B7 again; their first writer is a mode handler (C1/37B3-37D7).
  h->scanCur = 0; h->scanTotal = 0;                                // armed by battleCombatStart's boot block
  for (int i = 0; i < 8; i++) { BT_ENARRIVE(h, i) = 0; BT_MVREFX(h, i) = 0; BT_MVREFY(h, i) = 0; }
  // The arena collision grid (CC/E45E-E4B8, battle_ai_interp.md sec. 9): $7BFD[16x16] = the static border template
  // (rows 0-1/13-15 and cols 0-1/14-15 = 0xC0) OR'd with the field-projected planes: bit 7 of $2B23,X >> 1 (the
  // mover-solid window -> bit 6) | bit 7 of $2A23,X. $2A23/$2B23 are staged by the field transfer (field.c).
  for (int X = 0; X < 256; X++) {
    int r = X >> 4, c2 = X & 15;
    uint8_t t = (r <= 1 || r >= 13 || c2 <= 1 || c2 >= 14) ? 0xC0 : 0x00;
    s[0x7BFD + X] = (uint8_t)(t | ((s[0x2B23 + X] & 0x80) >> 1) | (s[0x2A23 + X] & 0x80));
  }
  // CC/E4BA-E4C9: the Tech list's character rows $99E3 x $500 := 2900 (C1/0A88 writes them from the first open on).
  for (int i = 0; i < 0x500; i += 2) { s[0x99E3 + i] = 0x00; s[0x99E4 + i] = 0x29; }
  // CC/E4CB-E4FA, the same stager: the strip's text images cleared to 2900 -- $A6E1 x $180 (CC/E4CB) and $0CC0 x $4C0
  // (CC/E4DC, the text map's rows 1..19: the command level, then $0E40.. and the item list's $0E80..) -- and `LDA $D15800,X
  // / STA $0B40,X` for X < $180 (CC/E4ED): the frame rows start as the base.
  for (int i = 0; i < 0x180; i += 2) { s[0xA6E1 + i] = 0x00; s[0xA6E2 + i] = 0x29; }
  for (int i = 0; i < 0x4C0; i += 2) { s[0x0CC0 + i] = 0x00; s[0x0CC1 + i] = 0x29; }
  battleHudChromeBase(s);
  // CC/E4FC-E563: the message window's tilemap rows $7FFD.., and `$80FD,X := 29FF` for X = $C0..$1FE -- among them
  // $81BD..$81FC, the source of BG3 row 0 (CC/E0AF).
  battleMsgWindowImage(s);
  for (int cmb = 0; cmb < 11; cmb++) { BT_MVEXTENT(h, cmb) = 8; BT_MVEXTENTY(h, cmb) = 8; BT_LIVEX(h, cmb) = 0; BT_LIVEY(h, cmb) = 0; }
  for (int seat = 0; seat < 3; seat++) {                           // PCs: $29B0 + 5*seat -> foot
    const uint8_t* r = s + 0x29B0 + seat * 5;
    if (!battlePresent(s, seat)) {                                 // CC/E941-E95D stage an absent seat's foot too (8-bit):
      BT_LIVEX(h, seat) = (uint8_t)((r[0] << 4) + r[2]);            //   nothing moves it again, and program op AF (CD/20F3)
      BT_LIVEY(h, seat) = (uint8_t)((r[1] << 4) + r[3]);            //   reads it
      continue;
    }
    if (!battlePresent(s, seat)) {
      BT_LIVEX(h, seat) = (uint8_t)((r[0] << 4) + r[2]);
      BT_LIVEY(h, seat) = (uint8_t)((r[1] << 4) + r[3]);
      continue;
    }
    BT_LIVEX(h, seat) = 16 * r[0] + r[2]; BT_LIVEY(h, seat) = 16 * r[1] + r[3];
    BT_MVEXTENT(h, seat) = battleMoveExtent(seat, 0); BT_MVEXTENTY(h, seat) = battleMoveExtentY(seat, 0);
  }
  for (int slot = 0; slot < 8; slot++) {                           // enemies: $29BF + 12*slot -> foot
    int cmb = slot + 3;
    // CC/EA5B-EA67: `LDA $29C5,X / BPL` -- the record's id high byte is the only gate: a slot hidden at the start ($29C6
    // bit 7, an enemy that appears later) is loaded like the others, and its id word lands in $9853 for C1/4497.
    const uint8_t* r = s + 0x29BF + slot * 12;
    if (r[6] & 0x80) continue;                                     // an empty slot (id FFFF)
    BT_LIVEX(h, cmb) = 16 * r[0] + r[2]; BT_LIVEY(h, cmb) = 16 * r[1] + r[3];
    BT_MIRX(h, cmb) = BT_LIVEX(h, cmb); BT_MIRY(h, cmb) = BT_LIVEY(h, cmb);
    s[0x9FF7 + cmb] = (uint8_t)(r[7] & 0x80);                      // CC/EAB5-EABA `LDA $29C6,X / AND #80 / STA $9FF7,Y`:
                                                                   //   hidden from the start (out of the target lists)
    BT_MVEXTENT(h, cmb) = battleMoveExtent(cmb, r[5]);
    BT_MVEXTENTY(h, cmb) = battleMoveExtentY(cmb, r[5]);
    { const uint8_t* fer = CtBattleFieldEnemyRecs();               // E4/F600 + id*10, byte +9 (CC/EBCC-EBE0):
      int id = r[5];                                                 //   & 7 -> $98C2,Y the phase step per wrap,
      int b9 = fer ? fer[(size_t)id * 10 + 9] : 0x41;                //   >> 4 -> $9742,Y the reload, also seeded into
      BT_MVPHASESTEP(h, slot) = b9 & 7; BT_MVSEGPERIOD(h, slot) = b9 >> 4; //   $9819,Y (CC/EBE0). Hetake/Avian 0x41 = 4/+1,
      BT_MVSEGCAD(h, slot) = BT_MVSEGPERIOD(h, slot);                      //   Beetle 0x61 = 6/+1
      // CC/EBE3-EBFA: the handler pass's reload $989F,Y = CC/F544[((period >> 1) << 2) + (step >> 1)] and the counter
      // $9897,Y = it + $80 (the slot). CC/EBFD-EC0B: $9853,X / $9854,X = the enemy's id as a word (the loader's $8C,
      // zero-extended), which C1/4497 indexes by. battle_yakra.md.
      s[0x9853 + slot * 2] = (uint8_t)id; s[0x9854 + slot * 2] = r[6];   // $8C / $8D = the record's word (CC/EAD2)
      // CC/EC0B-EC1E, right after: `BNE ->EC21` (the id's high byte), `LDA $9853,X / CMP #D8 / BEQ / CMP #94 / BEQ / CMP #AD /
      // BNE ->EC21`, then `LDX $80 / INC $1D26,X`: these three enemies stand one pixel lower than their staged record.
      if (id == 0xD8 || id == 0x94 || id == 0xAD) { BT_LIVEY(h, cmb) = (BT_LIVEY(h, cmb) + 1) & 0xFF; BT_MIRY(h, cmb) = BT_LIVEY(h, cmb); }
      { long rl = 0; const uint8_t* crom = CtBattleRom(&rl);
        int ix = (((BT_MVSEGPERIOD(h, slot) >> 1) << 2) + (BT_MVPHASESTEP(h, slot) >> 1)) & 0xFF;
        int rel = (crom && rl > 0x0CF544L + ix) ? CtRomByte(crom, 0x400000L, (long)(0x0CF544 + ix)) : 0x20;
        BT_MVMODERELOAD(h, slot) = rel;
        BT_MVMODECAD(h, slot) = (rel + slot) & 0xFF; }
      // CC/EB75-EB83, the same loader, byte +4: `LDA $E4F604,X / STA $9700,Y` (the staged flags byte) then `AND #80
      // / BEQ / STA $A5C5,Y / STA $A5D0,Y` -- bit 7 alone, into $A5C5+slot (never read) and $A5D0+slot = $A5CD+cmb,
      // the byte C1/28C2 reads to skip a body: the airborne Avian Chaos (id $19, byte +4 = C0) blocks nobody.
      // Bits 2, 3 and 5 are handled below.
      { int f4 = fer ? fer[(size_t)id * 10 + 4] : 0;
        s[0x9700 + slot] = (uint8_t)f4;
        if (f4 & 0x80) { s[0xA5C5 + slot] = 0x80; s[0xA5CD + cmb] = 0x80; }
        // CC/EB95-EBA3 `AND #20 / BEQ / LDA $80 / TAX / INC $A006,X` -- `$A003,cmb`, the flag C1/5B4D (the number's
        // origin, battlePopupOrigin) reads; then CC/EBB0-EBBE `LDA $E4F605,X / STA $970B,Y`, `LDA $E4F606,X / STA
        // $9716,Y` -- the offsets `$9708,cmb` / `$9713,cmb` it adds (and the hand's, CtBattleCursorOfs).
        if (f4 & 0x20) s[0xA003 + cmb]++;   // (A FLAGGED ENEMY'S OWN OFFSET)
        if (fer) { s[0x9708 + cmb] = fer[(size_t)id * 10 + 5]; s[0x9713 + cmb] = fer[(size_t)id * 10 + 6]; }
        // CC/EBA4-EBA9 `LDA $9700,Y / AND #04 / STA $A08F,Y` (no branch): `$A08C,cmb`, the part of the boss the arena is
        // (C1/5DEA, CD/0043's D0066 arm).
        s[0xA08F + slot] = (uint8_t)(f4 & 0x04);
        // CC/EB86-EB92: `AND #08 / BEQ / INC $AA63 / LDA $80 / STA $A002` -- the boss whose parts move with it: the
        // count of flagged slots and the last one's slot, the master the link (CF/F9D3) carries the others from.
        if (f4 & 0x08) { s[0xAA63]++; s[0xA002] = (uint8_t)slot; } } }
  }
  // CC/EC31-EC5D, after the eight slots: with `$AA63` set, every present enemy's offset from the master `$A002`:
  // `$AA64,X = $1D0F,X - $1D0F,master`, `$AA6C,X = $1D26,X - $1D26,master` for each `$96F8,X`.
  if (s[0xAA63]) {
    int m = s[0xA002] & 7, mx = BT_LIVEX(h, m + 3), my = BT_LIVEY(h, m + 3);
    for (int x = 0; x < 8; x++)
      if (s[0x96F8 + x]) { s[0xAA64 + x] = (uint8_t)(BT_LIVEX(h, x + 3) - mx); s[0xAA6C + x] = (uint8_t)(BT_LIVEY(h, x + 3) - my); }
  }
  // CC/EC63-ECAF, after the eight slots: each enemy's id word $9853,Y (Y = 0..E step 2) against the records of E1:DE00
  // (`id word, kind word`, up to a negative id). Kind 3 -> `$80 = 1`, kind 4 -> `$82 = 4`, any other kind -> the 16-bit
  // `STA $99D2` (the boss's arena: $99D2 = the kind's low byte, $99D3 its high byte); then `$A0A7 |= $80`, `$A113 = $82`.
  { long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
    if (rom && rl > 0x21DF00L) {
      int f80 = 0, f82 = 0;
      for (int y = 0; y < 16; y += 2) {
        int id = s[0x9853 + y] | (s[0x9854 + y] << 8);
        for (long x = 0x21DE00L; x + 3 < rl; x += 4) {
          int w = CtRomByte(rom, 0x400000L, (long)(x)) | (CtRomByte(rom, 0x400000L, (long)(x + 1)) << 8), k = CtRomByte(rom, 0x400000L, (long)(x + 2)) | (CtRomByte(rom, 0x400000L, (long)(x + 3)) << 8);
          if (w & 0x8000) break;                                     // CC/EC70 BMI
          if (w != id) continue;                                     // CC/EC72 CMP $9853,Y
          if (k == 3) f80 = 1;                                       // CC/EC7B-EC83
          else if (k == 4) f82 = 4;                                  // CC/EC87-EC8C
          else { s[0x99D2] = (uint8_t)k; s[0x99D3] = (uint8_t)(k >> 8); }   // CC/EC90
        }
      }
      s[0xA0A7] |= (uint8_t)f80;                                     // CC/ECA5-ECAA
      s[0xA113] = (uint8_t)f82;                                      // CC/ECAD-ECAF
    } }
  for (int seat = 2; seat >= 0; seat--)                            // C1/350F-354A: `$94` = 2, 1, 0 (DEC $94 / BPL)
    { int fx[11], fy[11]; for (int c = 0; c < 11; c++) { fx[c] = BT_LIVEX(h, c); fy[c] = BT_LIVEY(h, c); }
      BT_PCFACING(h, seat) = battlePcScanFace(h, seat, fx, fy); }
  { static int ft = -1; if (ft < 0) { const char* t = getenv("CT_BATTLE_FACETRACE"); ft = (t && *t) ? 1 : 0; }
    if (ft) fprintf(stderr, "pcface ENTRY f%d fac=%d,%d,%d crono=(%d,%d) e0=(%d,%d)\n",
                    h->frames, BT_PCFACING(h, 0), BT_PCFACING(h, 1), BT_PCFACING(h, 2),
                    BT_LIVEX(h, 0), BT_LIVEY(h, 0), BT_LIVEX(h, 3), BT_LIVEY(h, 3)); }
  h->mvInited = 1;
}

static int battleNameBoxPost(CtBattleHost* h, int id);
static void battleNameBoxFrame(CtBattleHost* h);              // (below: CD/0295's waits, one a frame)
// Open an action window: pick the target (a PC's target-selected slot; an enemy's AI decision,
// battle_interp_verify.md T1/P2.A), compute the deferred damage now (the RNG draws at dispatch, in order) and raise
// the action gate $95DB ($95D5 reads 0xFF through the span, an enemy's too, so no new turn opens while an action
// animates). The strike/apply and the timer reload are battleAdvanceAction's; a no-target dispatch just reloads.
// `reactive` = 1: the when-hit counter dispatch (block 2, cond 1F gated by battleAiRunReactive), independent of the
// ATB (battle_counter_gating.md sec. 3), so a reactive no-op must not touch the timer.
static void battleOpenAction(CtBattleHost* h, int atk, int reactive) {
  uint8_t* s = h->mem;
  // An enemy's chaos/berserk turn is an ordinary turn (battle_status_pipeline.md S9.5): C1/8657-866E's `BIT #04` is the
  // counter path's test ($B3B7, battleCounterGates). What changes is the script, swapped by the eval's C1/B4AA (aiB4AA:
  // berserk -> CC/8D08, chaos -> CC/8D1E); a changed chaos bit makes C1/B0B6 put $B268,Y = FF, so the next turn's
  // C1/8D34 finds no section chosen and only runs the eval (battleAiTurn).
  int isTech = 0, tgt;
  if (battleIsPc(atk)) {
    tgt = battleSelectedEnemy(s);                                 // the target-selected slot $9614 (T3.3)
  } else if (reactive) {
    // Enemy, reactively: the counter battleCounterDecode decoded on the first free frame after the action (the ROM's
    // handler tail, C1/8686-8E15) opens its window now (C1/4058). The counter is timer-independent: the ATB is untouched.
    if (h->ctrPendSlot != atk - 3) return;
    tgt = h->ctrTgt; isTech = h->ctrIsTech;
    h->ctrPendSlot = -1;
    h->actCounter = 1;
  } else {
    // Enemy, on his ATB turn: C1/8CF9 runs the entry his pointer stands on (battleAiTurn).
    int id = s[battleBlock(atk) + 0], slot = atk - 3;
    int op = battleAiTurn(h, slot, &tgt);
    char evbuf[32];                                                   // id/slot-tagged trace (multi-enemy legibility)
    if (op == 0) {
      // A turn with no action (op 00's move, 0F's message, a pointer the eval did not commit). C1/84D9 reloads the
      // ATB as after any turn, and C1/881C's eval runs for him at the end of the same pass (battleSpanEndArm), which
      // commits the pointer the turn just stepped and pre-reads its entry (hetake_noop_latch.md).
      // The ROM runs that eval in the handler's tail after C1/883D and C1/B223; the port runs it here, ahead of them,
      // and tells the tail it ran (battleH12Tail's slot -2).
      int ran = s[0xAEE3];
      // A message (CD/0033 from the handler: 0B 0C 0D 0F 11 14 ...) holds the turn inside its handler while CD/0295's box
      // runs -- its waits, then the step and this tail (battleThinkTick's enMsgHold). A message already up returns at once.
      if (h->aiTurnMsg) {
        int hold = battleNameBoxPost(h, h->aiTurnMsg);
        h->aiTurnMsg = 0;
        if (hold > 0) {
          h->enMsgHold[slot] = hold;
          snprintf(evbuf, sizeof evbuf, "enemy-message id%02X#%d", id, slot);
          battleTrace(h, evbuf); return;
        }
      }
      battleAtbLoad(s, atk); battleAtbRearm(s, atk);
      battleSpanEndArm(h, slot);
      snprintf(evbuf, sizeof evbuf, "%s id%02X#%d", ran == 0x0F ? "enemy-message" : "enemy-noop", id, slot);
      battleTrace(h, evbuf); return;
    }
    // C1/8E47 JSR C1/AC57 at once (BT_AI_ACT_HDR: 07's arrival, 09, 0A, 10, 16): no C1/8DA4 -- no C1/ACF2 of the turn (the
    // handler wrote $AE90-$AE94 itself), no target re-check, no C1/D7C4 / C1/D8D1 decode; C1/4058 plays the header's class-2
    // script ($9877 = $AE93, C1/469A) and C1/AC85 -> C1/EC7F applies what the $B328 slots hold. Then the step.
    isTech = (op == 0x02 || op == BT_AI_ACT_HDR);
    // C1/8DA4-8DF8: the eval's target, unless it has left the roster ($AEFF = FF, written by C1/B279 at a death).
    // An enemy target (C1/8DBC-8DCF): no action and no step -- the move request goes to 04 and the eval runs again.
    // A PC target, or none (FF): a living PC at random -- `LDA #30 / JSR C1/AF22 / LSR x4` until $AEFF holds one
    // (C1/8DE4-8DF5); with no PC left (C1/8DD2-8DE1) the turn just returns.
    if (op != BT_AI_ACT_HDR && (tgt == 0xFF || s[0xAEFF + tgt] == 0xFF)) {
      if (tgt != 0xFF && tgt >= 3) {
        // A tech's name box comes first: op 02's handler posts it (C1/9B35 JSL CD/0033) and CD/0295 waits it out inside
        // the handler; only then does C1/8D8B return into C1/8DA4 and C1/8DCF's JMP C1/8E78, so the header, the mode and
        // $B242 land on the box's last frame (enGoneHold, battleThinkTick).
        if (h->aiTurnMsg) {
          int hold = battleNameBoxPost(h, h->aiTurnMsg);
          h->aiTurnMsg = 0;
          if (hold > 0) {
            h->enMsgHold[slot] = hold; h->enGoneHold[slot] = 1;
            snprintf(evbuf, sizeof evbuf, "enemy-tgtgone-box id%02X#%d", id, slot);
            battleTrace(h, evbuf); return;
          }
        }
        battleAiActionHeader(s);                                       // C1/8DA4 JSR C1/ACF2 -- before the check: the
                                                                       //   header ($AE91-$AE93) stands with no action
        s[0xAECC] = s[0xAD8E];                                         // C1/8DA8-8DAB
        BT_MVREQ(h, slot) = 0x04;                                         // C1/8DC5-8DC7 STA $5E0D,X
        s[0xB242 + slot] = 0xFF;                                       // C1/8DCA-8DCC STA $B242,X
        battleAtbLoad(s, atk); battleAtbRearm(s, atk);
        battleSpanEndArm(h, slot);                                     // (C1/881C's eval, ahead of the tail: see above)
        snprintf(evbuf, sizeof evbuf, "enemy-tgtgone id%02X#%d", id, slot);
        battleTrace(h, evbuf); return;
      }
      int anyPc = 0;
      for (int x = 0; x < 3; x++) if (s[0xAEFF + x] != 0xFF) anyPc = 1;
      if (!anyPc) return;                                              // C1/8DE1 JMP C1/8EA6
      const uint8_t* rom = CtBattleRom(NULL);
      do { tgt = battleRng(s, rom, 0x2F) >> 4; } while (s[0xAEFF + tgt] == 0xFF);   // C1/8DE4-8DF5
      // C1/8DF7-8DFF `TXA / STA $AD8E / TXA / STA $AECC / JSR C1/AD09`: the re-drawn PC is the victim list's first and the
      // mask `$AE95` the animation's roles come from (CC/F186: `$A017`). playthrough_leg_ledger.md, leg 29.
      s[0xAD8E] = (uint8_t)tgt; s[0xAECC] = (uint8_t)tgt;               // (THE RE-DRAWN VICTIM)
      battleTargetMask(s);                                             // C1/8DFF JSR C1/AD09
    }
    h->aiTurnAdv[slot] = 1;                                            // C1/8E4A steps the entry when the action returns
  }
  if (tgt < 0) {
    if (battleIsPc(atk)) {                                      // degenerate no-target PC dispatch: still leave the
      battleQueueRemove(s, atk);                                //   queue + recompute $95D5; no window
      int nh = battleQueueHead(s); s[0x95D5] = (nh >= 0) ? (uint8_t)nh : 0xFF;
      if (atk >= 0 && atk < 3) h->pcInTurn[atk] = 0;           // battle_atb_reload.md sec. D: reload here -> clear the latch
    }
    if (!reactive) { battleAtbLoad(s, atk); battleAtbRearm(s, atk); }   // reactive: never touch the ATB
    return;
  }
  // Every non-reactive enemy action defers its window through the CT_BATTLE_ENEMY_THINK dispatch think; no arrival gate
  // and no walk are armed here (the movement program is battleSpanEndArm's cursor arm; battle_enemy_move_target.md,
  // battle_facing_engine.md). The reactive counter and PC actions open at once. One pending enemy dispatch at a time
  // (mvPendAtk); the acting enemy's mode handler holds while pending (battleMoveTick).
  if (!battleIsPc(atk) && !reactive && h->mvPendAtk < 0) {
    h->mvPendAtk = atk; h->mvPendTgt = tgt; h->mvPendTech = isTech;
    h->mvPendTgtN = (h->aiTurnTgtN >= 1 && h->aiTurnTgtN <= 8) ? h->aiTurnTgtN : 1;
    for (int i = 0; i < h->mvPendTgtN; i++) h->mvPendTgtList[i] = h->aiTurnTgtList[i];
    h->mvPendTgtList[0] = tgt;                                        // (C1/8DF8: a re-drawn PC replaces $AD8E's first)
    h->mvPendHdr = h->aiTurnHdr; h->mvPendAee3 = s[0xAEE3];           // C1/AC57 at once (no C1/8DA4), and its $AEE3
    h->enThinkDelay[atk - 3] = CT_BATTLE_ENEMY_THINK;
    if (isTech && h->aiTurnMsg) h->enThinkDelay[atk - 3] += battleNameBoxPost(h, h->aiTurnMsg);   // C1/9B35, before C1/4058
    h->aiTurnMsg = 0;                                                 //   (0A's message too: C1/9D0E, before C1/AC57)
    if (h->enThinkDelay[atk - 3] == CT_BATTLE_ENEMY_THINK && !h->actActive) {   // no name: C1/8DA4 + C1/4058 this frame
      if (h->mvPendHdr) h->mvPendDecoded = 1;
      else { battleAiActionHeader(s); battleArriveDecode(h, atk); }
      battleOpenWipe(h); }
    battleTrace(h, "enemy-think"); return;                        // window opens after the think (battleThinkTick -> battleArrive)
  }
  // Tech damage (battle_gato_moveset.md sec. C): a type-0/power-0 tech has base 0, and the ROM's min-1 floor
  // (battleComputeTechDamage, C1/DCF0-DCF9) makes it deal 1 (GATO's song). An attack (0x01) uses the enemy
  // physical formula (type 4, C1/E27B).
  if (!reactive) { h->actCrit = 0; h->actCritFlash = 0; h->actMiss = 0; }   // (a counter's: set at its decode)
  if (!h->actOpenWiped) { s[0xA0FD]++; CtBattlePcLadderWipe(h); }  // C1/4058 INC $A0FD / CC/F06B at the open (C1/405B) --
  h->actOpenWiped = 0;                                              //   unless C1/4058 ran it two frames ago (battleOpenWipe)
  battleOpen409C(h);                                        // CC/F102 at C1/409C, before INC $A013
  battleOpenPass40A3(h);                                    // C1/40A3 JSR C1/10FA
  if (!reactive) h->actTechId = 0, h->actItemId = 0;              // this path is an enemy AI action / the
                                                                  //   degenerate PC dispatch: never a PC
                                                                  //   tech or item, so clear any leftover
                                                                  //   (battleDispatchScheduled owns those)
  // The co-actors. The PC physical's C1/BFC8 `LDA #FF / STA $AE97 / STA $AE98` clears them; an enemy's were cleared at
  // its turn's head (C1/8D1F, battleAiTurn) and its AI may since have stored a tech's co-actors there (C1/9A77, C1/A086,
  // C1/A2CE -- `STA $AE97` from $AECC after C1/AC14, aiTechCoTargets), which the open must keep: CC/F156 binds them as
  // roles 1/2.
  if (!reactive) {
  if (battleIsPc(atk)) { s[0xAE97] = 0xFF; s[0xAE98] = 0xFF; }
  // An enemy tech runs the attack's pipeline on its class-2 header (C1/8E15 JSR C1/D7C4; see battleArrive).
  if (!battleIsPc(atk)) s[0xAEE3] = isTech ? 0x02 : 0x01;         // C1/8D7E, the turn's op
  battleShowRecordsClear(s);                                       // FD/ACEE at the enemy's command (C1/8835..)
  }
  if (reactive) { }                                                // (the counter's C1/8DA4-8E15 ran at its decode)
  else if (!battleIsPc(atk)) { int one = tgt; battleEnemyExecute(h, atk, 1, &one); }   // (no non-counter enemy opens here)
  else {
    s[0xAE92] = 1;                                                 // C1/BFDA-BFDC: the physical, before C1/D523 (D6AE)
    s[0xAE99] = s[0xAE9A] = 0;                                     // C1/BFBF-BFC2
    h->actValue  = battleComputeDamage(h, atk, &tgt);             // deferred damage (RNG advance $26 here) + crit roll
    h->actTgtN = 1; h->actTgtList[0] = tgt; h->actTgtVal[0] = h->actValue;
    h->actTgtApply[0] = 1;
    battleShowRecordsHits(h);                                      // its ShowDamage record (C1/DE6A / C1/E904)
  }
  h->actActive = 1; h->actAttacker = atk; h->actTarget = tgt;
  // A no-walk enemy physical still faces its target (battle_anim_polish2.md item 2, facing law sec. 2.2): mvFacing
  // gets the mover's ctBattleFaceTab[atan2(self -> target)], and the flurry pose pair follows it. Techs face the party.
  // Reset to front at span end (battleAdvanceAction). Gated on !mvActive (the mover owns the facing mid-walk), except
  // for the reactive counter: its CD attack script stamps $96DE itself (C1:600C; battle_polish3.md item 4).
  if (!battleIsPc(atk) && !isTech && tgt >= 0 && tgt < 11 && (!BT_MVACTIVE(h, atk - 3) || reactive)) {
    int b = battleAtan2(BT_LIVEX(h, atk), BT_LIVEY(h, atk), BT_LIVEX(h, tgt), BT_LIVEY(h, tgt));
    h->mvFacing[atk - 3] = ctBattleFaceTab[b & 0xFF];
    BT_ENFACING(h, atk - 3) = h->mvFacing[atk - 3];
  }
  battlePcAtkArm(h);                                            // arm Crono's physical approach mover (no-op for enemies)
  h->sfxAtkPosted = 0; h->actStart  = h->frames; h->actApplied = 0; h->popupSpawned = 0; h->critFlash2Done = 0; h->ascLoaded = 0;   // arm the late one-shot popup
  h->actSpan   = battleActionSpan(h, atk, isTech);                // per-attack $A013 span + mem[$9877] (once)
  battleFxStageCfg(h);                                            // C1/4693 / C1/45BB / C1/476F: $987A..$9886
  // Note: $95DB is the command sub-mode (0 command level / 1 Tech / 2 Item), not an action gate; the confirm clears
  // it and it stays 0 through the span. The action gate is $A013 (C1/40A6), set below.
  // The action window does not park $95D5 (battle_hud_render.md addendum 4 sec. H): a PC dispatch dequeues the
  // acting seat now and $95D5 moves to the next queue head, so the next chooser's command menu stays up during the
  // window. An enemy action leaves $95D5 untouched.
  if (battleIsPc(atk)) {
    battleQueueRemove(s, atk);                                  // leave the queue at dispatch
    int nh = battleQueueHead(s);
    s[0x95D5] = (nh >= 0) ? (uint8_t)nh : 0xFF;                 // $95D5 = the new queue head (0xFF iff empty)
  }
  h->menuPassHold = 0;                                          // the new action's loops pass again (C1/10FA)
  s[0xA013] = 1;   // C1/40A6 INC $A013: the action routine owns the frame, so the battle tick C1/10E3 does not
                   //   run and the whole ATB freezes for the span, in every ATB mode (battle_loop.md sec. E/F).
  battleRolesAtOpen(s);                                         // CC/F156 (see battleArrive's)
}
// The animate half (battle_confirm_queue.md sec. C.2): pop the oldest committed PC action and run the dispatch body
// battleOpenAction runs for a PC. The RNG damage draw happens here, at animate time, not at confirm time, as in the
// ROM. One action animates at a time: the committed action waits out the current freeze. The commit already
// dequeued and advanced $95D5, so this must not dequeue again.
#define CT_BATTLE_DISPATCH_LAT 5   // freeze end -> animate is 8 frames on the ROM (battle_pacing_v2.md fix D); the
                                   //   pop path contributes 3, so hold the remaining 5.
static void battleDispatchOpen(CtBattleHost* h);
static int battleC1ActionRoles(CtBattleHost* h);   // C1/4093-40A6 + CC/F156 + C1/4310 (below)
static void battleDispatchScheduled(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (h->demoDispatchAt >= 0) return;                           // the demo's synchronous C1/B967 owns the open (above)
  if (h->actActive || h->schedN <= 0) { h->schedDispatchDelay = CT_BATTLE_DISPATCH_LAT; return; }
  if (h->schedDispatchDelay > 0) { h->schedDispatchDelay--; return; }   // the executor-reach latency
  int atk = h->schedAtk[0], slot = h->schedTgtSlot[0], techId = h->schedTech[0];   // the committed tech id
  int itemId = h->schedItem[0], itemTgt = h->schedItemTgt[0];   // battle_item_slice.md: the committed item id + PC target
  int voidRec = h->schedVoid[0];
  for (int i = 1; i < h->schedN; i++) {                         // pop oldest (shift the FIFO down)
    h->schedAtk[i - 1] = h->schedAtk[i]; h->schedTgtSlot[i - 1] = h->schedTgtSlot[i]; h->schedTech[i - 1] = h->schedTech[i];
    h->schedItem[i - 1] = h->schedItem[i]; h->schedItemTgt[i - 1] = h->schedItemTgt[i]; h->schedVoid[i - 1] = h->schedVoid[i];
  }
  h->schedN--;
  // An empty record (C1/85C2-85C8, `LDA $93EE,X / EOR $B188,X / BPL -> C1/860D`): the seat stays in the confirm FIFO
  // $99D4 when its command record is zeroed -- FD/A8FE (the sweep C1/883D: dead, berserk, stop, sleep, chaos) or a death --
  // and the executor pops it with nothing to run: that pass opens no action, the next command waits for the next odd pass.
  if (atk >= 0 && atk < 3) s[0xB18B] = (uint8_t)atk;               // C1/8597-859A `LDA $99D4 / STA $B18B`: every pop,
                                                                   //   before C1/85B1's record test (an item's turn too)
  if (voidRec || (atk >= 0 && atk < 3 && !battleAlive(s, atk))) {
    battleTrace(h, "sched-pop-empty"); return; }
  // C1/B9B8-BA30, the executor's own check before it runs a PC command: the actor (and a dual/triple tech's co-actors, the
  // $93F3 nibbles) through FD/A8A5 -- any one berserk, or stop / sleep / chaos (+1E & 86) -> FD/A93C: FD/A8CE for each (the
  // ATB starts over, the command and its item go back) and C1/BD6B, no action. (A dead actor keeps the older path above.)
  if (atk >= 0 && atk < 3) s[0xB3F4] = (uint8_t)atk;              // C1/B9C1 `LDA $B18B / STA $B3F4`
  if (atk >= 0 && atk < 3 && battleDisabledA8B0(s, atk)) {
    battleTurnCancelEx(h, atk, 0, itemId);                         // FD/A93C -> FD/A8CE (the popped entry's item goes back)
    battleTrace(h, "sched-cancel-disabled");
    return;
  }
  // Resolve the target: an item heals a PC (the target-select result); a physical/tech hits the enemy slot captured
  // at confirm, re-validated alive.
  int tgt;
  if (itemId > 0 || (techId > 0 && itemTgt >= 0)) {            // item / PC-side tech: the PC captured at confirm
    // Keep the captured PC even if dead: Revive targets a fallen ally (battlePresent, not battleAlive;
    // battle_items_nonhp.md sec. 5). Fall back to the chooser only if absent.
    tgt = (itemTgt >= 0 && itemTgt < 3 && battlePresent(s, itemTgt)) ? itemTgt : atk;
    // C1/C1DD re-derives the target from the group at the dispatch (battle_target_select_pc_side.md sec. 0 law 11): a
    // one-PC group (00/80) whose target has fallen since the confirm, or a revive group (03) whose target is no longer
    // fallen, drops the action -- `$AF23 = 1`, no $A013 span, no effect, the item stays spent.
    { const uint8_t* rr = CtBattleRom(NULL);
      int grp = itemId > 0 ? (rr ? CtRomByte(rr, 0x400000L, (long)(ROM_ITEM_TGTGRP_TBL + (itemId - 0xBC))) : 0x80) : battleTechGroup(techId);
      int g = grp & 0x7F, fallen = (s[battleBlock(tgt) + 0x1D] & 0x80) != 0;
      if ((g == 0x00 && fallen) || (g == 0x03 && !fallen)) {
        s[0xAF23] = 1;
        battleAtbLoad(s, atk); battleAtbRearm(s, atk);
        battleCloseRecordsBCF8(h, atk);                          // C1/BB8B -> C1/BC5A -> C1/BCF8
        if (atk >= 0 && atk < 3) h->pcInTurn[atk] = 0;
        battleTrace(h, "sched-drop-target");
        return;
      } }
  } else if (slot >= 0 && slot < 8 && s[0xAF02 + slot] != 0xFF) tgt = 3 + slot;
  // A physical whose enemy died since the confirm keeps it here: C1/BFDF puts the committed seat in $AECC and C1/D523's
  // D63F re-validates it (battleComputeDamage) -- the hop through $AE6D, then a random living seat.
  else if (itemId == 0 && techId == 0 && slot >= 0 && slot < 8) tgt = 3 + slot;
  // A tech re-derives its target at C1/C1DD from its group (CC/1ACB & 7F, C1/C335's dispatch): the one-enemy groups 07,
  // 0B-0F, 12 and 1A take C1/C82D (C1/C427 / C1/C506) -- the committed seat $B2AE if present, else a random present seat
  // 3..$0A by C1/AF22 (the demo's first present one), $AF23 = 1 when none is (battlePcRetarget).
  else if (techId > 0 && slot >= 0 && slot < 8 && battleTechC82D(battleTechGroup(techId))) tgt = battlePcRetarget(h, 3 + slot);
  else tgt = battleFirstEnemy(s);
  if (tgt < 0) {                                                // degenerate: no enemy alive -> just reload the
    battleAtbLoad(s, atk); battleAtbRearm(s, atk);  //   timer (commit already dequeued)
    if (atk >= 0 && atk < 3) h->pcInTurn[atk] = 0;             // battle_atb_reload.md sec. D: reload here -> clear the latch
    return;
  }
  h->actCrit = 0; h->actCritFlash = 0; h->actMiss = 0;         // battle_crit/miss_evade.md: reset per dispatch (compute sets it)
  h->actTechId = techId; h->actItemId = itemId;                // 0/0 = physical; techId>0 = PC tech; itemId>0 = PC item
  h->actTgtN = 1;                                              // battle_multitarget.md: default single-target (the AoE tech branch expands it)
  const uint8_t* rom = CtBattleRom(NULL);
  int actor = atk;                                             // $AE91: the seat whose record carried the command...
  battleShowRecordsClear(s);                                   // FD/ACEE at the command (C1/BB29 / C1/BC56 / C1/C01D)
  if (itemId > 0) {
    // A PC item animates here (battle_item_slice.md sec. 3-5): no MP; $AE93 = the item id (C1/BB23, drives $9877 via
    // CD/5C26 in battleActionSpan); the heal is a negative delta staged in $B328, applied at span end by the curHP
    // writer and clamped to maxHP. The consume (DEC $1583) already happened at the target commit (sec. 2.5).
    s[0xAE93] = (uint8_t)itemId;                               // $AE93 = item id
    s[0xAE94] = 0;                                             // C1/BB23 STZ $AE94 (C1/4844's upload gate reads it)
    { const uint8_t* rr = CtBattleRom(NULL);                   // C1/BABE JSR C1/C1DD: the victims from the item's group
      int grp = rr ? CtRomByte(rr, 0x400000L, (long)(ROM_ITEM_TGTGRP_TBL + (itemId - 0xBC))) : 0x80;   //   (CC/1BB5): one PC, or every seat (01)
      h->actTgtN = battleBuildHitSet(h, grp & 0x7F, tgt, h->actTgtList, 8); }
    // C1/BAC9-BB09: `$AE90 = $AE94 = 0`, `$AE92 = 03` (the item), `$AECC` = the victims (`$AECB` the count), then C1/AD09
    // ($AE95, the first's bit) and C1/AD35 ($AE99, the others') -- the masks CC/F186 turns into the roles $A017/$A018.
    s[0xAE90] = 0; s[0xAE94] = 0; s[0xAE92] = 3; s[0xAECB] = 0;
    for (int x = 0; x < h->actTgtN && x < 11; x++) {
      if ((h->actTgtList[x] & 0xFF) == 0xFF) break;                 // BAEE-BB04
      s[0xAECC + x] = (uint8_t)h->actTgtList[x]; s[0xAECB]++;
    }
    battleTargetMask(s);                                       // C1/BB06 JSR C1/AD09
    aiAD35(s, 0);                                              // C1/BB09 JSR C1/AD35
    h->actValue = battleComputeItemEffect(h, tgt, itemId);     // heal = negative delta (Tonic -50), staged $B328
  } else if (techId > 0) {
    // C1/BB66-BB6B, the tech arm of the PC command record's decode (the demo's battleDemoCommand runs the same bytes):
    // `LDA $B1FC / AND #FD / STA $B1FC` -- bit 1 is the one-victim latch an enemy's physical attack sets (AI op 01,
    // C1/99C2) and C1/D357 reads after every victim of a kind-3 damage loop. Left set, a multi-target tech stops at
    // its first victim.
    s[0xB1FC] &= (uint8_t)~0x02;
    // C1/BB85 `STA $B2AE` / C1/BB88 JSR C1/C1DD: the area pass runs before C1/BF79 (the MP, C1/D74F, the effect). A PC's
    // pass that finds nobody (`$99C0` = FFFF, C1/C659-C668) stages the action 7B / 7C / 7D instead (C1/C66A-C6A6, JSR
    // C1/AC57) and sets `$AF23` (C1/C72B), so C1/BB8B -> C1/BC5A: nothing is spent. battle_multitarget.md;
    // tools/caster_radius_dispatch_cmp.py compares it with the ROM.
    int areaRes = -1;
    { int area = (rom && techId < 0x75) ? CtRomByte(rom, 0x400000L, (long)(0x0C1ACC + techId * 2)) : 0;
      int p0 = battleTechParticipantSeat(s, rom, techId, 0);
      if (area && tgt >= 3 && p0 >= 0 && p0 < 3) {
        s[0xB2AE] = (uint8_t)tgt;                                    // C1/BB85
        s[0xAF23] = 0;                                               // C1/C1DD STZ $AF23
        battleTechParticipants(s, rom, techId);                      // C1/C1E1 JSR C1/CB93
        battleTechCoActors(h, techId);                               // C1/C59A JSR C1/C74C: $02 / $AE97, $04 / $AE98
        areaRes = battleAreaC586(h, area, 0, p0, tgt);
        if (areaRes == 0 && s[0x99C0] == 0xFF && s[0x99C1] == 0xFF && atk >= 0 && atk < 3) {   // C1/C659-C66F
          s[0xAE91] = (uint8_t)atk; s[0xAE92] = 2;                   // C1/C671-C676
          s[0xAE94] = 0; s[0xAE95] = 0; s[0xAE96] = 0x10;            // C1/C679-C681
          s[0xAE93] = (uint8_t)(!(s[0xB2EC] & 0x80) ? 0x7D : s[0xB2EB] != 0xFF ? 0x7C : 0x7B);   // C1/C684-C6A0
          h->actTechId = s[0xAE93]; h->actItemId = 0; h->actTgtN = 0; h->actDropTech = techId;
          h->dispOpenPend = 1; h->dispActor = atk; h->dispTgt = -1; h->dispTech = s[0xAE93]; h->dispItem = 0;
          if (getenv("CT_BATTLE_TRACE"))
            fprintf(stderr, "techempty f%d seat=%d tech=%02X area=%02X -> action %02X (C1/C66A -> C1/AC57, then C1/BC5A)\n",
                    h->frames, atk, techId, area, s[0xAE93]);
          battleTrace(h, "sched-empty-area");
          return;                                                    // C1/AC57: C1/4058's waits, then C1/40A6
        }
        if (areaRes == 0) {                                          // C1/C723 -> C1/C72B with no action: C1/BC5A at once
          s[0xAF23] = 1;
          int fl = s[0xB03A + p0];
          s[0xB188 + p0] = 0; battleAtbLoad(s, p0); battleAtbRearm(s, p0);   // C1/BDB3
          if (fl) s[0x93EE + p0 * 7] = 0;
          battleTechCoReloadBDB3(h, techId);
          if (atk >= 0 && atk < 3) h->pcInTurn[atk] = 0;
          h->pcInTurn[p0] = 0; s[0xAF22] = 0;                        // C1/BD6B
          battleTrace(h, "sched-drop-tech");
          return;
        }
      } }
    // C1/BF79 -> C1/D523 -> C1/D573 JSR C1/D74F: a locked participant ($A0D1, +1E bit 3) or one short of MP drops the
    // tech before anything is spent (C1/BBDC -> C1/BC5A: C1/BDB3's reloads, C1/BCF8's record clears) -- battleTechFeasibleD74F.
    if (battleTechFeasibleD74F(h, techId)) {
      s[0xB18E] = s[0xB18F] = s[0xB190] = s[0xB191] = 0;         // C1/D742-D74B
      int p0 = battleTechParticipantSeat(s, rom, techId, 0);      // C1/BDB3: participant 0 ($B2EA's seat) --
      if (p0 < 0 || p0 > 2) p0 = atk;
      s[0xB188 + p0] = 0;                                         //   BDDE-BDE3
      int fl = s[0xB03A + p0];
      battleAtbLoad(s, p0); battleAtbRearm(s, p0);                //   BDE6-BDEC ($AFAB = $B158, BD6F), BE2D-BE34
      if (fl) s[0x93EE + p0 * 7] = 0;                             //   BE37-BE48 (on the flag's arm)
      battleTechCoReloadBDB3(h, techId);                          //   ...and the others
      if (atk >= 0 && atk < 3) h->pcInTurn[atk] = 0;
      if (p0 >= 0 && p0 < 3) h->pcInTurn[p0] = 0;
      s[0xAF22] = 0;                                              // C1/BD6B (C1/BCF8's tail)
      if (getenv("CT_BATTLE_TRACE"))
        fprintf(stderr, "techdrop f%d seat=%d tech=%02X B3C8=FF lock=%02X%02X%02X (C1/D74F -> C1/BC5A)\n", h->frames, atk,
                techId, s[0xA0D1], s[0xA0D2], s[0xA0D3]);
      battleTrace(h, "sched-drop-tech");
      return;
    }
    // A PC tech animates here (battle_tech_slice.md sec. 3): MP is spent at animate time, not at the confirm; $AE93 =
    // the tech id (queue $93F4 -> $AE93 -> $9877 via CD/45A6). Every participant pays its own effect's cost (C1/CB48 +
    // C1/CC71, battleTechSpendMp); C1/CC89 is a plain 16-bit SBC, and the menu's grey rule keeps it from going under.
    battleTechSpendMp(h, techId);
    battleTechCoActors(h, techId);                             // C1/C76F/C77F: $AE97/$AE98 = the co-actors' seats
    // For a tech, C1/BB9A-BBA1 `LDA $B2EA / TAX / LDA $B1BE,X / STA $AE91`: the actor is participant 0's seat
    // (CC/249F[group*3] through the charId -> seat map $B1BE), whoever confirmed.
    { int p0 = battleTechParticipantSeat(s, rom, techId, 0); if (p0 >= 0) actor = p0; }
    s[0xAE93] = (uint8_t)techId;                              // $AE93 = tech id (drives $9877 in battleActionSpan)
    // A multi-victim tech computes damage per victim, each with its own variance draw (C1/D221's `DEC $AD8D` loop;
    // battle_multitarget.md sec. 4c). A single-enemy tech gets a one-victim set from battleBuildHitSet.
    h->actTgtN = 0;
    { int grp = battleTechGroup(techId);
      // C1/C1DD's PC arm: the tech's area byte CC/1ACC[id * 2] ($0C) runs the area pass C1/C586 at the dispatch, on that
      // frame's positions (battleAreaC586); C1/C7A7 centres a radius on the action's target, C1/C78D on the caster. A shape
      // the pass does not port leaves the group's own set. battle_multitarget.md.
      { int area = (rom && techId < 0x75) ? CtRomByte(rom, 0x400000L, (long)(0x0C1ACC + techId * 2)) : 0;
        if (h->actTgtN == 0 && area && tgt >= 3 && actor >= 0 && actor < 3 &&
            (areaRes >= 0 ? areaRes : battleAreaC586(h, area, 0, actor, tgt)) == 1) {   // (the pass above, before C1/BF79)
          s[0xB2AE] = (uint8_t)tgt;                                  // C1/C74C's $06: the ROM's $B2AE is the target
          for (int x = 0; x < 0x0B && h->actTgtN < 8; x++) {
            int v = s[0xAD8E + x];
            if (v == 0xFF) break;
            h->actTgtList[h->actTgtN++] = v;
          }
        } }
      if (h->actTgtN == 0) h->actTgtN = battleBuildHitSet(h, grp, tgt, h->actTgtList, 8); }
    // C1/BB93-BBD1: `$AE90 = $AE94 = 0`, the victims C1/C1DD left in $AD8E copied to $AECC ($AECB counts them, up to $AD8D or
    // an FF), then C1/AD09 ($AE95, the first's bit) and C1/AD35 ($AE99, the others') -- before C1/BF79.
    s[0xAE90] = 0; s[0xAE94] = 0; s[0xAECB] = 0;
    for (int x = 0; x < h->actTgtN && x < 11; x++) {
      if ((h->actTgtList[x] & 0xFF) == 0xFF) break;                 // BBB6-BBBB
      s[0xAECC + x] = (uint8_t)h->actTgtList[x]; s[0xAECB]++;       // BBBD-BBC1
    }
    battleTargetMask(s);                                       // C1/BBCE JSR C1/AD09
    aiAD35(s, 0);                                              // C1/BBD1 JSR C1/AD35
    battleTechExecute(h, techId);                              // C1/D523: every effect, its kind, victims last-first
    h->actValue  = h->actTgtVal[0];                            // primary (single-victim readers: popup/flash/HUD)
    // a tech whose every victim missed (or met nothing to hit) is a miss for the presentation's single-victim readers
    { int any = 0; for (int vi = 0; vi < h->actTgtN; vi++) any |= h->actTgtApply[vi];
      h->actMiss = (!any && h->actTgtN == 1 && s[0xAD9E + h->actTgtList[0] * 4] == 5); }   // set 0's kind 5 (C1/E8E2)
  } else {
    // C1/BFDF-BFF0: `$AECC = $AD8E` (the target), `$AD8D = $AECB = 1`, C1/AD09 ($AE95), `STA $AE94` (0: AD09's TDC).
    if (itemId == 0) {
      s[0xAE92] = 1;                                           // C1/BFDA-BFDC, before C1/D523 reads it (D6AE)
      s[0xAE99] = s[0xAE9A] = 0;                               // C1/BFBF-BFC2 `STZ $AE99 / STZ $AE9A`: no other victims
      s[0xAECC] = (uint8_t)tgt; s[0xAD8D] = 1; s[0xAECB] = 1;
      battleTargetMask(s);
      s[0xAE94] = 0;
    }
    h->actValue  = battleComputeDamage(h, atk, &tgt);           // RNG draw here (animate time) + crit roll
  }
  if (h->actTgtN <= 1) { h->actTgtN = 1; h->actTgtList[0] = tgt; h->actTgtVal[0] = h->actValue; }  // single-target normalize (item/physical/Ice)
  if (techId == 0) h->actTgtApply[0] = 1;                      // physical / item: the one victim (a miss is actMiss)
  if (itemId == 0 && techId == 0) battleShowRecordsHits(h);    // the item and the tech staged their own records
  s[0xAE91] = (uint8_t)actor;                                  // C1/BBA1 (tech) -- the physical's own $AE91 is the seat
  if (techId > 0) s[0xAE92] = 2; else if (itemId == 0) s[0xAE92] = 1; else s[0xAE92] = 3;   // C1/BBA4-BBA6 (tech: 2) / C1/BFDA-BFDC (physical: 1) / C1/BB15 (item: 3)
  // C1/B967 is done with the command; C1/4058's two waits come next (battleThinkTick), then C1/40A6 opens it. (The demo's
  // synchronous dispatch opens at once: its caller already waited them out, battleCommitDemoTech.)
  h->dispOpenPend = 1; h->dispActor = actor; h->dispTgt = tgt; h->dispTech = techId; h->dispItem = itemId;
}

// C1/40A6 -- the decoded command opens: `INC $A013` after C1/4058's two waits (C1/405F, C1/40A0), the window, its span.
static void battleDispatchOpen(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (!h->dispOpenPend) return;
  h->dispOpenPend = 0;
  int actor = h->dispActor, tgt = h->dispTgt, techId = h->dispTech, itemId = h->dispItem;
  if (!h->actOpenWiped) { s[0xA0FD]++; CtBattlePcLadderWipe(h); }   // C1/4058-405B at the open, the PC dispatch path --
  h->actOpenWiped = 0;                                         //   unless C1/4058 ran it two frames ago (battleOpenWipe)
  battleOpen409C(h);                                   // CC/F102 at C1/409C, before INC $A013
  battleOpenPass40A3(h);                               // C1/40A3 JSR C1/10FA (before the window is the port's)
  h->actActive = 1; h->actAttacker = actor; h->actTarget = tgt;
  if (h->actDropTech) {                                        // C1/C66A's action 7B-7D (the empty area pass): C1/40A6 on the
    battleC1ActionRoles(h);                                    //   header C1/C66A wrote -- the roles and CD/45A6[$AE93], as
    h->actAttacker = s[0xA014]; h->actTarget = (s[0xA017] & 0x80) ? -1 : s[0xA017];   // the status timers' 7F opens
    h->actIsTech = 1; h->actTechId = s[0xAE93]; h->actItemId = 0; h->actPhysScript = 0;
    h->actCrit = 0; h->actCritFlash = 0; h->actMiss = 0; h->actValue = 0;
    h->actTgtN = 1; h->actTgtList[0] = h->actTarget; h->actTgtVal[0] = 0; h->actTgtApply[0] = 0;
    h->actApplied = 1; h->popupSpawned = 1; h->sfxAtkPosted = 2; h->critFlash2Done = 1;
    h->pcAtkAnchored = 0; h->pcAtkMvActive = 0; h->pcAtkArrRel = -1; h->pcAtkRetEndRel = -1;
    h->actStart = h->frames; h->actSpan = 0x7FFF; h->actEndByScript = 0; h->actScriptEnd = 0; h->actEndRel = 0;
    h->actEndHold = 0; h->ascLoaded = 0;
    battleTrace(h, "pc-act-empty-area");
    return;
  }
  if (techId == 0 && itemId == 0) battlePcAtkArm(h);           // physical: the op-18 engage walk (battlePcAtkArm)
  else { h->pcAtkAnchored = 0; h->pcAtkMvActive = 0; h->pcAtkArrRel = -1; h->pcAtkRetEndRel = -1; h->actPhysScript = 0; }
  h->sfxAtkPosted = 0; h->actStart  = h->frames; h->actApplied = 0; h->popupSpawned = 0; h->critFlash2Done = 0; h->ascLoaded = 0;
  h->actSpan   = battleActionSpan(h, actor, techId > 0);       // $9877 + $A013 span (item route if actItemId>0, else
                                                               //   PC tech if techId>0, else physical)
  battleFxStageCfg(h);                                         // C1/4693 / C1/45BB / C1/476F: $987A..$9886
  // $95DB is the command sub-mode, not an action gate (see battleOpenAction).
  s[0xA013] = 1;                                                // action freeze on (C1/40A6): the committed action animates
  battleRolesAtOpen(s);                                         // CC/F156 (see battleOpenAction's)
  const char* ev = itemId > 0 ? "pc-act-item" : techId > 0 ? "pc-act-tech" : "pc-act";
  if (techId > 0 && getenv("CT_BATTLE_TRACE"))                 // the whole tech dispatch in one greppable line
    fprintf(stderr, "techact: seat=%d tech=%02X tgt=%d n=%d dmg=%d mp=%d/%d/%d 9877=%02X span=%d demo=%d\n",
            actor, techId, tgt, h->actTgtN, h->actValue,
            s[0x5E34] | (s[0x5E35] << 8), s[0x5EB4] | (s[0x5EB5] << 8), s[0x5F34] | (s[0x5F35] << 8),
            s[0x9877], h->actSpan, h->demoPass);
  battleTrace(h, ev);                                          // the scheduled action now animates
  if (itemId > 0) battleItemTrace(h, ev); else if (techId > 0) battleTechTrace(h, ev, actor);
}

// The counter's decode: C1/8686-8E15 -- the walk and turn (battleCounterTurn), C1/8DA4's target check and C1/ACF2, C1/8E15's
// effect -- run on the first frame the engine is free after the action, as the ROM runs them in the action's handler tail
// (the handler holds the main loop until the counter's window opens). Returns 0 for no counter.
static int battleCounterDecodeRest(CtBattleHost* h, int slot, int op, int tgt);
static int battleCounterDecode(CtBattleHost* h, int slot) {
  uint8_t* s = h->mem; int atk = slot + 3, tgt = -1;
  // The loop's gates for this victim (C1/8694-8704), after the handler's sweep C1/8626 has run. A fallen one ($AEFF FF)
  // counters only when its block 2 opens with condition 20, and is listed again for it (86BC-86C3 `$AF02,X := $AF0D,X`):
  // its block 2 then sees itself on the roster -- tech 7F's own-side group (CC/86C9 = 01, C1/C37B) finds it. Then C1/86FF
  // `LDA $5E4B,X / BIT #8F` (stop, lock, chaos, sleep, blind) -> C1/8809, no counter.
  { long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
    if (s[0xAEFF + atk] == 0xFF) {
      int fid = s[0xAF0A + atk];
      long p = rom ? aiFlat(CtRomByte(rom, 0x400000L, (long)(ROM_AI_PTR_TABLE + fid * 2)) | (CtRomByte(rom, 0x400000L, (long)(ROM_AI_PTR_TABLE + fid * 2 + 1)) << 8)) : 0;
      for (int g = 0; rom && g < 0x2000 && p < romLen && CtRomByte(rom, 0x400000L, (long)(p)) != 0xFF; p++, g++) {}   // C1/B488: block 2
      if (!rom || p + 1 >= romLen || CtRomByte(rom, 0x400000L, (long)(p + 1)) != 0x20) return 0;  // 86B4-86C8
      s[0xAF02 + slot] = s[0xAF0D + slot];                           // 86BC-86C3
    }
    if (s[battleBlock(atk) + 0x1E] & 0x8F) return 0; }               // C1/86FF-8704
  int id = s[battleBlock(atk) + 0];
  int prevMsg = h->aiTurnMsg;                                      // (a section that commits runs C1/8CF9, which sets it:
  h->aiTurnMsg = 0;                                                //  only this counter's own message may post below)
  int op = battleCounterTurn(h, h->enCounterK[slot], atk, h->enCounterBy[slot], &tgt);   // C1/8686-87FB
  char evbuf[32];
  if (op == 0) {                                                   // no section held, or one with no action (a message)
    // A section with a message and no action (op 0B/0C/0D... with $B3C7, $B3B8 = 2) is the turn's "step alone" inside
    // C1/8CF9 -- CD/0033's box runs there, so the loop waits it out before its next victim (or C1/881C).
    if (h->aiTurnMsg) {
      int hold = battleNameBoxPost(h, h->aiTurnMsg);
      h->aiTurnMsg = 0;
      if (hold > 0) {
        h->ctrMsgHold = hold; h->ctrMsgSlot = slot; h->ctrMsgOp = 0; h->ctrMsgTgt = tgt;
        snprintf(evbuf, sizeof evbuf, "counter-msg id%02X#%d", id, slot);
        battleTrace(h, evbuf); return 2;
      }
    } else h->aiTurnMsg = prevMsg;
    // C1/8780 `JSR C1/8CF9` returned with no action: C1/8787 `JSR C1/B223` all the same -- the sweep takes the fallen
    // enemy 86C3 listed again off the roster (C1/B2C3) on this frame, before C1/881C's scan and eval. MEASURED, the
    // ending's leg e13 (f13782): `$AF06` DE by C1:86C6, FF by C1:B2C3; the port's stayed DE through the death routine and
    // C1/8C09 then chose the survivor's section with its partner still listed. (The seats were swept at C1/8626.)
    battleDeadFlagSweep(h, 3, LL_CONT_H12);
    snprintf(evbuf, sizeof evbuf, "counter-nofire id%02X#%d", id, slot);
    battleTrace(h, evbuf); return 0;
  }
  // A tech's name box comes first, inside op 02's handler (C1/9B35 JSL CD/0033, CD/0295's waits), and only then C1/8D8B
  // returns into C1/8DA4 -- as on a turn.
  if (h->aiTurnMsg && (op == 0x02 || op == BT_AI_ACT_HDR)) {
    int hold = battleNameBoxPost(h, h->aiTurnMsg);
    h->aiTurnMsg = 0;
    if (hold > 0) {
      h->ctrMsgHold = hold; h->ctrMsgSlot = slot; h->ctrMsgOp = op; h->ctrMsgTgt = tgt;
      snprintf(evbuf, sizeof evbuf, "counter-box id%02X#%d", id, slot);
      battleTrace(h, evbuf); return 2;
    }
  }
  h->aiTurnMsg = 0;
  return battleCounterDecodeRest(h, slot, op, tgt);
}
// ...C1/8DA4-8E15, the counter's decode after its handler (and its name box) returned. Returns 0 for no counter.
static int battleCounterDecodeRest(CtBattleHost* h, int slot, int op, int tgt) {
  uint8_t* s = h->mem; int atk = slot + 3, id = s[battleBlock(atk) + 0];
  char evbuf[32];
  int isTech = (op == 0x02 || op == BT_AI_ACT_HDR);
  // C1/8DA4-8DF8 inside the counter's C1/8CF9, as on a turn: a target that has left the roster -- an enemy: no action;
  // a PC: a living PC at random (`LDA #30 / JSR C1/AF22 / LSR x4`).
  if (op != BT_AI_ACT_HDR && (tgt < 0 || tgt == 0xFF || s[0xAEFF + tgt] == 0xFF)) {
    int anyPc = 0;
    for (int x = 0; x < 3; x++) if (s[0xAEFF + x] != 0xFF) anyPc = 1;
    if ((tgt >= 3 && tgt != 0xFF) || !anyPc) {
      snprintf(evbuf, sizeof evbuf, "counter-tgtgone id%02X#%d", id, slot);
      battleTrace(h, evbuf); return 0;
    }
    const uint8_t* rom = CtBattleRom(NULL);
    do { tgt = battleRng(s, rom, 0x2F) >> 4; } while (s[0xAEFF + tgt] == 0xFF);
  }
  if (op == BT_AI_ACT_HDR) { h->aiTurnTgtN = 1; h->aiTurnTgtList[0] = tgt; }
  h->actCrit = 0; h->actCritFlash = 0; h->actMiss = 0;
  h->actTechId = 0; h->actItemId = 0;
  // C1/8D93-8D9E: `$B3B8 = 1` -> JMP C1/8E47 (JSR C1/AC57 at once) -- the counter's C1/8CF9 takes the turn's branch: no
  // C1/8DA4 (no C1/ACF2 header, no C1/8E15 effect), so no hit roll and no value; $AEE3 stays the handler's op, as
  // battleArrive's hdr arm keeps it (e.g. a counter that transforms the enemy and carries its HP).
  if (op == BT_AI_ACT_HDR) {
    h->actValue = 0;
    h->actTgtN = 1; h->actTgtList[0] = tgt; h->actTgtVal[0] = 0; h->actTgtApply[0] = 0;
    h->ctrTgt = tgt; h->ctrIsTech = isTech;
    return 1;
  }
  // No co-actor clear here: C1/8CF9's only `STA $AE97 / STA $AE98` is its head, C1/8D1F-8D24 (battleAiTurn, which the
  // counter's turn ran), and the handler between may have stored a tech's co-actors, which 8DA4-8E15 keep.
  battleAiActionHeader(s);                                         // C1/8DA4 JSR C1/ACF2
  s[0xAEE3] = isTech ? 0x02 : 0x01;                                // C1/8D7E, the turn's op
  battleShowRecordsClear(s);                                       // FD/ACEE
  { int list[8], n = h->aiTurnTgtN;                                // C1/8E15 on the turn's victim list (C1/C1DD for a
    if (n < 1 || n > 8) n = 1;                                     //   tech: action 76's group 08 is every PC), its first
    for (int i = 0; i < n; i++) list[i] = h->aiTurnTgtList[i];    //   the C1/8DF8 re-draw
    list[0] = tgt;
    battleEnemyExecute(h, atk, n, list); }
  h->ctrTgt = tgt; h->ctrIsTech = isTech;
  return 1;
}
// Drain the reactive when-hit counter countdowns (disasm/notes/battle_counter_gating.md and its "Source notes"): on
// expiry the enemy's block 2 is dispatched via battleOpenAction(reactive = 1). Held while the engine is busy
// (actActive); one dispatch per hit.
// `decodeOnly`: the close's own pass -- the counters an action provoked are decided in its handler's tail
// C1/8671-8819, before C1/881C's death scan (battleDeathScanNext).
// battleCounterLoopReturn: the loop's last victim done with no action of its own, the handler returns into the loop --
// C1/8120's head on this frame, as after an action's end.
static void battleCounterLoopReturn(CtBattleHost* h) {
  if (battleCounterPhase(h) || h->mem[0xA013] || battleThinkPending(h) || h->demoDispatchAt >= 0) return;
  h->iterPh = 0; h->mem[0x00E5] = 0;
  battleIterHead(h);
}
void battleReactiveCounterTick(CtBattleHost* h, int decodeOnly) {
  uint8_t* s = h->mem;
  for (int slot = 0; slot < 8; slot++) {
    if (h->enCounterDelay[slot] <= 0) continue;
    if (decodeOnly && (h->ctrMsgHold > 0 || h->ctrPendSlot >= 0)) return;
    if (h->actActive) continue;                                   // engine busy -> hold the countdown (fire when free)
    // No position gate: the dispatch is independent of where the enemy stands (battle_ai_interp.md sec. 11).
    int cmb = slot + 3;
    if (h->ctrMsgHold > 0) {                                      // a counter's name box (CD/0295) -- its decode waits
      if (h->ctrMsgSlot != slot || h->ctrDecodeF == h->frames) continue;
      if (h->nameBoxT >= 0) battleNameBoxFrame(h);
      if (--h->ctrMsgHold > 0) continue;
      if (h->ctrMsgOp && battleCounterDecodeRest(h, slot, h->ctrMsgOp, h->ctrMsgTgt)) {   // the box done, then the same
        h->ctrPendSlot = slot; battleOpenWipe(h); continue; }                             //   C1/4058 (below)
      h->enCounterDelay[slot] = 0;                                // (its target left, or a message alone: C1/881C as below)
      // A message alone: CD/0295 returned this frame and the loop's head runs here (the enemy-message-end's own rule), so
      // the idle tick's frame A is the next frame and its first ATB pass the one after.
      if (!h->ctrMsgOp) h->msgHoldEndF = h->frames;
      int more = 0;
      for (int k2 = 0; k2 < 8; k2++) if (h->enCounterDelay[k2] > 0) more = 1;
      if (!more) battleTail881C(h);
      battleCounterLoopReturn(h);
      continue;
    }
    if (h->ctrPendSlot < 0) {                                     // the next counter in the victim list's order ($B315)
      int best = -1;
      for (int k2 = 0; k2 < 8; k2++)
        if (h->enCounterDelay[k2] > 0 && (best < 0 || h->enCounterK[k2] < h->enCounterK[best])) best = k2;
      if (best != slot) continue;
      if (h->enCounterWait[slot] > 0) { if (!decodeOnly) h->enCounterWait[slot]--; continue; }
      // No alive test: the loop takes a fallen enemy for its block 2's condition 20 (C1/8694-86C6 and C1/86FF are the
      // decode's own gates).
      int dec = battleCounterDecode(h, slot);
      if (dec == 2) { h->ctrDecodeF = h->frames; continue; }      // its name box first (ctrMsgHold)
      if (!dec) {
        h->enCounterDelay[slot] = 0;
        // C1/87FE-8826: the loop's last victim done (C1/880C-8814), C1/881C `JSR C1/AC5E / STZ $B2C0 / LDA $24 / BNE /
        // JSR C1/8C09` -- the eval of every slot whose $B2B6 is 0 runs after the counters, a counter that took no action
        // included, with its RNG draws (C1/AF22).
        int more = 0;
        for (int k2 = 0; k2 < 8; k2++) if (h->enCounterDelay[k2] > 0) more = 1;
        if (!more) battleTail881C(h);
        if (!decodeOnly) battleCounterLoopReturn(h);              // (the close's own pass: its head is the close's)
        continue;
      }
      h->ctrPendSlot = slot; h->ctrDecodeF = h->frames;          // decoded: its window opens on the countdown,
      // ...and C1/4058 runs on this frame: `INC $A0FD / JSL CC/F06B` (CC/F0E6 restarts `$9931`, the phase of the counter's
      // C1/10FA menu passes), then its two waits (C1/405F, C1/40A0) before C1/40A6. battle_counter_gating.md.
      battleOpenWipe(h);
      continue;                                                   //   from the next frame (C1/4058's two waits)
    }
    if (decodeOnly || h->ctrPendSlot != slot || h->ctrDecodeF == h->frames) continue;
    if (--h->enCounterDelay[slot] > 0) continue;                  // still counting down (about 4 render frames)
    // C1/40A3's C1/10FA -> CD/0009: the provoking action's effect program torn down inside the open (CD/0453's frames,
    // the main tick holding this loop), and `INC $A013` the frame after its last.
    // C1/40A3's pass comes first; when CD/0009 then enters CD/0453 (CD/04C4) its CD/04DB -- the frame's step -- is not
    // reached (leg 65 f37944's window: C1:40A3, CD:04C4, CD:0453, no CD:04DF).
    battleOpenPass40A3Pass(h);
    if (battleFxTeardownAtOpen(h)) { gTypeStepDue = 0; h->enCounterDelay[slot] = 1; continue; }
    battleOpenAction(h, cmb, 1);                                  // the decoded counter's window (C1/4058)
  }
}
// ---- Battle action script interpreter (C1/4CA2; disasm/notes/battle_enemy_anim_script.md) ----
// Up to 16 tracks, one opcode per track per frame unless the handler sets the continue flag $A00F (C1/4CD7), which
// battleAscOpFree reads from the ROM. The loader C1/4562 walks the header mask MSB-first (bit 15 = track 0); the
// track index is also the C1/762E resolver role `$A014,X` (CC/F156-F1E6); tracks >= 8 are effect objects
// ($A2B6/$AB5F). It runs enemy actions and PC techs, items and physicals (bank CE scripts, C1/432C;
// battle_pc_physical_script.md); the pose engine (C1/423A + C1/424C) below gives each one-shot its duration.
#define ROM_ANIM_SPEED_TBL 0x0CF4BCu /* CC/F4BC[op-8]: the move SPEED ops 08-0F select (C1/4F54) */
#define ROM_ANIM_RATE_TBL  0x0CF5BCu /* CC/F5BC[op-8]: its rate divider half -> $A2FE / $A309 (C1/4F54) */

// Does opcode `op`'s handler set the `$A00F` continue flag, i.e. cost zero frames? Scanned out of the handler body
// up to its own terminator, as battleAnimOpLenRom does. Handlers whose INC is conditional (0x24 waits on the
// rendezvous) are decided in the switch instead.
static int battleAscOpFree(const uint8_t* rom, long romLen, int op) {
  int hd = battleAnimOpHandler(rom, romLen, op);
  if (hd < 0) return 0;
  // The scan walks bytes, so an operand byte that reads as RTS/RTL/JMP misleads it. Four free handlers are named by
  // disassembly: C1/56CC (op 1E, its INC at C1/56F5), C1/56FB (op 1F, C1/570E), C1/61EB (op 7C) and C1/61F5 (op 7D, the
  // INC at C1/6213 after the JSL C7/0004). battle_enemy_anim_script.md, "Source notes".
  if (hd == 0x56CC || hd == 0x56FB || hd == 0x61EB || hd == 0x61F5) return 1;
  long hb = 0x010000L | (long)hd;
  for (int hop = 0; hop < 4; hop++) {                    // a handler may end in a tail JMP; follow it
    int jumped = 0;
    for (int i = 0; i < 0x100 && hb + i + 4 < romLen; i++) {
      uint8_t b = CtRomByte(rom, 0x400000L, (long)(hb + i));
      if (b == 0xEE && CtRomByte(rom, 0x400000L, (long)(hb + i + 1)) == 0x0F && CtRomByte(rom, 0x400000L, (long)(hb + i + 2)) == 0xA0) return 1;   // INC $A00F
      if (b == 0x4C) {                                                                 // JMP abs
        if (CtRomByte(rom, 0x400000L, (long)(hb + i + 1)) == 0xBB && CtRomByte(rom, 0x400000L, (long)(hb + i + 2)) == 0x75) return 0;              //   the advance tail
        hb = 0x010000L | (long)(CtRomByte(rom, 0x400000L, (long)(hb + i + 1)) | (CtRomByte(rom, 0x400000L, (long)(hb + i + 2)) << 8));             //   a tail call:
        jumped = 1; break;                                                             //   op 02 ends
      }                                                                                //   `JMP C1/4E19`,
      if (b == 0x60 || b == 0x6B) return 0;                                            //   op 1B `JMP C1/561F`
    }
    if (!jumped) break;
  }
  return 0;
}
// The track's live position. A combatant role reads/writes the shared live foot; a scratch object owns its own.
static void battleAscGetPos(const CtBattleHost* h, int t, int* x, int* y) {
  int c = (t >= 0 && t < 16) ? h->ascRole[t] : -1;
  if (c >= 0 && c < 11) { *x = BT_LIVEX(h, c); *y = BT_LIVEY(h, c); }
  else                  { *x = h->ascScrX[t]; *y = h->ascScrY[t]; }
}
// One writer per foot, and it is the script's. Every move op splits on the track alone -- C1/5135 (ops 11/12) and
// C1/6299 (98/99/9A/9B): `LDA $A010 / CMP #08 / BCS effect-object / CMP #04 / BEQ every-victim / TAX / LDA
// $A014,X / TAX` then `$A35D,X := $1D0C,X ... CF/F113 writes $1D0C,X/$1D23,X` -- with no test of who the
// combatant is. So a co-actor's track moves the co-actor and a PC caster's track moves the PC.
uint16_t gOamPosScript;   // bit c: a script's teleport (ops 19 / 1A / 1B, C1/561F) wrote combatant c's foot this frame
// A teleport's write (C1/561F) is the main loop's, after this frame's NMI movers (CF/F07C): the compose read the foot
// as the movers left it, so its copy keeps the foot just before the script's first write of the frame, not the
// frame's start. playthrough_leg_ledger.md, leg 114 f63100.
static void battleAscFootMark(const CtBattleHost* h, int c) {
  if (c < 0 || c >= 11) return;
  if (!(gOamPosScript & (1 << c))) { gOamPreX[c] = h->mem[0x1D0C + c]; gOamPreY[c] = h->mem[0x1D23 + c]; }
  gOamPosScript |= (uint16_t)(1 << c);
}
static uint16_t gOamHopScript;   // bit c: a script's op C4 / C5 (C1/6FC9 / C1/6FE1) stepped combatant c's offset `$A4AF` this frame
static int gOamPreHop[11];       // ...and the offset the frame's service left there, before the op's first step
static uint8_t gOamPreHopX[11];  // ...and the X offset `$A4A4` beside it (op 2B zeroes both)
static void battleOamHopBefore(const CtBattleHost* h, int c) {
  if (c < 0 || c >= 11 || (gOamHopScript & (1 << c))) return;
  gOamPreHop[c] = h->ascHopY[c]; gOamPreHopX[c] = h->mem[0xA4A4 + c]; gOamHopScript |= (uint16_t)(1 << c);
}
// ...and an EFFECT OBJECT's point (C1/561F's other branch, a track >= 8: C1/5652 writes $A240,X / $A250,X). The
// frame's compose ran before it in the IRQ chain, right after the movers (CF/E750 .. CF/E8AF), so a script-placed
// object is on the screen a picture after one its mover stepped. battleFxPosScriptMark keeps the point of before the
// write for this frame's compose. battle_picture_lags.md.
static uint8_t gFxPosScript;     // bit o: a script's teleport wrote effect object o's point this frame
static int gFxPreX[8], gFxPreY[8];                                // its point before the write
static void battleFxPosScriptMark(const CtBattleHost* h, int t) {
  if (t < 8 || t >= 16 || (gFxPosScript & (1 << (t - 8)))) return;
  const uint8_t* m = h->mem; const int o = t - 8;
  gFxPreX[o] = m[0xA240 + 2 * o] | (m[0xA241 + 2 * o] << 8);
  gFxPreY[o] = m[0xA250 + 2 * o] | (m[0xA251 + 2 * o] << 8);
  gFxPosScript |= (uint8_t)(1 << o);
}
static void battleAscSetPos(CtBattleHost* h, int t, int x, int y) {
  int c = (t >= 0 && t < 16) ? h->ascRole[t] : -1;
  if (c >= 0 && c < 11) { BT_LIVEX(h, c) = x & 0xFF; BT_LIVEY(h, c) = y & 0xFF; }
  else                  { h->ascScrX[t] = x & 0xFF; h->ascScrY[t] = y & 0xFF;
                          if (t >= 8) { h->mem[0xA240 + 2 * (t - 8)] = (uint8_t)x; h->mem[0xA250 + 2 * (t - 8)] = (uint8_t)y; } }   // the ROM's own
}                                                                                                                                  // $A240/$A250 (every scratch mover writes them)
// The move-forward's writer: C1/69C3 / C1/6AF0 arm the mover of $A014[$A010], the combatant of the role running
// the track -- the victim on role 3, the attacker on role 0, every victim on role 4 -- and CF/F194 writes that
// combatant's $1D0C/$1D23.
static void battleAscFwdSetPos(CtBattleHost* h, int t, int x, int y) {
  battleAscSetPos(h, t, x, y);
}
// The move-forward mover, mode 2 of the per-frame service: CF/F194 (a combatant; CF/F61F is the effect object's twin).
// Finished ($A19D,X) or at the arena's edge (CF/F19B-F1B1) -> nothing; `DEC $A639,X` (the tick that zeroes it moves
// nothing); $A311,X += $A324,X; the foot = the base $A370/$A35D + trig($A34A,X, acc) (CF/F9FB). It runs on the rate
// divider ($A2EB / $A2FE, CF/EFC9), before the script's own visit. battle_enemy_move_target.md.
static void battleAscFwdService(CtBattleHost* h, int t, int rel, int tr) {
  int c = h->ascRole[t];
  if (h->ascFwdDone[t]) return;
  // The arena's edge, on both movers. CF/F194 tests the combatant's foot $1D23/$1D0C; CF/F61F, the effect object's twin,
  // tests its point the same way before the count (CF/F628-F63E: `LDA $A250,Y / JSR CF/FADD (LSR x4) / BEQ / CMP #0E / BEQ /
  // LDA $A240,Y / JSR CF/FADD / BEQ / CMP #0F / BEQ` -> CF/F687 `$A1E0,X := 1`), Y = the slot * 2 -- so an object carried
  // off the arena stops on the first tile row / column it reaches, whatever count it still holds.
  if ((c >= 0 && c < 11) || t >= 8) {
    int x, y;
    if (t >= 8) { x = h->mem[0xA240 + 2 * (t - 8)]; y = h->mem[0xA250 + 2 * (t - 8)]; }
    else battleAscGetPos(h, t, &x, &y);
    int ty = (y >> 4) & 15, tx = (x >> 4) & 15;
    if (ty == 0 || ty == 0x0E || tx == 0 || tx == 0x0F) {
      h->ascFwdDone[t] = 1;
      if (t >= 8) h->mem[0xA1E0 + (t - 8)] = 1;                    // CF/F687-F689
      if (tr) fprintf(stderr, "ascfwd f%d rel=%d t%d edge at=(%d,%d)\n", h->frames, rel, t, x, y);
      return;
    }
  }
  --h->ascFwdN[t];
  if (t >= 8) h->mem[0xA644 + (t - 8)] = (uint8_t)h->ascFwdN[t];   // CF/F640 `DEC $A644,X` (the object's own count)
  if (h->ascFwdN[t] <= 0) {                                         // `DEC $A639 / BEQ` -> finished, no step
    h->ascFwdN[t] = 0; h->ascFwdDone[t] = 1;
    if (t >= 8) h->mem[0xA1E0 + (t - 8)] = 1;                       // CF/F687-F689
    if (tr) { int ex, ey; battleAscGetPos(h, t, &ex, &ey);          // the landing point
              fprintf(stderr, "asc f%d rel=%d t%d FWD-end at=(%d,%d)\n", h->frames, rel, t, ex, ey); }
    return;
  }
  h->ascFwdAcc[t] = (h->ascFwdAcc[t] + h->ascSpeed[t]) & 0xFF;      // $A311 += $A324 (8-bit)
  if (t >= 8) { h->mem[0xA31C + (t - 8)] = (uint8_t)h->ascFwdAcc[t];   // CF/F645-F64C: the object's $A31C,
                h->mem[0xA5B5 + (t - 8)] = h->mem[0xA355 + (t - 8)]; }   //   and CF/F651-F654 `$A5B5 = $A355`
  { int nx = h->ascFwdX[t] + battleS8(battleTrigMul((h->ascHead[t] + 0x40) & 0xFF, h->ascFwdAcc[t]));
    int ny = h->ascFwdY[t] + battleS8(battleTrigMul(h->ascHead[t], h->ascFwdAcc[t]));
    battleAscFwdSetPos(h, t, nx, ny);
    if (tr && c >= 0 && c < 11)
      fprintf(stderr, "ascfwd f%d rel=%d t%d cmb%d cnt=%d acc=%d head=%02X pos=(%d,%d)\n", h->frames, rel, t, c,
              h->ascFwdN[t], h->ascFwdAcc[t], h->ascHead[t] & 0xFF, nx & 0xFF, ny & 0xFF); }
}
// Op A9's own visit, C1/6B46-6B9A (C1/6C97 for an effect object, without the body test), every frame and at the arm
// too (C1/6B43): finished ($A19D,Y), the grid 16 px ahead ($7BFD, `AND #C0`), a body overlap (C1/7C2B) or the count
// ($A639) stop it. A8's visit (C1/6A1B) only waits for the finished flag. Returns 1 to stay parked, 0 to release.
// Op A2 (C1/6751) is the same walk with the count FF (C1/678F) and only the first two tests (C1/679A-67D1; the effect
// object's C1/68BF-68FF). battle_enemy_move_target.md; battle_yakra.md sec. 3.
static int battleAscA9Revisit(CtBattleHost* h, int t, int rel, int tr) {
  int c = h->ascRole[t];
  int x, y; battleAscGetPos(h, t, &x, &y);
  const char* why = NULL;
  if (h->ascFwdDone[t]) why = "done";
  else {
    int head = h->ascHead[t] & 0xFF;
    int ly = (y + battleS8(battleTrigMul(head, 0x10))) & 0xFF;               // C1/6B4B-6B6A
    int lx = (x + battleS8(battleTrigMul((head + 0x40) & 0xFF, 0x10))) & 0xFF; // C1/6B57-6B72
    if (h->mem[0x7BFD + ((ly & 0xF0) | (lx >> 4))] & 0xC0) why = "grid";     // C1/6B78-6B7D
    else if (h->ascFwdOp[t] == 0xA2) { }                                     // C1/67DA / C1/6909: clear -> stay
    else if (c >= 0 && c < 11) {                                             // C1/6B7F-6B8B JSR C1/7C2B
      battleMirrorRefresh(h);                                                //   (C1/40C8's per-frame C1/283D)
      if (battleBodyBlocked(h, c, x, y)) why = "body";
    }
    if (!why && h->ascFwdOp[t] != 0xA2) {                                    // C1/6B8E DEC $A639,X / BNE (A9 only;
      --h->ascFwdN[t];                                                       //   the effect object's C1/6CDC DEC $A644,X)
      if (t >= 8) h->mem[0xA644 + (t - 8)] = (uint8_t)h->ascFwdN[t];
      if (h->ascFwdN[t] <= 0) why = "count";
    }
  }
  if (!why) return 1;
  h->ascFwdN[t] = 0;
  if (tr) fprintf(stderr, "ascfwd f%d rel=%d t%d stop(%s) at=(%d,%d)\n", h->frames, rel, t, why, x, y);
  return 0;
}
// C1/762E's mode table (`TAY / ASL / TAX / JSR ($79D3,X)`, 64 entries): battle_enemy_anim_script.md, "Source notes".
// Every mode but 12 (C1/767D, a bare RTS) stores its point into $A2B0/$A2B2; mode 16 (C1/76D8) puts the X sum / 3 in
// both (a ROM quirk, kept). A combatant that is not there (a role of FF) returns 0 and the caller leaves the op inert.
static int battleAscCmbX(const CtBattleHost* h, int c) { return BT_LIVEX(h, c) & 0xFF; }   // $1D0C,c (the port's live foot)
static int battleAscCmbY(const CtBattleHost* h, int c) { return BT_LIVEY(h, c) & 0xFF; }   // $1D23,c
static int battleAscResolvePt(const CtBattleHost* h, int self, int mode, int* gx, int* gy) {
  if (mode >= 0 && mode <= 8) {
    int c = h->ascRole[mode];
    if (c < 0 || c >= 11) return 0;
    *gx = BT_LIVEX(h, c); *gy = BT_LIVEY(h, c); return 1;
  }
  if (mode == 0x12) { *gx = h->mem[0xA2B0]; *gy = h->mem[0xA2B2]; return 1; }   // C1/767D RTS: the pair as it stands
  if (mode >= 0x13 && mode <= 0x15) {                   // C1/767E-76D7: (actor + role r) >> 1 per axis, r = 3 / 1 / 2
    int a = h->ascRole[0], b = h->ascRole[mode == 0x13 ? 3 : mode == 0x14 ? 1 : 2];
    if (a < 0 || a >= 11 || b < 0 || b >= 11) return 0;
    *gx = ((battleAscCmbX(h, a) + battleAscCmbX(h, b)) >> 1) & 0xFF;
    *gy = ((battleAscCmbY(h, a) + battleAscCmbY(h, b)) >> 1) & 0xFF;
    return 1;
  }
  if (mode == 0x40) {                                   // C1/7914: `LDY #0002 / STY $84 / LDA $A015 / TAX / JMP C1/7697` --
    int a = h->ascRole[1], b = h->ascRole[2];           //   the same halving as 13-15, between role 1 and role 2 ($A014 + 2)
    if (a < 0 || a >= 11 || b < 0 || b >= 11) return 0;
    *gx = ((battleAscCmbX(h, a) + battleAscCmbX(h, b)) >> 1) & 0xFF;
    *gy = ((battleAscCmbY(h, a) + battleAscCmbY(h, b)) >> 1) & 0xFF;
    return 1;
  }
  if (mode >= 0x41 && mode <= 0x47) {                   // C1/7920: between the actor ($A014) and effect object 0 ($A240 /
    long rl = 0; const uint8_t* rom = CtBattleRom(&rl); //   $A250, the low bytes): (wA * A + wB * obj0) >> 3 per axis, the
    int k = mode - 0x41, a = h->ascRole[0];             //   weights CC/FB7F[2k] / [2k+1] (C1/0089 x2, a 16-bit ADC, C1/011B)
    if (a < 0 || a >= 11 || !rom || 0x0CFB80L + 2 * k >= rl) return 0;
    int wa = CtRomByte(rom, 0x400000L, (long)(0x0CFB7F + 2 * k)), wb = CtRomByte(rom, 0x400000L, (long)(0x0CFB80 + 2 * k));
    *gx = ((battleAscCmbX(h, a) * wa + h->mem[0xA240] * wb) >> 3) & 0xFF;
    *gy = ((battleAscCmbY(h, a) * wa + h->mem[0xA250] * wb) >> 3) & 0xFF;
    return 1;
  }
  if (mode == 0x16) {                                   // C1/76D8-774D: the three roles' X sum / 3, into both $A2B0 and $A2B2
    int sx = 0;
    for (int r = 0; r < 3; r++) { int c = h->ascRole[r]; if (c < 0 || c >= 11) return 0; sx += battleAscCmbX(h, c); }
    *gx = *gy = (sx / 3) & 0xFF;                        // C1/00D7 (16 / 8 -> $B5), twice on $80/$81
    return 1;
  }
  if (mode == 0x17) {                                   // C1/774E-77D0: 0x18 px ahead along the object's own heading
    if (self < 0 || self == 4 || (self > 4 && self < 8)) return 0;   // (a track 4-7 reads $A014,X = the list: not reached)
    if (self < 8) {
      int c = h->ascRole[self]; if (c < 0 || c >= 11) return 0;
      int hd = h->mem[0xA34A + c];
      *gy = (battleAscCmbY(h, c) + battleTrigMul(hd, 0x18)) & 0xFF;                 // C1/775C-7781
      *gx = (battleAscCmbX(h, c) + battleTrigMul((hd + 0x40) & 0xFF, 0x18)) & 0xFF;  // C1/776A-778A
    } else {
      int y = self - 8, hd = h->mem[0xA355 + y];
      *gy = (h->mem[0xA250 + 2 * y] + battleTrigMul(hd, 0x18)) & 0xFF;              // C1/7795-77C1
      *gx = (h->mem[0xA240 + 2 * y] + battleTrigMul((hd + 0x40) & 0xFF, 0x18)) & 0xFF;   // C1/77A5-77CA
    }
    return 1;
  }
  if (mode == 0x18) { *gx = 0x80; *gy = 0x80; return 1; }   // C1/77D1-77D9
  if (mode >= 9 && mode <= 0x11) {             // C1/764A: role (mode - 9)'s foot + the cursor offsets $9708/$9713 (CC/E3C7-E3CA
    int c = h->ascRole[mode - 9];              //   for a PC, the E4/F604 record's bytes +1/+2 for an enemy: CtBattleCursorOfs)
    if (c < 0 || c >= 11) return 0;
    int ox, oy; if (!CtBattleCursorOfs(h, c, &ox, &oy)) return 0;
    *gx = (BT_LIVEX(h, c) + ox) & 0xFF;         // C1/7653-765A `CLC / LDA $1D0C,X / ADC $9708,X` (8-bit, no clamp)
    int o8 = oy & 0xFF, sum = (BT_LIVEY(h, c) & 0xFF) + o8;
    if (o8 & 0x80) *gy = (sum >= 0x100) ? (sum & 0xFF) : 0;   // C1/7660-766C: a negative offset with no carry floors at 0
    else           *gy = (sum >= 0x100) ? 0xFF : sum;         // C1/766E-7677: a positive one with a carry caps at FF
    return 1;
  }
  if ((mode >= 0x24 && mode <= 0x29) || (mode >= 0x32 && mode <= 0x3F)) {
    // C1/780B: the point between A and $A017 (the primary target, role 3): (wA * A + wB * B) >> 3 per axis, the weights
    // CC/FB7F[2k] / [2k+1] (C1/0089 x2, a 16-bit add, C1/011B = 3 LSR). 24-29: A = the actor $A014, k = mode - 24 (7/1,
    // 6/2, 5/3, 3/5, 2/6, 1/7); 32-38: A = $A015 (role 1), k = mode - 32 (C1/7820); 39-3F: A = the actor, k = mode - 39, and
    // both points take their cursor offsets first (C1/7847-786C / C1/7888-78AD, mode 09's rule: C1/764A).
    int a = h->ascRole[(mode >= 0x32 && mode < 0x39) ? 1 : 0], b = h->ascRole[3];
    int k = (mode >= 0x39) ? mode - 0x39 : (mode >= 0x32) ? mode - 0x32 : mode - 0x24;
    long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
    if (a < 0 || a >= 11 || b < 0 || b >= 11 || !rom || 0x0CFB80L + 2 * k >= rl) return 0;
    int wa = CtRomByte(rom, 0x400000L, (long)(0x0CFB7F + 2 * k)), wb = CtRomByte(rom, 0x400000L, (long)(0x0CFB80 + 2 * k));
    int axp = battleAscCmbX(h, a), ayp = battleAscCmbY(h, a), bxp = battleAscCmbX(h, b), byp = battleAscCmbY(h, b);
    if (mode >= 0x39) {
      int pt[2][2] = { { a, 0 }, { b, 0 } };
      for (int i = 0; i < 2; i++) {
        int c = pt[i][0], ox, oy; if (!CtBattleCursorOfs(h, c, &ox, &oy)) return 0;
        int x = (battleAscCmbX(h, c) + ox) & 0xFF, o8 = oy & 0xFF, sum = battleAscCmbY(h, c) + o8, y;
        if (o8 & 0x80) y = (sum >= 0x100) ? (sum & 0xFF) : 0; else y = (sum >= 0x100) ? 0xFF : sum;
        if (i == 0) { axp = x; ayp = y; } else { bxp = x; byp = y; }
      }
    }
    *gx = ((axp * wa + bxp * wb) >> 3) & 0xFF;          // C1/7878-78D0
    *gy = ((ayp * wa + byp * wb) >> 3) & 0xFF;          // C1/78D3-78FD
    return 1;
  }
  if (mode >= 0x1C && mode <= 0x23) {          // C1/77EC: effect object k = mode - 1C, whichever track asks:
    int k = mode - 0x1C;                       //   `TYA / SBC #1C / ASL / TAX / REP #21 / LDA $A260,X / ADC $A240,X /
    const uint8_t* m = h->mem;                 //   STA $A2B0` and the same for $A270 + $A250 -> $A2B2 -- the object's
    *gx = (m[0xA260 + 2 * k] + m[0xA240 + 2 * k]) & 0xFF;   // position plus its record's offsets. Object k is track
    *gy = (m[0xA270 + 2 * k] + m[0xA250 + 2 * k]) & 0xFF;   // 8 + k (C1/4C14-4C9A: `$A2B6 := k` before track 8 + k
    return 1;                                  //   runs), and the consumers read the two bytes 8-bit (C1/50CD / 50D3).
  }                                            //   (Yakra's needles slide to their siblings: tech 0E, CD/9D54 `12 1E`.)
  if (mode >= 0x19 && mode <= 0x1B) {
    *gx = h->ascHomeX[mode - 0x19]; *gy = h->ascHomeY[mode - 0x19]; return 1;
  }
  if (mode >= 0x2A && mode <= 0x31) {
    int k = (mode - 0x2A) * 2;
    *gx = h->mem[0x5D80 + k]; *gy = h->mem[0x5D80 + k + 1]; return 1;
  }
  return 0;
}
// C1/762E itself: the point, and the ROM's own copy of it in $A2B0/$A2B2 (every mode's store; mode 12 re-reads them).
static int battleAscResolve(CtBattleHost* h, int self, int mode, int* gx, int* gy) {
  if (!battleAscResolvePt(h, self, mode, gx, gy)) return 0;
  h->mem[0xA2B0] = (uint8_t)*gx; h->mem[0xA2B2] = (uint8_t)*gy;
  return 1;
}
// $96DB,X := facing, for the track's combatant. An enemy's byte is the $96DE model (enFacing -- the mover aims
// and these script ops are its only writers: C1:37F2/3B1D/600C/6B25), which the pose engine reads for the
// window column; a PC's byte is $96DB+seat (pcFacing). A scratch/effect object keeps its own ($A230,X) and is
// not a sprite here.
static void battleAscSetFacing(CtBattleHost* h, int cmb, int facing) {
  if (cmb < 0 || cmb >= 11) return;
  if (getenv("CT_BATTLE_ASCTRACE") && (facing & 3) != ((cmb < 3) ? BT_PCFACING(h, cmb) : BT_ENFACING(h, cmb - 3)) % 4)
    fprintf(stderr, "ascface f%d cmb%d %d -> %d\n", h->frames, cmb,
            ((cmb < 3) ? BT_PCFACING(h, cmb) : BT_ENFACING(h, cmb - 3)) & 3, facing & 3);
  if (cmb < 3) BT_PCFACING(h, cmb) = facing & 3;
  else         BT_ENFACING(h, cmb - 3) = facing & 3;
}
static int battleAscGetFacing(const CtBattleHost* h, int cmb) {
  if (cmb < 0 || cmb >= 11) return 0;
  return (cmb < 3) ? (BT_PCFACING(h, cmb) & 3) : (BT_ENFACING(h, cmb - 3) & 3);
}
// C1/75CC, the facing modes of anim-script op 72 (table C1/79A1) on the place (sx, sy): modes 00-18 write the latch $A2B4
// (C1/75D7 a role's own facing, 75E3 the bearing to a role, 760A a literal, 7612 the bearing to (80,70)); modes 19-23
// (C1/7639, C1/764A) compute a point and leave it. Returns the latch the op then stores (C1/6006 `LDA $A2B4`), or -1 for a
// mode outside the table or one whose role is not a combatant.
static int battleAscFaceMode(CtBattleHost* h, int mode, int sx, int sy) {
  int fac = -1;
  if (mode <= 0x09) { int o = h->ascRole[mode]; if (o < 0 || o >= 11) return -1; fac = battleAscGetFacing(h, o); }
  else if (mode <= 0x13) { int o = h->ascRole[mode - 0x0A]; if (o < 0 || o >= 11) return -1;
                           fac = ctBattleFaceTab[battleAtan2(sx, sy, BT_LIVEX(h, o), BT_LIVEY(h, o)) & 0xFF]; }
  else if (mode <= 0x17) fac = mode - 0x14;
  else if (mode == 0x18) fac = ctBattleFaceTab[battleAtan2(sx, sy, 0x80, 0x70) & 0xFF];
  else if (mode > 0x23) return -1;
  if (fac >= 0) h->mem[0xA2B4] = (uint8_t)fac;
  return h->mem[0xA2B4];
}
// C1/6549, ops 9C / 9D: the slide of 98 / 99 (handlers C1/6299 / C1/672E, the op read back from $9895) toward the
// quarter point -- the goal replaced by the position moved |d| >> 2 toward it per axis -- with the count * 4 ($ABFE,Y;
// the effect object's $AC09), so the object bounces four times. battle_asc_ops_orbit_shake_offsets.md.
static void battleAscQuarterGoal(int lx, int ly, int* gx, int* gy) {
  int x3 = lx & 0xFF, y3 = ly & 0xFF, x5 = *gx & 0xFF, y5 = *gy & 0xFF;
  int negx = x5 < x3, negy = y5 < y3;                                        // C1/654D-656D (the borrows -> $82 / $83)
  int ax = negx ? (x3 - x5) : (x5 - x3), ay = negy ? (y3 - y5) : (y5 - y3);  // C1/656F-6583 ($DE / $E0, 8-bit)
  ax >>= 2; ay >>= 2;                                                        // C1/6585-658F
  *gx = (negx ? x3 - ax : x3 + ax) & 0xFF;                                   // C1/6591-65A3
  *gy = (negy ? y3 - ay : y3 + ay) & 0xFF;                                   // C1/65A5-65B7
}
// Arm the linear slide every move op shares (C1/6299 -> CF/F113): count = dominantDist/speed, per-axis step =
// speed*delta/dominant, through an 8.8 accumulator seeded 0x80. Every arm restarts the rate countdown at 1 (`STA
// $A2EB,Y` C1/6A04; effect object `$A2F6,Y` C1/6AB5 / C1/6C73), and a combatant's arm turns it to face its way:
// `$96DB,Y = C0/F700[$DB]` (C1/51A6 ops 11/12, C1/6380 98/99/9A/9B). sequence_table.md.
// C1/5024-503F: on track 4 the slide ops arm the movers of every combatant of the list $A018 and leave by C1/512C (no
// park). g_ascMvFree: 1 = this track's slide runs free. battle_enemy_anim_script.md.
static uint8_t g_ascMvFree[16];
static void battleAscSlideArm(CtBattleHost* h, int t, int gx, int gy) {
  int lx, ly; battleAscGetPos(h, t, &lx, &ly);
  g_ascMvFree[t] = 0;
  h->ascMvN[t] = battleSlideArmSteps(lx, ly, gx, gy, h->ascSpeed[t], &h->ascStepX[t], &h->ascStepY[t]);
  h->ascMvDone[t] = 0;                                 // $A19D / $A1E0 := 0 (C1/63A1 / C1/64E8)
  h->ascAccX[t] = 0; h->ascAccY[t] = 0;                // C1/63C9 `STA $A8D4,Y / STA $A8FA,Y` (A = 0)
  h->ascBaseX[t] = lx & 0xFF; h->ascBaseY[t] = ly & 0xFF;   // $A35D/$A370 := the foot at the arm (C1/62CF-62D7)
  h->ascDiv[t] = 1;                                  // the arm's own `LDA #01 / STA $A2EB,Y`
  int c = h->ascRole[t];
  if (t < 8 && c >= 0 && c < 11)
    battleAscSetFacing(h, c, ctBattleFaceTab[battleAtan2(lx, ly, gx, gy) & 0xFF]);
  if (t >= 8) {                                      // an effect object: C1/50BF-50CA (11/12) / C1/64C6-64D0 (98/99)
    int db = battleAtan2(lx, ly, gx, gy) & 0xFF;     //   `$A355,Y = $DB`, `$A230,Y = C0:F700[$DB]` -- the facing its
    h->mem[0xA355 + (t - 8)] = (uint8_t)db;          //   animation groups are read by (CC/F2A9)
    h->mem[0xA230 + (t - 8)] = ctBattleFaceTab[db];
  }
}
// ---- The hop of a mode-1 slide (ops 98/99/9A/9B) ----
// Ops 11/12 arm mover mode 0 (C1/51C7, CF/F03E: position only); C1/6299's arm sets mode 1 (C1/639D) and the hop
// (C1/635F-63D5: $AA04 = the `mm` byte, velocity $A920, decrement $A9B8, height $A96C/$A96E), stepped by the service
// (CF/F0B3-F18E) into the draw offset $A4AF. An effect object hops too (arm C1/63FC, tick CF/F503), its height
// written into its point $A250 (CF/F5B1-F60B). battle_tech_cyclone_choreography.md, "Source notes".
static void battleAscHopArm(CtBattleHost* h, int t, int lx, int ly, int gx, int gy, int mm, int down) {
  int c = h->ascRole[t];
  h->ascHopOn[t] = 0;
  if (t == 4 || (t < 8 && (c < 0 || c >= 11))) return;         // every-victim (C1/63F9: no arm at all)
  int dx = abs(gx - lx), dy = abs(gy - ly);
  int half = ((dx >= dy) ? dx : dy) >> 1;                       // C1/65FA-6606 / C1/6626-662E
  int b1 = (mm == 2) ? 0x7FFF : 0xFFFF;                         // C1/636B-6377
  h->ascHopOn[t] = 1; h->ascHopMm[t] = mm & 0xFF; h->ascHopDown[t] = down;
  h->ascHopDec[t] = half ? (b1 / half) : 0xFFFF;                // C1/00D7: $4204/$4206 (x/0 reads FFFF)
  h->ascHopVel[t] = b1; h->ascHopInit[t] = b1; h->ascHopH[t] = 0; h->ascHopFall[t] = 0;
}
static void battleAscHopAdvance(CtBattleHost* h, int t) {        // the `speed` sub-ticks: CF/F0B3-F126 | CF/F531-F5A3
  for (int k = 0; k < (h->ascSpeed[t] > 0 ? h->ascSpeed[t] : 1); k++) {   // CF/F0B5 `$CC = $A324` | CF/F531 `$A32F`
    if (!h->ascHopFall[t]) {
      int v = h->ascHopVel[t] - h->ascHopDec[t];                // CF/F0C6-F0DD
      if (v < 0) { h->ascHopVel[t] = 0; h->ascHopFall[t] = 1; } else h->ascHopVel[t] = v;
    } else {
      int v = h->ascHopVel[t] + h->ascHopDec[t];                // CF/F0DF-F0F5
      if (v > 0xFFFF) { h->ascHopVel[t] = h->ascHopInit[t]; h->ascHopFall[t] = 0; } else h->ascHopVel[t] = v;
    }
    if (!h->ascHopFall[t]) h->ascHopH[t] += (uint32_t)h->ascHopVel[t];   // CF/F0FD
    else                   h->ascHopH[t] -= (uint32_t)h->ascHopVel[t];   // CF/F112
  }
}
static void battleAscHopTick(CtBattleHost* h, int t, int last) {
  int c = h->ascRole[t];
  if (!h->ascHopOn[t] || c < 0 || c >= 11) return;
  battleAscHopAdvance(h, t);
  int px = (int)((h->ascHopH[t] >> 16) & 0xFF);                 // CF/F129 `LDA $A96E / STA $04`
  int off = h->ascHopMm[t] ? px : px * 2;                       // CF/F14E / F15D
  int was = h->ascHopY[c];
  h->ascHopY[c] = (int)(int8_t)(uint8_t)((h->ascHopDown[t] ? off : -off) & 0xFF);
  if (last) { h->ascHopY[c] = 0; h->ascHopOn[t] = 0; }         // CF/F186 DEC $ABFE -> 0: STZ $A4AF
  h->mem[0xA4AF + c] = (uint8_t)h->ascHopY[c];                 // CF/F158-F18B write the WRAM byte the readers use
  if (h->ascHopY[c] != was && getenv("CT_BATTLE_ASCTRACE"))     // comparable with --monitor 7EA4AF:11 --diff
    fprintf(stderr, "aschop f%d cmb%d A4AF=%02X\n", h->frames, c, h->ascHopY[c] & 0xFF);
}
// One slide step (CF/F04E-F079 / CF/F09B-F146: acc += step, live = base + acc-hi).
static void battleAscSlideStep(CtBattleHost* h, int t) {
  h->ascAccX[t] = (h->ascAccX[t] + h->ascStepX[t]) & 0xFFFF; h->ascAccY[t] = (h->ascAccY[t] + h->ascStepY[t]) & 0xFFFF;
  int y = h->ascBaseY[t] + (h->ascAccY[t] >> 8);
  if (t >= 8 && h->ascHopOn[t]) {                               // an effect object's hop (CF/F531-F60B)
    battleAscHopAdvance(h, t);
    int px = (int)((h->ascHopH[t] >> 16) & 0xFF);               // CF/F5A5 `LDA $A99A,Y / STA $04`
    int off = h->ascHopMm[t] ? px : px * 2;                     // CF/F5C4 / F5EA `LDA $AA1A,Y / BEQ` (twice when 0)
    y += h->ascHopDown[t] ? off : -off;                         // CF/F5BF `LDA $AA35,X / BNE` (+ when set)
  }
  battleAscSetPos(h, t, h->ascBaseX[t] + (h->ascAccX[t] >> 8), y);   // CF/F068 | CF/F5B1-F60B (8-bit)
  h->ascMvN[t]--;
  if (t < 8) battleAscHopTick(h, t, h->ascMvN[t] <= 0);
}
// ---- Pose engine (C1/423A + C1/424C; disasm/notes/battle_enemy_anim_script.md) ----
// The playAnim opcodes only arm per-combatant state. C1/423A counts every entry's dwell $A12F down; C1/424C advances
// one combatant a call (round-robin cursor $A21F, mode $A124, cursor $A13A, hold $A150) and publishes through C1/1C4A
// unless `$A028` or `$A012` is set. `$A012` is a countdown (2 on every publish, C1/430C), so at most one pose is
// published every other frame. A `03 aa` park re-visits until `$A124` reads 0 (C1/4D6F, C1/4E41).
static int battleAscAnimEntry(int id, int anim, int facing, int cursor, int* pose, int* dwell) {
  if (id < 0) {                                                 // id < 0 = a PC seat: charId = -1 - id.
    int ch = -1 - id;                                           //   Same anim*4 law, the PC pose tables
    int pw = CtBattlePcWinPose(ch, anim * 4, cursor, facing);   //   (anim_window_offset.md 2.4: the PC
    int dw = CtBattlePcWinDwell(ch, anim * 4, cursor);          //   window names are anim*4).
    if (dw < 0) return 0;
    *pose = (pw < 0) ? 0xFF : pw; *dwell = dw;
    return 1;
  }
  CtEnemyPoseStage st;
  if (!CtBattleEnemyPoseStage(id, &st)) return 0;
  if (anim < 0 || cursor < 0 || facing < 0 || facing > 3) return 0;
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return 0;
  uint32_t a = 0x240000u | ((uint32_t)st.ptrA & 0xFFFF);        // ptrA/ptrB live in bank E4
  uint32_t b = 0x240000u | ((uint32_t)st.ptrB & 0xFFFF);
  uint32_t oa = (uint32_t)(anim * 4 + facing * st.stride + cursor);   // C1/42F6: the facing term is on ptrA
  uint32_t ob = (uint32_t)(anim * 4 + cursor);                        // C1/42C9: ptrB has no facing term
  if ((long)(a + oa) >= rl || (long)(b + ob) >= rl) return 0;
  *pose = CtRomByte(rom, 0x400000L, (long)(a + oa)); *dwell = CtRomByte(rom, 0x400000L, (long)(b + ob));
  return 1;
}
// The arm shared by every playAnim op (C1/4D08 body tail, C1/4D5C-4D6C).
static void battleAscPoseArm(CtBattleHost* h, int cmb, int anim, int mode) {
  // A PC combatant is armed here too: the engine services one combatant per pass, so the victim's `06 03` (on the
  // track bound to role 3) takes a publish slot from the attacker and shifts its animation. The published index is
  // also what battleStanceRender draws for any seat while the interpreter is armed (a PC physical, which arms none,
  // keeps battleSkeleton / battlePcAtkTick).
  if (cmb < 0 || cmb >= 11) return;
  h->ascPmAnim[cmb] = anim; h->ascPmMode[cmb] = mode;
  h->ascPmDwell[cmb] = 0; h->ascPmCur[cmb] = 0xFF;              // $A12F = 0, $A13A = $A214 = 0xFF
  if (getenv("CT_BATTLE_ASCTRACE"))
    fprintf(stderr, "ascposearm f%d cmb%d anim=%02X mode=%d\n", h->frames, cmb, anim, mode);
}
// $A012's two steps down (below). Both are the NMI's and the compose's, every frame, not the interpreter's: while no script
// runs (battleUploadService calls this with the interpreter off) a publish made on the action's last frame still ships.
// MEASURED, the rule's cartridge, playthrough leg 92 (the Flea's Magic): the Flea's pose 04 is published on the frame the
// action's last track ends; its tiles (VRAM words $0840-$09DF) are in two frames later and on every picture after it.
static void battleAscPmBlockService(CtBattleHost* h) {
  const uint8_t* s = h->mem;
  if (h->ascPmBlock == 1) {
    h->ascPmBlock = 0;
    // CF/E48D-E50C: `STZ $A012`, then the combatant `$9679` names (the last C1/42A8 or walk store) unless its published type
    // is 3 -- its two runs from the $A654 / $A680 / $A6AC tables into VRAM.
    int uc = s[0x9679];
    if (g_ctBattleObjUploadHook && uc < 11 && s[0x967C + uc] < 3) g_ctBattleObjUploadHook(s, -1, uc);
  }
  else if (!h->composeHeld && s[0xA013] && h->ascPmBlock == 2) h->ascPmBlock = 1;
}
// One frame of C1/423A + C1/424C.
static void battleAscPoseTick(CtBattleHost* h) {
  const uint8_t* s = h->mem;
  // $A012's two steps down, once a frame each: CF/E481-E48D (the NMI's tail, 1 -> 0, no gate) and CF/E764-E775 (the
  // compose, 2 -> 1 only with `$A028` clear and `$A013` set). battle_enemy_anim_script.md.
  battleAscPmBlockService(h);
  for (int c = 0; c < 11; c++) if (h->ascPmDwell[c] > 0) h->ascPmDwell[c]--;   // C1/423C
  int x = h->ascPmRR % 11, found = -1;
  for (int n = 0; n < 11; n++) {                                                // C1/4250 scan
    if (h->ascPmMode[x] != 0 && h->ascPmDwell[x] == 0) { found = x; break; }
    x = (x + 1) % 11;
  }
  if (found < 0) return;
  if (s[0xA028]) return;                                                        // C1/4269: $A028 gate (program op DE)
  if (h->ascPmBlock) return;                                                    // C1/426E: $A012 gate
  h->ascPmRR = (found + 1) % 11;                                                // C1/427E
  int cmb = found;
  h->mem[0x9679] = (uint8_t)cmb;                                                // C1/42A6 LDA $80 / C1/42A8 STA $9679
  int id, facing;
  if (cmb < 3) {                                                                // a PC seat
    int ch = s[0x2980 + cmb];
    if (ch & 0x80) { h->ascPmMode[cmb] = 0; return; }                           // empty party slot
    id = -1 - ch; facing = BT_PCFACING(h, cmb) & 3;
  } else {
    // The pose tables are the combatant's own, laid at the staging (C1/4283-42C9: $96DB/$A214, $966E, $A2C8, the pointer
    // pair $A1FE,Y); nothing here reads the alive list $AF02 or the staged list $AF0D. So the tables are named by the id
    // the staging wrote into the slot's stat block (block+0, FD/B438), and only a slot no enemy was staged into stops
    // (its record `$29BF + 12k` +6, the renderer's own test). battle_enemy_anim_script.md.
    if (s[0x29BF + (cmb - 3) * 12 + 6] != 0) { h->ascPmMode[cmb] = 0; return; }   // no enemy staged in the slot
    id = s[0x5FAD + (cmb - 3) * 0x80];
    facing = BT_ENFACING(h, cmb - 3) & 3;
  }
  h->ascPmCur[cmb] = (h->ascPmCur[cmb] + 1) & 0xFF;                             // C1/42B0
  if (h->ascPmHold[cmb] != 0) {                                                 // C1/42B8: the hold ops
    h->ascPmCur[cmb] = (h->ascPmHold[cmb] - 1) & 0xFF;
    h->ascPmMode[cmb] = 0;
  }
  for (int guard = 0; guard < 32; guard++) {                                    // C1/42C4
    int pose = 0, dwell = 0;
    if (!battleAscAnimEntry(id, h->ascPmAnim[cmb], facing, h->ascPmCur[cmb], &pose, &dwell)) {
      h->ascPmMode[cmb] = 0; return;                                            // unreadable -> stop, no guess
    }
    if (dwell == 0) {                                                           // C1/42D4: the terminator
      if (h->ascPmMode[cmb] == 2) { h->ascPmCur[cmb] = 0; continue; }           //   loop: wrap and retry
      h->ascPmMode[cmb] = 0; return;                                            //   one-shot: done
    }
    h->ascPmDwell[cmb] = dwell;                                                 // C1/42EE
    h->ascPmPose[cmb] = pose;                                                   // C1/4304 -> $967B
    if (cmb >= 0 && cmb < 3) gPcTileHeld[cmb] = -1;                             // (its own upload: CF/E481 on `$A012`)
    // C1/4307 JSR C1/1C4A with $9679 = cmb (C1/42A8): unless the published type $967C,X is 3, C1/1C5A STZ $9922,X and
    // C1/1C66 STA $9907,X -- the one displayed byte the idle walks publish into too, for an enemy as for a PC. So the
    // last pose an action published stays on screen after its script ends, until an idle walk replaces it.
    if (cmb < 3) { BT_PCPUB(h, cmb) = pose; BT_PCDEFER(h, cmb) = 0; }                 //   the idle walk reads it back
    else if (s[0x967C + cmb] != 3) {
      if (BT_IDLEPUB(h, cmb - 3) != pose) gGatherGen[cmb]++;                     //   (C1/1C60: a new pose is gathered)
      BT_IDLEPUB(h, cmb - 3) = pose; BT_IDLEDEFER(h, cmb - 3) = 0;
    }
    h->ascPmBlock = 2;                                                          // C1/430C `LDA #02 / STA $A012`
    if (getenv("CT_BATTLE_ASCTRACE"))
      fprintf(stderr, "ascpose f%d cmb%d anim=%02X cur=%d pose=%02X dwell=%d\n",
              h->frames, cmb, h->ascPmAnim[cmb], h->ascPmCur[cmb], pose, dwell);
    return;
  }
}
// Load the dispatched script for the current action window: the C1/4541 header read + the C1/4562 MSB-first mask walk
// + the CC/F156 role/home filler.
// CC/F186-F1C9, the victims' roles from the dispatch's two masks: $A017 = the index of $AE95's first set bit, then
// every set bit of $AE99 at $A018,Y (the list the track-4 ops walk), each FF-closed; $AC5C/$AC5D.. the same.
// battle_guardian_revive.md sec. 2.
void battleRoleVictims(uint8_t* s) {
  int w = s[0xAE95] | (s[0xAE96] << 8), x = 0;
  if (w) while (!(w & 0x8000)) { w = (w << 1) & 0xFFFF; x++; }      // CF18A-CF196
  s[0xA017] = s[0xAC5C] = (uint8_t)x; s[0xA018] = s[0xAC5D] = 0xFF;  // CF198-CF1A7
  int m = s[0xAE99] | (s[0xAE9A] << 8), y = 0;                       // CF1AD-CF1C7
  if (m) for (x = 0; x < 0x0B; x++, m = (m << 1) & 0xFFFF)
    if (m & 0x8000) { s[0xA018 + y] = s[0xAC5D + y] = (uint8_t)x; s[0xA019 + y] = s[0xAC5E + y] = 0xFF; y++; }
}
static void battleAscArm(CtBattleHost* h, int sel, int isTech, int isPcSide) {
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  h->ascOn = 0; h->ascSel = sel; h->ascStall = 0; h->ascGateSaid = 0;
  memset(h->ascLive, 0, sizeof h->ascLive);
  memset(h->mem + 0x5D80, 0, 0x40);                      // the $5D80 file: zeroed at the arm as the host copy was
                                                          //   (CC/F06B's open wipe, CtBattlePcLadderWipe, already did)
  for (int t = 0; t < 16; t++) {
    h->ascRole[t] = -1; h->ascIp[t] = 0; h->ascRet[t] = 0; h->ascPause[t] = 0;
    h->ascSpeed[t] = 1; h->ascMvN[t] = 0; h->ascStepX[t] = 0; h->ascStepY[t] = 0;
    h->ascRate[t] = 1; h->ascDiv[t] = 1;             // no speed op yet -> CC/F5BC's neutral divider
    h->ascAccX[t] = 0x80; h->ascAccY[t] = 0x80; h->ascScrX[t] = 0; h->ascScrY[t] = 0; h->ascHead[t] = 0;
    h->ascFwdN[t] = 0; h->ascFwdAcc[t] = 0; h->ascFwdDone[t] = 0; h->ascFwdOp[t] = 0; h->ascFwdX[t] = 0; h->ascFwdY[t] = 0;
    h->ascHopOn[t] = 0; h->ascMv90[t] = -1; h->ascWalkOn[t] = 0; h->ascMvOn[t] = 0; h->ascParkLen[t] = 0;
    g_ascMvFree[t] = 0;
    h->ascMvDone[t] = 0; h->ascMvTicked[t] = 0; h->ascFwdOn[t] = 0;
  }
  for (int k = 0; k < 3; k++) { h->ascHomeX[k] = 0; h->ascHomeY[k] = 0; }
  for (int c = 0; c < 11; c++) h->ascFootWas[c] = -1;
  for (int c = 0; c < 11; c++) {                                    // the pose engine starts idle; -1 pose
    h->ascPmMode[c] = 0; h->ascPmDwell[c] = 0; h->ascPmCur[c] = 0xFF;
    h->ascPmHold[c] = 0; h->ascPmLatch[c] = 0; h->ascPmAnim[c] = 0; h->ascPmPose[c] = -1;
  }
  h->ascPmRR = 0; h->ascPmBlock = 0;
  if (!rom || !h->mvInited) return;
  // `kind` on the PC side: 0 = physical (CD/5EC6), 1 = tech (CD/5EF0), 2 = item (CD/63F0). All three
  // resolve into bank CE and are loaded by the same three instructions (C1/442C / C1/4617 / C1/47C6,
  // each followed by `LDA $CE0000,X`), so the only thing that changes is the table base.
  long pte = (isPcSide ? (isTech == 2 ? ROM_PC_ITM_ANIM_TBL
                        : isTech == 1 ? ROM_PC_TEC_ANIM_TBL : ROM_PC_ATK_ANIM_TBL)
                       : (isTech ? ROM_TEC_ANIM_TBL    : ROM_ATK_ANIM_TBL)) + (long)(sel & 0xFF) * 2;
  if (pte + 1 >= romLen) return;
  long hdr = (isPcSide ? ROM_PC_ANIM_BANK : 0x0D0000L) | (long)(CtRomByte(rom, 0x400000L, (long)(pte)) | (CtRomByte(rom, 0x400000L, (long)(pte + 1)) << 8));
  if (hdr + 4 >= romLen) return;
  int m1 = (CtRomByte(rom, 0x400000L, (long)(hdr)) << 8) | CtRomByte(rom, 0x400000L, (long)(hdr + 1));                          // word 1 = the $A0B3==0 dispatch mask
  int m2 = (CtRomByte(rom, 0x400000L, (long)(hdr + 2)) << 8) | CtRomByte(rom, 0x400000L, (long)(hdr + 3));
  int a0b3 = h->mem[0xA0B3];
  int useMask = (a0b3 == 0) ? m1 : m2;
  int pc1 = 0; for (int b = 0; b < 16; b++) if (m1 & (1 << b)) pc1++;
  long tp = hdr + 4 + ((a0b3 == 0) ? 0 : (long)pc1 * 2);            // word-2's pointers follow word-1's
  // Roles ($A014, CC/F156): 0 = the actor, 3 = the primary victim, 4.. = the rest of the target list, 1/2 = the
  // co-actors $AE97/$AE98. A negative one on a party actor becomes the other two seats (CC/F16C, CC:FBC8 = 01 02 |
  // 02 00 | 00 01); on an enemy it stays FF = unbound. battle_ai_interp.md.
  h->ascRole[0] = h->actAttacker;
  for (int k = 1; k <= 2; k++) {
    int v = h->mem[0xAE96 + k];                                     // $AE97 / $AE98
    if ((v & 0x80) && h->actAttacker >= 0 && h->actAttacker < 3)
      v = CtRomByte(rom, 0x400000L, (long)(ROM_ROLE_COACTOR_TBL + h->actAttacker * 2 + (k - 1))); // CF173 / CF17F
    h->ascRole[k] = (v & 0x80 || v >= 11) ? -1 : v;
  }
  // Role 3 is $A017 = the top bit of $AE95 (CF/F18A-F198), which C1/AD09 made from $AECC[0] -- the first of the
  // dispatch's victim list, not the cursor's target (battle_target_select_pc_side.md sec. 5.7). The rest is the ROM's
  // own table (CC/F156-F1C9): $A018.. the other targets, FF-closed (the track-4 ops' list), and $AC5C for the close.
  { uint8_t* s = h->mem;
    for (int i = 0; i < 11; i++) s[0xA014 + i] = 0xFF;
    s[0xA014] = (uint8_t)(h->actAttacker & 0xFF);
    for (int j = 1; j <= 2; j++) { int v = s[0xAE96 + j];
      if ((v & 0x80) && h->actAttacker >= 0 && h->actAttacker < 3) v = CtRomByte(rom, 0x400000L, (long)(ROM_ROLE_COACTOR_TBL + h->actAttacker * 2 + (j - 1)));
      s[0xA014 + j] = (uint8_t)v; }
    // $A017 and $A018.. from the dispatch's masks $AE95 / $AE99 (CC/F186-F1C9), not from the port's target list.
    battleRoleVictims(s);
    h->ascRole[3] = (s[0xA017] < 11) ? s[0xA017] : -1;
    for (int i = 0; i < 4; i++) h->ascRole[4 + i] = (s[0xA018 + i] < 11) ? s[0xA018 + i] : -1; }
  for (int k = 0; k < 3; k++) {                                     // $99AF/$99B2 = role k's dispatch pos
    int c = h->ascRole[k];
    if (c >= 0 && c < 11) { h->ascHomeX[k] = BT_LIVEX(h, c); h->ascHomeY[k] = BT_LIVEY(h, c); }
  }
  int loaded = 0;
  for (int b = 15; b >= 0; b--) {                                   // MSB-first: bit 15 -> track 0
    if (!(useMask & (1 << b))) continue;
    int t = 15 - b;
    if (tp + 1 >= romLen) break;
    h->ascIp[t] = (uint32_t)(isPcSide ? ROM_PC_ANIM_BANK : 0x0D0000L) | (uint32_t)(CtRomByte(rom, 0x400000L, (long)(tp)) | (CtRomByte(rom, 0x400000L, (long)(tp + 1)) << 8));
    tp += 2;
    h->ascLive[t] = 1; loaded++;
  }
  if (a0b3) h->mem[0xA0B3] = 0;                                    // C1/4749-474E `LDA $A0B3 / BEQ / STZ $A0B3`, word 2 loaded
  h->ascOn = (loaded > 0);
  h->ascLoaded = h->ascOn;                                          // sticky for the action: its script owns op 0x50
  if (h->ascOn && getenv("CT_BATTLE_ASCTRACE"))
    fprintf(stderr, "asc arm f%d sel=%02X mask=%04X tracks=%d actor=%d victim=%d home=(%d,%d) roles=%d,%d,%d,%d,%d AE91=%02X %02X %02X %02X %02X %02X %02X %02X\n",
            h->frames, sel, useMask, loaded, h->actAttacker, h->actTarget, h->ascHomeX[0], h->ascHomeY[0],
            h->ascRole[0], h->ascRole[1], h->ascRole[2], h->ascRole[3], h->ascRole[4],
            h->mem[0xAE91], h->mem[0xAE92], h->mem[0xAE93], h->mem[0xAE94], h->mem[0xAE95], h->mem[0xAE96], h->mem[0xAE97], h->mem[0xAE98]);
}
// One interpreter frame: every live track, in track order, runs opcodes until one costs the frame.
static unsigned rd16(const uint8_t* s, int a);
static void wr16(uint8_t* s, int a, unsigned v);

// The combatants an op on track t acts on. Every combatant-side handler opens with the same split (C1/5806, C1/6D14,
// C1/74B4 ...): `LDA $A010 / CMP #08 / BCS` (an effect object: not a combatant), `CMP #04 / BEQ` (every entry of the
// $A018 list up to a byte with bit 7), else `TAX / LDA $A014,X` -- the one combatant of that role.
static int battleAscCmbs(const CtBattleHost* h, int t, int* out);
// C1/561F with the track 4 (`CMP #04 / BEQ` -> C1/563B-564E): every combatant of the $A018 list, up to a byte with
// bit 7, takes the point (`STA $1D0C,X / STA $1D23,X`). Ops 19 / 1A / 1B all end there. The writes are the main
// loop's, so the compose's copy keeps each foot as it found it (gOamPosScript). playthrough_leg_ledger.md, leg 114.
static void battleAscTeleportList(CtBattleHost* h, int x, int y) {
  int cs[11], nc = battleAscCmbs(h, 4, cs);
  for (int i = 0; i < nc; i++) {
    battleAscFootMark(h, cs[i]);
    BT_LIVEX(h, cs[i]) = (uint8_t)x; BT_LIVEY(h, cs[i]) = (uint8_t)y;
    h->mem[0x1D0C + cs[i]] = (uint8_t)x; h->mem[0x1D23 + cs[i]] = (uint8_t)y;
  }
}
static int battleAscCmbs(const CtBattleHost* h, int t, int* out) {
  int n = 0;
  if (t < 4 && t != 4) { int c = h->ascRole[t]; if (c >= 0 && c < 11) out[n++] = c; }
  if (t == 4) for (int i = 0; i < 11; i++) { int c = h->mem[0xA018 + i]; if (c & 0x80) break; if (c < 11) out[n++] = c; }
  return n;
}
// $A4A4 / $A4AF, the combatant's draw offsets (signed): CF/EAE3 and CF/EAF8 add them to the cells' $1D0C / $1D23 -- the
// cells only, never the ground shadow (CF/EA8A reads the bare foot). The renderer reads the X one from WRAM and the Y one
// through ascHopY, which every writer here keeps equal to the byte.
static void battleAscOffsetMirror(CtBattleHost* h, int c) { h->ascHopY[c] = (int)(int8_t)h->mem[0xA4AF + c]; }
// The orbit arm on a combatant (C1/6D25-6DB3, ops C0-C3 on tracks 0-4): the foot jumps to the centre ($1D0C/$1D23 := $A2B0 /
// $A2B2, kept as $AA74/$AA87), the angle starts at b -/+ the combatant's own speed $A324 (a bit 7 picks the sense), the
// radius is a & 7F, the count ($40 * c) / speed (C1/0089, C1/00D7: x/0 = FFFF), and the mover takes it in `mode` (3 = the
// orbit, 5 = the ellipse) -- the whole motion then lives in the draw offsets, the foot stays on the centre.
static void battleAscOrbitCmbArm(CtBattleHost* h, int c, int A, int* B, int C, int mode) {
  uint8_t* s = h->mem;
  if (*B == 0xFF) *B = s[0xA5AA + c];                                       // C1/6D34-6D3D
  battleAscFootMark(h, c);                                                  // (THE ORBIT ARM'S FOOT: the main loop's store)
  s[0xAA74 + c] = s[0x1D0C + c] = s[0xA2B0]; s[0xAA87 + c] = s[0x1D23 + c] = s[0xA2B2];   // C1/6D40-6D55
  BT_LIVEX(h, c) = s[0xA2B0]; BT_LIVEY(h, c) = s[0xA2B2];
  int sp = s[0xA324 + c];
  if (!(A & 0x80)) { s[0xAA9A + c] = (uint8_t)(*B - sp); s[0xAAD3 + c] = (uint8_t)sp; }      // C1/6D5C-6D6B
  else             { s[0xAA9A + c] = (uint8_t)(*B + sp); s[0xAAD3 + c] = (uint8_t)(-sp); }   // C1/6D6E-6D7F
  s[0xAAE6 + c] = (uint8_t)(A & 0x7F); s[0xA2EB + c] = 1; s[0xA86D + c] = (uint8_t)mode; s[0xA19D + c] = 0;   // C1/6D82-6D92
  unsigned q = sp ? (((unsigned)(0x40 * C)) & 0xFFFF) / (unsigned)sp : 0xFFFF;               // C1/6D95-6DAA
  wr16(s, 0xAAAD + 2 * c, q);
  s[0xA337 + c] = 1;                                                         // C1/6DAD-6DAF
}
// ---- CF/F9FB: r * sin(a), the $C0:F900 table ----
// The table is read every 4th byte (256 entries, the magnitude 0..255 with 255 at a = $40), negated for a >= $80; the
// answer is the high byte of the hardware product, (r * v) >> 8 in 8-bit two's complement (r = 12 gives +11 at
// a = $40, -12 at a = $C0). battle_effect_orbit.md sec. 3.
static int battleFxSinScaled(const uint8_t* rom, long romLen, int ang, int r) {
  int idx = (ang * 4) & 0x3FF;
  int v = (0xF900 + idx < romLen) ? CtRomByte(rom, 0x400000L, (long)(0xF900 + idx)) : 0;
  if (idx >= 0x200) v = -v;
  return (int)(((uint32_t)((r & 0xFF) * (v & 0xFFFF)) & 0xFFFF) >> 8);
}
// ---- CF/EFED-F01B: the effect-object mover, once a frame over the eight scratch objects ----
// Per moving object ($A342,X) on its rate countdown ($A2F6,X, reload $A309,X): `JSR ($F02E,X)` by the mode $A878,X.
// Mode 3 (CF/F68D) is the orbit: the angle $AAA5,Y += $AADE,Y, the point $A240,X / $A250,X = the centre $AA7F,Y /
// $AA92,Y + r * cos / sin (r = $AAF1,Y, CF/F9FB), the count $AAC3,X down to the done flag $A1E0,Y. A slot in a mode
// the port does not drive from this table is named. The port mirrors the object's position into the track that owns
// it (slot Y = track - 8, C1/4C0F-4C92). battle_effect_orbit.md sec. 3.
// CF/F957, the movers' arrival test: |$CC - $CE| < $D1 and |$CD - $CF| < $D1, 8-bit differences made absolute (a
// difference of exactly 0x80 stays 0x80 and never counts as near); $D0 = 1 when both hold.
static int battleFxNear(int cx, int cy, int tx, int ty, int thr) {
  int dx = (cx - tx) & 0xFF; if (dx & 0x80) dx = (-dx) & 0xFF;               // CF/F959-F962
  int dy = (cy - ty) & 0xFF; if (dy & 0x80) dy = (-dy) & 0xFF;               // CF/F967-F970
  return dx < thr && dy < thr;                                              // CF/F963 / F971 `CMP $D1 / BCS`
}
static unsigned rd16(const uint8_t* s, int a) { return (unsigned)(s[a] | (s[a + 1] << 8)); }
static void wr16(uint8_t* s, int a, unsigned v) { s[a] = (uint8_t)v; s[a + 1] = (uint8_t)(v >> 8); }
// C1/6671 -- op D2's deltas: $82/$83 = the signs (goal < position), $DE/$E0 = |dx|/|dy| (8-bit), $A880/$A882 = 4 * the
// signed deltas (16-bit), $AAF9 = position.x -/+ |dx|/2, $AAFA = position.y -/+ |dy|/2 then minus 0x40 floored at 0 (the
// hop's midpoint), $AAFC = 0x24 (16-bit).
static void battleLaw6671(uint8_t* s, int lx, int ly, int gx, int gy, unsigned* sx, unsigned* sy) {
  int dx = (gx - lx) & 0xFF, negx = gx < lx, dy = (gy - ly) & 0xFF, negy = gy < ly;   // C1/6677-6697
  int ax = negx ? (-dx) & 0xFF : dx, ay = negy ? (-dy) & 0xFF : dy;            // C1/6699-66AD (`EOR $D8 / SEC / SBC $D8`)
  unsigned ux = (unsigned)(ax << 2) & 0xFFFF, uy = (unsigned)(ay << 2) & 0xFFFF;   // C1/66B1-66BC
  if (negx) ux = (0u - ux) & 0xFFFF;                                          // C1/66C8-66CF
  if (negy) uy = (0u - uy) & 0xFFFF;                                          // C1/66F3-66FA
  s[0xAAF9] = (uint8_t)(negx ? lx - (ax >> 1) : lx + (ax >> 1));               // C1/66D5-66DF / 66E4-66EA
  int my = negy ? ly - (ay >> 1) : ly + (ay >> 1);                            // C1/6700-670A / 670F-6715
  my &= 0xFF; my = (my >= 0x40) ? my - 0x40 : 0;                              // C1/6718-6722
  s[0xAAFA] = (uint8_t)my;
  s[0xAAFC] = 0x24; s[0xAAFD] = 0;                                            // C1/6725-672A
  wr16(s, 0xA880, ux); wr16(s, 0xA882, uy); *sx = ux; *sy = uy;
}
// C1/65BA -- the linear law's unit steps: the dominant axis 0x100 per step, the other (minor << 8) / dominant (C1/010D,
// C1/00D7: x/0 = FFFF), signed; $AAFE = the dominant distance (8-bit); returns it.
static int battleLaw65BA(uint8_t* s, int lx, int ly, int gx, int gy, unsigned* ux, unsigned* uy) {
  int dx = (gx - lx) & 0xFF, negx = gx < lx, dy = (gy - ly) & 0xFF, negy = gy < ly;
  int ax = negx ? (-dx) & 0xFF : dx, ay = negy ? (-dy) & 0xFF : dy;            // C1/65E4-65F8
  unsigned x, y; int dom;
  if (ax >= ay) { dom = ax; x = 0x100; y = ax ? ((unsigned)(ay << 8) / (unsigned)ax) & 0xFFFF : 0xFFFF; }   // C1/65FA-6622
  else          { dom = ay; y = 0x100; x = ((unsigned)(ax << 8) / (unsigned)ay) & 0xFFFF; }                // C1/6624-6647
  s[0xAAFE] = (uint8_t)dom;                                                   // C1/6602 / C1/662A `STA $AAFE`
  if (negx) x = (0u - x) & 0xFFFF;                                            // C1/664A-665A
  if (negy) y = (0u - y) & 0xFFFF;                                            // C1/665D-666D
  wr16(s, 0xA880, x); wr16(s, 0xA882, y); *ux = x; *uy = y;
  return dom;
}
// C1/7313 -- the D3 timers: $AAFE = $AAFE / speed (C1/00D7, x/0 = FFFF), then the two 16-bit timers are balanced: $AAFC >=
// $AAFE -> $AAFE = $AAFC - $AAFE and $AAFC = 0; else $AAFC = $AAFE - $AAFC and $AAFE = 0.
static void battleLaw7313(uint8_t* s, int speed) {
  unsigned fe = speed ? (unsigned)s[0xAAFE] / (unsigned)(speed & 0xFF) : 0xFFFF;   // C1/7313-7321 (`LDA $AAFE / STZ $B2`)
  unsigned fc = rd16(s, 0xAAFC);
  if (fc >= fe) { wr16(s, 0xAAFE, fc - fe); wr16(s, 0xAAFC, 0); }               // C1/7326-732D / 733F-7345
  else          { wr16(s, 0xAAFC, fe - fc); wr16(s, 0xAAFE, 0); }               // C1/732F-733D
}
// Mode 0 (CF/F4B2): the straight slide of op D3 (and the 11/12 family for scratch objects): the 8.8 accumulators
// $A8EA/$A910 (Y = slot*2) take the steps $A89E/$A8C4, the position is base $A368/$A37B + the high bytes, $ABF6 counts
// the steps down and its zero sets $A1E0.
static void battleFxMode0(uint8_t* s, int y) {
  int x2 = y * 2;
  if (s[0xA1E0 + y]) return;                                                 // CF/F4B4-F4B7
  if (s[0xABF6 + y]) {                                                       // CF/F4B9-F4BC
    wr16(s, 0xA8EA + x2, (rd16(s, 0xA89E + x2) + rd16(s, 0xA8EA + x2)) & 0xFFFF);   // CF/F4C2-F4C8
    wr16(s, 0xA910 + x2, (rd16(s, 0xA8C4 + x2) + rd16(s, 0xA910 + x2)) & 0xFFFF);   // CF/F4CC-F4D2
    s[0xA240 + x2] = (uint8_t)(s[0xA8EB + x2] + s[0xA368 + y]); s[0xA241 + x2] = 0;   // CF/F4DC-F4E7
    s[0xA250 + x2] = (uint8_t)(s[0xA911 + x2] + s[0xA37B + y]); s[0xA251 + x2] = 0;   // CF/F4EA-F4F5
    if (--s[0xABF6 + y] != 0) return;                                        // CF/F4F8-F4FB
  }
  s[0xA1E0 + y] = 1;                                                         // CF/F4FD-F4FF
}
// Mode 4 (CF/F6E2): op D2's hop-slide. Falling ($A9F4), the object is tested against its goal $A38E/$A3A1 (0x18 px,
// then 1 px once $AB0B is raised) -> done $A1E0; else the slide accumulators step and four sub-steps of the hop run
// (velocity $A94C, decrement $A9CE, reset $AA53, height $A998). battle_effect_orbit.md sec. 6.2.
static void battleFxMode4(uint8_t* s, int y) {
  int x2 = y * 2, x4 = y * 4;
  if (s[0xA9F4 + x2]) {                                                      // CF/F6E4-F6E7
    int thr = s[0xAB0B + y] ? 1 : 0x18;                                      // CF/F6FF-F706 / F716-F718
    if (battleFxNear(s[0xA240 + x2], s[0xA250 + x2], s[0xA38E + y], s[0xA3A1 + y], thr)) {   // CF/F708 / F71A
      s[0xA1E0 + y]++;                                                       // CF/F70F / F721
      if (thr == 0x18) s[0xAB0B + y]++;                                      // CF/F712
      return;
    }
  }
  wr16(s, 0xA8EA + x2, (rd16(s, 0xA89E + x2) + rd16(s, 0xA8EA + x2)) & 0xFFFF);   // CF/F729-F72F
  wr16(s, 0xA910 + x2, (rd16(s, 0xA8C4 + x2) + rd16(s, 0xA910 + x2)) & 0xFFFF);   // CF/F733-F739
  for (int k = 0; k < 4; k++) {                                              // CF/F73F `LDX #0004 / STX $CC`
    unsigned vel = rd16(s, 0xA94C + x4), dec = rd16(s, 0xA9CE + x2);
    if (!s[0xA9F4 + x2]) {                                                   // CF/F74A-F74D
      if (vel >= dec) wr16(s, 0xA94C + x4, vel - dec);                       // CF/F74F-F759
      else { wr16(s, 0xA94C + x4, 0); wr16(s, 0xA94E + x4, 0); wr16(s, 0xA9F4 + x2, 1); s[0xA1E0 + y]++; }   // CF/F75B-F76C
    } else {
      if (vel + dec <= 0xFFFF) wr16(s, 0xA94C + x4, vel + dec);              // CF/F76F-F779
      else { wr16(s, 0xA94C + x4, rd16(s, 0xAA53 + x2)); wr16(s, 0xA94E + x4, 0); wr16(s, 0xA9F4 + x2, 0); }   // CF/F77B-F785
    }
    uint32_t v = rd16(s, 0xA94C + x4) | (rd16(s, 0xA94E + x4) << 16);
    uint32_t hgt = rd16(s, 0xA998 + x4) | (rd16(s, 0xA99A + x4) << 16);
    hgt = s[0xA9F4 + x2] ? (hgt - v) : (hgt + v);                            // CF/F788-F7B2
    wr16(s, 0xA998 + x4, hgt & 0xFFFF); wr16(s, 0xA99A + x4, (hgt >> 16) & 0xFFFF);
  }
  int h04 = s[0xA99A + x4];                                                  // CF/F7B9 `LDA $A99A,Y / STA $04` (the low byte is read back)
  s[0xA240 + x2] = (uint8_t)(s[0xA8EB + x2] + s[0xA368 + y]); s[0xA241 + x2] = 0;   // CF/F7C5-F7D0
  int yy = s[0xA911 + x2] + s[0xA37B + y] - h04;                             // CF/F7D9-F7E0 / F7E8-F7EF
  if (!s[0xAA1A + x2]) yy -= h04;                                            // CF/F7D3-F7D6: cleared -> twice
  s[0xA250 + x2] = (uint8_t)yy; s[0xA251 + x2] = 0;                          // CF/F7E2 / F7F4-F7F8
}
// ---- Mover mode 7: op 15's homing turn (combatant CF/F405, effect object CF/F884) ----
// Each tick: the arrival test CF/F957 ($D1 = 0x10) raises the done flag ($A19D | $A1E0); else CF/FA43 takes the
// bearing $AC52 and the heading ($AC11 | $AC1C) turns toward it up to `speed` units, by the direction byte ($AC37 |
// $AC42), to the lock ($AC24 | $AC2F); the facing follows (C0/F700) and the object steps `speed` px (CF/F9FB).
// battle_asc_ops_orbit_shake_offsets.md.
static int battleMode7Turn(uint8_t* s, int headAt, int lockAt, int dirAt, int speed, int bearing) {
  int a = s[headAt];
  if (s[lockAt]) a = bearing;                                                 // CF/F441-F449 / CF/F8D2-F8DA
  else if (a != bearing) {                                                    // CF/F44B-F451
    int d = s[dirAt] ? -1 : 1;
    for (int y = speed & 0xFF, first = 1; first || y; first = 0) {            // `DEY / BNE` (speed 0 runs 256)
      a = (a + d) & 0xFF;
      if (a == bearing) { s[lockAt]++; break; }                               // CF/F478 / CF/F909 INC the lock
      y = (y - 1) & 0xFF; if (!y) break;
    }
  }
  s[headAt] = (uint8_t)a;                                                     // CF/F47B / CF/F90C
  return a;
}
static void battleCmbMode7(CtBattleHost* h, int c) {
  uint8_t* s = h->mem;
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  int x = BT_LIVEX(h, c) & 0xFF, y = BT_LIVEY(h, c) & 0xFF;                    // $1D0C/$1D23 (the port's live foot)
  if (battleFxNear(x, y, s[0xA383 + c], s[0xA396 + c], 0x10)) { s[0xA19D + c]++; return; }   // CF/F407-F435
  int b = battleAtan2(x, y, s[0xA383 + c], s[0xA396 + c]);                   // CF/F436 JSR CF/FA43
  int sp = s[0xA324 + c];
  int a = battleMode7Turn(s, 0xAC11 + c, 0xAC24 + c, 0xAC37 + c, sp, b);     // CF/F439-F47B
  battleAscSetFacing(h, c, ctBattleFaceTab[a]);                               // CF/F47E-F485 `STA $96DB,X`
  if (!rom) return;
  int dy = battleFxSinScaled(rom, rl, a, sp), dx = battleFxSinScaled(rom, rl, (a + 0x40) & 0xFF, sp);   // CF/F488-F49B
  y = (y + dy) & 0xFF; x = (x + dx) & 0xFF;                                   // CF/F49D-F4AE (8-bit adds)
  s[0x1D23 + c] = (uint8_t)y; s[0x1D0C + c] = (uint8_t)x;
  BT_LIVEX(h, c) = x; BT_LIVEY(h, c) = y;
}
static void battleFxMode7(CtBattleHost* h, int o) {
  uint8_t* s = h->mem; int x2 = o * 2;
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  int x = (s[0xA241 + x2] & 0x80) ? 0 : s[0xA240 + x2];                      // CF/F888-F893
  int y = (s[0xA251 + x2] & 0x80) ? 0 : s[0xA250 + x2];                      // CF/F898-F8A3
  if (battleFxNear(x, y, s[0xA38E + o], s[0xA3A1 + o], 0x10)) { s[0xA1E0 + o]++; return; }   // CF/F8A8-F8C6
  int b = battleAtan2(x, y, s[0xA38E + o], s[0xA3A1 + o]);                   // CF/F8C7 JSR CF/FA43
  int sp = s[0xA32F + o];
  int a = battleMode7Turn(s, 0xAC1C + o, 0xAC2F + o, 0xAC42 + o, sp, b);     // CF/F8CA-F90C
  s[0xA230 + o] = ctBattleFaceTab[a];                                         // CF/F90F-F916
  if (!rom) return;
  int dy = (int8_t)(uint8_t)battleFxSinScaled(rom, rl, a, sp);               // CF/F919-F929 ($CA/$CB sign-extended)
  int dx = (int8_t)(uint8_t)battleFxSinScaled(rom, rl, (a + 0x40) & 0xFF, sp);   // CF/F92B-F93C ($CC/$CD)
  unsigned ny = (rd16(s, 0xA250 + x2) + (unsigned)dy) & 0xFFFF;              // CF/F940-F950 (16-bit)
  unsigned nx = (rd16(s, 0xA240 + x2) + (unsigned)dx) & 0xFFFF;
  wr16(s, 0xA250 + x2, ny); wr16(s, 0xA240 + x2, nx);
}
// C1/53B0: op 15's turn direction ($AC37 / $AC42): 0 turns the heading +1 per unit, 1 turns it -1. $86 = the bearing's
// quadrant ($DB >> 6, C1/0118), $87 = the start heading's ($82 >> 6); the same quadrant -> 1 when heading >= bearing; the
// opposite quadrant -> C1/53FA `(heading + 80) & FF < bearing` gives 1; an adjacent one decides by the pair, as read.
static int battleOp15TurnDir(int head, int bear) {
  int qb = (bear >> 6) & 3, qh = (head >> 6) & 3;
  if (qh == qb) return (head >= bear) ? 1 : 0;                                // C1/53BE-53C8
  int opp = (((head + 0x80) & 0xFF) < bear) ? 1 : 0;                          // C1/53FA-5401
  static const int t[4][4] = {                                                // [qh][qb]: 0 / 1 / 2 = the C1/53FA test
    { -1, 0, 2, 1 },                                                          // C1/53CA-53D6
    {  1, -1, 0, 2 },                                                         // C1/53D8-53E3
    {  2, 1, -1, 0 },                                                         // C1/53E5-53EF
    {  0, 2, 1, -1 } };                                                       // C1/53F1-53F8
  int r = t[qh][qb];
  return (r == 2) ? opp : r;
}
// The combatant mover's mode 4 (CF/F23D, from CF/EFAF's loop over the $A337-live combatants, rate $A2EB / $A2FE): the
// object's machine on the combatant arrays (phase $A9DE, goal $A383/$A396, done $A19D, draw offset $A4AF). Only a
// mode-4 arm goes through here, not the port's own movers of ops 11/12/98... battle_effect_orbit.md sec. 6.2.
static void battleCmbMode4Frame(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int c = 10; c >= 0; c--) {                                            // CF/EFBD `LDX #000A` down to 0
    if (!s[0xA337 + c]) continue;                                            // CF/EFC4-EFC7
    if (--s[0xA2EB + c] != 0) continue;                                      // CF/EFC9-EFCC
    s[0xA2EB + c] = s[0xA2FE + c];                                           // CF/EFCE-EFD1
    { long rl = 0; const uint8_t* rom = CtBattleRom(&rl); int mode = s[0xA86D + c];
      if ((mode == 3 || mode == 5) && rom) {                                 // CF/F1F8 / CF/F354: the orbit / ellipse
        if (s[0xA19D + c]) continue;                                         //   done -> RTS
        int r = s[0xAAE6 + c];
        s[0xAA9A + c] = (uint8_t)(s[0xAA9A + c] + s[0xAAD3 + c]);           //   the angle steps
        s[0xA4AF + c] = (uint8_t)battleFxSinScaled(rom, rl, s[0xAA9A + c], mode == 5 ? (r >> 1) : r);   // r*sin -> Y
        s[0xA4A4 + c] = (uint8_t)battleFxSinScaled(rom, rl, (s[0xAA9A + c] + 0x40) & 0xFF, r);          // r*cos -> X
        unsigned cnt = (rd16(s, 0xAAAD + 2 * c) - 1) & 0xFFFF; wr16(s, 0xAAAD + 2 * c, cnt);
        if (!cnt) s[0xA19D + c]++;
        battleAscOffsetMirror(h, c);
        continue;
      }
      if (mode == 6 && rom) {                                                // CF/F39F -> CF/F3BA: the shake
        if (--s[0xAB13 + c] == 0) { s[0xA4A4 + c] = s[0xA4AF + c] = 0; s[0xA337 + c] = 0; }
        else if (--s[0xAB29 + c] == 0) {
          s[0xAB29 + c] = s[0xAB34 + c];
          s[0xAB3F + c] ^= 1;
          if (s[0xAB3F + c]) { s[0xA4A4 + c] = s[0xA4AF + c] = 0; }          //   at rest
          else { int r = s[0xAB1E + c];                                      //   displaced along its heading
                 s[0xA4AF + c] = (uint8_t)battleFxSinScaled(rom, rl, s[0xA5AA + c], r);
                 s[0xA4A4 + c] = (uint8_t)battleFxSinScaled(rom, rl, (s[0xA5AA + c] + 0x40) & 0xFF, r); }
        }
        if (c == 3 && s[0xA113]) { s[0xA4AD] = s[0xA4A7]; s[0xA4B8] = s[0xA4B2]; battleAscOffsetMirror(h, 9); }   // CF/F3A2
        battleAscOffsetMirror(h, c);
        continue;
      }
      if (mode == 7) { battleCmbMode7(h, c); continue; }                   // CF/F405: op 15's homing turn
      if (mode != 4) continue;                                               // CF/EFE1-EFE6 (modes 0-2 live in the port's fields)
    }
    int x2 = c * 2, x4 = c * 4;
    if (s[0xA9DE + x2]) {                                                    // CF/F23D-F242
      int thr = s[0xAB00 + c] ? 1 : 0x10;                                    // CF/F25A-F261 / F278-F27A
      if (battleFxNear(s[0x1D0C + c], s[0x1D23 + c], s[0xA383 + c], s[0xA396 + c], thr)) {   // CF/F263 / F27C
        if (thr == 0x10) { if (s[0xA4AF + c] >= 0xE8) { s[0xA19D + c]++; s[0xAB00 + c]++; goto mirror; } }   // CF/F26A-F277
        else { s[0xA19D + c]++; goto mirror; }                               // CF/F283-F286
      }
    }
    wr16(s, 0xA8D4 + x2, (rd16(s, 0xA888 + x2) + rd16(s, 0xA8D4 + x2)) & 0xFFFF);   // CF/F28B-F291
    wr16(s, 0xA8FA + x2, (rd16(s, 0xA8AE + x2) + rd16(s, 0xA8FA + x2)) & 0xFFFF);   // CF/F295-F29B
    for (int k = 0; k < 4; k++) {                                            // CF/F2A1 `LDX #0004 / STX $CC`
      unsigned vel = rd16(s, 0xA920 + x4), dec = rd16(s, 0xA9B8 + x2);
      if (!s[0xA9DE + x2]) {                                                 // CF/F2AC-F2AF
        if (vel >= dec) wr16(s, 0xA920 + x4, vel - dec);                     // CF/F2B1-F2BB
        else { wr16(s, 0xA920 + x4, 0); wr16(s, 0xA922 + x4, 0); wr16(s, 0xA9DE + x2, 1); s[0xA19D + c]++; }   // CF/F2BD-F2CE
      } else {
        if (vel + dec <= 0xFFFF) wr16(s, 0xA920 + x4, vel + dec);            // CF/F2D1-F2DB
        else { wr16(s, 0xA920 + x4, rd16(s, 0xAA3D + x2)); wr16(s, 0xA922 + x4, 0); wr16(s, 0xA9DE + x2, 0); }   // CF/F2DD-F2E7
      }
      uint32_t v = rd16(s, 0xA920 + x4) | (rd16(s, 0xA922 + x4) << 16);
      uint32_t hgt = rd16(s, 0xA96C + x4) | (rd16(s, 0xA96E + x4) << 16);
      hgt = s[0xA9DE + x2] ? (hgt - v) : (hgt + v);                          // CF/F2EA-F314
      wr16(s, 0xA96C + x4, hgt & 0xFFFF); wr16(s, 0xA96E + x4, (hgt >> 16) & 0xFFFF);
    }
    { int h04 = s[0xA96E + x4];                                              // CF/F31B `LDA $A96E,Y / STA $04`
      s[0x1D0C + c] = (uint8_t)(s[0xA8D5 + x2] + s[0xA35D + c]);             // CF/F327-F32E
      s[0x1D23 + c] = (uint8_t)(s[0xA8FB + x2] + s[0xA370 + c]);             // CF/F331-F338
      s[0xA4AF + c] = (uint8_t)(s[0xAA04 + x2] ? (0 - h04) : (0 - h04 - h04)); }   // CF/F33B-F350
  mirror:
    BT_LIVEX(h, c) = s[0x1D0C + c]; BT_LIVEY(h, c) = s[0x1D23 + c];            // the port's live foot
    h->ascHopY[c] = (int)(int8_t)s[0xA4AF + c];                              // the draw offset (CF/EAF8 adds it to $1D23)
  }
}
static void battleEffectMoverFrame(CtBattleHost* h) {
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  uint8_t* s = h->mem;
  if (!rom) return;
  static int tr = -1; if (tr < 0) { const char* e = getenv("CT_BATTLE_ORBTRACE"); tr = (e && *e) ? 1 : 0; }
  int any = 0;
  battleCmbMode4Frame(h);                                                    // CF/EFAF: the combatants' loop runs first and falls into CF/EFED
  for (int y = 7; y >= 0; y--) {
    if (!s[0xA342 + y]) continue;
    int mode = s[0xA878 + y];
    if (mode == 2) continue;                                                // CF/F61F: battleAscMoverFrame's (the track's fields)
    if (mode != 0 && mode != 3 && mode != 4 && mode != 5 && mode != 7) {
      static int said = 0;
      if (!said) { said = 1; fprintf(stderr, "effmover: slot %d in mode %d (CF/F02E[%d]) -- only modes 0, 3, 4, 5 and 7 are driven here\n", y, mode, mode); }
      continue;
    }
    any = 1;
    if (--s[0xA2F6 + y] != 0) continue;                                    // CF/EFF9 DEC $A2F6,X / BNE
    s[0xA2F6 + y] = s[0xA309 + y];                                          // CF/EFFE-F001 the rate reload
    if (mode == 0) { battleFxMode0(s, y); h->ascScrX[y + 8] = s[0xA240 + y * 2]; h->ascScrY[y + 8] = s[0xA250 + y * 2]; continue; }
    if (mode == 7) { battleFxMode7(h, y);                                   // CF/F884 (no done test of its own: an
                     h->ascScrX[y + 8] = s[0xA240 + y * 2]; h->ascScrY[y + 8] = s[0xA250 + y * 2]; continue; }   // arrived object re-increments $A1E0)
    if (mode == 4) { battleFxMode4(s, y); h->ascScrX[y + 8] = s[0xA240 + y * 2]; h->ascScrY[y + 8] = s[0xA250 + y * 2]; continue; }
    if (s[0xA1E0 + y]) continue;                                            // CF/F68F: done
    if (mode == 5) {                                                        // CF/F7FC: the depth against combatant $AB4F,
      int X = (y * 11 + s[0xAB4F + y]) & 0xFF;                              //   decided on the angle before this tick's step
      s[0xA3DF + X] = (uint8_t)((s[0xA3DF + X] & 0x3F) | (s[0xAAA5 + y] < 0x80 ? 0x80 : 0x40));
      // The compose that follows in the same IRQ chain reads this byte as the mover just left it, like the point it moves
      // (the tick's head latched the matrix before the movers). battle_picture_lags.md, "Source notes" (leg 150).
      if (!h->composeHeld && X < (int)sizeof h->fxObjMatCmp) h->fxObjMatCmp[X] = s[0xA3DF + X];   // (THE ORBIT'S DEPTH)
    }
    int r = s[0xAAF1 + y];                                                  // CF/F694 -> $00
    s[0xAAA5 + y] = (uint8_t)(s[0xAAA5 + y] + s[0xAADE + y]);               // CF/F699-F6A0 the angle += the step
    int cc = battleFxSinScaled(rom, romLen, s[0xAAA5 + y], mode == 5 ? (r >> 1) : r);   // CF/F6A3 -> $CC (mode 5: r/2)
    int cd = battleFxSinScaled(rom, romLen, (s[0xAAA5 + y] + 0x40) & 0xFF, r);   // CF/F6A9-F6B1 -> $CD
    int x2 = y * 2;
    s[0xA240 + x2] = (uint8_t)(s[0xAA7F + y] + cd);                         // CF/F6B6-F6BB
    s[0xA250 + x2] = (uint8_t)(s[0xAA92 + y] + cc);                         // CF/F6BF-F6C4
    int cnt = (s[0xAAC3 + x2] | (s[0xAAC4 + x2] << 8)) - 1;                 // CF/F6C7-F6D5 (16-bit, borrow through)
    s[0xAAC3 + x2] = (uint8_t)cnt; s[0xAAC4 + x2] = (uint8_t)(cnt >> 8);
    if ((cnt & 0xFFFF) == 0) s[0xA1E0 + y] = 1;                             // CF/F6D8-F6DE
    h->ascScrX[y + 8] = s[0xA240 + x2]; h->ascScrY[y + 8] = s[0xA250 + x2];
  }
  (void)any; (void)tr;
}

// CT_BATTLE_ORBTRACE=1: the effect-object mover's arrays as the frame leaves them (after the tracks' visits, which is when the
// oracle's --monitor samples them), on every frame a scratch object is orbiting.
static void battleOrbitTrace(CtBattleHost* h) {
  static int tr = -1; if (tr < 0) { const char* e = getenv("CT_BATTLE_ORBTRACE"); tr = (e && *e) ? 1 : 0; }
  if (!tr) return;
  const uint8_t* s = h->mem; int any = 0;
  for (int y = 0; y < 8; y++) if (s[0xA342 + y] && (s[0xA878 + y] == 3 || s[0xA878 + y] == 5)) any = 1;   // modes 3 and 5
  static int was = 0; if (!any && !was) return; was = any;
  if (any || was)
    fprintf(stderr, "orbit f%d A240=%02X%02X%02X%02X%02X%02X%02X%02X A250=%02X%02X%02X%02X%02X%02X%02X%02X AAA5=%02X%02X%02X%02X%02X%02X%02X%02X AAC3=%02X%02X%02X%02X%02X%02X%02X%02X A1E0=%02X%02X%02X%02X%02X%02X%02X%02X AA7F=%02X%02X%02X%02X%02X%02X%02X%02X AA92=%02X%02X%02X%02X%02X%02X%02X%02X A342=%02X%02X%02X%02X%02X%02X%02X%02X\n",
            h->frames, s[0xA240], s[0xA242], s[0xA244], s[0xA246], s[0xA248], s[0xA24A], s[0xA24C], s[0xA24E],
            s[0xA250], s[0xA252], s[0xA254], s[0xA256], s[0xA258], s[0xA25A], s[0xA25C], s[0xA25E],
            s[0xAAA5], s[0xAAA6], s[0xAAA7], s[0xAAA8], s[0xAAA9], s[0xAAAA], s[0xAAAB], s[0xAAAC],
            s[0xAAC3], s[0xAAC5], s[0xAAC7], s[0xAAC9], s[0xAACB], s[0xAACD], s[0xAACF], s[0xAAD1],
            s[0xA1E0], s[0xA1E1], s[0xA1E2], s[0xA1E3], s[0xA1E4], s[0xA1E5], s[0xA1E6], s[0xA1E7],
            s[0xAA7F], s[0xAA80], s[0xAA81], s[0xAA82], s[0xAA83], s[0xAA84], s[0xAA85], s[0xAA86],
            s[0xAA92], s[0xAA93], s[0xAA94], s[0xAA95], s[0xAA96], s[0xAA97], s[0xAA98], s[0xAA99],
            s[0xA342], s[0xA343], s[0xA344], s[0xA345], s[0xA346], s[0xA347], s[0xA348], s[0xA349]);
}

// CF/ED18, the afterimage recorder (CF/E756, in the IRQ chain while `$A013`, after CF/EC78 and CF/ECC2): combatants 10..0
// with $A192 set count $AB72 down; at zero it reloads from $AB67 and the four history slots shift back one (x $AB93 ->
// $ABA9 -> $ABBF -> $ABD5, their high bytes $AC64 -> $AC7A -> $AC90 -> $ACA6; y $AB9E.. / $AC6F..), the newest = $1D0C +
// $A4A4 and $1D23 + $A4AF (signed: the high byte is FF when the offset is negative, plus the carry).
static void battleTrailRecord(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (!s[0xA013]) return;                                          // CF/E74B LDA $A013 / BEQ
  for (int x = 10; x >= 0; x--) {                                  // CF/ED18 LDX #000A ... CF/EDAF DEX / BMI
    if (!s[0xA192 + x]) continue;
    if (--s[0xAB72 + x] != 0) continue;                            // CF/ED25 DEC $AB72,X / BEQ
    s[0xAB72 + x] = s[0xAB67 + x];                                 // CF/ED2D-ED30
    s[0xABD5 + x] = s[0xABBF + x]; s[0xABBF + x] = s[0xABA9 + x]; s[0xABA9 + x] = s[0xAB93 + x];   // CF/ED33-ED42
    s[0xACA6 + x] = s[0xAC90 + x]; s[0xAC90 + x] = s[0xAC7A + x]; s[0xAC7A + x] = s[0xAC64 + x];   // CF/ED45-ED54
    { int o = s[0xA4A4 + x], v = s[0x1D0C + x] + o;                // CF/ED57-ED6E
      s[0xAC64 + x] = (uint8_t)(((o & 0x80) ? 0xFF : 0) + (v >> 8)); s[0xAB93 + x] = (uint8_t)v; }
    s[0xABE0 + x] = s[0xABCA + x]; s[0xABCA + x] = s[0xABB4 + x]; s[0xABB4 + x] = s[0xAB9E + x];   // CF/ED71-ED80
    s[0xACB1 + x] = s[0xAC9B + x]; s[0xAC9B + x] = s[0xAC85 + x]; s[0xAC85 + x] = s[0xAC6F + x];   // CF/ED83-ED92
    { int o = s[0xA4AF + x], v = s[0x1D23 + x] + o;                // CF/ED95-EDAC
      s[0xAC6F + x] = (uint8_t)(((o & 0x80) ? 0xFF : 0) + (v >> 8)); s[0xAB9E + x] = (uint8_t)v; }
    // The draw this picture shows reads the points after this record: in the ROM the recorder (CF/E756) runs before the
    // compose (CF/E778) in the same IRQ chain. The port's compose ran at the previous tick's end and its draw was
    // published at this frame's NMI head, before this record, so the published points are read again here.
    if (h->trailShown[x]) {
      static const int lo[4][2] = { { 0xAB93, 0xAB9E }, { 0xABA9, 0xABB4 }, { 0xABBF, 0xABCA }, { 0xABD5, 0xABE0 } };
      static const int hi[4][2] = { { 0xAC64, 0xAC6F }, { 0xAC7A, 0xAC85 }, { 0xAC90, 0xAC9B }, { 0xACA6, 0xACB1 } };
      for (int k = 0; k < 4; k++) {
        h->trailXShown[x][k] = (int16_t)(s[lo[k][0] + x] | (s[hi[k][0] + x] << 8));
        h->trailYShown[x][k] = (int16_t)(s[lo[k][1] + x] | (s[hi[k][1] + x] << 8));
      }
    }
  }
}
// CF/E92C, the afterimage's draw, from the compose's combatant entry (CF/E909-E91E: `$A013` and the entry's `$A186,X`,
// X = cmb + $0C, i.e. $A192 + cmb): `DEC $AB88`, and at zero it reloads from $AB7D and puts the combatant's current cells
// down four more times (CF/E99C -> CF/EB94, OAM after the body's) at the history points, newest first.
static void battleTrailCompose(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int c = 0; c < 11; c++) {
    h->trailCmp[c] = 0;
    if (!s[0xA013] || !s[0xA192 + c]) continue;
    if (--s[0xAB88 + c] != 0) continue;                            // CF/E92E DEC $AB7C,X / BNE
    s[0xAB88 + c] = s[0xAB7D + c];                                 // CF/E933-E936
    static const int lo[4][2] = { { 0xAB93, 0xAB9E }, { 0xABA9, 0xABB4 }, { 0xABBF, 0xABCA }, { 0xABD5, 0xABE0 } };
    static const int hi[4][2] = { { 0xAC64, 0xAC6F }, { 0xAC7A, 0xAC85 }, { 0xAC90, 0xAC9B }, { 0xACA6, 0xACB1 } };
    for (int k = 0; k < 4; k++) {                                  // CF/E939-E998: $32/$33 low, $34/$35 high
      h->trailXCmp[c][k] = (int16_t)(s[lo[k][0] + c] | (s[hi[k][0] + c] << 8));
      h->trailYCmp[c][k] = (int16_t)(s[lo[k][1] + c] | (s[hi[k][1] + c] << 8));
    }
    h->trailCmp[c] = 1;
    if (getenv("CT_TRAILTRACE")) fprintf(stderr, "trail f%d cmb%d x %d %d %d %d y %d %d %d %d\n", h->frames, c, h->trailXCmp[c][0], h->trailXCmp[c][1], h->trailXCmp[c][2], h->trailXCmp[c][3], h->trailYCmp[c][0], h->trailYCmp[c][1], h->trailYCmp[c][2], h->trailYCmp[c][3]);
  }
}


// CT_BATTLE_M4TRACE=1: the hop-slide movers' arrays as the frame leaves them, on every action frame -- the port's side of the
// cartridge's --monitor over $A240/$A250/$A1E0/$A342/$A878/$A9F4/$A998/$AAFC/$1D0C/$1D23/$A4AF/$A19D/$A86D/$A9DE/$AAF9/$5D9E.
static void battleM4Trace(CtBattleHost* h) {
  static int tr = -1; if (tr < 0) { const char* e = getenv("CT_BATTLE_M4TRACE"); tr = (e && *e) ? 1 : 0; }
  if (!tr || !h->ascOn) return;
  const uint8_t* s = h->mem; char b[1024]; int n = 0;
  n += sprintf(b + n, "m4 f%d A240=", h->frames); for (int y = 0; y < 8; y++) n += sprintf(b + n, "%02X", s[0xA240 + 2 * y]);
  n += sprintf(b + n, " A250="); for (int y = 0; y < 8; y++) n += sprintf(b + n, "%02X", s[0xA250 + 2 * y]);
  n += sprintf(b + n, " A1E0="); for (int y = 0; y < 8; y++) n += sprintf(b + n, "%02X", s[0xA1E0 + y]);
  n += sprintf(b + n, " A342="); for (int y = 0; y < 8; y++) n += sprintf(b + n, "%02X", s[0xA342 + y]);
  n += sprintf(b + n, " A878="); for (int y = 0; y < 8; y++) n += sprintf(b + n, "%02X", s[0xA878 + y]);
  n += sprintf(b + n, " A9F4="); for (int y = 0; y < 8; y++) n += sprintf(b + n, "%02X", s[0xA9F4 + 2 * y]);
  n += sprintf(b + n, " A99A="); for (int y = 0; y < 8; y++) n += sprintf(b + n, "%02X%02X", s[0xA99A + 4 * y], s[0xA99B + 4 * y]);
  n += sprintf(b + n, " AAFC=%02X%02X AAFE=%02X%02X AAF9=%02X%02X 5D9E=%02X%02X", s[0xAAFC], s[0xAAFD], s[0xAAFE], s[0xAAFF], s[0xAAF9], s[0xAAFA], s[0x5D9E], s[0x5D9F]);
  n += sprintf(b + n, " LX="); for (int c = 0; c < 11; c++) n += sprintf(b + n, "%02X", BT_LIVEX(h, c) & 0xFF);
  n += sprintf(b + n, " LY="); for (int c = 0; c < 11; c++) n += sprintf(b + n, "%02X", BT_LIVEY(h, c) & 0xFF);
  n += sprintf(b + n, " A4AF="); for (int c = 0; c < 11; c++) n += sprintf(b + n, "%02X", h->ascHopY[c] & 0xFF);
  n += sprintf(b + n, " A19D="); for (int c = 0; c < 11; c++) n += sprintf(b + n, "%02X", s[0xA19D + c]);
  n += sprintf(b + n, " A86D="); for (int c = 0; c < 11; c++) n += sprintf(b + n, "%02X", s[0xA86D + c]);
  n += sprintf(b + n, " A9DE="); for (int c = 0; c < 11; c++) n += sprintf(b + n, "%02X", s[0xA9DE + 2 * c]);
  n += sprintf(b + n, " A337="); for (int c = 0; c < 11; c++) n += sprintf(b + n, "%02X", s[0xA337 + c]);
  n += sprintf(b + n, " AB0B="); for (int y = 0; y < 8; y++) n += sprintf(b + n, "%02X", s[0xAB0B + y]);
  n += sprintf(b + n, " ABF6="); for (int y = 0; y < 8; y++) n += sprintf(b + n, "%02X", s[0xABF6 + y]);
  n += sprintf(b + n, " AB00="); for (int c = 0; c < 11; c++) n += sprintf(b + n, "%02X", s[0xAB00 + c]);
  fprintf(stderr, "%s\n", b);
}
// C1/5DDC (op 69 past its operand, op 6C's ON arm): `$993C := 08` for the track's combatant (`$A014,t`, t < 4) or
// every entry of the `$A018` list; D1:4D90[k*24]'s twelve words into the live page at $2382, colours 13-15 := FFFF
// (C1/5E1D-5E51); for a lit arena part (`$99D2`, `$A08C,X`; C1/5DEA) the words repeat from word `$99D3` to $80
// (C1/5E58-5E7A). battle_hurt_flash_sync.md.
static void battleAscFlashOn(CtBattleHost* h, int t, int k, const uint8_t* rom, long romLen) {
  uint8_t* m = h->mem;
  int bg = 0;
  for (int i = (t < 4) ? t : 4; i < 16; i++) {
    int c = h->ascRole[i];
    if (c < 0) break;
    if (c < 11) {
      if ((t >= 4 || c >= 3) && m[0x99D2] && m[0xA08C + c]) bg = 1;   // C1/5DEA-5DF8 / C1/5E09-5E13
      BT_OBJPAL(h, c) = 0x08;                                            // C1/5DFA / C1/5E15
    }
    if (t < 4) break;
  }
  long base = 0x114D90L + (long)k * 24;                               // C1/5E1D-5E2B: X = k*8 + k*16
  for (int j = 0; j < 0x18 && base + j < romLen; j++) m[0x2382 + j] = CtRomByte(rom, 0x400000L, (long)(base + j));   // C1/5E32-5E3E
  for (int j = 0; j < 6; j++) m[0x239A + j] = 0xFF;                   // C1/5E40-5E51
  if (bg)                                                             // C1/5E58-5E7A
    for (int y = m[0x99D3] * 2, j = 0; y < 0x100; y += 2, j = (j + 2) % 24)
      if (base + j + 1 < romLen) { m[0x2200 + y] = CtRomByte(rom, 0x400000L, (long)(base + j)); m[0x2201 + y] = CtRomByte(rom, 0x400000L, (long)(base + j + 1)); }
}
// C1/5E8B (op 6A, op 6C's OFF arm and exit): `$993C := $9888` for the same combatants; on the track path an enemy that
// is part of the arena (`$99D2`) also gets the live page back from the base page, word `$99D3` up to word $80.
static void battleAscFlashOff(CtBattleHost* h, int t) {
  uint8_t* m = h->mem;
  for (int i = (t < 4) ? t : 4; i < 16; i++) {
    int c = h->ascRole[i];
    if (c < 0) break;
    if (c < 11) {
      BT_OBJPAL(h, c) = BT_OBJPALDEF(h, c);                                 // C1/5EA0-5EA3 / C1/5EA8-5EAB / C1/5ED1-5ED4
      if (t < 4 && c >= 3 && m[0x99D2])                               // C1/5E97-5E9E -> C1/5EB0-5EC2
        for (int y = m[0x99D3] * 2; y < 0x100; y++) m[0x2200 + y] = m[0x2000 + y];
    }
    if (t < 4) break;
  }
}
// ---- Effect objects' animation: C1/48EC's table, CC/F278's service, CC/F1E7's palette cycle ----
// C1/48EC, at the effect load (C1/4861, after CD/0018): `$A280 = $9885` (the tech's animation set in bank CE) and a
// walk of its 4-byte records fills the 16 animation starts `$A280[]` and the group lengths `$A2A0[]`. The record's end
// bits: battle_fx_sprites.md.
void battleFxAnimTableLoad(CtBattleHost* h) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  int x = s[0x9885] | (s[0x9886] << 8);                            // C1/48EC-48EF
  s[0xA280] = (uint8_t)x; s[0xA281] = (uint8_t)(x >> 8);
  int cnt = 0, anim = 0;                                           // $80 / $82 (C1/48F2-48F6)
  for (int guard = 0; guard < 0x4000; guard++) {
    long r = 0x0E0000L + (x & 0xFFFF);
    int b = (r < rl ? CtRomByte(rom, 0x400000L, (long)(r)) : 0) & 0xE0;                          // C1/48F8-48FC
    if (!b) { x += 4; cnt++; continue; }                           // C1/493A
    if (!(b & 0x80)) {
      if (b & 0x40) {                                              // C1/490F-491F
        x += 4; cnt++;
        s[0xA2A0 + anim] = (uint8_t)cnt; cnt = 0;
        continue;
      }
      s[0xA2A0 + anim] = 0;                                        // C1/4906-490D
    }
    x += 4; anim++;                                                // C1/4921-4925
    if (anim == 0x10) break;                                       // C1/492B
    s[0xA280 + anim * 2] = (uint8_t)x; s[0xA281 + anim * 2] = (uint8_t)(x >> 8);   // C1/492F-4932
    cnt = 0;
    x += 4; cnt++;                                                 // C1/493A
  }
}
// C1/4DDF (ops 02/03/04-06/26 on an effect track, object o = $A2B6): the animation k's facing-group length and base,
// the mode (1 once, 2 loop) into $A1A8, the dwell 0, the cursor and $A2B8 to FF.
static void battleFxObjArm(CtBattleHost* h, int o, int k, int mode) {
  uint8_t* s = h->mem;
  if (o < 0 || o >= 8) return;
  s[0xA238 + o] = s[(0xA2A0 + k) & 0xFFFF];                         // C1/4DE2-4DE8
  s[0xA220 + o * 2] = s[(0xA280 + k * 2) & 0xFFFF];                 // C1/4DF4-4DFD
  s[0xA221 + o * 2] = s[(0xA281 + k * 2) & 0xFFFF];
  s[0xA1A8 + o] = (uint8_t)mode;                                   // C1/4E03
  s[0xA1B0 + o] = 0;                                               // C1/4E08
  s[0xA1B8 + o] = 0xFF; s[0xA2B8 + o] = 0xFF;                      // C1/4E0C-4E10
}
// CC/F2A9: object o's next record, X = cursor*4 + facing * (groupLength*4) + base (CC/F365's product through
// $4202/$4203): the dwell into $A1B0, dx/dy into $A260/$A270; a latched object ($A1C8) stops at the cursor's wrap, an
// end record restarts a loop (mode 2) or switches the object off. battle_fx_sprites.md.
static void battleFxObjFrame(CtBattleHost* h, int o) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  int fac = s[0xA230 + o];                                         // CC/F2AB-F2BB (both arms load $A230)
  int prod = fac * ((s[0xA238 + o] << 2) & 0xFF);                  // CC/F2BD-F2C4 + CC/F365
  int cur = (s[0xA1B8 + o] + 1) & 0xFF;                            // CC/F2D3-F2D9
  if (!cur && s[0xA1C8 + o]) s[0xA1A8 + o] = 0;                    // CC/F2DB-F2E0
  s[0xA1B8 + o] = (uint8_t)cur;                                    // CC/F2E4
  int x = (cur * 4 + prod + (s[0xA220 + o * 2] | (s[0xA221 + o * 2] << 8))) & 0xFFFF;   // CC/F2E7-F2F2
  long r = 0x0E0000L + x;
  if (r + 3 >= rl) return;
  int d3 = CtRomByte(rom, 0x400000L, (long)(r + 3)), one = 0, end = 0;                           // CC/F2F6-F304
  if (d3 & 0x80) { one = 1; d3 &= 0x7F; }
  s[0xA1B0 + o] = (uint8_t)d3;                                     // CC/F306
  s[0xA260 + o * 2] = CtRomByte(rom, 0x400000L, (long)(r + 1)); s[0xA261 + o * 2] = (CtRomByte(rom, 0x400000L, (long)(r + 1)) & 0x80) ? 0xFF : 0;   // CC/F30B-F319
  s[0xA270 + o * 2] = CtRomByte(rom, 0x400000L, (long)(r + 2)); s[0xA271 + o * 2] = (CtRomByte(rom, 0x400000L, (long)(r + 2)) & 0x80) ? 0xFF : 0;   // CC/F31C-F32A
  if (CtRomByte(rom, 0x400000L, (long)(r)) & 0xE0) {                                             // CC/F32F-F335
    if (s[0xA1A8 + o] != 2) { s[0xA1A8 + o] = 0; end = 0x80; }     // CC/F33E-F344
    else s[0xA1B8 + o] = 0xFF;                                     // CC/F348
  }
  int fr = (CtRomByte(rom, 0x400000L, (long)(r)) & 0x1F) | end;                                  // CC/F34D-F355
  if (one) fr |= 0x20;                                             // CC/F358-F361
  s[0xA2C0 + o] = (uint8_t)fr;
}
// CF/ECC2 (the IRQ chain, CF/E753, after the movers and before the compose, while an action runs): every object whose
// link $A437 is not negative takes a point -- bit 6: object (link & 7)'s 16-bit point; else combatant `link`'s live foot
// ($1D0C/$1D23, the high bytes zero). Ops 1C / 1D set and clear the link.
// The heading ops' WRAM: C1/6273 / C1/612D / C1/616F store it at $A5AA,X for the track's combatant, C1/628C / C1/6149 /
// C1/6193 at $A5B5,$A2B6 for an effect object (the orbit's arm reads it back when its angle operand is FF, C1/6E9A). The
// port keeps one heading per track (h->ascHead) and writes the ROM's byte from it.
static void battleAscHeadMirror(CtBattleHost* h, int t) {
  if (t >= 8) { h->mem[0xA5B5 + (t - 8)] = (uint8_t)h->ascHead[t]; return; }
  int c = (t >= 0 && t < 16) ? h->ascRole[t] : -1;
  if (c >= 0 && c < 11) h->mem[0xA5AA + c] = (uint8_t)h->ascHead[t];
}
static void battleFxObjFollow(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int o = 7; o >= 0; o--) {                                   // CF/ECC5-ED13 (X = 7..0)
    int link = s[0xA437 + o];
    if (link & 0x80) continue;                                     // CF/ECCE BMI
    int x, y;
    if (link & 0x40) {                                             // CF/ECEF-ED0E
      int k = link & 7;
      x = s[0xA240 + 2 * k] | (s[0xA241 + 2 * k] << 8); y = s[0xA250 + 2 * k] | (s[0xA251 + 2 * k] << 8);
    } else {                                                       // CF/ECD4-ECEA
      if (link >= 11) continue;
      x = battleNmiFootX(h, link);                                 // (the foot the chain read: before a script's store)
      y = battleNmiFootY(h, link);
    }
    s[0xA240 + 2 * o] = (uint8_t)x; s[0xA241 + 2 * o] = (uint8_t)(x >> 8);
    s[0xA250 + 2 * o] = (uint8_t)y; s[0xA251 + 2 * o] = (uint8_t)(y >> 8);
    h->ascScrX[8 + o] = x & 0xFF; h->ascScrY[8 + o] = y & 0xFF;   // the port's copy of the effect track's point
  }
}
// CC/F278 (C1/40B9, once per iteration of the action loop, before the script): every active object counts its dwell
// down; every active object whose dwell is 0 loads its next record.
static void battleFxObjService(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int o = 0; o < 8; o++)                                      // CC/F278-F28B
    if (s[0xA1A8 + o] && s[0xA1B0 + o]) s[0xA1B0 + o]--;
  for (int o = 0; o < 8; o++)                                      // CC/F28D-F2A6
    if (s[0xA1A8 + o] && !s[0xA1B0 + o]) battleFxObjFrame(h, o);
}
// CC/F1E7 (C1/40BD): the four palette cycles ops 61-64 arm. A live cycle k counts $A3C1 down; at 0 it reloads $A3C5,
// steps $A3BD, and loads the record $A3C9 + $A3BD (back to $A3C9 past $A3CD) the way op 60 does -- CD:($9882 +
// idx*2) = [p, f], Y = (f & 3) * 8, six bytes D1:4100[p*6] or (f bit 7) fourteen D1:4400[p*14] into $2302 + Y.
static void battleFxPalCycleService(CtBattleHost* h) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  for (int k = 0; k < 4; k++) {
    if (!s[0xA3B9 + k]) continue;                                  // CC/F1ED-F1F0
    if (--s[0xA3C1 + k]) continue;                                 // CC/F1F2-F1F5
    s[0xA3C1 + k] = s[0xA3C5 + k];                                 // CC/F1F7-F1FA
    s[0xA3BD + k]++;                                               // CC/F1FD
    int idx = (s[0xA3C9 + k] + s[0xA3BD + k]) & 0xFF;              // CC/F200-F204
    if (idx > s[0xA3CD + k]) { s[0xA3BD + k] = 0; idx = s[0xA3C9 + k]; }   // CC/F207-F211
    long x = 0x0D0000L + ((((idx << 1) & 0xFF) + (s[0x9882] | (s[0x9883] << 8))) & 0xFFFF);   // CC/F214-F21A
    if (x + 1 >= rl) continue;
    int p = CtRomByte(rom, 0x400000L, (long)(x)), f = CtRomByte(rom, 0x400000L, (long)(x + 1)), y = (f & 3) * 8;               // CC/F220-F231
    long src = (f & 0x80) ? (long)ROM_FXPAL7_TBL + p * 14L : (long)ROM_FXPAL3_TBL + p * 6L;
    int n = (f & 0x80) ? 14 : 6;
    for (int j = 0; j < n && src + j < rl; j++) s[0x2302 + y + j] = CtRomByte(rom, 0x400000L, (long)(src + j));
  }
}
// The tracks' movers tick before the script. In the ROM every mover mode is CF/EFAF (the NMI chain's CF/E748: the
// combatants 10..0 at CF/EFBD, the effect objects 7..0 at CF/EFED, gated by the moving flag $A337 / $A342 and the rate
// countdown $A2EB / $A2F6); it runs before the main loop's iteration and ignores the tracks' own gates (C1/4C07).
// battle_effect_orbit.md.
static void battleAscMoverFrame(CtBattleHost* h, int rel, int tr) {
  for (int t = 0; t < 16; t++) {
    h->ascMvTicked[t] = 0;
    if (!h->ascLive[t] && !g_ascMvFree[t]) continue;                // (a free slide is the combatant's, not the track's: it outlives it)
    if (h->ascMvOn[t] || h->ascMvN[t] > 0) {                        // a slide: CF/F03E / CF/F087 | CF/F4B2 / CF/F503
      if (--h->ascDiv[t] > 0) continue;                             //   the divider (CF/EFC9 / CF/EFF9)
      h->ascDiv[t] = (h->ascRate[t] > 0) ? h->ascRate[t] : 1;       //   reload from $A2FE / $A309
      if (h->ascMvN[t] > 0) battleAscSlideStep(h, t);
      else if (h->ascHopOn[t]) {                                    //   the zero count's tick: CF/F18B `STZ $A4AF,X`
        int c = h->ascRole[t];
        if (c >= 0 && c < 11) h->ascHopY[c] = 0;
        h->ascHopOn[t] = 0;
      }
      h->ascMvTicked[t] = 1;
      if (h->ascMvN[t] <= 0) h->ascMvDone[t] = 1;                   //   the tick that ran the count out: $A19D / $A1E0
      continue;
    }
    if (h->ascFwdOn[t] && h->ascFwdN[t] > 0) {                      // a move-forward: CF/F194 | CF/F61F
      if (--h->ascDiv[t] > 0) continue;
      h->ascDiv[t] = (h->ascRate[t] > 0) ? h->ascRate[t] : 1;
      battleAscFwdService(h, t, rel, tr);
    }
  }
}
// The feet as the script loop's menu pass reads them: the pass (C1/40B6 `JSR C1/10FA`) runs before that iteration's
// tracks (C1/40CB `JSR C1/4BBE`), so it reads $1D0C,X / $1D23,X as they stood at the tracks' entry. The port runs the
// tracks first, so it keeps that copy. Statics, keyed on the host and its frame (the raw savestates keep
// CtBattleHost's layout). battle_menu_pass.md.
static uint8_t gPassFeet[22]; static const CtBattleHost* gPassFeetHost; static int gPassFeetFrame = -1;
static void battleAscTick(CtBattleHost* h, int rel) {
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  if (!h->ascOn || !rom) return;
  static int tr = -1; if (tr < 0) { const char* e = getenv("CT_BATTLE_ASCTRACE"); tr = (e && *e) ? 1 : 0; }
  // CT_BATTLE_ASCIP: every track's script cursor, printed on the frames it moves -- the port's side of the
  // oracle's `--monitor "7E5DBD:16" --diff` ($5DBD + 4*track = the cursor, C1:4CEF its per-op writer).
  static int ipTr = -1; if (ipTr < 0) { const char* e = getenv("CT_BATTLE_ASCIP"); ipTr = (e && *e) ? 1 : 0; }
  uint32_t ipWas[16]; memcpy(ipWas, h->ascIp, sizeof ipWas);
  battleEffectMoverFrame(h);                                      // CF/EFED: the scratch objects' mover, once a frame
  battleAscMoverFrame(h, rel, tr);                                // ...and the tracks' slides and move-forwards (CF/EFAF)
  // CF/E756 JSR CF/ED18, the afterimage recorder: in the IRQ chain (CF/E74B, after the stepper and the links), i.e. before
  // the main loop's script runs this frame's ops -- an `A4` armed on frame N is first recorded on N+1, with N+1's point.
  battleTrailRecord(h);
  h->ascScr90 = 6;                                                // C1/4212 (C1/40C1, before C1/4BBE): `INC $90 / CMP #06 / BNE`
  battleAscPoseTick(h);                                           // C1/423A: the pose engine, once per frame
  battleFxObjService(h);                                          // C1/40B9 JSL CC/F278: the effect objects' animations
  battleFxPalCycleService(h);                                     // C1/40BD JSL CC/F1E7: the four palette cycles
  // C1/4212 (C1/40C1, before the tracks): the bound points. `81..84 tt` / `47 48 tt` (C1/623C) keep $A4E8[k] = tt+1,
  // and every frame the point $5DA0[k*2] follows resolve(tt) (e.g. X-Strike's `82 00` / `84 01` bind $5DA2 and $5DA6
  // to the two attackers' live feet, the ends of the slash its program draws with op D9).
  for (int k = 0; k < 6; k++) {
    int b = h->mem[0xA4E8 + k], gx, gy;
    if (b && battleAscResolve(h, -1, b - 1, &gx, &gy)) { h->mem[0x5DA0 + k * 2] = (uint8_t)gx; h->mem[0x5DA1 + k * 2] = (uint8_t)gy; }
  }
  battleMirrorRefresh(h);                                         // C1/40C8 JSR C1/283D, every frame of the action, before
                                                                  //   the tracks (C1/40CB JSR C1/4BBE)
  memcpy(gPassFeet, h->mem + 0x1D0C, 11); memcpy(gPassFeet + 11, h->mem + 0x1D23, 11);   // (the pass's feet: above)
  gPassFeetHost = h; gPassFeetFrame = h->frames;
  for (int t = 0; t < 16; t++) {
    if (!h->ascLive[t]) continue;
    // Which tracks run (C1/4BBE-4C9D): 0-3 when live; 4 only when the action has an $AE99 list (C1/4BF7 `LDA $AE99 /
    // ORA $AE9A / BEQ` -- the port's $A018 list is roles 4 on); 5-7 never; 8-15 only while no ShowDamage is up
    // (C1/4C07 `LDA $A3D1 / BEQ / JMP C1/4C9D`).
    if (t >= 5 && t <= 7) continue;
    if (t == 4 && h->ascRole[4] < 0) {
      if (tr && !(h->ascGateSaid & 1)) { fprintf(stderr, "asc f%d rel=%d t4 not run (no $A018 list)\n", h->frames, rel); h->ascGateSaid |= 1; }
      continue;
    }
    if (t >= 8 && h->mem[0xA3D1]) {
      if (tr && !(h->ascGateSaid & 2)) { fprintf(stderr, "asc f%d rel=%d t%d waits (ShowDamage $A3D1=%d)\n", h->frames, rel, t, h->mem[0xA3D1]); h->ascGateSaid |= 2; }
      continue;
    }
    if (h->ascPause[t] > 0) { h->ascPause[t]--; continue; }         // C1/4CB5: the $5DFD countdown
    // A parked move op keeps its cursor: the arm (C1/5008 / C1/63E3: `$A337 := 1`, `$A3A9,X` := the op's length) ends
    // with `LDA #00 / JMP C1/75BB`, and every later visit tests the service's finished flag $A19D -- clear: advance 0
    // (C1/653B); set: `STZ $A337` and advance by $A3A9 (C1/63F0 -> C1/6540). A zero count still parks one tick. The
    // tick itself is battleAscMoverFrame's. battle_pc_physical_script.md.
    int mvFree = g_ascMvFree[t];                                    // (a free slide never holds its track, its last tick included)
    if (mvFree && h->ascMvN[t] <= 0) g_ascMvFree[t] = 0;
    if (!mvFree && (h->ascMvOn[t] || h->ascMvN[t] > 0 || h->ascMvTicked[t])) {   // parked on a move op's travel (C1/63EB)
      if (h->ascMv90[t] >= 0) h->ascScr90 = h->ascMv90[t];          //   (a parked 98/9A's re-visit: C1/629E)
      if (h->ascMvOn[t] && h->ascMvDone[t]) {                       // $A19D set: the visit releases the op
        h->ascMvOn[t] = 0; h->ascIp[t] += (uint32_t)h->ascParkLen[t]; h->ascParkLen[t] = 0;
      }
      continue;
    }
    if (h->ascFwdOn[t]) {                                           // parked on a move-forward (op A8/A9)
      // The service (mode 2, CF/F194 / CF/F61F) moves the object in battleAscMoverFrame, before the tracks; the op's
      // own visit runs every frame after it (A8 waits for the finished flag; A9 / A2 re-test the way ahead,
      // battleAscA9Revisit). A release costs the frame (C1/6CEE has no `INC $A00F`) -- hence the `continue` either
      // way.
      if (h->ascFwdOp[t] != 0xA8 ? battleAscA9Revisit(h, t, rel, tr) : !h->ascFwdDone[t]) continue;   // stay parked
      h->ascFwdN[t] = 0; h->ascFwdOn[t] = 0;                        // released (A8: C1/6A21; A9: C1/6B94),
      if (t >= 8) h->mem[0xA342 + (t - 8)] = 0;                     //   the effect object's C1/6AE1 `STZ $A342,X`
      h->ascIp[t] += (uint32_t)h->ascParkLen[t]; h->ascParkLen[t] = 0;   //   `LDA #02 / JMP C1/75BB` (C1/6AEB / C1/6CEE)
      continue;
    }
    for (int guard = 0; guard < 64; guard++) {
      uint32_t ip = h->ascIp[t];
      if ((long)ip + 1 >= romLen) { h->ascLive[t] = 0; break; }
      int op = CtRomByte(rom, 0x400000L, (long)(ip));
      int cls = battleAnimOpClass(rom, romLen, op);
      // The end waits out the numbers. C1/4CF7 (op 01 and every op sharing it) is `LDA $A3D1 / BEQ ->4D00 / TDC / JMP C1/75BB`:
      // while a ShowDamage is up the op advances 0 with no INC $A00F -- the track parks on it, the frame spent -- and only a
      // clear $A3D1 reaches C1/4D00 `INC $9876`.
      if (cls == ANIM_ENDACT && h->mem[0xA3D1]) {
        if (tr && !(h->ascGateSaid & 4)) { fprintf(stderr, "asc f%d rel=%d t%d end-action waits (ShowDamage $A3D1=%d)\n", h->frames, rel, t, h->mem[0xA3D1]); h->ascGateSaid |= 4; }
        break;
      }
      if (cls == ANIM_TRACKEND || cls == ANIM_ENDACT) {             // 00 Return / 01 EndTech (C1/4CF0,4CF7):
        h->ascLive[t] = 0;                                          //   this track (or the script) is done.
        if (cls == ANIM_ENDACT) {                                   // C1/4CF7 -> C1/4D00 `INC $9876`: the action
          h->mem[0x9876]++;                                         //   loop's exit test (C1/40CE) sees it this frame
          if ((h->actEndByScript || h->actScriptEnd) && h->actEndRel <= 0) h->actEndRel = rel;   //   (its test follows C1/4BBE)
        }
        if (tr) fprintf(stderr, "asc f%d rel=%d t%d %s\n", h->frames, rel, t,
                        cls == ANIM_TRACKEND ? "track-end" : "end-action");
        break;
      }
      int len = (op == 0x1F) ? 1 : battleAnimOpLenAt(rom, romLen, ip);  // 1F: C1/56FB advances by A=0 after
      if (len < 0) {                                                //   replacing $E6, so it has no `A9 len`
                                                                    //   tail for the length scan to find
                                                                    // unknown op -> stop
        h->ascLive[t] = 0; h->ascStall = 1;
        if (tr) fprintf(stderr, "asc f%d rel=%d t%d STOP unknown op %02X\n", h->frames, rel, t, op);
        break;
      }
      int a1 = (len > 1) ? CtRomByte(rom, 0x400000L, (long)(ip + 1)) : 0, a2 = (len > 2) ? CtRomByte(rom, 0x400000L, (long)(ip + 2)) : 0;
      int isFree = battleAscOpFree(rom, romLen, op), adv = 1, gx = 0, gy = 0;
      switch (op) {
        case 0x16: case 0x17:                                       // 16 x y / 17: walk to a point, the same walker
          // C1/5409 (16): `LDA [$E6],Y / STA $A2B0 / ... / STA $A2B2`, the point from the operands; C1/541B (17): the stored
          // point `$5D9E` / `$5D9F`; both `BRA ->C1/5437`, op 18's shared tail (the grid, the flood, the controller).
        case 0x18: {                                                // 18 rr: walk to role rr's foot over the arena grid
          // C1/542D -> C1/5437: the first visit arms the walker (C1/5480: the $7CFD grid, the flood C1/4A71, the
          // backtrace C1/4B77) and the op stays; every later visit is the segment controller C1/54C1 (after the
          // frame service's stepper CF/EC78, battlePcWalkTick's order), and the op completes when it finds the
          // victim one clear cell ahead (C1/55FE).
          int c = h->ascRole[t];
          if (c < 0 || c >= 11) { h->ascLive[t] = 0; h->ascStall = 1; adv = 0; isFree = 0;
            if (tr) fprintf(stderr, "asc f%d rel=%d t%d WALK on no combatant -- stopped\n", h->frames, rel, t); break; }
          if (!h->ascWalkOn[t]) {
            if (op == 0x16) { gx = a1; gy = a2; }                                         // C1/5409-5412
            else if (op == 0x17) { gx = h->mem[0x5D9E]; gy = h->mem[0x5D9F]; }            // C1/541B-5424
            else if (!battleAscResolve(h, t, a1, &gx, &gy)) { h->ascLive[t] = 0; h->ascStall = 1; adv = 0; isFree = 0; break; }
            battlePcWalkArm(h, c, gx, gy); h->ascWalkOn[t] = 1;
            if (tr) fprintf(stderr, "asc f%d rel=%d t%d WALK cmb%d from=(%d,%d) to=(%d,%d)\n", h->frames, rel, t, c,
                            BT_LIVEX(h, c), BT_LIVEY(h, c), gx, gy);
            adv = 0; isFree = 0; break;
          }
          if (battlePcWalkTick(h)) { adv = 0; isFree = 0; break; }  // walking: the op stays
          h->ascWalkOn[t] = 0;                                      // stopped: the op completes
          if (tr) fprintf(stderr, "asc f%d rel=%d t%d WALK-end at=(%d,%d)\n", h->frames, rel, t, BT_LIVEX(h, c), BT_LIVEY(h, c));
          break;
        }
        case 0x7C: case 0x7D: {                                     // 7C / 7D: the weapon's two sounds
          // C1/61EB `LDA $A4E7 / TAX / LDA $CD6D4C,X`, C1/61F5 the same from CD/6DAC; then `STA $1E01 / LDA #18 /
          // STA $1E00 / LDA $A014 / TAX / LDA $1D0C,X / STA $1E02 / JSL C7/0004 / INC $A00F`: cmd 18, the pan is
          // the actor's live X, and the op costs nothing.
          long tb = (op == 0x7C ? 0x0D6D4CL : 0x0D6DACL) + h->mem[0xA4E7];
          int id = (tb < romLen) ? CtRomByte(rom, 0x400000L, (long)(tb)) : 0, a = h->ascRole[0];
          int pan = (a >= 0 && a < 11) ? (BT_LIVEX(h, a) & 0xFF) : 0x80;
          if (battleSfxPostScript(h, 0x18, id, pan) || !gBattleSndOn)
            if (getenv("CT_BATTLE_TRACE"))
              fprintf(stderr, "battlesfx f%d rel=%d op%02X wpn=%02X id=%02X pan=%02X\n", h->frames, rel, op, h->mem[0xA4E7], id, pan);
          break;
        }
        case 0xC0: case 0xC1: case 0xC2: case 0xC3: {               // C1 a b c: the orbit (C1/6F31 -> C1/6D10, effect arm C1/6E8F)
          // The family (battle_asc_ops_orbit_shake_offsets.md sec. 2): C0 tt a b c / C2 tt a b c take the centre from
          // resolve(tt) (C1/6CF3 / C1/6F53, `JSR C1/762E`, advance 5), C1 a b c / C3 a b c from the stored point
          // $5D9E/$5D9F (advance 4); C0/C1 arm mover mode 3 (the orbit), C2/C3 mode 5 (the ellipse: the sine term's radius
          // halved; on an effect object also its depth against combatant $AB4F). All four land in C1/6D14's split.
          int two = (op == 0xC0 || op == 0xC2), omode = (op <= 0xC1) ? 3 : 5;
          int oA = (ip + 1 + two < (uint32_t)romLen) ? CtRomByte(rom, 0x400000L, (long)(ip + 1 + two)) : 0;
          int oB = (ip + 2 + two < (uint32_t)romLen) ? CtRomByte(rom, 0x400000L, (long)(ip + 2 + two)) : 0;
          int oC = (ip + 3 + two < (uint32_t)romLen) ? CtRomByte(rom, 0x400000L, (long)(ip + 3 + two)) : 0;
          { uint8_t* s = h->mem;
            if (two) { if (battleAscResolve(h, t, a1, &gx, &gy)) { s[0xA2B0] = (uint8_t)gx; s[0xA2B2] = (uint8_t)gy; } }   // C1/762E
            else     { s[0xA2B0] = s[0x5D9E]; s[0xA2B2] = s[0x5D9F]; }                                                 // C1/6F40-6F49
            if (t == 4) {                                            // C1/6DC7: every target of the list
              int cs[11], nc = battleAscCmbs(h, t, cs), live = -1;
              for (int i = 0; i < nc; i++) if (s[0xA337 + cs[i]]) { live = i; break; }
              if (live < 0) {                                        //   the arm: each target (b = FF becomes the first's $A5AA)
                for (int i = 0; i < nc; i++) battleAscOrbitCmbArm(h, cs[i], oA, &oB, oC, omode);
                adv = 0; isFree = 0; break;
              }
              int n = 0;                                             // C1/6E69: done targets get $A337 = 0, counted
              for (int i = 0; i < nc; i++) if (s[0xA19D + cs[i]]) { s[0xA337 + cs[i]] = 0; n++; }
              if (n) { adv = 0; isFree = 0; }                        //   any done -> park; none -> advance (the ROM's literal
              else isFree = 0;                                       //   branch, sec. 2)
              break;
            }
            if (t < 8) {                                             // C1/6D25: one combatant
              int c = h->ascRole[t];
              if (c < 0 || c >= 11) break;
              if (s[0xA337 + c]) {                                   // C1/6DB8 revisit
                if (!s[0xA19D + c]) { adv = 0; isFree = 0; break; }  //   not done: park
                s[0xA337 + c] = 0; isFree = 0; break;                //   done: C1/6F2C advance
              }
              battleAscOrbitCmbArm(h, c, oA, &oB, oC, omode);
              if (tr) fprintf(stderr, "asc f%d rel=%d t%d ORBIT-CMB cmb%d mode=%d a=%02X b=%02X c=%02X centre=(%d,%d)\n",
                              h->frames, rel, t, c, omode, oA, oB, oC, s[0xA2B0], s[0xA2B2]);
              adv = 0; isFree = 0; break;
            }
          }
          a1 = oA; a2 = oB;                                          // the effect arm below reads a1 = a, a2 = b, ip + 3 = c
          // C1/6F31 -> C1/6E8F for a track >= 8 (Y = $A2B6 = track - 8). Arm while `$A342,Y` = 0: the centre
          // $AA7F/$AA92, the angle $AAA5 and step $AADE (by a's bit 7 and the speed $A32F,Y), the radius $AAF1, mode
          // $A878 = 3, the count $AAC3 = ($40 * c) / speed, `$A342 = 1`, and the op stays (C1/6F27). Revisit
          // (C1/6F1A): `$A1E0,X` set -> `STZ $A342,X`, advance 4 (C1/6F2C). A combatant track took C1/6D25 above.
          // battle_effect_orbit.md.
          { int y = t - 8, x2 = y * 2; uint8_t* s = h->mem;
            if (s[0xA342 + y]) {                                        // C1/6E92 BNE -> C1/6F1A
              if (!s[0xA1E0 + y]) { adv = 0; isFree = 0; break; }       //   C1/6F1D BEQ -> C1/6F27: stay, the frame spent
              s[0xA342 + y] = 0;                                        //   C1/6F22 STZ $A342,X -> C1/6F2C: advance by $8E
              if (tr) fprintf(stderr, "asc f%d rel=%d t%d ORBIT-end at=(%d,%d)\n", h->frames, rel, t, s[0xA240 + x2], s[0xA250 + x2]);
              break;
            }
            int a3 = oC;
            int bb = (a2 == 0xFF) ? s[0xA5B5 + y] : a2;                 // C1/6E9A-6EA3
            int speed = h->ascSpeed[t] & 0xFF;                          // $A32F,Y (CC/F4BC[op-8])
            s[0xA32F + y] = (uint8_t)speed; s[0xA309 + y] = (uint8_t)(h->ascRate[t] & 0xFF);   // the slot's own copies
            s[0xAA7F + y] = s[0xA2B0]; s[0xAA92 + y] = s[0xA2B2];       // C1/6EA5-6EAE the centre
            if (!(a1 & 0x80)) { s[0xAAA5 + y] = (uint8_t)(bb - speed); s[0xAADE + y] = (uint8_t)speed; }        // C1/6EB5-6EC1
            else              { s[0xAAA5 + y] = (uint8_t)(bb + speed); s[0xAADE + y] = (uint8_t)(-speed); }     // C1/6EC6-6ED5
            s[0xAAF1 + y] = (uint8_t)(a1 & 0x7F);                       // C1/6ED8-6EDC
            s[0xA2F6 + y] = 1;                                          // C1/6EDF-6EE1
            s[0xA878 + y] = (uint8_t)omode;                             // C1/6EE4-6EE6 ($8F: 3 from C1/6D10, 5 from C2/C3)
            s[0xA1E0 + y] = 0;                                          // C1/6EE9-6EEA
            { unsigned prod = (unsigned)((0x40 * a3) & 0xFFFF);         // C1/6EEE-6EF6: $AF = $40 * c (C1/0089)
              unsigned q = speed ? (prod / (unsigned)speed) : 0xFFFF;    // C1/6EF9-6F02: / $A32F,Y (C1/00D7; x/0 = FFFF)
              s[0xAAC3 + x2] = (uint8_t)q; s[0xAAC4 + x2] = (uint8_t)(q >> 8); }   // C1/6F05-6F0F
            s[0xA342 + y] = 1;                                          // C1/6F13-6F15
            if (tr) fprintf(stderr, "asc f%d rel=%d t%d ORBIT op=%02X a=%02X b=%02X c=%02X centre=(%d,%d) r=%d angle=%02X step=%02X count=%d speed=%d mode=%d\n",
                            h->frames, rel, t, op, a1, a2, a3, s[0xAA7F + y], s[0xAA92 + y], s[0xAAF1 + y], s[0xAAA5 + y], s[0xAADE + y],
                            s[0xAAC3 + x2] | (s[0xAAC4 + x2] << 8), speed, s[0xA878 + y]);
            adv = 0; isFree = 0; }                                      // C1/6F27 `LDA #00 / JMP C1/75BB`: parked
          break; }
        case 0xD2: {                                                // D2 tt: the hop-slide to resolve(tt) (C1/705A, mover mode 4)
          // C1/705A: resolve(tt) -> $A2B0/$A2B2 (C1/762E); a track >= 8 takes C1/7138 (the scratch object $A2B6),
          // track 4 nothing (C1/7135), else the combatant $A014[track]. C1/0222's bearing and C1/6671's arc (steps
          // $A880/$A882, the midpoint $AAF9/$AAFA raised by 0x40, $AAFC = 0x24), then the mover's arm, mode 4.
          // C1/7209: advance 2. battle_effect_orbit.md.
          { uint8_t* s = h->mem; int gx, gy;
            if (t == 4) break;                                          // C1/706A-706E -> C1/7135
            if (!battleAscResolve(h, t, a1, &gx, &gy)) { if (tr) fprintf(stderr, "asc f%d rel=%d t%d D2 tt=%02X unresolved -- inert\n", h->frames, rel, t, a1); break; }
            s[0xA2B0] = (uint8_t)gx; s[0xA2B2] = (uint8_t)gy;             // C1/762E's stores
            int lx, ly; battleAscGetPos(h, t, &lx, &ly); lx &= 0xFF; ly &= 0xFF;
            int speed = h->ascSpeed[t] & 0xFF;
            unsigned sx, sy; battleLaw6671(s, lx, ly, gx & 0xFF, gy & 0xFF, &sx, &sy);   // C1/6671
            sx = (sx * (unsigned)speed) & 0xFFFF; sy = (sy * (unsigned)speed) & 0xFFFF;  // C1/00A7 x2 (the low 16 bits)
            if (t >= 8) { int y = t - 8, x2 = y * 2, x4 = y * 4; int db = battleAtan2(lx, ly, gx & 0xFF, gy & 0xFF) & 0xFF;   // C1/7159 (C1/0222)
              s[0xA240 + x2] = (uint8_t)lx; s[0xA250 + x2] = (uint8_t)ly;    // the object's own position, as C1/713F reads it
              s[0xA368 + y] = (uint8_t)lx; s[0xA37B + y] = (uint8_t)ly;      // C1/7144 / C1/714C
              s[0xA32F + y] = (uint8_t)speed; s[0xA309 + y] = (uint8_t)(h->ascRate[t] & 0xFF);   // the slot's own copies
              wr16(s, 0xAA1A + x2, 0);                                      // C1/7195-7198
              s[0xA355 + y] = (uint8_t)db; s[0xA230 + y] = ctBattleFaceTab[db];   // C1/71AA-71B4
              s[0xA38E + y] = s[0xA2B0]; s[0xA3A1 + y] = s[0xA2B2];        // C1/71B7-71C0
              s[0xA2F6 + y] = 1; s[0xA878 + y] = 4; s[0xA1E0 + y] = 0; s[0xAB0B + y] = 0;   // C1/71C3-71D1
              wr16(s, 0xA89E + x2, sx); wr16(s, 0xA8C4 + x2, sy); wr16(s, 0xA9CE + x2, 0xFF);   // C1/71DB-71E9
              wr16(s, 0xA94C + x4, 0x7FFF); wr16(s, 0xAA53 + x2, 0x7FFF); wr16(s, 0xA94E + x4, 0);   // C1/71EC-71F5
              wr16(s, 0xA8EA + x2, 0); wr16(s, 0xA910 + x2, 0); wr16(s, 0xA998 + x4, 0); wr16(s, 0xA99A + x4, 0); wr16(s, 0xA9F4 + x2, 0);   // C1/71F8-7204
              if (tr) fprintf(stderr, "asc f%d rel=%d t%d HOPSLIDE tt=%02X from=(%d,%d) to=(%d,%d) mid=(%d,%d) step=%04X/%04X speed=%d AAFC=%d\n",
                              h->frames, rel, t, a1, lx, ly, gx & 0xFF, gy & 0xFF, s[0xAAF9], s[0xAAFA], sx, sy, speed, rd16(s, 0xAAFC));
            } else { int c = h->ascRole[t]; if (c < 0 || c >= 11) break; int x2 = c * 2, x4 = c * 4;
              s[0x1D0C + c] = (uint8_t)lx; s[0x1D23 + c] = (uint8_t)ly;      // the combatant's position, as C1/7078 reads it
              s[0xA35D + c] = (uint8_t)lx; s[0xA370 + c] = (uint8_t)ly;      // C1/707D / C1/7085
              s[0xA2FE + c] = (uint8_t)(h->ascRate[t] & 0xFF);              // the mover's reload
              wr16(s, 0xAA04 + x2, 0);                                      // C1/70CC-70CF
              s[0xA383 + c] = s[0xA2B0]; s[0xA396 + c] = s[0xA2B2];        // C1/70E0-70E9
              s[0xA2EB + c] = 1; s[0xA86D + c] = 4; s[0xA19D + c] = 0; s[0xAB00 + c] = 0;   // C1/70EC-70FA
              wr16(s, 0xA888 + x2, sx); wr16(s, 0xA8AE + x2, sy); wr16(s, 0xA9B8 + x2, 0xFF);   // C1/7104-7112
              wr16(s, 0xA920 + x4, 0x7FFF); wr16(s, 0xAA3D + x2, 0x7FFF); wr16(s, 0xA922 + x4, 0);   // C1/7115-711E
              wr16(s, 0xA8D4 + x2, 0); wr16(s, 0xA8FA + x2, 0); wr16(s, 0xA96C + x4, 0); wr16(s, 0xA96E + x4, 0); wr16(s, 0xA9DE + x2, 0);   // C1/7121-712D
              if (tr) fprintf(stderr, "asc f%d rel=%d t%d HOPSLIDE cmb%d tt=%02X from=(%d,%d) to=(%d,%d) mid=(%d,%d) step=%04X/%04X speed=%d AAFC=%d\n",
                              h->frames, rel, t, c, a1, lx, ly, gx & 0xFF, gy & 0xFF, s[0xAAF9], s[0xAAFA], sx, sy, speed, rd16(s, 0xAAFC));
            } }
          break; }
        case 0xD3: {                                                // D3: the slide to the midpoint $AAF9/$AAFA (C1/720E)
          // C1/720E: $A2B0/$A2B2 = $AAF9/$AAFA; track 4 nothing (C1/7241); a combatant: C1/5135's slide arm, `STZ
          // $A337,X` and C1/7313 with $A324,X; a scratch object (C1/7244): the same arm on its own fields (C1/0222,
          // C1/65BA, the count $ABF6 = dominant / $A32F,Y), mode 0, then C1/7313 with `LDA $A32F,X` -- X is the slot *
          // 2 there (C1/72E3), read as the ROM reads it. C1/730E: advance 1. battle_effect_orbit.md.
          { uint8_t* s = h->mem;
            s[0xA2B0] = s[0xAAF9]; s[0xA2B2] = s[0xAAFA];                    // C1/720E-7217
            if (t == 4) break;                                          // C1/7224-7228 -> C1/7241
            int gx = s[0xA2B0], gy = s[0xA2B2];
            int lx, ly; battleAscGetPos(h, t, &lx, &ly); lx &= 0xFF; ly &= 0xFF;
            if (t >= 8) { int y = t - 8, x2 = y * 2;
              s[0xA240 + x2] = (uint8_t)lx; s[0xA250 + x2] = (uint8_t)ly;
              int db = battleAtan2(lx, ly, gx, gy) & 0xFF;                  // C1/725E (C1/0222)
              unsigned ux, uy; int dom = battleLaw65BA(s, lx, ly, gx, gy, &ux, &uy);   // C1/7261 (C1/65BA: $A880/$A882, $AAFE)
              int speed = s[0xA32F + y] = (uint8_t)(h->ascSpeed[t] & 0xFF); s[0xA309 + y] = (uint8_t)(h->ascRate[t] & 0xFF);
              unsigned q = speed ? ((unsigned)dom / (unsigned)speed) : 0xFFFF;   // C1/7267-727E (C1/00D7, x/0 = FFFF)
              s[0xABF6 + y] = (uint8_t)q;                                   // C1/7281-7283
              wr16(s, 0xA880, (ux * (unsigned)speed) & 0xFFFF); wr16(s, 0xA882, (uy * (unsigned)speed) & 0xFFFF);   // C1/7286-72B2 (C1/00A7)
              s[0xA355 + y] = (uint8_t)db; s[0xA5B5 + y] = (uint8_t)db; s[0xA230 + y] = ctBattleFaceTab[db];   // C1/72B7-72C4
              s[0xA38E + y] = s[0xA2B0]; s[0xA3A1 + y] = s[0xA2B2];        // C1/72C7-72D0
              s[0xA2F6 + y] = 1; s[0xA878 + y] = 0; s[0xA31C + y] = 0; s[0xA1E0 + y] = 0;   // C1/72D3-72DF
              s[0xA368 + y] = s[0xA240 + x2]; s[0xA37B + y] = s[0xA250 + x2];   // C1/72E5-72EE
              wr16(s, 0xA89E + x2, rd16(s, 0xA880)); wr16(s, 0xA8C4 + x2, rd16(s, 0xA882));   // C1/72F3-72FC
              wr16(s, 0xA8EA + x2, 0); wr16(s, 0xA910 + x2, 0);              // C1/72FF-7303
              battleLaw7313(s, s[0xA32F + x2]);                             // C1/7308-730B (`LDA $A32F,X`, X = slot * 2)
              if (tr) fprintf(stderr, "asc f%d rel=%d t%d SLIDE-MID to=(%d,%d) n=%d step=%04X/%04X AAFC=%d AAFE=%d\n",
                              h->frames, rel, t, gx, gy, s[0xABF6 + y], rd16(s, 0xA89E + x2), rd16(s, 0xA8C4 + x2), rd16(s, 0xAAFC), rd16(s, 0xAAFE));
            } else { int c = h->ascRole[t]; if (c < 0 || c >= 11) break;
              battleAscSlideArm(h, t, gx, gy);                              // C1/5135 (the 11/12 arm)
              { int dx = (gx - lx) & 0xFF, dy = (gy - ly) & 0xFF;             // C1/65BA's `STA $AAFE`: the dominant distance
                if (dx & 0x80) dx = (-dx) & 0xFF; if (dy & 0x80) dy = (-dy) & 0xFF;
                s[0xAAFE] = (uint8_t)((dx >= dy) ? dx : dy); }
              s[0xA337 + c] = 0;                                            // C1/7235
              battleLaw7313(s, h->ascSpeed[t] & 0xFF);                      // C1/7238-723B (`LDA $A324,X`)
              if (tr) fprintf(stderr, "asc f%d rel=%d t%d SLIDE-MID cmb%d to=(%d,%d) n=%d AAFC=%d AAFE=%d\n",
                              h->frames, rel, t, c, gx, gy, h->ascMvN[t], rd16(s, 0xAAFC), rd16(s, 0xAAFE));
            } }
          break; }
        case 0xD7: {                                                // D7 nn tt: store the point nn steps toward resolve(tt) (C1/740B)
          // C1/740B: $8E = nn, resolve(tt) -> $A2B0/$A2B2; the position of the combatant (track 4: nothing, C1/7445) or the scratch
          // object; C1/7468: C1/65BA (unit steps $A880/$A882, |dx| $DE, |dy| $E0, $8C = the Y-dominant flag, $AAFE = the
          // dominant), nn >= the dominant distance -> $5D9E/$5D9F = 0, else $80/$82 += the steps nn times (an 8-bit `DEC $8E /
          // BNE`: nn = 0 runs 256) and $5D9E/$5D9F = the position + the high bytes. C1/7463 `LDA #03`: advance 3.
          { uint8_t* s = h->mem; int gx, gy;
            if (t == 4) break;
            if (!battleAscResolve(h, t, a2, &gx, &gy)) { if (tr) fprintf(stderr, "asc f%d rel=%d t%d D7 tt=%02X unresolved -- inert\n", h->frames, rel, t, a2); break; }
            s[0xA2B0] = (uint8_t)gx; s[0xA2B2] = (uint8_t)gy;
            int lx, ly; battleAscGetPos(h, t, &lx, &ly); lx &= 0xFF; ly &= 0xFF;
            unsigned ux, uy; battleLaw65BA(s, lx, ly, gx & 0xFF, gy & 0xFF, &ux, &uy);   // C1/7468
            int dx = (gx - lx) & 0xFF, dy = (gy - ly) & 0xFF;
            if (dx & 0x80) dx = (-dx) & 0xFF; if (dy & 0x80) dy = (-dy) & 0xFF;
            int dom = (dx >= dy) ? dx : dy;                                 // $8C clear -> $DE, set -> $E0
            if (a1 >= dom) { s[0x5D9E] = 0; s[0x5D9F] = 0; }                // C1/746F-7483
            else { unsigned ax = 0, ay = 0; int n = a1;
              do { ax = (ax + ux) & 0xFFFF; ay = (ay + uy) & 0xFFFF; n = (n - 1) & 0xFF; } while (n);   // C1/748B-74A1
              s[0x5D9E] = (uint8_t)(lx + (ax >> 8)); s[0x5D9F] = (uint8_t)(ly + (ay >> 8)); }   // C1/74A3-74B0
            if (tr) fprintf(stderr, "asc f%d rel=%d t%d STORE-ALONG nn=%d tt=%02X from=(%d,%d) to=(%d,%d) -> (%d,%d)\n",
                            h->frames, rel, t, a1, a2, lx, ly, gx & 0xFF, gy & 0xFF, s[0x5D9E], s[0x5D9F]); }
          break; }
        case 0xD4: case 0xD5: case 0xD6: {                          // wait for the move (C1/7349 / C1/73AD / C1/7364)
          // D4 / D5 first spend the 16-bit timer $AAFC / $AAFE (park, C1/73A3), then fall into D6: an effect track
          // (`$A010 >= 8`, C1/738E) holds `$A342,X` = 1 until `$A1E0,X`; a combatant track (C1/7373) holds `$A337,X` =
          // 1 until `$A19D,X`; done -> both cleared, advance 1 (C1/73A8). The port sets $A19D when a combatant's own
          // mover fields run out. battle_effect_orbit.md.
          { uint8_t* s = h->mem;
            if (op != 0xD6) { int lo = (op == 0xD4) ? 0xAAFC : 0xAAFE; int v = s[lo] | (s[lo + 1] << 8);
              if (v) { v--; s[lo] = (uint8_t)v; s[lo + 1] = (uint8_t)(v >> 8); adv = 0; isFree = 0; break; } }
            if (t >= 8) { int y = t - 8;
              s[0xA342 + y] = 1;                                        // C1/7391-7393
              if (!s[0xA1E0 + y]) { adv = 0; isFree = 0; break; }        // C1/7396-7399 -> C1/73A3
              s[0xA342 + y] = 0; s[0xA1E0 + y] = 0;                     // C1/739B-739E
              if (tr) fprintf(stderr, "asc f%d rel=%d t%d WAIT-MOVE done (slot %d at %d,%d) op=%02X ip=%04X len=%d\n", h->frames, rel, t, y, s[0xA240 + 2 * y], s[0xA250 + 2 * y], op, ip & 0xFFFF, len);
            } else if (t != 4) {                                      // C1/736D `CMP #04 / BNE`: track 4 has no mover -> C1/738C, done
              int c = h->ascRole[t];
              if (c >= 0 && c < 11) s[0xA337 + c] = 1;                  // C1/7378-737A: the combatant stays live for CF/EFAF
              int busy = h->ascMvN[t] > 0 || h->ascFwdN[t] > 0 || h->ascHopOn[t]
                      || (c >= 0 && c < 11 && (s[0xA86D + c] == 3 || s[0xA86D + c] == 4 || s[0xA86D + c] == 5 || s[0xA86D + c] == 7)
                          && !s[0xA19D + c]);                       // C1/737D-7380: modes 3/4/5/7 keep $A19D themselves
              if (busy) { adv = 0; isFree = 0; break; }                 // -> C1/73A3
              if (c >= 0 && c < 11) { s[0xA337 + c] = 0; s[0xA19D + c] = 0; }   // C1/7382-7385
            }
            isFree = 0; }                                             // C1/73A8: advance 1, no INC $A00F
          break; }
        case 0x22:                                                  // `22 xx yy`: wait until $5D80[xx] == yy (C1/572C)
          // `INY / LDA [$E6],Y / TAX / INY / LDA $5D80,X / CMP [$E6],Y / BEQ +5 / TDC / BRA tail` -- unequal: A = 0
          // and no INC $A00F, so the IP stays and the frame is spent; equal: `INC $A00F / LDA #03`, free, advance 3.
          // (The run-off script parks here on $5D9B, the flag the bank-D1 program runner clears when it ends.)
          if (h->mem[0x5D80 + a1] != a2) { isFree = 0; adv = 0; }
          break;
        case 0x80:                                                  // C1/621B: nn = a1 & 0F operand bytes -> $53.., JSL CD/001B
          // `INY / LDA [$E6],Y / AND #0F / STA $80` then `LDA [$E6],Y / STA $53,X / INY / INX / DEC $80 / BNE`: the count byte
          // itself lands in $53 (its high nibble picks D1/F67A's handler) and the next n-1 bytes in $54.. -- the handlers read
          // them there, so bytes past a short request are the previous request's (kept in the WRAM as the ROM keeps them).
          { uint8_t arg[16]; int n = a1 & 0x0F;
            for (int i = 0; i < n && ip + 1 + i < (uint32_t)romLen; i++) { arg[i] = CtRomByte(rom, 0x400000L, (long)(ip + 1 + i)); h->mem[0x53 + i] = arg[i]; }
            battleFxPalStage(h, arg, n); }
          break;
        case 0x2D: h->mem[0xCFFF] = 1; break;                       // C1/58DE `LDA #01 / STA $CFFF` (costs: no INC $A00F)
        case 0x2E: h->mem[0xCFFF] = 0; break;                       // C1/58E4 `STZ $CFFF` -- the effect lock D1/F426 reads
        case 0x34: h->mem[0x5D80 + a1]++; break;                    // `34 xx`: INC $5D80,X (C1/5931; free)
        case 0x20: h->ascPause[t] = a1; break;                      // pause a1 frames (C1/5714 STA $5DFD,X)
        // The two script counters live in the $5D80 file itself -- $5D9D = $5D80[0x1D] (the rendezvous) and
        // $5D9C = $5D80[0x1C] -- so a `30 1D ..` or `34 1C` touches the same bytes these ops wait on.
        case 0x24:                                                  // wait until $5D9D == a1 (C1/5756)
          if (h->mem[0x5D9D] == a1) isFree = 1;                     //   satisfied -> INC $A00F, fall through
          else { isFree = 0; adv = 0; }                             //   else re-run this same op next frame
          break;
        case 0x23:                                                  // wait until $5D9C == a1 (C1/5743: `CMP $5D9C /
          if (h->mem[0x5D9C] == a1) isFree = 1;                     //   BEQ` -> INC $A00F, advance 2; else A = 0)
          else { isFree = 0; adv = 0; }                             //   (X-Strike's victim track `23 02` waits for
          break;                                                    //   both attackers' `35`.)
        case 0x35: h->mem[0x5D9C]++; break;                         // INC $5D9C (C1/5940, free)
        case 0x36: h->mem[0x5D9D]++; break;                         // INC $5D9D (C1/594B)
        case 0x37: h->mem[0x5D80 + a1]--; break;                    // `37 xx`: DEC $5D80,X (C1/5956; free) -- ends a 6C
                                                                    //   blink on $5D80 (action 76's track 8 `37 00`)
        case 0x38: h->mem[0x5D9C]--; break;                         // DEC $5D9C (C1/5965, free)
        case 0x39: h->mem[0x5D9D]--; break;                         // DEC $5D9D (C1/5970)
        case 0x42: if (a1 < 0x40) h->mem[0x5D80 + a1] = h->mem[0x5D9C]; break;   // `42 xx`: $5D80[xx] := $5D9C (C1/59FA)
        // The three literal stores. `32 nn` sets the rendezvous outright: GATO's song (CD/61F0[0x10] = CD/9EDA)
        // opens track 0 with `24 05 | 3D 00 | 30 1B 01 | 32 0A`, and tracks 3 and 4 wait on 0x0A (`24 0A | 02 09 |
        // 78 AA | ...`), where the song's sound (id 0xAA) and the victim's flinch (anim 9) live.
        case 0x30:                                                  // `30 xx yy`: $5D80[xx] := yy (C1/58EC)
          if (a1 < 0x40) h->mem[0x5D80 + a1] = a2;
          break;
        case 0x32: h->mem[0x5D9D] = (uint8_t)a1; break;             // `32 nn`: $5D9D := nn (C1/590C)
        // `3D..40 tt` / `45..46 tt` = C1/59B9: resolve(tt) (C1/762E) stored as a point at $5DA0[k*2], k = op-3D (or
        // op-41 from 45 on).
        case 0x81: case 0x82: case 0x83: case 0x84: case 0x47: case 0x48:   // C1/623C: bind point k to tt
          h->mem[0xA4E8 + ((op >= 0x81) ? op - 0x81 : op - 0x43)] = (uint8_t)(a1 + 1);   //   ($A4E8[k] = tt + 1)
          break;
        case 0x3D: case 0x3E: case 0x3F: case 0x40: case 0x45: case 0x46: {
          int k = (op >= 0x45) ? op - 0x41 : op - 0x3D;
          if (battleAscResolve(h, t, a1, &gx, &gy)) { h->mem[0x5DA0 + k * 2] = (uint8_t)gx; h->mem[0x5DA1 + k * 2] = (uint8_t)gy; }
          break; }
        case 0x08: case 0x09: case 0x0A: case 0x0B:
        case 0x0C: case 0x0D: case 0x0E: case 0x0F: {                // speed (C1/4F54)
          // The speed opcode sets two halves (C1/4F54, X = $9895 - 8): the step CC/F4BC[X] into $A324,Y | $A32F,Y and
          // the rate divider CC/F5BC[X] into $A2FE,Y | $A309,Y (a combatant, Y = $A014[track] | an effect object, Y =
          // $A2B6; the `== 4` arm loops every victim). Ops 08..0F = 0.25 0.5 1 2 4 8 16 32 px per frame; the divider
          // gates every mover mode (CF/EFC2 / CF/EFF2). battle_enemy_anim_script.md.
          long sp = ROM_ANIM_SPEED_TBL + (long)(op - 8);
          long rt = ROM_ANIM_RATE_TBL  + (long)(op - 8);
          h->ascSpeed[t] = (sp < romLen && CtRomByte(rom, 0x400000L, (long)(sp)) > 0) ? CtRomByte(rom, 0x400000L, (long)(sp)) : 1;
          h->ascRate[t]  = (rt < romLen && CtRomByte(rom, 0x400000L, (long)(rt)) > 0) ? CtRomByte(rom, 0x400000L, (long)(rt)) : 1;
          { uint8_t st = (uint8_t)(sp < romLen ? CtRomByte(rom, 0x400000L, (long)(sp)) : 1), ra = (uint8_t)(rt < romLen ? CtRomByte(rom, 0x400000L, (long)(rt)) : 1);
            if (t >= 8) { h->mem[0xA309 + t - 8] = ra; h->mem[0xA32F + t - 8] = st; }   // C1/4FAC-4FB7 (the object)
            else { int cs[11], nc = battleAscCmbs(h, t, cs);                            // C1/4F6B-4F76 (the combatant,
              for (int i = 0; i < nc; i++) { h->mem[0xA2FE + cs[i]] = ra; h->mem[0xA324 + cs[i]] = st; } } }   // track 4: each)
          break; }
        case 0x07: {                                                 // 07: the combatant's own speed (C1/4F1A)
          // `$A324,X = $98BF,X / $A2FE,X = $973F,X` for the track's combatant ($A014[track]; track 4 loops its $A018
          // list, an effect object is left alone), then `LDA #01 / JMP C1/75BB` -- the frame is spent. The pair is the
          // staging's (a PC seat: CC/E3DE-E3EC; an enemy: CC/EBCC-EBE0), held as mvPhaseStep / mvSegPeriod.
          // battle_pc_physical_script.md.
          int c = (t < 8) ? h->ascRole[t] : -1;
          if (c >= 0 && c < 11) {
            h->ascSpeed[t] = (c < 3) ? 2 : BT_MVPHASESTEP(h, c - 3);
            h->ascRate[t]  = (c < 3) ? 1 : BT_MVSEGPERIOD(h, c - 3);
          }
          { int cs[11], nc = (t < 8) ? battleAscCmbs(h, t, cs) : 0;
            for (int i = 0; i < nc; i++) { int k = cs[i];
              h->mem[0xA324 + k] = (uint8_t)((k < 3) ? 2 : BT_MVPHASESTEP(h, k - 3));
              h->mem[0xA2FE + k] = (uint8_t)((k < 3) ? 1 : BT_MVSEGPERIOD(h, k - 3)); } }
          break; }
        case 0x33:                                                   // store resolve(a1) -> $5D9E/$5D9F
          if (battleAscResolve(h, t, a1, &gx, &gy)) { h->mem[0x5D80 + 0x1E] = gx; h->mem[0x5D80 + 0x1F] = gy; }
          break;
        // ---- the combatant flags (disasm/notes/battle_asc_ops_orbit_shake_offsets.md sec. 1, 4) ----
        case 0x27: case 0x28: {                                      // $A5CD bit 0: the always-in-front render entry
          int cs[11], nc = battleAscCmbs(h, t, cs), v = (op == 0x27);  // (C1/5806 / C1/5840; bit 7, the loader's, kept)
          for (int i = 0; i < nc; i++) h->mem[0xA5CD + cs[i]] = (uint8_t)((h->mem[0xA5CD + cs[i]] & 0x80) | v);
          break; }
        case 0x29: case 0x2A: {                                      // $9FF7: hidden (no cells, shadow, afterimage) --
          int v = (op == 0x29);                                      //   the whole byte on a role (C1/5844 / C1/5879),
          if (t < 4) { int c = h->ascRole[t]; if (c >= 0 && c < 11) h->mem[0x9FF7 + c] = (uint8_t)v; }   //   bit 0 on the
          else if (t == 4) { int cs[11], nc = battleAscCmbs(h, t, cs);                                     //   list's
            for (int i = 0; i < nc; i++) h->mem[0x9FF7 + cs[i]] = (uint8_t)((h->mem[0x9FF7 + cs[i]] & 0x80) | v); }
          break; }
        // `5E` / `5D`: $9FF7 bit 7 set / cleared -- hidden and out of the target lists and body collisions, and back.
        // C1/5D12 `LDA #80 / STA $8E / BRA 5CF3`, C1/5CF1 `STZ $8E`; 5CF3: `$9FF7,X = ($9FF7,X & 7F) | $8E` for the track's
        // combatant, tracks 0-3 only (`CMP #08 / BCS`, `CMP #04 / BCS`), then `LDA #01 / JMP C1/75BB`: the frame is spent.
        // (E.g. action 7D's summoned guard, CD/D235 `1B 00 / 06 00 / 06 03 / 5D / 2A`: in sight from the 5D.)
        case 0x5D: case 0x5E: {
          if (t < 4) { int c = h->ascRole[t];
            if (c >= 0 && c < 11) h->mem[0x9FF7 + c] = (uint8_t)((h->mem[0x9FF7 + c] & 0x7F) | (op == 0x5E ? 0x80 : 0x00)); }   // (BIT 7, BOTH WAYS)
          break; }
        case 0x2B: {                                                 // both draw offsets to 0 (C1/587D)
          // C1/588D `STZ $A4A4,X / STZ $A4AF,X` (the list's twin C1/5895-58A0 on track 4): the main loop's stores,
          // after the frame's compose (CF/E778, the NMI's service), so the zeros reach the picture a frame later --
          // held for the compose like ops C4 / C5's step. battle_picture_lags.md.
          int cs[11], nc = battleAscCmbs(h, t, cs);
          for (int i = 0; i < nc; i++) { battleOamHopBefore(h, cs[i]);
            h->mem[0xA4A4 + cs[i]] = 0; h->mem[0xA4AF + cs[i]] = 0; battleAscOffsetMirror(h, cs[i]); }
          break; }
        // `2C`: the combatant back in the fight (C1/58AB): `INC $96F5,X / STZ $A0A8,X` -- present again and its "gone" flag
        // cleared, so the target lists (C1/2045) take it -- on `$A014[$A010]`, or the list `$A018..` (to its FF) on track 4;
        // nothing from track 8 on. Then `INC $A00F` (free). (E.g. the Guardian's Bits after their revive.)
        case 0x2C: {
          uint8_t* s = h->mem;
          if (t >= 8) break;
          if (t == 4) { for (int y = 0; y < 11 && !(s[0xA018 + y] & 0x80); y++) { int x = s[0xA018 + y]; s[0x96F5 + x]++; s[0xA0A8 + x] = 0; } }
          else { int x = s[0xA014 + t]; s[0x96F5 + x]++; s[0xA0A8 + x] = 0; }
          break; }
        case 0xC4: case 0xC5: {                                      // $A4AF toward xx by yy, parked until equal (C1/6F9A,
          int X = (op == 0xC4) ? a1 : 0, Y = (op == 0xC4) ? a2 : a1; //   C5 = C1/6FEF with xx = 0): the float and the land
          isFree = 0;
          if (t >= 8) break;                                         // C1/6FEA: an effect track advances
          if (t == 4) { int cs[11], nc = battleAscCmbs(h, t, cs), eq = 0;
            for (int i = 0; i < nc; i++) { int c = cs[i];            // C1/6FCE: the first equal target advances the op;
              if (h->mem[0xA4AF + c] == X) { eq = 1; break; }        //   the ones before it have stepped
              battleOamHopBefore(h, c);
              h->mem[0xA4AF + c] = (uint8_t)(h->mem[0xA4AF + c] + Y); battleAscOffsetMirror(h, c); }
            if (!eq) adv = 0;
            break; }
          { int c = h->ascRole[t]; if (c < 0 || c >= 11) break;
            if (h->mem[0xA4AF + c] == X) break;                      // C1/6FC4 BEQ -> C1/6FEA: advance
            battleOamHopBefore(h, c);                                // (the main loop's store: the mirror's a frame later)
            h->mem[0xA4AF + c] = (uint8_t)(h->mem[0xA4AF + c] + Y); battleAscOffsetMirror(h, c); adv = 0; }
          break; }
        case 0xD8: {                                                 // `D8 xx yy zz`: the shake (C1/74B4 -> mover mode 6)
          int a3 = (ip + 3 < (uint32_t)romLen) ? CtRomByte(rom, 0x400000L, (long)(ip + 3)) : 0;
          int cs[11], nc = battleAscCmbs(h, t, cs);
          for (int i = 0; i < nc; i++) { int c = cs[i]; uint8_t* s = h->mem;
            s[0xAB1E + c] = (uint8_t)a1; s[0xAB34 + c] = (uint8_t)a2; s[0xAB13 + c] = (uint8_t)(a3 + 1);
            s[0xAB29 + c] = 1; s[0xAB3F + c] = 1; s[0xA2FE + c] = 1; s[0xA2EB + c] = 1; s[0xA86D + c] = 6; s[0xA337 + c] = 1; }
          isFree = 0;
          break; }
        case 0x75: {                                                 // `75 nn`: a heading copied (C1/6093, free)
          uint8_t* s = h->mem;
          int src = (a1 < 0x0A) ? s[(0xA5AA + s[0xA014 + a1]) & 0xFFFF] : s[0xA5B5 + a1 - 0x0A];
          if (t >= 8) { s[0xA5B5 + t - 8] = (uint8_t)src; h->ascHead[t] = src; }
          else if (t == 4) { for (int i = 0; i < 11; i++) { int c = s[0xA015 + i]; if (c & 0x80) break;   // C1/60C6: from
              s[0xA5AA + c] = (uint8_t)src;                                                            //   $A015 (literal)
              for (int k = 0; k < 16; k++) if (h->ascRole[k] == c) h->ascHead[k] = src; } }
          else { int c = h->ascRole[t]; if (c >= 0 && c < 11) { s[0xA5AA + c] = (uint8_t)src;
              for (int k = 0; k < 16; k++) if (h->ascRole[k] == c) h->ascHead[k] = src; } }
          break; }
        case 0x19: {                                                 // `19 xx yy`: teleport to a literal point (C1/5611)
          if (t == 4) battleAscTeleportList(h, a1, a2);                 // (C1/563B: the list)
          else { if (t < 8) battleAscFootMark(h, h->ascRole[t]); battleFxPosScriptMark(h, t); battleAscSetPos(h, t, a1, a2);
            if (t >= 8) { h->mem[0xA241 + 2 * (t - 8)] = 0; h->mem[0xA251 + 2 * (t - 8)] = 0; }
            else { int c = h->ascRole[t]; if (c >= 0 && c < 11) { h->mem[0x1D0C + c] = (uint8_t)a1; h->mem[0x1D23 + c] = (uint8_t)a2; } } }
          isFree = 0;
          break; }
        case 0x25: {                                                 // `25 nn`: end the track unless target nn exists
          if (h->mem[0xA018 + a1] & 0x80) { h->ascLive[t] = 0; adv = 0; isFree = 0;   // C1/577A JMP C1/4CF0
            if (tr) fprintf(stderr, "asc f%d rel=%d t%d track-end (25 %02X: no target)\n", h->frames, rel, t, a1); }
          break; }
        case 0x6B: {                                                 // `6B xx`: OBJ palette 4 rotates every xx frames (C1/5EDF)
          uint8_t* s = h->mem;
          s[0xAB4B] = (uint8_t)a1; s[0xAB4A] = 1; s[0xAB4E] = 1;
          if (s[0x99D2]) for (int i = 0; i < 11; i++) { int y = s[0xA017 + i]; if (y & 0x80) break;   // C1/5EED: the arena
              if (s[0xA08C + y] && BT_OBJPAL(h, y) == 0x08) { s[0xA08B]++; break; } }                     //   rotates too
          isFree = 0;
          break; }
        case 0x43: {                                                 // `43 tt xx yy`: the stored point := resolve(tt) + (xx, yy)
          // C1/5A0C: `$80 = tt`, `$5D9E = xx`, `$5D9F = yy`, `JSR C1/762E` (-> $A2B0/$A2B2), then `CLC / LDA $A2B0 / ADC $5D9E /
          // STA $5D9E` and the same for Y -- 8-bit adds; `INC $A00F` (free), advance 4.
          int a3 = (ip + 3 < (uint32_t)romLen) ? CtRomByte(rom, 0x400000L, (long)(ip + 3)) : 0;
          h->mem[0x5D9E] = (uint8_t)a2; h->mem[0x5D9F] = (uint8_t)a3;
          if (battleAscResolve(h, t, a1, &gx, &gy)) {
            h->mem[0x5D9E] = (uint8_t)(gx + a2); h->mem[0x5D9F] = (uint8_t)(gy + a3);
          }
          if (tr) fprintf(stderr, "asc f%d rel=%d t%d STORE-OFFSET tt=%02X (%d,%d)+(%d,%d) -> (%d,%d)\n", h->frames, rel, t, a1,
                          h->mem[0xA2B0], h->mem[0xA2B2], battleS8(a2), battleS8(a3), h->mem[0x5D9E], h->mem[0x5D9F]);
          break; }
        case 0x4A: {                                                 // `4A`: swap $5D9C and $5D9D (C1/5A99, free, advance 1)
          uint8_t v = h->mem[0x5D9C]; h->mem[0x5D9C] = h->mem[0x5D9D]; h->mem[0x5D9D] = v;
          break; }
        case 0x41:                                                   // $5D80[a2] := $5D80[a1] (C1/59E4)
          if (a1 < 0x40 && a2 < 0x40) h->mem[0x5D80 + a2] = h->mem[0x5D80 + a1];
          break;
        case 0x49:                                                   // $5D80[a1] += a2, saturating (C1/5A70)
          if (a1 < 0x40) { int v = h->mem[0x5D80 + a1] + battleS8(a2);
                           h->mem[0x5D80 + a1] = (v < 0) ? 0 : (v > 255) ? 255 : v; }
          break;
        case 0x1B:                                                   // teleport to resolve(a1) (C1/567D)
          if (t == 4 && battleAscResolve(h, t, a1, &gx, &gy)) { battleAscTeleportList(h, gx, gy); break; }   // (C1/563B: the list)
          if (battleAscResolve(h, t, a1, &gx, &gy)) { if (t < 8) battleAscFootMark(h, h->ascRole[t]); battleFxPosScriptMark(h, t); battleAscSetPos(h, t, gx, gy);
            if (t >= 8) { h->mem[0xA241 + 2 * (t - 8)] = 0; h->mem[0xA251 + 2 * (t - 8)] = 0; }   // C1/565C, C1/5664
            }
          break;
        // ---- The links. 1C rr (C1/5694, an effect track only): $A437[$A2B6] = $A014[rr] for rr < 9, else (rr - 9) | 40 --
        // the object then takes that combatant's (or object's) point every frame (CF/ECC2). 1D kk (C1/56BB): $A437[kk] = FF.
        // Both free, two bytes.
        case 0x1C:
          if (t >= 8) h->mem[0xA437 + (t - 8)] = (uint8_t)((a1 < 9) ? (h->ascRole[a1] < 0 ? 0xFF : h->ascRole[a1]) : (((a1 - 9) & 0xFF) | 0x40));
          isFree = 1;
          break;
        case 0x1D:
          if (a1 < 8) h->mem[0xA437 + a1] = 0xFF;
          isFree = 1;
          break;
        // ---- Point arithmetic. A script builds a point in the $5D80 file, places an effect object on it, gives it a
        // heading and drifts it (e.g. GATO's song notes, CD/9EDA tracks 8-12: `33 00 | 3A 1E 09 | 3A 1F D7 | 1A | ... |
        // 85 00 | A8 30`).
        case 0x3A:                                                   // `3A xx yy`: $5D80[xx] += yy (C1/597B)
          if (a1 < 0x40) h->mem[0x5D80 + a1] = (h->mem[0x5D80 + a1] + a2) & 0xFF;   // 8-bit ADC, wraps (unlike 0x49,
          break;                                                     //   C1/5A70, which saturates)
        case 0x1A:                                                   // teleport to the stored point (C1/566C)
          // `LDA $5D9E / STA $80 / LDA $5D9F / STA $81 / JMP C1/561F` -- the same place body ops 19 and 1B
          // end in, with the point taken from the store ($5D9E/$5D9F = $5D80[0x1E]/[0x1F]). C1/561F splits on the track
          // index -- < 8 writes the combatant's $1D0C/$1D23, >= 8 the effect object's $A240/$A250 -- as battleAscSetPos does.
          if (t == 4) { battleAscTeleportList(h, h->mem[0x5D80 + 0x1E], h->mem[0x5D80 + 0x1F]); break; }   // (C1/563B: the list)
          if (t < 8) battleAscFootMark(h, h->ascRole[t]);
          battleFxPosScriptMark(h, t);
          battleAscSetPos(h, t, h->mem[0x5D80 + 0x1E], h->mem[0x5D80 + 0x1F]);
          if (t >= 8) { h->mem[0xA241 + 2 * (t - 8)] = 0; h->mem[0xA251 + 2 * (t - 8)] = 0; }     // C1/565C, C1/5664
          break;
        case 0x44: {                                                 // 44: store the track's own position (C1/5A3E)
          // `LDA $A010 / CMP #08 / BCS`: a combatant track copies $1D0C/$1D23 of $A014[track], an effect object its
          // $A240/$A250 (slot $A2B6), into $5D9E/$5D9F -- the point op 1A teleports to -- then `LDA #01 / JMP C1/75BB`
          // (no INC $A00F: the frame is spent).
          int x, y; battleAscGetPos(h, t, &x, &y);
          h->mem[0x5D80 + 0x1E] = (uint8_t)x; h->mem[0x5D80 + 0x1F] = (uint8_t)y;
          break; }
        case 0x85:                                                   // `85 hh`: set the heading (C1/6258)
          // Same track split as every other object op (`LDA $A010 / CMP #08 / BCS`): a combatant track
          // stores the byte at `$A5AA,X` (C1/6273), an effect track at `$A5B5,$A2B6` (C1/628C). Both are
          // the heading the move-forward ops A8/A9 read (`LDA $A5AA,Y / TAX / LDA $C0F700,X`, C1/69F1); the port
          // keeps one per-track heading for both (op 0x76 writes it through the same split, C1/611B).
          h->ascHead[t] = a1 & 0xFF;
          battleAscHeadMirror(h, t);
          // ...and on track 4 the byte goes to every entry of the target list: C1/6267 `CMP #04 / BNE` -> C1/627A,
          // `STA $A5AA,Y` per `$A018,X` (tracks 5-7 take their own entry, `$A014,X`); the hit's shudder (CF/F36x) runs
          // along each heading. battle_asc_ops_orbit_shake_offsets.md.
          if (t == 4)
            for (int i = 5; i < 16 && h->ascRole[i] >= 0 && h->ascRole[i] < 11; i++) {
              h->ascHead[i] = a1 & 0xFF;
              h->mem[0xA5AA + h->ascRole[i]] = (uint8_t)a1;
            }
          break;
        case 0x11: case 0x99: case 0x9B: case 0x9D: {                // slide to the stored point
          // The same move ops with the stored point $5D9E/$5D9F as the target; the ROM shares the bodies: C1/4FD1 (op
          // 11) -> C1/4FED (op 12 past its resolve), C1/672E (op 99) -> C1/62AA (op 98's body), C1/674A (op 9B) ->
          // C1/6730. $8F is the hop's direction (CF/F149) and 99/9B's amplitude the stale $90 (battleAscHopArm); op 11
          // is mode 0, no hop. battle_tech_cyclone_choreography.md.
          int lx, ly; battleAscGetPos(h, t, &lx, &ly);
          gx = h->mem[0x5D80 + 0x1E]; gy = h->mem[0x5D80 + 0x1F];
          h->mem[0xA2B0] = (uint8_t)gx; h->mem[0xA2B2] = (uint8_t)gy;   // C1/4FD1-4FDA / C1/6730-6739: the pair, as a resolve's
          if (op == 0x9D) battleAscQuarterGoal(lx, ly, &gx, &gy);    // C1/62E4-62EF / C1/6425-6430 -> C1/6549
          battleAscSlideArm(h, t, gx, gy);
          if (op == 0x9D) h->ascMvN[t] = (h->ascMvN[t] * 4) & 0xFF;  // C1/6319-6329 / C1/645B-646B: the count x 4
          if (op == 0x11 && t >= 8) {                                // C1/50C2 `STA $A5B5,Y`: the 11/12 arm keeps the
            h->ascHead[t] = battleAtan2(lx, ly, gx, gy) & 0xFF;      //   bearing as the object's heading too
            battleAscHeadMirror(h, t); }                             //   (the byte C1/6E9A's FF-angle orbit reads back)
          if (op == 0x11) h->ascHopOn[t] = 0;
          else battleAscHopArm(h, t, lx, ly, gx, gy, h->ascScr90, op == 0x9B);
          if (tr) fprintf(stderr, "asc f%d rel=%d t%d SLIDE-STORED (%d,%d)->(%d,%d) speed=%d n=%d\n",
                          h->frames, rel, t, lx, ly, gx, gy, h->ascSpeed[t], h->ascMvN[t]);
          h->ascMvOn[t] = 1; h->ascParkLen[t] = len; adv = 0;         // parked on the op, $A3A9 := its length
          break; }
        case 0x15: {                                                 // `15 hh tt`: the homing move (C1/521C, mover mode 7)
          // Every visit runs the handler from the top (`$82 = hh`, resolve(tt) -> $A2B0/$A2B2 by C1/762E, `$8E = 3`).
          // Arm (not moving, $A337 | $A342 clear): C1/0222's bearing, the start heading into $AC11 | $AC1C, C1/53B0's
          // turn direction into $AC37 | $AC42, mode 7, the goal = the point, moving := 1, and the op parks (C1/53A6);
          // an effect object's arm also zeroes its position's high bytes (C1/534B-534E). Revisit: done ($A19D | $A1E0)
          // -> moving := 0, advance 3 (C1/53AB). Track 4 arms the whole $A018 list (C1/52A7-5330).
          // battle_asc_ops_orbit_shake_offsets.md.
          uint8_t* s = h->mem;
          isFree = 0; adv = 0;
          if (!battleAscResolve(h, t, a2, &gx, &gy)) {
            if (tr) fprintf(stderr, "asc f%d rel=%d t%d op 15 tt=%02X unresolved -- inert\n", h->frames, rel, t, a2);
            adv = 1; break;
          }
          if (t >= 8) {
            int o = t - 8, x2 = o * 2;
            if (s[0xA342 + o]) {                                     // C1/5399
              if (s[0xA1E0 + o]) { s[0xA342 + o] = 0; adv = 1;
                if (tr) fprintf(stderr, "asc f%d rel=%d t%d HOMING-end at=(%d,%d)\n", h->frames, rel, t, s[0xA240 + x2], s[0xA250 + x2]); }
              break;
            }
            int lx = s[0xA240 + x2], ly = s[0xA250 + x2];            // C1/533E-5349
            s[0xA241 + x2] = 0; s[0xA251 + x2] = 0;                  // C1/534B-534E
            int db = battleAtan2(lx, ly, gx, gy) & 0xFF;             // C1/535B
            int hd = (a1 == 0xFF) ? s[0xA5B5 + o] : a1;              // C1/535E-5364
            s[0xAC1C + o] = (uint8_t)hd;                             // C1/5367
            s[0xAC42 + o] = (uint8_t)battleOp15TurnDir(hd, db);      // C1/536C-536F
            s[0xA2F6 + o] = 1; s[0xA878 + o] = 7;                    // C1/5372-5379
            s[0xA31C + o] = 0; s[0xA1E0 + o] = 0; s[0xAC2F + o] = 0; // C1/537C-5383
            s[0xA38E + o] = (uint8_t)gx; s[0xA3A1 + o] = (uint8_t)gy;   // C1/5386-538F
            s[0xA342 + o] = 1;                                       // C1/5392-5394 (speed / rate: $A32F / $A309 as the
                                                                     //   last speed op on this slot left them, C1/4FAC)
            h->ascScrX[t] = lx; h->ascScrY[t] = ly;
            if (tr) fprintf(stderr, "asc f%d rel=%d t%d HOMING from=(%d,%d) to=(%d,%d) head=%02X bear=%02X dir=%d speed=%d\n",
                            h->frames, rel, t, lx, ly, gx, gy, hd, db, s[0xAC42 + o], s[0xA32F + o]);
            break;
          }
          { int cs[11], nc = 0;
            if (t == 4) nc = battleAscCmbs(h, t, cs);
            else if (h->ascRole[t] >= 0 && h->ascRole[t] < 11) cs[nc++] = h->ascRole[t];
            if (!nc) { adv = 1; break; }
            int i = 0;
            for (; i < nc; i++) {                                      // the arm loop (C1/5241 / C1/52AB): up to a member
              int c = cs[i];                                           //   that is already moving
              if (s[0xA337 + c]) break;
              int lx = BT_LIVEX(h, c) & 0xFF, ly = BT_LIVEY(h, c) & 0xFF;   // C1/5246-524E
              int db = battleAtan2(lx, ly, gx, gy) & 0xFF;             // C1/525A
              int hd = (a1 == 0xFF) ? s[0xA5AA + c] : a1;              // C1/525D-5263
              s[0xAC11 + c] = (uint8_t)hd;                             // C1/5266
              s[0xAC37 + c] = (uint8_t)battleOp15TurnDir(hd, db);      // C1/526B-526E
              s[0xA2EB + c] = 1; s[0xA86D + c] = 7;                    // C1/5271-5278
              s[0xA311 + c] = 0; s[0xA19D + c] = 0; s[0xAC24 + c] = 0; // C1/527B-5282
              s[0xA383 + c] = (uint8_t)gx; s[0xA396 + c] = (uint8_t)gy;   // C1/5285-528E
              s[0xA337 + c] = 1;                                       // C1/5291-5293
              s[0x1D0C + c] = (uint8_t)lx; s[0x1D23 + c] = (uint8_t)ly;
              if (tr) fprintf(stderr, "asc f%d rel=%d t%d HOMING cmb%d from=(%d,%d) to=(%d,%d) head=%02X bear=%02X dir=%d speed=%d\n",
                              h->frames, rel, t, c, lx, ly, gx, gy, hd, db, s[0xAC37 + c], s[0xA324 + c]);
            }
            if (i < nc) {                                            // the revisit (C1/5298 / C1/530E) from that member on:
              int still = 0;                                         //   done -> not moving, else counted
              for (; i < nc; i++) { int c = cs[i]; if (s[0xA19D + c]) s[0xA337 + c] = 0; else still++; }
              if (!still) adv = 1;                                   // C1/53AB: advance by $8E = 3
            }
          }
          break; }
        case 0x10: {                                                 // `10 xx yy`: op 11 with a literal point (C1/4FBF:
          int lx, ly; battleAscGetPos(h, t, &lx, &ly);               //   $A2B0/$A2B2 = xx/yy, $8E = 3, then C1/4FED)
          gx = a1; gy = a2;
          h->mem[0xA2B0] = (uint8_t)gx; h->mem[0xA2B2] = (uint8_t)gy;   // C1/4FC2 / C1/4FC8
          battleAscSlideArm(h, t, gx, gy);
          if (t >= 8) { h->ascHead[t] = battleAtan2(lx, ly, gx, gy) & 0xFF; battleAscHeadMirror(h, t); }   // C1/50C2: the bearing as its heading ($A5B5,Y)
          h->ascHopOn[t] = 0;
          if (tr) fprintf(stderr, "asc f%d rel=%d t%d SLIDE-XY (%d,%d)->(%d,%d) speed=%d n=%d\n",
                          h->frames, rel, t, lx, ly, gx, gy, h->ascSpeed[t], h->ascMvN[t]);
          h->ascMvOn[t] = 1; h->ascParkLen[t] = len; adv = 0;
          break; }
        case 0x12: case 0x98: case 0x9A: case 0x9C: {                // slide to a resolved point (C1/6743 op 9A: $8F = 1, then 98's)
          int mode = (op == 0x12) ? a1 : a2;                         //   `12 tt` / `98 mm tt`
          // C1/629E `STA $90` precedes the resolve and the track split, and a parked 98/9A re-enters this very
          // handler every frame (C1/62C0 `LDA $A337,X / BEQ` is past it) -- so it re-stores $90 each frame too.
          h->ascMv90[t] = (op == 0x12) ? -1 : a1;
          if (op != 0x12) h->ascScr90 = a1;
          if (battleAscResolve(h, t, mode, &gx, &gy)) {
            int lx, ly; battleAscGetPos(h, t, &lx, &ly);
            if (op == 0x9C) battleAscQuarterGoal(lx, ly, &gx, &gy);  // C1/62E4-62EF / C1/6425-6430 -> C1/6549
            battleAscSlideArm(h, t, gx, gy);
            if (op == 0x9C) h->ascMvN[t] = (h->ascMvN[t] * 4) & 0xFF;   // C1/6319-6329 / C1/645B-646B: the count x 4
            if (op == 0x12 && t >= 8) { h->ascHead[t] = battleAtan2(lx, ly, gx, gy) & 0xFF; battleAscHeadMirror(h, t); }   // C1/50C2
            if (op == 0x12) h->ascHopOn[t] = 0;
            else battleAscHopArm(h, t, lx, ly, gx, gy, a1, op == 0x9A);
            if (tr) fprintf(stderr, "asc f%d rel=%d t%d SLIDE (%d,%d)->(%d,%d) speed=%d n=%d\n",
                            h->frames, rel, t, lx, ly, gx, gy, h->ascSpeed[t], h->ascMvN[t]);
            // Op 12 on track 4 (C1/4FF7 `CMP #04` -> C1/5024-503F, then C1/512C): no park -- the next op runs while the mover
            // goes on. MEASURED, the rule's cartridge, playthrough leg 114, action AB: track 4's `12 2B` then `1B 2B` lands
            // at f55429 (C1:564D) with cmb9's y still stepping (CF:F07C, 40 frames); its `06 07` at f55462, the parked
            // track 3's at f55502. The port parked track 4 too: cmb9's window 40 frames late.
            if (op == 0x12 && t == 4) g_ascMvFree[t] = 1;
            else { h->ascMvOn[t] = 1; h->ascParkLen[t] = len; adv = 0; }   // parked on the op, $A3A9 := its length
            // No step on the arm frame: the first step is the mover's next tick.
          }
          break; }
        case 0x1E: {                                                 // super: a 1-deep call into bank CE
          // C1/56CC: `$A569[obj] = $E6 + 2` (the return, past the 2-byte op), `$E6 = CE/0000[ss*2]`,
          // `$E8 = #CE`, `INC $A00F`, then JMP C1/75BB with A = 0 -- so the call is free and the pointer is
          // replaced, not advanced.
          long tb = (long)ROM_CE_SUPER_TBL + (long)a1 * 2;
          if (tb + 1 < romLen) {
            h->ascRet[t] = ip + (uint32_t)len;
            h->ascIp[t]  = ROM_CE_BASE + (uint32_t)(CtRomByte(rom, 0x400000L, (long)(tb)) | (CtRomByte(rom, 0x400000L, (long)(tb + 1)) << 8));
            adv = 0;
            if (tr) fprintf(stderr, "asc f%d rel=%d t%d SUPER %02X -> CE/%04X\n",
                            h->frames, rel, t, a1, CtRomByte(rom, 0x400000L, (long)(tb)) | (CtRomByte(rom, 0x400000L, (long)(tb + 1)) << 8));
          }
          break; }
        case 0x1F:                                                   // pop back to the caller (C1/56FB)
          if (h->ascRet[t]) { h->ascIp[t] = h->ascRet[t]; h->ascRet[t] = 0; adv = 0; }
          break;
        case 0x21:                                                   // C1/5722 `LDA $5D9F / BEQ C1/56FB`: the stored point's Y
          if (h->mem[0x5D9F] == 0) {                                 //   at 0 pops back to the caller (the Ice's D7 loop exit);
            // ...through op 1F's own body, whose C1/570E `INC $A00F` makes the pop free: the caller's next op runs in the same
            // frame. (Only the other arm, C1/5727 `LDA #01 / JMP C1/75BB`, costs -- the one the handler scan reads.)
            isFree = 1;
            if (h->ascRet[t]) { h->ascIp[t] = h->ascRet[t]; h->ascRet[t] = 0; adv = 0; }   //   else `LDA #01`: advance 1
            if (tr) fprintf(stderr, "asc f%d rel=%d t%d POP-IF-ZERO ($5D9F = 0)\n", h->frames, rel, t);
          }
          break;
        case 0x72: {                                                 // set facing (C1/5FDE -> C1/75CC)
          // `72 tt`: the track's combatant's $96DB := the latch $A2B4 after the C1/75CC mode table (C1/79A1) ran on
          // tt. C1/6006 / 6029 / 604E store the latch whatever the mode, so a point mode (19-23) puts back the facing
          // the last facing mode wrote; the port keeps $A2B4 in the WRAM image. battle_enemy_anim_script.md.
          int c = h->ascRole[t], fac = -1, sx, sy;
          if ((c < 0 || c >= 11) && t < 8) break;                      // a scratch object below 8: no facing
          battleAscGetPos(h, t, &sx, &sy);                             // (an effect object: C1/6034 `$80/$81 = $A240/$A250`)
          // track 4 (C1/600E-6031): the same for every combatant of its $A018 list, each from its own place ($1D0C/$1D23,X)
          if (t == 4) {
            for (int y = 0; y < 11 && !(h->mem[0xA018 + y] & 0x80); y++) {
              int x = h->mem[0xA018 + y];
              if (x >= 11) continue;
              int lf = battleAscFaceMode(h, a1, BT_LIVEX(h, x), BT_LIVEY(h, x));
              if (lf >= 0) battleAscSetFacing(h, x, lf);
              if (tr) fprintf(stderr, "asc f%d rel=%d t%d FACE cmb%d (list) mode=%02X -> %d\n", h->frames, rel, t, x, a1, lf);
            }
            break;
          }
          fac = battleAscFaceMode(h, a1, sx, sy);
          if (t >= 8) {                                                // C1/604B-6051: `$A230,X = $A2B4`
            if (fac >= 0) h->mem[0xA230 + (t - 8)] = (uint8_t)fac;
            if (tr) fprintf(stderr, "asc f%d rel=%d t%d FACE obj%d mode=%02X -> %d\n", h->frames, rel, t, t - 8, a1, fac);
          } else if (fac >= 0) {
            battleAscSetFacing(h, c, fac);
            if (tr) fprintf(stderr, "asc f%d rel=%d t%d FACE cmb%d mode=%02X -> %d\n", h->frames, rel, t, c, a1, fac);
          } else if (tr) fprintf(stderr, "asc f%d rel=%d t%d FACE mode=%02X inert\n", h->frames, rel, t, a1);
          break; }
        case 0x76: {                                                 // heading := atan2(res(a1), res(a2))
          int ax, ay, bx, by;                                        //   (C1/60E6 -> C1/0222 -> $A5AA,X)
          if (battleAscResolve(h, t, a1, &ax, &ay) && battleAscResolve(h, t, a2, &bx, &by)) {
            h->ascHead[t] = battleAtan2(ax, ay, bx, by) & 0xFF;
            battleAscHeadMirror(h, t);
          }
          break; }
        // `77 dd` (C1/6154): the heading += dd -- the track's combatant's $A5AA, track 4's $A015 list, an effect object's
        // $A5B5 (C1/618A-6193); free, two bytes. The next drift's arm stamps the new facing (C1/6AB2).
        case 0x77:
          h->ascHead[t] = (h->ascHead[t] + a1) & 0xFF;
          battleAscHeadMirror(h, t);
          break;
        case 0x78: case 0x79: {                                      // sound, centre pan (C1/619E)
          uint8_t cmd = (uint8_t)(0x18 + (op - 0x78));               //   cmd = $9895 - #78 + #18
          battleSfxPostScript(h, cmd, (uint8_t)a1, 0x80);            //   id = the script operand, pan #80
          if (getenv("CT_BATTLE_TRACE"))
            fprintf(stderr, "battlesfx f%d rel=%d op%02X track=%d cmd=%02X id=%02X pan=80\n",
                    h->frames, rel, op, t, cmd, a1);
          break; }
        case 0x7A: case 0x7B: {                                      // sound, resolved pan (C1/61C1)
          uint8_t cmd = (uint8_t)(0x18 + (op - 0x7A));
          int pan = 0x80;
          if (battleAscResolve(h, t, a2, &gx, &gy)) pan = gx & 0xFF;    //   pan = $A2B0 = the point's X
          battleSfxPostScript(h, cmd, (uint8_t)a1, (uint8_t)pan);
          if (getenv("CT_BATTLE_TRACE"))
            fprintf(stderr, "battlesfx f%d rel=%d op%02X track=%d cmd=%02X id=%02X pan=%02X\n",
                    h->frames, rel, op, t, cmd, a1, pan);
          break; }
        // `A4 rr dd` (C1/691B) arms the afterimage, `A5` (C1/69BA `STZ $8F / JMP C1/692B`) clears it, for the track's
        // combatant ($A014,X) or every member of the $A018 list (tracks 8 and up do nothing, C1/692E): $AB67 = rr,
        // $AB7D = dd, $AB72 = $AB88 = 1, the history slots = $1D0C / $1D23 now, $A192 = $8F (3 on, 0 off).
        // battle_afterimage.md.
        case 0xA4: case 0xA5: {
          uint8_t* s = h->mem;
          if (op == 0xA4) { s[0x80] = (uint8_t)a1; s[0x81] = (uint8_t)a2; }   // C1/691C-6923
          int on = (op == 0xA4) ? 3 : 0;                             // C1/6925 / C1/69BE: $8F
          int list[12], n = 0;
          // ($A014,X is the port's h->ascRole[X]: roles 0-2 the actors, 3 the target $A017, 4.. the rest of the list $A018..)
          if (t < 4) list[n++] = h->ascRole[t];                      // C1/6935-693D
          else if (t < 8)                                            // C1/6975-69B3
            for (int y = 0; 4 + y < 16 && h->ascRole[4 + y] >= 0; y++) list[n++] = h->ascRole[4 + y];
          for (int k = 0; k < n; k++) {
            int x = list[k];
            if (x < 0 || x > 10) continue;
            s[0xAB67 + x] = s[0x80]; s[0xAB7D + x] = s[0x81];         // C1/6940-6945
            s[0xAB72 + x] = 1; s[0xAB88 + x] = 1;                     // C1/6948-694D
            s[0xAB93 + x] = s[0xABA9 + x] = s[0xABBF + x] = s[0xABD5 + x] = s[0x1D0C + x];   // C1/6950-695C
            s[0xAB9E + x] = s[0xABB4 + x] = s[0xABCA + x] = s[0xABE0 + x] = s[0x1D23 + x];   // C1/695F-696B
            s[0xA192 + x] = (uint8_t)on;                              // C1/696E-6970
          }
          if (getenv("CT_BATTLE_TRACE"))
            fprintf(stderr, "asc f%d rel=%d t%d %s afterimage rec=%d draw=%d n=%d\n", h->frames, rel, t, op == 0xA4 ? "A4" : "A5",
                    s[0x80], s[0x81], n);
          break; }
        case 0xA2:                                                   // walk forward until the arena stops it (C1/6751)
          // Not ported: track 4's arm (C1/67E2-6880) walks every member of the $A018 list at once, each with its own
          // $A337 -- per-combatant state these per-track fields do not have. It is traced and skipped.
          if (t == 4) { battleAiTraceUnknown(h, "anim-op-A2-track4", (uint8_t)op); break; }
          /* fall through */
        case 0xA8: case 0xA9: {                                      // move forward along the stored heading
          // C1/69C3 / C1/6AF0: `$A639[obj] = dd` (the pass count), `$A34A[obj] = $A5AA[obj]` (the heading op
          // 0x76 stored), `$A35D/$A370[obj]` latch the start, `$A337[obj] = 1` = moving. The travel is the polar
          // mover (CF/F9C2: pos = base + trigMul(bearing, phase)), the phase advancing by the op-08..0F speed once
          // per pass (battleAscFwdService).
          int lx, ly; battleAscGetPos(h, t, &lx, &ly);
          h->ascFwdX[t] = lx; h->ascFwdY[t] = ly;                    // $A35D/$A370 := the live position
          h->ascFwdN[t] = (op == 0xA2) ? 0xFF : a1;                  // $A639 := dd (A2: FF, C1/6796 `DEC A`)
          h->ascFwdAcc[t] = 0; h->ascFwdDone[t] = 0;                 // $A311 := 0, $A19D := 0
          h->ascFwdOp[t] = op;
          h->ascDiv[t] = 1;                                          // C1/6AB5 / C1/6C73: `LDA #01 / STA $A2F6,Y`
          // The arm also stamps the object's facing from the heading (C1/69F1 / C1/6B1E:
          // `LDA $A5AA,Y / TAX / LDA $C0F700,X / STA $96DB,Y`).
          { int c2 = h->ascRole[t];
            if (c2 >= 0 && c2 < 11) battleAscSetFacing(h, c2, ctBattleFaceTab[h->ascHead[t] & 0xFF]);
            if (t < 8 && c2 >= 0 && c2 < 11) h->mem[0xA34A + c2] = (uint8_t)h->ascHead[t]; }   // C1/69EA-69ED `$A34A,Y = $A5AA,Y`
          if (t >= 8) {                                              // the effect arm C1/6AA7-6AB2 / C1/6C65-6C70:
            int o = t - 8; uint8_t* s = h->mem;
            s[0xA355 + o] = (uint8_t)h->ascHead[t];                  //   `$A355,Y = $A5B5,Y`, `$A230,Y = C0:F700[..]`
            s[0xA230 + o] = ctBattleFaceTab[h->ascHead[t] & 0xFF];
            s[0xA644 + o] = (uint8_t)h->ascFwdN[t];                  //   C1/6AA1-6AA4 / C1/68AC-68AD (A2: FF)
            s[0xA2F6 + o] = 1; s[0xA878 + o] = 2;                    //   C1/6AB5-6ABB
            s[0xA31C + o] = 0; s[0xA1E0 + o] = 0;                    //   C1/6ABE-6AC2
            s[0xA368 + o] = s[0xA240 + 2 * o]; s[0xA37B + o] = s[0xA250 + 2 * o];   // C1/6AC5-6AD1
            s[0xA342 + o] = 1;                                       //   C1/6AD4-6AD6 (the tick itself is the track's:
          }                                                          //   battleAscMoverFrame, battleAscFwdService)
          if (tr) fprintf(stderr, "asc f%d rel=%d t%d FWD%s n=%d speed=%d rate=%d head=%02X from=(%d,%d)\n",
                          h->frames, rel, t, op == 0xA2 ? "-A2" : "", h->ascFwdN[t], h->ascSpeed[t], h->ascRate[t],
                          h->ascHead[t], lx, ly);
          if (op != 0xA8) battleAscA9Revisit(h, t, rel, tr);          // C1/6B43 BRA -> 6B46 / A2's fall into C1/679A,
                                                                     //   C1/68BF: the arm's own visit
          if (h->ascFwdN[t] > 0) { h->ascParkLen[t] = len; adv = 0; h->ascFwdOn[t] = 1; }   // parked on the op (C1/6A27 ->
          else if (t >= 8) h->mem[0xA342 + (t - 8)] = 0;             //   C1/6AE6 `LDA #00`); stopped at once: C1/6CE4
          break; }
        // ---- playAnim: the C1/4D08 body with a mode and an "already armed" latch -- 02 C1/4D04 (loop, no park), 03
        // C1/4E22 (one-shot, latch $A145, waits for $A124 = 0), 04/05/06 C1/4EA2 ($A150 = 1: one pose, then release),
        // 26 C1/577D ($A150 = nn). Tracks 0-3 arm their own combatant ($A014,X, C1/4D1B), track 4 every member of the
        // $A018 list (C1/4D79); the parking wrappers latch and hold $A018[0] alone
        // (disasm/notes/battle_playanim_list.md).
        case 0x02: {                                                 // loop (C1/4D04): arm and move on
          if (t >= 8) { battleFxObjArm(h, t - 8, a1, 2); isFree = 1; break; }   // C1/4DDF, then C1/4E19 INC $A00F
          for (int i = t; i < 16; i++) {
            int c = h->ascRole[i];
            if (c < 0) break;
            if (c < 11) battleAscPoseArm(h, c, a1, 2);
            if (t != 4) break;
          }
          break; }
        case 0x03: case 0x04: case 0x05: case 0x06: case 0x26: {     // the parking variants
          // The static walk cannot decide these: it follows C1/4E22 -> C1/4D08 -> the mode-2 tail
          // `JMP C1/4E19` and finds that INC, but at runtime `$8E == 1` takes the `BEQ -> RTS` at C1/4D73
          // instead. So the flag is set here, from the branch the mode actually takes.
          isFree = 0;
          if (t >= 8) {                                              // an effect object (o = $A2B6)
            // 03 (C1/4E78): latch $A1C0; the first visit arms mode 1 and shows the object (C1/5FC3 INC $A1D8),
            //   staying; later visits stay while $A1A8 is set, then clear the latch, hide it and advance 2.
            // 04-06 (C1/4EF7) / 26 (C1/57E1): latch $A1C8 (INC / := nn); the first visit arms (mode 1 / mode 2) and
            //   stays -- the latch makes CC/F2A9 switch the object off at its first record; then as 03, no hide.
            uint8_t* m = h->mem; int o = t - 8;
            if (op == 0x03) {
              if (!m[0xA1C0 + o]) { m[0xA1C0 + o]++; battleFxObjArm(h, o, a1, 1); m[0xA1D8 + o]++; adv = 0; }
              else if (m[0xA1A8 + o]) adv = 0;
              else { m[0xA1C0 + o] = 0; m[0xA1D8 + o] = 0; }
            } else {
              if (!m[0xA1C8 + o]) {
                m[0xA1C8 + o] = (op == 0x26) ? (uint8_t)a2 : 1;                    // C1/57EB / C1/4EFF
                battleFxObjArm(h, o, a1, (op == 0x26) ? 2 : 1); adv = 0;
              } else if (m[0xA1A8 + o]) adv = 0;
              else m[0xA1C8 + o] = 0;
            }
            break;
          }
          // The latch, the hold and the 04-06 wait belong to one combatant: the track's own ($A014,X) on 0-3, $A018[0]
          // on track 4 (C1/4E4F / C1/4ECF / C1/57B6). On track 4, 03 / 26 wait for every member's $A124 (C1/4E62-4E70
          // / C1/57CB-57D9) and advance without clearing their latch (C1/4E72 / C1/57DB); 04-06 wait on $A018[0] only
          // and clear it (C1/4EE2-4EEB), as every 0-3 wrapper does. battle_playanim_list.md.
          int c = h->ascRole[t];
          if (c < 0 || c >= 11) break;                               // a scratch object has no pose window
          int hold = (op == 0x03) ? 0 : (op == 0x26) ? a2 : 1;       // $A150: 0 / nn / 1
          int* latch = (op == 0x03) ? &h->ascPmLatch[c] : &h->ascPmHold[c];
          int waitAll = (t == 4 && (op == 0x03 || op == 0x26));
          if (*latch == 0) {                                         // first visit: arm, and do not advance
            *latch = (op == 0x03) ? 1 : hold;
            if (op != 0x03) h->ascPmHold[c] = hold;
            for (int i = t; i < 16; i++) {                           // C1/4D1B one combatant / C1/4D79 the list
              int cm = h->ascRole[i];
              if (cm < 0) break;
              if (cm < 11) battleAscPoseArm(h, cm, a1, 1);
              if (t != 4) break;
            }
            adv = 0;                                                 // C1/4D78 / C1/4E21 RTS -- the IP does not move
          } else {
            int busy = 0;
            for (int i = t; i < 16; i++) {
              int cm = h->ascRole[i];
              if (cm < 0) break;
              if (cm < 11 && h->ascPmMode[cm] != 0) { busy = 1; break; }
              if (!waitAll) break;
            }
            if (busy) adv = 0;                                       // C1/4E4E / C1/4E77 / C1/4EF0 RTS -- still playing
            else if (!waitAll) {                                     // done: clear the latch and advance
              *latch = 0;
              if (op != 0x03) h->ascPmHold[c] = 0;
            }
          }
          break; }
        // ---- An effect palette, op 0x60 = C1/5D1D. The operand k names the record CD:($9882 + k*2) = [p, f] ($9882 is the
        // config's word, C1/45FF / C1/46D7 / C1/47B3); Y = (f & 7) * 8. f bit 7 clear: the six bytes D1:4100[p*6], set
        // (C1/5D5F): the fourteen bytes D1:4400[p*14] -- into $2302 + Y, the live page only (colours 1-3 / 1-7 of a four-
        // colour block of OBJ palette 0 for Y < 32), which the NMI uploads (CF/E3C0). `INC $A00F` (free), advance 2.
        case 0x60: {
          uint8_t* m = h->mem;
          long x = 0x0D0000L + (long)(((m[0x9882] | (m[0x9883] << 8)) + 2 * a1) & 0xFFFF);   // C1/5D1D-5D27
          if (x + 1 >= (long)romLen) break;
          int p = CtRomByte(rom, 0x400000L, (long)(x)), fl = CtRomByte(rom, 0x400000L, (long)(x + 1)), y = (fl & 7) * 8;          // C1/5D2B-5D36
          long src = (fl & 0x80) ? (long)ROM_FXPAL7_TBL + p * 14L : (long)ROM_FXPAL3_TBL + p * 6L;
          int n = (fl & 0x80) ? 14 : 6;
          for (int k = 0; k < n && src + k < (long)romLen; k++) m[0x2302 + y + k] = CtRomByte(rom, 0x400000L, (long)(src + k));
          if (tr) fprintf(stderr, "asc f%d rel=%d t%d PAL60 k=%02X p=%02X f=%02X -> $%04X\n", h->frames, rel, t, a1, p, fl, 0x2302 + y);
          break; }
        // ---- The victim's white flash: both edges are opcodes. Op 69 (C1/5DD3) stores 08 to $993C of the track's
        // combatant (C1/5DFA) or of the $A018 list; free, len 2. Op 6A (C1/5E87) restores `$9888,X` (C1/5EA8) and
        // costs the frame. battle_hurt_flash_sync.md.
        // ---- The palette cycles: ops 61-64 (C1/5D93) arm cycle k ($A3C5 the period, $A3C9 / $A3CD the first / last
        // record, $A3C1 = $A3B9 = 1, $A3BD = FF); ops 65-68 (C1/5DC1) switch it off. All free.
        case 0x61: case 0x62: case 0x63: case 0x64: {
          uint8_t* m = h->mem; int k = op - 0x61;
          int a3 = (ip + 3 < (uint32_t)romLen) ? CtRomByte(rom, 0x400000L, (long)(ip + 3)) : 0;
          m[0xA3C5 + k] = (uint8_t)a1; m[0xA3C9 + k] = (uint8_t)a2; m[0xA3CD + k] = (uint8_t)a3;
          m[0xA3C1 + k] = 1; m[0xA3B9 + k] = 1; m[0xA3BD + k] = 0xFF;
          isFree = 1;
          break; }
        case 0x65: case 0x66: case 0x67: case 0x68:
          h->mem[0xA3B9 + (op - 0x65)] = 0; isFree = 1;
          break;
        // ---- The effect objects' visibility and place in the OAM order. 6D (C1/5F9A): $AB4E = $A08B = 0. 6E / 6F
        // (C1/5FA5 / C1/5FB3): all eight objects shown ($A1D8 += 1) / hidden. 70 / 71 (C1/5FC1 / C1/5FD3): this track's
        // object ($A2B6) shown / hidden. 73 / 74 rr (C1/6059 / C1/605F): $AB4F[o] = the combatant X of role rr and
        // $A3DF[o*11 + X] = o | 80 (drawn before X: in front of it) / o | 40 (after: behind it). None is free.
        case 0x6D: h->mem[0xAB4E] = 0; h->mem[0xA08B] = 0; break;
        case 0x6E: for (int o = 0; o < 8; o++) h->mem[0xA1D8 + o]++; break;
        case 0x6F: for (int o = 0; o < 8; o++) h->mem[0xA1D8 + o] = 0; break;
        case 0x70: if (t >= 8) h->mem[0xA1D8 + (t - 8)]++; break;
        case 0x71: if (t >= 8) h->mem[0xA1D8 + (t - 8)] = 0; break;
        case 0x73: case 0x74: {
          uint8_t* m = h->mem;
          int o = h->mem[0xA2B6], x = (a1 < 16) ? h->ascRole[a1] : -1;   // C1/6063-606A `LDA $A014,X`
          if (t >= 8) o = t - 8;
          if (x < 0) x = 0xFF;
          m[0xAB4F + (o & 0xFF)] = (uint8_t)x;                           // C1/606C-6074
          int idx = (o * 11 + x) & 0xFFFF;                               // C1/6077-6083 (C1/0089)
          if (idx < 0x58) m[0xA3DF + idx] = (uint8_t)((o & 0x3F) | (op == 0x73 ? 0x80 : 0x40));   // C1/6084-608B
          if (tr) fprintf(stderr, "asc f%d rel=%d t%d OBJORDER obj%d cmb%d %s\n", h->frames, rel, t, o, x, op == 0x73 ? "before" : "after");
          break; }
        // ---- Priority. D9 pp (C1/753A): an effect object's $AB5F / a combatant's $99B5 (track 4: the list) := pp;
        // DA (C1/7579): back to the defaults $AB57 / $9F3B. Neither is free.
        case 0xD9: case 0xDA: {
          uint8_t* m = h->mem;
          if (t >= 8) { int o = t - 8; m[0xAB5F + o] = (op == 0xD9) ? (uint8_t)a1 : m[0xAB57 + o]; break; }
          for (int i = (t == 4) ? 4 : t; i < 16; i++) {
            int c = h->ascRole[i];
            if (c < 0) break;
            if (c < 11) m[0x99B5 + c] = (op == 0xD9) ? (uint8_t)a1 : m[0x9F3B + c];
            if (t != 4) break;
          }
          break; }
        case 0x69:
        case 0x6A: {
          int on = (op == 0x69);
          if (on) battleAscFlashOn(h, t, a1, rom, romLen); else battleAscFlashOff(h, t);
          if (getenv("CT_BATTLE_ASCTRACE"))
            fprintf(stderr, "ascflash f%d rel=%d t%d op%02X %s\n", h->frames, rel, t, op, on ? "ON" : "OFF");
          break; }
        // ---- The blink, op 6C = C1/5F13 (`6C k n`): with `$5D80 == 0` it is op 6A's body (C1/5E8B) and advances 3,
        // the loop's exit; an effect track just advances 3 (C1/5F95). Else per combatant a non-zero `$A17C,X` counts
        // down (C1/5F3E) and a zero one reloads n and flips `$A187,X`: on = op 69's body (C1/5DDC; free, the op runs
        // again at once), off = op 6A's (the frame spent). A walk that toggles nothing stays (C1/5F91).
        // battle_tech_cyclone_fx.md.
        case 0x6C: {
          uint8_t* m = h->mem;
          isFree = 0;
          if (!m[0x5D80]) {                                           // C1/5F17-5F1C -> C1/5E8B, advance 3
            battleAscFlashOff(h, t);
            if (getenv("CT_BATTLE_ASCTRACE")) fprintf(stderr, "ascexit f%d rel=%d t%d op6C\n", h->frames, rel, t);
            break;
          }
          if (t >= 8) break;                                          // C1/5F29-5F2E -> C1/5F95, advance 3
          adv = 0;                                                    // C1/5F91 / the $8E = 0 arms: stay
          for (int i = (t == 4) ? 4 : t; i < 16; i++) {
            int c = h->ascRole[i];
            if (c < 0) break;
            if (c < 11) {
              if (m[0xA17C + c]) m[0xA17C + c]--;                     // C1/5F39-5F41 / C1/5F6A-5F6F
              else {
                m[0xA17C + c] = (uint8_t)a2;                          // C1/5F43-5F45 / C1/5F74-5F76
                m[0xA187 + c] ^= 1;                                   // C1/5F4A-5F4F / C1/5F7B-5F80
                if (m[0xA187 + c]) { battleAscFlashOn(h, t, a1, rom, romLen); isFree = 1; }   // C1/5F54 -> C1/5DDC
                else battleAscFlashOff(h, t);                         // C1/5F59 -> C1/5E8B
                if (getenv("CT_BATTLE_ASCTRACE"))
                  fprintf(stderr, "ascblink f%d rel=%d t%d cmb%d %s\n", h->frames, rel, t, c, m[0xA187 + c] ? "ON" : "OFF");
                break;
              }
            }
            if (t != 4) break;
          }
          break; }
        // ---- The ground shadow: D0 = C1/6FFC `INC $A5D8,X`, D1 = C1/702B `STZ $A5D8,X` (an effect track does
        // nothing; track 4 walks the roles from $A015 on); both cost the frame. CF/EA8A draws the shadow while the
        // byte is non-zero.
        // ---- ShowDamage, op 50 = C1/5ADB: a three-visit machine on $A3D1 (C1/5AE0 clears the digits, C1/5B2D draws
        // them and `$AC5A := 1`, C1/5CE0 waits for $AC5A), every visit costing the frame; the popup animator (CF/E781)
        // clears $AC5A 57 frames after the spawn. battle_asc_inert_ops.md.
        case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: {
          // 50-55 share C1/5ADB (C1/7A6B), and the handler reads its opcode through $9895 (C1/4CC6 keeps the op byte
          // there): C1/5B33 `LDA $9895 / AND #07 / STA $A3D3` picks the record set the second visit paints -- 50 the
          // first number, 51 the second (Elixir / MegaElixir: the MP after the HP), 52/53 Confuse's and Triple Kick's
          // later hits (battleShowRecordPut). 54/55 dispatch to the same handler; no script the census walks carries one.
          isFree = 0; adv = 0;
          uint8_t* m = h->mem;
          if (m[0xA3D1] == 0) {
            // C1/5AE0-5B1F, the first visit whole: INC $A3D1; the digit OAM buffers $922D..$92DC := F0 and $92DD..$92E7
            // := 0; STZ $A3B9-$A3BC; the digits' palettes into the live page -- `$999F,Y -> $2300,Y` and `$99A7,Y ->
            // $2380,Y` for Y < 8 (OBJ rows 0 and 4, colours 0-3, staged by the boot's CC/EF07). They stay there after the
            // fight.
            m[0xA3D1] = 1;
            for (int x = 0; x <= 0xAF; x++) m[0x922D + x] = 0xF0;
            for (int x = 0; x <= 0x0A; x++) m[0x92DD + x] = 0;
            m[0xA3B9] = m[0xA3BA] = m[0xA3BB] = m[0xA3BC] = 0;
            for (int y = 0; y < 8; y++) { m[0x2300 + y] = m[0x999F + y]; m[0x2380 + y] = m[0x99A7 + y]; }
          }
          else if (m[0xA3D1] == 1) {
            m[0xA3D2] = 0; m[0xA3D1] = 2; m[0xA3D3] = (uint8_t)(op & 7);   // C1/5B2D-5B38
            battleSpawnActionPopups(h, op & 7);                          // C1/5B3B-5CD4
            m[0xAC5A] = 1;                                               // C1/5CD7
            if (tr) fprintf(stderr, "asc f%d rel=%d t%d SHOWDAMAGE spawn\n", h->frames, rel, t);
          } else if (!m[0xAC5A]) { m[0xA3D1] = 0; adv = 1; }          // C1/5CE0-5CEE ($AC5A is CF/E781's)
          break; }
        case 0xD0: case 0xD1: {
          if (t >= 8) break;
          for (int k = (t == 4) ? 1 : t; k < 16; k++) {
            int c = h->ascRole[k];
            if (c < 0) break;
            if (c < 11) h->ascShadow[c] = (op == 0xD0) ? ((h->ascShadow[c] + 1) & 0xFF) : 0;
            if (t != 4) break;
          }
          break; }
        default:                                                     // an op with no case is inert, and named in
          if (tr) fprintf(stderr, "asc f%d rel=%d t%d op %02X has no case (inert, len %d)\n",   //   the trace
                          h->frames, rel, t, op, len);
          break;
      }
      if (adv) h->ascIp[t] += (uint32_t)len;
      if (!isFree) break;                                            // $A00F clear -> the frame is spent
    }
  }
  // The script's own end disarms the interpreter: op 00 kills one track (C1/4CF0 `LDX $A010 / STZ $5DAC,X`), op 01
  // ends the action (C1/4CF7 -> C1/4D00 `INC $9876`, which C1/40CE loops on). `ascOn` follows the tracks, not the
  // action window (otherwise battleStanceRender would keep drawing the last published pose into the next action).
  // CF/E753 `JSR CF/ECC2` -- the links, after this frame's movement -- then the compose (CF/E8AF): the port's movement
  // is complete here.
  battleLinkParts(h);                                              // CF/E75C: after this frame's movers (CF/E750)
  battleFxObjFollow(h);
  if (!h->composeHeld) battleTrailCompose(h);                      // the compose's CF/E909-E91E -> CF/E92C (CF/E764's gate)
  // A script's teleport of an effect object (C1/5652-5664) is the main loop's, after this frame's IRQ chain: the links
  // (CF/ECC2) copied the point as it stood before it, so an object linked to it through bit 6 (CF/ECEF-ED0E) keeps
  // that point until the next frame's links. battle_picture_lags.md.
  if (gFxPosScript) {
    uint8_t* s = h->mem;
    int pm = gFxPosScript & 0xFF;
    for (int o = 7; o >= 0; o--) {                                 // CF/ECC5-ED13's order (X = 7..0)
      int link = s[0xA437 + o];
      if ((link & 0x80) || !(link & 0x40)) continue;
      int k = link & 7;
      if (!(pm & (1 << k))) continue;
      gFxPreX[o] = gFxPreX[k]; gFxPreY[o] = gFxPreY[k]; pm |= 1 << o;
      s[0xA240 + 2 * o] = (uint8_t)gFxPreX[k]; s[0xA241 + 2 * o] = (uint8_t)(gFxPreX[k] >> 8);
      s[0xA250 + 2 * o] = (uint8_t)gFxPreY[k]; s[0xA251 + 2 * o] = (uint8_t)(gFxPreY[k] >> 8);
      h->ascScrX[8 + o] = gFxPreX[k] & 0xFF; h->ascScrY[8 + o] = gFxPreY[k] & 0xFF;
    }
    gFxPosScript = pm;
  }
  if (!h->composeHeld) for (int o = 0; o < 8; o++) {
    const uint8_t* m = h->mem;
    int px = m[0xA240 + 2 * o] | (m[0xA241 + 2 * o] << 8), py = m[0xA250 + 2 * o] | (m[0xA251 + 2 * o] << 8);
    if (gFxPosScript & (1 << o)) { px = gFxPreX[o]; py = gFxPreY[o]; }   // (a script's teleport: the next frame's)
    h->fxObjCmp[o].x = (int16_t)((px + h->fxObjCmp[o].ox) & 0xFFFF);
    h->fxObjCmp[o].y = (int16_t)((py + h->fxObjCmp[o].oy) & 0xFFFF);
  }
  gFxPosScript = 0;
  if (ipTr) for (int t = 0; t < 16; t++)
    if (h->ascIp[t] != ipWas[t]) fprintf(stderr, "ascip f%d rel=%d t%d %04X\n", h->frames, rel, t, h->ascIp[t] & 0xFFFF);
  if (ipTr) for (int t = 0; t < 4; t++) {                           // ...and the live foot of each role's combatant
    int c = h->ascRole[t];                                          //   as the frame leaves it, on change: the port's
    if (c < 0 || c >= 11) continue;                                 //   side of --monitor 7E1D0C:11,7E1D23:11
    int xy = ((BT_LIVEX(h, c) & 0xFF) << 8) | (BT_LIVEY(h, c) & 0xFF);
    if (xy != h->ascFootWas[c]) { h->ascFootWas[c] = xy;
      fprintf(stderr, "ascfoot f%d rel=%d cmb%d (%d,%d)\n", h->frames, rel, c, xy >> 8, xy & 0xFF); }
  }
  { int anyLive = 0;                                                // a live track the loop never runs (5-7, or 4
    for (int t = 0; t < 16; t++)                                    //   without an $A018 list) cannot end, and holds
      if (h->ascLive[t] && !(t >= 5 && t <= 7) && !(t == 4 && h->ascRole[4] < 0)) { anyLive = 1; break; }   // nothing
    if (!anyLive) {
      if (getenv("CT_BATTLE_ASCTRACE"))
        fprintf(stderr, "asc off f%d rel=%d (every track ended)\n", h->frames, rel);
      h->ascOn = 0;
      for (int c = 0; c < 11; c++) h->ascPmPose[c] = -1;   // stop publishing the last pose
    } }
  battleOrbitTrace(h);
  battleM4Trace(h);
}

// Drain the enemy think handshake (battle_pacing_v2.md fix B), the idle between ready and the action window opening;
// on expiry battleArrive opens the deferred dispatch. Held while another window animates.
// The enemy tech's name box: CD/0033 -> CD/0295, JSL'd by the op-02 turn (C1/9B35) and op 0F's (C1/9E63) with A = the
// id, inside the turn, before C1/4058 (`$020D-$020F := CC:CBC9`; nothing more when `$CE17` already holds the id). From
// the decision frame D: $CCEC = 10 at D + C + 2, $CCEB and $CE17 at D + C + 10, C1/4058 at D + C + 11; C = C2/0009's
// render, not priced (oracle_logical_frames.md sec. 2). Returns the frames the turn is held. battle_yakra.md sec. 4.
static int battleNameBoxPost(CtBattleHost* h, int id) {
  uint8_t* s = h->mem;
  s[0xCD1D]++;                                                     // CD/0295
  s[0x020D] = 0xC9; s[0x020E] = 0xCB; s[0x020F] = 0xCC;            // CD/0298-02A1
  if (id == s[0xCE17]) return 0;                                   // CD/02A5 CMP $CE17 / BEQ ->02CA
  s[0xCE18] = (uint8_t)id;                                         // CD/02AA
  s[0x020C] = (uint8_t)id; s[0xCCED] = 0; s[0x02A1] = 0;           // CD/025E-0264
  s[0x0210] = 0x00; s[0x0211] = 0xB4; s[0x0212] = 0x7E; s[0x0214] = 0;   // CD/0267-0272
  for (int a = 0xB400; a < 0xB800; a++) s[a] = 0;                  // CD/0239: $B3FE + X (X = 80..2) in eight $80 stripes
  battleMsgVwfBegin(h);                                            // CD/0278 JSL C2/0003
  battleMsgVwfRun(h, 0x40);                                        // CD/027C-0282: `LDA #40 / STA $0213 / JSL C2/0009`
  h->nameBoxT = 0;
  if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "namebox f%d post id=%02X (CD/0295, CC:CBC9)\n", h->frames, id);
  return 11;                                                       // 2 (CD/3E7D x2) + 8 (CD/3E3B) + 1 (CD/3E75); C unpriced
}
static void battleNameBoxFrame(CtBattleHost* h) {
  uint8_t* s = h->mem;
  int t = ++h->nameBoxT;
  if (t >= 3 && s[0x993A]) { s[0x993A] = 0; s[0x00E5] = 0; battleMenuPass(h, 0, "frozen"); }   // CD/3E78 JSL C1/0012 -> C1/10E3
  if (t == 2) { s[0xCCEC] = 0x10; s[0xCA24]++; }                   // CD/028C-0291
  if (t == 10) {                                                   // CD/02B8-02C4
    long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
    int idx = (s[0x2991] >> 3) & 7;                                // CD/01A5
    s[0xCCEB] = (rom && rl > (long)(ROM_MSG_DWELL_TBL + idx)) ? CtRomByte(rom, 0x400000L, (long)(ROM_MSG_DWELL_TBL + idx)) : 0xA0;
    s[0xCE17] = s[0xCE18]; s[0xCCED]++;
  }
  if (t >= 11) h->nameBoxT = -1;                                   // CD/02C7's wait returned: RTL -> C1/4058
}
static int battleThinkPending(const CtBattleHost* h) {            // a turn is inside C1/4058 (no iteration runs)
  if (h->pcThinkDelay > 0) return 1;                               //   a PC's committed command too (C1/B967 -> C1/4058)
  for (int slot = 0; slot < 8; slot++) if (h->enThinkDelay[slot] > 0) return 1;
  for (int slot = 0; slot < 8; slot++) if (h->enMsgHold[slot] > 0) return 1;   // ...or a turn inside its message's CD/0295
  if (h->stActOpenAt >= 0) return 1;                              // ...or a status timer's action 7F (C1/895B -> C1/4058)
  if (h->llSeat >= 0) return 1;                                   // ...or the sweep C1/B223 stopped on a lifeline revive
  if (h->ctrPendSlot >= 0) return 1;                              // ...or a counter decoded in the handler's tail (C1/8780)
  if (battleCounterPhase(h)) return 1;                            // ...or the counter loop C1/8671-881C, armed to its last turn
  return 0;
}
static void battleThinkTick(CtBattleHost* h) {
  if (h->pcThinkDelay > 0 && !h->actActive && h->ctrPendSlot < 0) {   // C1/B967 -> C1/4058 for a PC's committed command:
    if (h->pcThinkDelay == CT_BATTLE_ENEMY_THINK) h->mem[0x00E5] = 0;   //   C1/4062 STZ $E5 after C1/405F's wait, and
    if (--h->pcThinkDelay == 0) {
      if (h->dispOpenPend) battleDispatchOpen(h);                               //   C1/40A6 on C1/40A0's
      else { h->schedDispatchDelay = 0; battleDispatchScheduled(h); }           //   (the demo's: battleCommitDemoTech)
      // C1/B967 ran no action (C1/B9B8's cancel, a dropped target, a fallen actor): C1/85D1 -> the handler's tail now.
      if (h->h12TailPc && !h->actActive) { h->h12TailPc = 0; battleH12Tail(h, LL_CONT_DISPATCH, -1); }
    }
  }
  for (int slot = 0; slot < 8; slot++) {
    // A turn with no action whose handler posted a message (0B 0C 0D 0F 11 14 ..., battle_ai_interp.md sec. 23): CD/0295's
    // waits run inside the handler, then C1/8E4A's step, C1/8E78, and the ATB handler's tail C1/84D9 (the reload) ->
    // C1/860A (C1/883D, C1/B223) -> C1/881C -- all on the frame the box's last wait returns.
    if (h->enMsgHold[slot] > 0) {
      if (h->nameBoxT >= 0) battleNameBoxFrame(h);
      if (--h->enMsgHold[slot] == 0) {
        int atk = slot + 3;
        if (h->enGoneHold[slot]) {                                  // C1/8DA4-8DCF after the name box (see the tgt-gone arm)
          uint8_t* sg = h->mem; h->enGoneHold[slot] = 0;
          battleAiActionHeader(sg);                                 // C1/8DA4 JSR C1/ACF2
          sg[0xAECC] = sg[0xAD8E];                                  // C1/8DA8-8DAB
          BT_MVREQ(h, slot) = 0x04;                                    // C1/8DC5-8DC7
          sg[0xB242 + slot] = 0xFF;                                 // C1/8DCA-8DCC
        }
        battleAtbLoad(h->mem, atk); battleAtbRearm(h->mem, atk);    // C1/84D9 (the reload after the turn)
        if (h->stSweepAtEnd == atk + 1) {                           // the scan's C1/860A, held with the turn
          h->stSweepAtEnd = 0;
          battleDisabledSweep883D(h);
          battleH12Tail(h, LL_CONT_H12, slot);                      // C1/B223, then the step and C1/881C
        } else battleSpanEndArm(h, slot);                           // the step (aiTurnAdv) and C1/881C
        // ...and the handler returns into the loop: C1/8120's head on this frame, the idle tick's frame A next and its
        // first ATB pass on frame B -- as after an action's end.
        h->iterPh = 0; h->mem[0x00E5] = 0; h->msgHoldEndF = h->frames;
        if (!h->mem[0xA013] && !battleThinkPending(h)) battleIterHead(h);
        battleTrace(h, "enemy-message-end");
      }
      continue;
    }
    if (h->enThinkDelay[slot] <= 0) continue;
    if (h->actActive || h->ctrPendSlot >= 0) continue;            // a window animates (or a decoded counter waits on its
                                                                  //   open: the ROM is inside it) -> hold the think
    if (h->nameBoxT >= 0) battleNameBoxFrame(h);                  // CD/0295's waits (the box posted at the turn)
    if (h->enThinkDelay[slot] == CT_BATTLE_ENEMY_THINK) h->mem[0x00E5] = 0;   // C1/4062 STZ $E5, after C1/405F's wait
    if (--h->enThinkDelay[slot] == CT_BATTLE_ENEMY_THINK) {                  // CD/02C7 returned: C1/8DA4's C1/ACF2,
      if (h->mvPendHdr && h->mvPendAtk == slot + 3) h->mvPendDecoded = 1;    //   the effect, then C1/4058, now -- or, for
      else { battleAiActionHeader(h->mem); battleArriveDecode(h, slot + 3); }   //   a C1/AC57-at-once turn, C1/4058 alone
      battleOpenWipe(h); }
    if (h->enThinkDelay[slot] > 0) continue;                      // still thinking (CT_BATTLE_ENEMY_THINK frames)
    battleArrive(h, slot + 3);                                    // think done -> open the deferred window (C1/40A6)
  }
}

// The death-sound countdown (CD/0043's tail). CD/0052: `$99D2` in {0,2} -> CD/0083; CD/005B: `$2A21` bit 4 -> CD/0093;
// CD/0062: `$A08C,X` set -> the dissolve, #40 via CD/0E05; CD/0083: `$A01D,X` bit 0 -> #38 via CD/0E05; CD/0093, the
// plain death: id #95, pan `$1D0C,X` (CD/3B71). battle_boss_death_0e05.md.
// CF/FE2D-FE33, per dying combatant with `$9FF7,X` clear: `INC $A0A8,X / STZ $AEB0,X / STZ $98A4,X` -- the corpse's
// segment flag ($98A7 + slot), so the stepper CF/F978 never moves it again.
// C1/AC5E-AC73 (the death scan's head, C1/881C): with `$AEB2` set, each enemy slot whose death byte `$AEB3,X` is set
// gets `$AE85,X := 1`, the "killed" list FD/AAB0 hands to the field. Idempotent. battle_death_dissolve_order.md.
void battleKilledLatchAC5E(uint8_t* s) {
  if (!s[0xAEB2]) return;                                        // AC5E LDA $AEB2 / BEQ AC81
  for (int x = 0; x < 8; x++) if (s[0xAEB3 + x]) s[0xAE85 + x] = 1;   // AC63-AC73
}
void battleDeathScanStores(CtBattleHost* h, int cmb) {
  uint8_t* s = h->mem;
  battleKilledLatchAC5E(s);                                      // C1/AC5E ran before CF/FE20's loop
  if (s[0x9FF7 + cmb]) return;                                   // CF/FE28-FE2B -> FE7B
  // CF/FE2D `INC $A0A8,X`: the corpse leaves the target lists (C1/1F79 skips a set $A0A8). The icon dispatch C1/308C
  // cleared it on the death's own state change (C1/30A4 `STZ $A0A8,X`), so this INC is what holds. MEASURED, the ending's
  // leg e13 (the 1D3 replicas, f3818): `$A0AB` 00 by C1:30A7, then 01 by CF:FE30; the port's stayed 0, the next PC's cursor
  // landed on the dead seat 3 and its attack re-rolled the target seven times on $26 (C1/D677).
  s[0xA0A8 + cmb]++;                                             // CF/FE2D
  s[0xAEB0 + cmb] = 0;                                           // CF/FE30
  s[0x98A4 + cmb] = 0;                                           // CF/FE33
}
// CF/FE20 (C1/AC75 -> C1/006D, the post-action death scan): for each dying combatant, X = 10 down to 3, the palette
// step and then its death routine CD/0024, serially. FE4F-FE59 `$993C,X := 08`; FE5C-FE72 its own palette's colours
// 1-12 ($2302 + old $993C * 16) into the live page at $2382 and at $2182. Skipped (CF/FE28-FE4D) when `$9FF7,X` is
// set, `$99B5,X` is 0 or the record's byte +7 has bit 6. battle_death_dissolve_gate.md.
void battleDeathPalCopy(CtBattleHost* h, int slot) {
  uint8_t* s = h->mem;
  int cmb = 3 + slot;
  if (s[0x9FF7 + cmb] || !s[0x99B5 + cmb]) return;              // CF/FE28-FE2B, CF/FE36-FE39
  if (s[0x29C6 + slot * 12] & 0x40) return;                     // CF/FE3B-FE4D
  int y = (BT_OBJPAL(h, cmb) << 4) & 0xFF;                         // CF/FE4F-FE56: $993C,X * 16 (8-bit)
  BT_OBJPAL(h, cmb) = 0x08;                                        // CF/FE57-FE59
  h->deathPal[cmb] = 1;
  for (int x = 0; x < 0x18; x++) s[0x2382 + x] = s[0x2182 + x] = s[0x2302 + y + x];   // CF/FE61-FE72
}
static void battleDeathSfxTick(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int slot = 0; slot < 8; slot++) {
    if (h->deathSfxDue[slot] <= 0) continue;
    // The death sound belongs to the death routine (CD/0043: the $CCEA wait, then the `LDA #95 / JSR CD/3B71` post),
    // and the routines run one at a time, highest combatant index first (battle_death_dissolve_order.md): a queued
    // corpse holds its countdown until its dissolve is the one running. A death with no dissolve (anim-set 2) never
    // sets dissolveActive.
    if (h->dissolveActive[slot] && h->dissolveRunning != slot) continue;
    // Each frame of the wait is one turn of D0046-D0050 `JSR CD/3E75 / JSL CD04AA / LDA $CCEA / BNE`: CD/04AA's CD/04DB
    // types a character after the packet's own CD/3E89 (playthrough leg 114, f65793: CD:3E89, CD:04AA, CD:04DB -- the
    // routine of the corpse after the one that dissolved, `--lifetrace`).
    if (h->dissolveActive[slot] && s[0xCD05]) battleTypewriterStep(h);
    // CD/0043's wait is on $CCEA, not on a frame count: `JSR CD/3E75 / JSL CD/04AA` until $CCEA == 0, then the #95 post and
    // CD/00A5's fade record. $CCEA is the effect program's flag (CD/1609 `INC $CCEA` when its program ends, CD/0497 `STZ
    // $CCEA` when CD/0453 has restored the colours), so a death a tech causes waits for the tech's own clean-up, whose
    // colour record (`50 10 10 10`) uses the same objslot record 10 ($0598).
    if (h->deathSfxDue[slot] == 1 && h->deathCceaSeen) continue;   // (the loop waits a frame, then reads $CCEA)
    if (--h->deathSfxDue[slot] > 0) continue;
    int cmb = 3 + slot;
    int q = s[0x99D2], arena = q != 0 && q != 2;                 // D0052-D0059
    int plain = arena && (s[0x2A21] & 0x10);                     // D005B-D0060 -> D0093
    int sib40 = arena && !plain && s[0xA08C + cmb] != 0;         // D0062-D0069 -> D006B
    int sib38 = !plain && !sib40 && (s[0xA01D + cmb] & 1);       // D0083-D008C -> D008E
    if (sib38) {                                                 // `LDA #38 / JMP CD/0E05`: no post, no dissolve
      h->deathFxSlot = slot; h->deathFxId = 0x38; h->deathFxT = 0; h->deathFxTd = 0;
      continue;
    }
    if (sib40) {                                                 // `JSL CD00A0` (the dissolve, no post; $99D2 != 0 skips
      h->deathFxAfter[slot] = 0x40;                              //   CD/00A5's record), then `LDA #40 / JSL CD0E05`
      continue;
    }
    uint8_t pan = h->mvInited ? (uint8_t)BT_LIVEX(h, cmb) : s[0x1D0C + cmb];   // $1D0C[$CD00]
    if (gBattleSndOn && gDeathSfxN < 8) gDeathSfxQ[gDeathSfxN++].pan = pan;   // CD/3B71: $1E01=95, $1E00=$18, $1E02=pan --
                                                                 //   after this frame's menu pass (battleDeathSfxFlush)
    // CD/00A0 `$CD01 = 7`, then CD/00A5: with `$99D2 == 0` the death's fade record CE:EFE1-EFE9 into $CCD9..$CCE1 and
    // `$CCE5 |= 80`; the NMI's CD/0C4F makes it record 10 ($0598) and FD/E39C pulls every colour's red toward 31 over
    // 16 frames (FD:E989). battle_death_dissolve_gate.md.
    if (h->dissolveActive[slot] && !s[0x99D2]) {
      long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
      if (rom && rl > 0x0EEFE9) {
        for (int x = 9; x >= 1; x--) s[0xCCD8 + x] = CtRomByte(rom, 0x400000L, (long)(0x0EEFE0 + x));   // CD/00AA-00B5
        s[0xCCE5] |= 0x80;                                      // CD/00B7-00BC
      }
    }
    if (getenv("CT_BATTLE_TRACE"))
      fprintf(stderr, "battlesfx f%d death slot=%d cmb=%d cmd=18 id=95 pan=%02X\n", h->frames, slot, cmb, pan);
  }
}
// C1/4136-4146, the close's walk of the victims `$AC5C,X` up to the FF: an entry 0 / 1 / 2 -- a PC -- takes C1/4148
// (the doomed test, three more waits); none goes straight to `STZ $A013`. The port's list is the action's (the run-off's
// own, C1/895B, is the page's).
static int battleClosePcVictim(const CtBattleHost* h) {
  const uint8_t* s = h->mem;
  if (h->actEndByScript) return (s[0xAC5C] & 0x80) == 0 && s[0xAC5C] < 3;
  for (int i = 0; i < h->actTgtN; i++) if (h->actTgtList[i] >= 0 && h->actTgtList[i] < 3) return 1;
  return 0;
}
// C1/41BE: for each seat k, `$A119,k` = 1 when the action's set-0 record shows damage (`$AD9E + 4k` = 3) with a value
// (`$AD9C + 4k`) on a living PC (`$5E30 + $80 k`) that the value fells -- HP - value zero or a borrow (C1/41E2-41EC);
// else 0 (C1/4202-420E store all three).
static void battleCloseDoomed41BE(uint8_t* s) {
  for (int k = 0; k < 3; k++) {
    int kind = s[0xAD9E + 4 * k] | (s[0xAD9F + 4 * k] << 8), v = s[0xAD9C + 4 * k] | (s[0xAD9D + 4 * k] << 8);
    int hp = s[0x5E30 + 0x80 * k] | (s[0x5E31 + 0x80 * k] << 8);
    s[0xA119 + k] = (uint8_t)(kind == 3 && hp && v && v >= hp);
  }
}
// Advance the action window one render frame (called every post-intro frame, before the logic-tick gate): the death
// sounds, the popups and flashes, the action's script, and the window's close.
static void battleAdvanceAction(CtBattleHost* h) {
  uint8_t* s = h->mem;
  battleDeathSfxTick(h);                                         // CD/0043's $CCEA wait, then the #95 post
  h->deathCceaSeen = h->mem[0xCCEA];                             // what next frame's wait loop reads (CD/3E75 first)
  for (int i = 0; i < CT_BATTLE_FX_POOL; i++)                    // age every live popup (per render frame), and step its
    if (h->popups[i].active) {                                   //   row along the curve its `$A0DC` picks (battlePopupRise)
      if (++h->popups[i].age >= CT_FX_LIFETIME) h->popups[i].active = 0;
      else battlePopupRise(h, &h->popups[i], i);
    }
  if (s[0xA013]) battlePopupAnimator(h);                         // CF/E74B `LDA $A013 / BEQ` .. CF/E759 `JSR CF/E781`
  if (h->flashLeft > 0 && --h->flashLeft == 0) { h->flashTarget = -1; h->fxFlashPal = -1; }
  if (h->critFlashLeft > 0) h->critFlashLeft--;                 // battle_crit.md sec. C.2: crit flash fades over ~15f
  if (h->hurtPoseLeft > 0 && --h->hurtPoseLeft == 0) h->hurtPoseTgt = -1;   // struck-enemy hurt pose (~15f)
  if (!h->actActive) { h->fxAtkPal = -1; h->fxAtkPose = -1; h->fxEnemyRearup = 0; h->critAnim = 0;
                       // CT_BATTLE_ASCTRACE names the frame the interpreter is disarmed: clearing ascOn is what
                       // stops battleStanceRender drawing the pose engine's published index (h->ascPmPose).
                       if (h->ascOn && getenv("CT_BATTLE_ASCTRACE"))
                         fprintf(stderr, "asc off f%d (no action live)\n", h->frames);
                       h->ascOn = 0;
                       // $993C is left as the script left it: the ROM restores it only through C1/5E8B (op 6A,
                       // op 6C's off arm), for the track's combatant or the $A018 list -- never all eleven, so an
                       // empty slot keeps the boot's 00 beside its $9888 FF (disasm/notes/battle_objpal_restore.md).
                       if (h->ascOwnsFlash) { h->flashTarget = -1; h->fxFlashPal = -1; h->ascOwnsFlash = 0; }
                       h->fxScriptFlashMask = 0;
                       return; }                                                  // no action -> no tech FX
  int rel = h->frames - h->actStart;
  int isPc = battleIsPc(h->actAttacker);
  // ---- The action's own script (battleAscArm/Tick), armed on the frame the staging pre-roll ends (battleActPreroll)
  // and ticked once per render frame; its 69/6A opcodes own the victim flash, the fallback below otherwise.
  // The effect load, C1/4833-48EB, one frame each (battleFxActionLoadFrame): the caster's sheets, C1/4857 `JSL CD0018`
  // = CD/0F2C when `$987C` != FF (D1:6240[fx*4] and the two background programs, CD/0D53 -> CD/15D5), the frame table.
  // Its rel 0 is the $A013 rise's frame; a frame not yet run runs on the next pass, before that pass's own.
  // battle_fx_program_census.md.
  if (!h->actEndByScript && rel >= 0 && rel <= battleActPreroll(h)) {
    if (h->fxStageAct != h->actStart) { h->fxStageAct = h->actStart; h->fxStageNext = 0; }
    while (h->fxStageNext <= rel) battleFxActionLoadFrame(h, h->fxStageNext++);
  }
  // ...and, before those eight packets, the load's palette: CD/0F04 / CD/0F20 `JSR CD/0E79` arms the fade of CGRAM $10-$1F
  // down to black (CE:EFFE, mode 50), then CD/3E3B waits it out (31 or 15 frames) -- in the ROM's order the arm, the
  // wait, CD/0F33, CD/0F3F, the four sheets and the map's two, and the load's last frame above. CD/0453's fade back up
  // (CE:F006) later starts from that black.
  { int w = battleActLoadWait(h);
    if (!h->actEndByScript && w && rel == battleActPreroll(h) - CT_FX_LOAD_TO_FIRST_OP - 8 - w)
      battleFxLoadPalArm(h->mem); }
  // A PC tech, a PC item and a scripted PC physical are always the interpreter's (their CE scripts); an enemy action is
  // when its CD script parsed. (animParsed is 0 for the PC kinds: battleAnimParse does not walk their scripts.)
  int ascDrives = isPc ? (h->actIsTech || h->actItemId > 0 || h->actPhysScript) : h->animParsed;
  // The action's close is its script's. C1/40CE `LDA $9876 / BEQ ->40B0` is the action loop's only exit for every
  // action -- enemy, PC tech, item, run-off -- and every script ends in op 01 (C1/4CF7 -> C1/4D00 INC $9876); there is
  // no per-action length in the ROM. The pinned spans (CT_SPAN_ENEMY_AVG, battlePcTechSpan, battlePcItemSpan) remain
  // only as the fallback when there is no ROM or no script.
  if (!isPc && h->animParsed) {
    int pr = battleActPreroll(h);
    if (rel == pr) { battleAscArm(h, s[0x9877], h->actIsTech, 0); h->actScriptEnd = 1; h->actEndHold = 0; h->actSpan = 0x7FFF; }
    if (rel >= pr) battleAscTick(h, rel);
  }
  // ---- The PC tech's own script. PC scripts resolve through CD/5EF0[$9877*2] (techs) into bank CE (C1/4617 then
  // C1/4623 `LDA $CE0000,X`), not the CD tables the enemy arm reads. The script owns the caster's and its co-actors'
  // feet, facings and poses (battleAscSetPos).
  if (isPc && h->actIsTech) {
    int pr = battleActPreroll(h);
    if (rel == pr) { battleAscArm(h, s[0x9877], 1, 1); h->actScriptEnd = 1; h->actEndHold = 0; h->actSpan = 0x7FFF; }
    if (rel >= pr) battleAscTick(h, rel);
  }
  // ---- The PC physical's (battlePcAtkArm): CD/5EC6[$9877] into bank CE, armed where the pre-roll ends, closed by
  // its op 01 as a tech's is.
  if (isPc && h->actPhysScript) {
    int pr = battleActPreroll(h);
    if (rel == pr) { battleAscArm(h, s[0x9877], 0, 1); h->actScriptEnd = 1; h->actEndHold = 0; h->actSpan = 0x7FFF; }
    if (rel >= pr) battleAscTick(h, rel);
  }
  // ---- The PC item's own script, a bank-CE multi-track script like a tech's: C1/475B takes the item id ($AE93),
  // makes `sub = id - 0xBC`, reads the 7-byte config CD/5C26[sub*7] (+0 -> $9877, battleActionSpan), and C1/47C6
  // `LDA $CD63F0,X / STA $9878` + C1/47D7 `LDA $CE0000,X` load the script header. Its sounds are its own op-0x78/
  // 0x79/0x7A; op 0x7A's pan is the resolved target's X ($A2B0), not the caster's. Closed by its op 01.
  if (isPc && h->actItemId > 0) {
    int pr = battleActPreroll(h);
    if (rel == pr) { battleAscArm(h, s[0x9877], 2, 1); h->actScriptEnd = 1; h->actEndHold = 0; h->actSpan = 0x7FFF; }
    if (rel >= pr) battleAscTick(h, rel);
  }
  if (h->actScriptEnd && h->ascStall && h->actSpan == 0x7FFF) {     // an underived opcode stopped the script (a tech's
    h->actSpan = rel + 2;                                            //   or an enemy's): it can never reach its 01 --
    if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "asc f%d rel=%d STALLED script -> closing the action without its op 01\n", h->frames, rel);
  }                                                                  //   close now (traced above)
  // ---- An action that ends when its script does (battle_flee.md 5.2): the action loop C1/40B0-40CE falls through to
  // C1/40D3's #FF post, then up to five frame waits to `STZ $A013` (C1/41BA): C1/40E1 (the `$5D9B` re-test), C1/4116
  // (before the CC/F06B wipe and the C1/411D scan-all), C1/414B, C1/41B4, C1/41B7. This one's span is written on its
  // end-action frame.
  if ((h->actEndByScript || h->actScriptEnd) && h->actEndRel > 0) {
    if (rel == h->actEndRel) {
      if (battleSfxPostScriptNoPan(h, 0x18, 0xFF /* C1/40D3 */) || !gBattleSndOn)
        if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battlesfx f%d act-end id=FF (C1/40D3, no pan; the script's own end)\n", h->frames);
      // The tail: C1/40E1 `JSR C1/007E` then `LDA $5D9B / BNE ->40E1` (one frame, more while the programs run),
      // C1/4116 `JSR C1/007E` + CC/F06B + the C1/305C loop (no wait in it), then C1/4138 walks the target list $AC5C:
      // an entry 0/1/2 (a PC victim) takes C1/4148 -- C1/414B, C1/41B4, C1/41B7 = three more waits; the FF terminator
      // first takes C1/41BA `STZ $A013` at once. So 5 frames with a PC victim, 2 without.
      int pcIn = battleClosePcVictim(h);                           // (the run-off's own list: C1/895B)
      h->actSpan = h->actEndRel + 2 + (pcIn ? 3 : 0);
    }
    { int e2 = h->actEndRel + 1 + h->actEndHold;                    // C1/40E1's re-test frame
      if (rel == e2 && s[0x5D9B]) { h->actEndHold++; h->actSpan++; }   //   `LDA $5D9B / BNE ->40E1`: one more frame
      else if (rel == e2 + 1) { battleCloseRebase40FB(h);         // C1/40FB-4114, then
                                CtBattlePcLadderWipe(h);          // C1/4119 JSL CC/F06B: the roles to FF, $5D80.. zeroed
                                // ...and C1/411D-4131, the status loop, on the same frame -- before C1/4138's walk of
                                // the victims, whose PC entries wait three frames more (C1/414B, 41B4, 41B7).
                                // battle_status_render.md.
                                battleStatusCloseService(h);
                                h->actCloseWiped = 1;                //   (once: the act-end below does not repeat it)
                                h->menuPassHold = 1;                 //   (C1/4116 on: no C1/10FA menu pass to the close)
                                // ...then C1/4138's walk: with a PC among the victims, C1/4148 `JSR C1/41BE` -- the seats
                                // the shown damage will fell (`$A119,k`) -- before C1/414B's wait.
                                if (battleClosePcVictim(h)) battleCloseDoomed41BE(s); }
      // C1/414E-41AC, after that wait: each flagged seat's fallen pose D1:5F42[char * 4 + facing] through C1/1C4A, the
      // flag cleared, `LDA #02 / STA $A118` (the NMI's countdown to the seats' tile upload, CF/E510), then the waits
      // C1/41B4 / C1/41B7 to `STZ $A013` -- a PC the action kills is down two rows before its HP is written.
      // battle_pc_pose_ladder.md.
      else if (rel == e2 + 2 && h->actCloseWiped && (s[0xA119] | s[0xA11A] | s[0xA11B])) {
        for (int k = 0; k < 3; k++)
          if (s[0xA119 + k]) { s[0xA119 + k] = 0; CtBattlePcLadderFallen(h, k); }   // (THE DOOMED SEAT'S POSE)
        s[0xA118] = 2;                                             // C1/41AF
      } }
  }
  // Project $993C onto the render fields (flashTarget / fxFlashPal). $993C is the OAM attribute's palette field (bits
  // 1-3), so the stance-palette number is $9888 >> 1 (PC seats 5, 6, 7; each enemy its staged palette). The picture's
  // $993C is the uploaded one (h->objPalShown) and every combatant carrying 08 is white; the single flashTarget below
  // is the older single-victim view. battle_hurt_flash_sync.md.
  h->ascOwnsFlash = ascDrives;
  h->fxScriptFlashMask = 0;
  if (ascDrives) {
    int lit = -1;
    for (int c = 0; c < 11; c++) if (h->objPalShown[c] == 0x08) { if (lit < 0) lit = c; h->fxScriptFlashMask |= 1 << c; }
    { static int lastMask = -1;                                   // CT_BATTLE_ASCTRACE: the picture's white set
      if (h->fxScriptFlashMask != lastMask && getenv("CT_BATTLE_ASCTRACE"))
        fprintf(stderr, "scriptflash f%d mask=%03X\n", h->frames, h->fxScriptFlashMask);
      lastMask = h->fxScriptFlashMask; }
    // flashLeft stays 1 while lit: the countdown at the top of this function then clears the pair every
    // frame and this projection immediately re-sets it, so `flashLeft > 0` keeps meaning "flashing" for
    // the trace line and for anything else that reads the legacy triple.
    if (lit >= 0) { h->flashTarget = lit; h->fxFlashPal = BT_OBJPALDEF(h, lit) >> 1; h->flashLeft = 1; }
    else if (h->flashTarget >= 0)          { h->flashTarget = -1; h->fxFlashPal = -1; h->flashLeft = 0; }
  }
  // Per-attacker visual strike offset (the fallback route): Crono melee (rel 29) / his crit anim 0x01 (rel 87,
  // battle_crit.md sec. C.2) / Marle crossbow (rel 67, char id 1) / GATO claw (rel 27).
  int strikeRel = isPc ? (s[0x2980 + h->actAttacker] == 1 ? CT_MARLE_STRIKE
                          : (h->actCrit ? CT_CRONO_CRIT_STRIKE : CT_CRONO_STRIKE))
                       : CT_GATO_STRIKE;
  int animRel   = isPc ? CT_CRONO_WINDOW : CT_GATO_WINDOW;      // animation length: swing/rear-up return-to-idle
  int spanRel   = h->actSpan;                                  // per-attack $A013 frozen span (stored at dispatch);
                                                                //   the HP apply lands on the span's last frame.
  // ---- The unscripted PC physical's weapon sounds (the fallback route; battle_sfx_ops_inputs.md sec. 4-7): the
  // script's first sound op 7C (C1/61EB: cmd $18, id `CD/6D4C[$A4E7]`, pan `$1D0C,$A014`) is placed on `rel` --
  // arrival + 2 for a melee, dispatch + 24 for the no-walk route (measured offsets, not derived from a ROM counter:
  // sec. 7.6). The crit's script CE/03CC (`$9877 == 0x01`) carries a second op 7D (C1/61F5, `CD/6DAC[$A4E7]`), posted
  // 41 frames after the first, same pan. `h->actItemId == 0`: an item's sounds come from its own script.
  if (isPc && !h->actIsTech && h->actItemId == 0 && !h->actPhysScript && !h->actMiss && h->sfxAtkPosted < 2) {
    long rl = 0; const uint8_t* srom = CtBattleRom(&rl);
    int slot = h->actAttacker;                                    // $AE91, the acting battle slot
    unsigned wpn = s[0x1C48 + (unsigned)slot * 5];                 // $1C48[5*$AE91] -> $A4E7 (C1/4341-4349)
    // pan = `LDA $A014,Y / TAX / LDA $1D0C,X` = the caster's screen X (C1/61EB/61F5). The port's live
    // per-combatant X (BT_LIVEX) is that byte.
    uint8_t pan = h->mvInited ? (uint8_t)BT_LIVEX(h, slot) : s[0x1D0C + slot];
    int twoSlash = (h->actCrit && s[0x9877] == 0x01);              // CE/03CC = the script carrying the 7D
    if (h->sfxAtkPosted == 0) {
      int sfxRel = h->pcAtkAnchored ? (h->pcAtkArrRel >= 0 ? h->pcAtkArrRel + CT_PC_SFX_AFTER_ARRIVAL : -1)
                                    : CT_PC_SFX_NO_WALK;
      if (sfxRel >= 0 && rel >= sfxRel) {
        if (srom && ROM_SFX_TBL_7C + wpn < (unsigned long)rl) {
          uint8_t id = CtRomByte(srom, 0x400000L, (long)(ROM_SFX_TBL_7C + wpn));                 // CD/6D4C[$A4E7]  (C1/61EB)
          battleSfxPost(h, 0x18, id, pan);                         // cmd $18 (C1/61EB `LDA #18`)
          h->sfxAtkRel = rel;
          if (getenv("CT_BATTLE_TRACE"))
            fprintf(stderr, "battlesfx f%d rel=%d op7C slot=%d wpn=%02X id=%02X pan=%02X\n",
                    h->frames, rel, slot, wpn, id, pan);
          h->sfxAtkPosted = twoSlash ? 1 : 2;                      // 1 = the 7D is still due
        } else h->sfxAtkPosted = 2;                                // no ROM -> never retry (no guessed id)
      }
    } else if (rel >= h->sfxAtkRel + CT_PC_SFX_CRIT_2ND) {         // the 7D, anchored on the 7C
      if (srom && ROM_SFX_TBL_7D + wpn < (unsigned long)rl) {
        uint8_t id = CtRomByte(srom, 0x400000L, (long)(ROM_SFX_TBL_7D + wpn));                   // CD/6DAC[$A4E7]  (C1/61F5)
        battleSfxPost(h, 0x18, id, pan);                           // cmd $18 (C1/61F5 `LDA #18`)
        if (getenv("CT_BATTLE_TRACE"))
          fprintf(stderr, "battlesfx f%d rel=%d op7D slot=%d wpn=%02X id=%02X pan=%02X\n",
                  h->frames, rel, slot, wpn, id, pan);
      }
      h->sfxAtkPosted = 2;
    }
  }
  battleSkeleton(h, rel);                                       // Crono pose+offset (auto-idles past the table clamp)
  battlePcAtkTick(h, rel);                                      // advance his run-to-victim / spring-home foot
  // Once a PC route is armed, the victim flash, the ShowDamage popup and the span end are arrival-anchored (op 18 /
  // the leap park the script for the whole travel; battle_pc_attack_sequencing.md sec. 4, battle_crit_timeline.md
  // sec. 5). While the arrival is still unknown (mid-walk) nothing downstream may fire.
  if (h->pcAtkAnchored) {
    if (h->pcAtkArrRel < 0) { strikeRel = INT_MAX; spanRel = INT_MAX; animRel = INT_MAX; }
    else {
      strikeRel = h->pcAtkArrRel + (h->actCrit ? CT_CRONO_CRIT_STRIKE : CT_PC_ATK_FLASH);
      spanRel   = h->actSpan;                                   // set on the arrival frame (melee) / at arm (crit)
      animRel   = (h->pcAtkRetEndRel >= 0) ? h->pcAtkRetEndRel + CT_PC_ATK_IDLE : INT_MAX;
    }
  }
  h->fxEnemyRearup = (!isPc && rel < animRel) ? 1 : 0;          // GATO rear-up only during its anim phase; idle
                                                                //   for the rest of the frozen span (field.c)
  if (!h->actApplied && rel >= strikeRel) {                     // the visual strike (the anim's strike moment, not
    h->actApplied = 1;                                          //   the HP apply): hurt flash + knockback.
    // The fallback route's strike, on the pinned CT_CRONO_STRIKE / CT_GATO_STRIKE frame: fired by a 1E super (C1/56CC)
    // or a physical's 50 ShowDamage (battle_span_emergence.md sec. 3; a tech's 50 is its late damage), and always
    // without a parsed script. None for an item (battle_item_slice.md sec. 5) or a miss (battle_miss_evade.md sec. 2);
    // the popup spawns late, below (battle_hp_timing.md sec. c).
    int wantStrike  = (!h->animParsed || h->animHasStrike || (h->animHasShowDmg && !h->actIsTech)) && h->actItemId == 0
                      && !h->actMiss;
    if (wantStrike) {
      // While the interpreter drives, the flash is the script's own op 0x69/0x6A. What script event marks the
      // knockback/hurt pose below is underived (battle_hurt_flash_sync.md A9.1), so they stay on strikeRel.
      if (!ascDrives) { h->flashTarget = h->actTarget; h->flashLeft = CT_FX_FLASH_DUR; h->fxFlashPal = battleFlashPal(h->actTarget); }
      if (h->actTarget >= 0 && h->actAttacker >= 0) {           //   inside the span, before the HP write lands.
        // The victim's live recoil is the victim track's own `A9 dd` (e.g. GATO's `76 00 03 | 0C | A9 04`), run by the
        // interpreter's move-forward mover (battle_enemy_move_target.md, "the move-forward mover").
        h->fxKnockTarget = h->actTarget;
        // An enemy victim's foot does not move during a hit; its recoil is its hurt pose (E3 0x0C, held ~15f;
        // battle_anim_polish2.md item 1). Not while the interpreter drives: the hurt pose is then the victim track's
        // own playAnim, published when the script reaches it.
        if (h->actTarget >= 3 && !ascDrives) {                     // (a PC victim gets no offset at all: see
          h->hurtPoseLeft = CT_ENEMY_HURT_POSE_F; h->hurtPoseTgt = h->actTarget;   //  CT_FX_KNOCK_MAG)
        }
      }
      // Crono's crit (anim 0x01, actCritFlash) lights the first of two whole-screen BG->white flashes here, fading
      // over CT_CRIT_FLASH_DUR1; the second slash's comes below (battle_timing_audit.md sec. 2). Marle's crit (0x0F,
      // her normal anim) sets actCritFlash = 0: no flash.
      if (h->actCrit && h->actCritFlash) { h->critFlashLeft = CT_CRIT_FLASH_DUR1; h->critFlashDur = CT_CRIT_FLASH_DUR1; }
    }
    battleTrace(h, "strike");
  }
  // Fallback only (no parsed script): GATO's attack-B flurry ($9877 = 0x34) pulses the struck PC's flash on each fist
  // onset (battle_polish3.md sec. 1). With the interpreter, CD/7B8F's own seven `78 46 / 69 00 / 06 05 / 20 03 / 6A /
  // 06 03 / 20 04` blocks do it.
  if (!ascDrives && !isPc && s[0x9877] == 0x34 && h->actTarget >= 0 && h->actTarget < 3 && !h->actMiss) {  // no flurry flash on a MISS
    int per = CT_FLURRY_FLASH_DWELL * 2;                                    // fist+retract period (16f)
    int flurryEnd = CT_FLURRY_FLASH_WINDUP + per * CT_FLURRY_FLASH_CYCLES;  // window [WINDUP, WINDUP+96)
    if (rel >= CT_FLURRY_FLASH_WINDUP && rel < flurryEnd &&
        ((rel - CT_FLURRY_FLASH_WINDUP) % per) == 0) {                      // a fist onset
      h->flashTarget = h->actTarget;
      h->fxFlashPal  = battleFlashPal(h->actTarget);
      h->flashLeft   = CT_FLURRY_FLASH_DUR;                                 // ~7f on -> 9f off completes the 16f period
    }
  }
  // Crono's 0x01 crit emits a second whole-screen flash at the second slash (`03 32`): flash only, fading over
  // CT_CRIT_FLASH_DUR, arrival-relative (battle_crit_timeline.md sec. 5).
  { int flash2Rel = h->pcAtkAnchored && h->pcAtkArrRel >= 0 ? h->pcAtkArrRel + CT_CRONO_CRIT_STRIKE2 : INT_MAX;
  if (h->actActive && h->actCrit && h->actCritFlash && !h->critFlash2Done && rel >= flash2Rel) {
    h->critFlash2Done = 1;
    h->critFlashLeft = CT_CRIT_FLASH_DUR; h->critFlashDur = CT_CRIT_FLASH_DUR;
    // The second slash flashes the victim too, unconditionally: op 0x69 (C1/5DD3) has no aliveness branch.
    if (h->actTarget >= 0) {
      h->flashTarget = h->actTarget; h->fxFlashPal = battleFlashPal(h->actTarget);
      h->flashLeft = CT_FX_FLASH_DUR;
    }
    battleTrace(h, "crit-flash2");
  } }
  // Late popup spawn, fallback only (battle_span_emergence.md sec. 5): birth = span end - CT_FX_POPUP_LIFE - the
  // end tail (CT_ACT_TAIL_PC / _ENEMY), so the number ages out just before the span-end HP write. One-shot
  // (popupSpawned, reset at dispatch); an action whose parsed script carries no 50 stays popup-free. An interpreted
  // script shows its numbers from its own op 0x50 (battleAscTick) instead.
  if (!h->popupSpawned && !h->ascLoaded && rel >= spanRel - (CT_FX_POPUP_LIFE + (isPc ? CT_ACT_TAIL_PC : CT_ACT_TAIL_ENEMY))) {
    if (h->actMiss || !h->animParsed || h->animHasShowDmg) battleSpawnActionPopups(h, 0);   // the op-50 gate
    else h->popupSpawned = 1;
  }
  if (h->fxKnockTarget >= 0 && rel >= animRel) { h->fxKnockTarget = -1; }  // the struck marker ends at the
                                                                       //   anim's end, not the longer frozen-span end
  if (rel >= spanRel) {                                         // span end ($A013 0<-1, C1/41BA STZ): the HP apply,
    int atk = h->actAttacker;                                  //   death and dissolve land on the last frame
    // A miss applies no HP (C1/EC39 zeros the 0x20-flagged stage before the EC99 HP write) and is no landed attack
    // (battle_miss_evade.md sec. 3), but the turn is consumed. A script-ended window (the run-off) applies nothing:
    // the flee's end writes back through C1/8212's chain.
    // The counter path's arm (C1/8626-8704), for every action that reaches its tail, hit or miss (C1/BB2D: nothing
    // reads the result); not a status timer's action 7F nor a script-ended window.
    if (!h->actStatusFx && !h->actEndByScript && !h->actCounter && !h->actDropTech)   // (C1/BC5A: no C1/BC4A, no victims)
      battleCounterArmROM(h, h->actTgtN, h->actTgtList);
    int wasCounter = h->actCounter;                          // (kept for the reload below)
    h->actCounter = 0;                                       // (a counter runs inside C1/8706's loop: it arms none)
    if (h->actStatusFx) {
      // a status timer's action 7F applies its staged slots after the close (battleStatusActClose, C1/AC85 -> C1/EC7F)
    } else if (!h->actMiss && !h->actEndByScript) {
      // C1/AC57 `JSR C1/BFA4 / JSR C1/AC85` -> C1/EC7F: every action's span end writes what its effect staged in the slots
      // $B328 (C1/EBF8 -- the damage, a heal's negated restore, an MP lane, a drain's two sides, a miss's flag-20 zero),
      // all three sets, then clears them (ED84 FD/ACFD). EC7F is called only from C1/8B0C and C1/AC85, and AC85 is every
      // action's. The when-hit counter is armed first, per victim.
      battleApplySlotsEC7F(h);
      if (!h->actStatusFx && !h->actEndByScript && !wasCounter && !h->actDropTech) battleEarlyDeathB762(h);   // C1/863D
      if (h->actItemId > 0)
        for (int vi = 0; vi < h->actTgtN && vi < 8; vi++) battleItemFxTrace(h, h->actTgtList[vi], h->actItemId);
      // The charm roll (C1/E9D5 at the physical hit tail 1D34C; battle_drop_charm.md): a PC physical hit rolls to steal
      // the target's charm item iff the attacker's staged header byte +7 bit 1 ($AE4D) is set (Ayla's Charm only).
      // Not ported: the attack-header staging ($AEE6/$AE4D, C1/1BF81 -> C1/EB0E), so the natural gate is unreachable
      // and no RNG byte is drawn here. CT_BATTLE_CHARMTEST=<chance> forces the roll for testing.
      if (isPc && !h->actIsTech && h->actItemId == 0 && h->actTgtN >= 1) {
        const char* cf = getenv("CT_BATTLE_CHARMTEST");
        if (cf) battleCharmRoll(h, atk, h->actTgtList[0], atoi(cf));   // forced only
      }
      // The status rider (C1/D338-D342) runs at dispatch, inside battleComputeDamage right after C1/DCAD; the span
      // end only writes the HP (C1/ED1A).
      if (isPc) h->pcAttacks++; else h->enemyAttacks++;
      // The multi-victim trace (battle_multitarget.md sec. 0/4): per-victim damage, resulting HP and the alive list
      // ($AF02). Only for actTgtN > 1 under CT_BATTLE_TRACE, so single-target output is unchanged.
      if (h->actTgtN > 1 && getenv("CT_BATTLE_TRACE")) {
        printf("battle-multi f%d atk=%d group=%02X n=%d", h->frames, atk, battleTechGroup(h->actTechId), h->actTgtN);
        for (int vi = 0; vi < h->actTgtN; vi++) { int vb = battleBlock(h->actTgtList[vi]);
          printf(" [cmb%d dmg%d hp%d]", h->actTgtList[vi], h->actTgtVal[vi], s[vb + 3] | (s[vb + 4] << 8)); }
        printf(" af02=%02X%02X%02X%02X\n", s[0xAF02], s[0xAF03], s[0xAF04], s[0xAF05]);
      }
    } else {                                                   // miss: no HP write, no landed-attack count
      if (!h->actEndByScript) battleApplySlotsEC7F(h);           // C1/AC85: the miss's slot (flag 20) zeroed, the slots cleared
      if (isPc) h->pcMisses++;
      // One-shot trace of the miss presentation (battle_miss_evade.md sec. 3): the target HP flat, the "MISS" popup
      // (kind 1) live, no hurt flash or hurt pose. Read by the forced-miss regression check.
      if (!h->missReported) {
        h->missReported = 1;
        int tb2 = battleBlock(h->actTarget), thp = s[tb2 + 3] | (s[tb2 + 4] << 8);
        printf("battlemiss: f%d pc=%d tgt=%d tgtHP=%d(dmg0,flat) missPopup=%d hurtPose=%d flash=%d span=%d\n",
               h->frames, atk, h->actTarget, thp, h->missPopupSpawned, (h->hurtPoseLeft > 0), (h->flashLeft > 0), h->actSpan);
      }
    }
    int statusFx = h->actStatusFx;                              // a timer handler's action 7F takes no turn: none of
    if (!statusFx) {                                            //   the turn's reload / latch / settle below (C1/895B)
    // ...but not a counter's: C1/BCE1 reloads `$B18B`'s timer at a turn's close, and a when-hit counter leaves the
    // provoking turn's C1/8706 loop through C1/882F (`$B18B := 00`) without reaching it.
    // ...nor the run-off's: its script ends the window and the flee's end goes through C1/8212's chain, so seat 0's
    // `$99DD` / `$9F22` stay as they are. battle_atb_reload.md.
    if (!wasCounter && !h->actEndByScript) {   // (NO RELOAD FOR THE RUN-OFF)
    battleAtbLoad(s, atk);                                      // reload the countdown (C1/BCE5-BCEB, C1/BD6F: a PC's $9F22 too)
    battleAtbRearm(s, atk);                                     //   ...and re-arm its flag (C1/BCEE-BCF5)
    }
    // C1/BDB3 -- a PC tech reloads every participant ($B2EA, $B2EB, $B2EC; FF ends the list): `$AFAB = $B158` +
    // C1/BD6F, then `$AFAB += $AFAB * f / 10` (cap FF; f = CC/2BDC[id] & 0F for k = 1, CC/2BEB[id] & 0F for k = 2),
    // mirrored to $9F22. Participant 0's factor never applies (C1/BE17 divides by the $2A C1/C90B left, 0).
    // battle_dual_triple_techs.md sec. 8.
    if (isPc && h->actDropTech) {                              // C1/C72B `$AF23 = 1` -> C1/BB8B -> C1/BC5A: C1/BDB3 for the
      int fl = s[0xB03A + atk];                                 //   tech whose pass was empty (`$B188 = 0`, the flag's record
      s[0xAF23] = 1; s[0xB188 + atk] = 0;                       //   arm), then C1/BCF8 (`STZ $AF22`, C1/BD6B)
      if (fl) s[0x93EE + atk * 7] = 0;
      battleTechCoReloadBDB3(h, h->actDropTech);
      s[0xAF22] = 0;
    } else if (isPc && h->actTechId > 0) battleTechCoReloadBDB3(h, h->actTechId);
    if (isPc && !wasCounter) battleCloseRecordsBCF8(h, atk);   // C1/BCE1 / C1/BC5A, both into C1/BCF8
    }
    if (isPc && atk >= 0 && atk < 3 && !statusFx) h->pcInTurn[atk] = 0;   // battle_atb_reload.md sec. D: clear the turn
                                                               //   latch at span end (C1:85D8, the C1:BCEB reload twin) ->
                                                               //   the seat re-arms only after a full recharge
    // The acting PC already left the queue at dispatch (battleOpenAction): no dequeue here.
    // The enemy's turn returns into C1/84D9 and C1/84E9 `JMP C1/860A`: the disabled-seat sweep C1/883D, then
    // C1/860D-8626 -- the $B186 bit and the dead-flag sweep C1/B223, which revives a fallen PC with a lifeline
    // (battleH12Tail) before the eval C1/881C. The action's own FD/ACEE comes first (C1/8E88 in C1/8E78's tail,
    // FD/AB30's after its C1/AC57). A PC's committed command (C1/85CE `JSR C1/B967`) returns into C1/85D1 -> C1/860D
    // the same way, past C1/883D (h12TailPc).
    int tailWaits = 0, tailRan = 0;
    int turnSlot = (!isPc && atk >= 3 && atk < 11) ? atk - 3 : -1;
    if (h->stSweepAtEnd && h->stSweepAtEnd == atk + 1 && !statusFx) {
      h->stSweepAtEnd = 0;
      battleShowRecordsClear(s);                                // C1/8E88 JSL FD/ACEE
      battleDisabledSweep883D(h);
      tailWaits = battleH12Tail(h, LL_CONT_H12, turnSlot); tailRan = 1;   // (C1/881C waits with a revive)
    } else if (h->h12TailPc && isPc && !statusFx && !h->actForced && !h->actEndByScript) {
      h->h12TailPc = 0;
      battleShowRecordsClear(s);                                // the command's FD/ACEE (C1/BC56 / C1/C01D)
      tailWaits = battleH12Tail(h, LL_CONT_H12, -1); tailRan = 1;
    }
    // A counter's close: C1/8780 `JSR C1/8CF9` returns into C1/8787 `JSR C1/B223` -- the sweep, which takes a fallen enemy
    // that countered off the roster again -- then the loop's tail and its step-less C1/881C (battleSpanEndArm). A lifeline revive the sweep
    // meets waits there as on the handler's own tail, and the eval after it (battleLifelineResume -> battleH12TailRest).
    if (!tailRan && turnSlot >= 0) {
      int ctrMore = 0;                                          // another victim's counter still in the loop (C1/87FE ->
      if (wasCounter)                                           //   C1/8694): C1/881C's eval waits for the loop's end
        for (int k2 = 0; k2 < 8; k2++) if (h->enCounterDelay[k2] > 0) ctrMore = 1;
      if (wasCounter && battleDeadFlagSweep(h, 0, LL_CONT_H12)) { h->llSlot = turnSlot; tailWaits = 1; }
      else if (ctrMore) {
        // One counter's end goes straight to the next victim's (C1/8E7D -> C1/87FE -> C1/8694) with no C1/8C09 eval
        // between, so only the step runs here.
        if (h->aiTurnAdv[turnSlot]) { h->aiTurnAdv[turnSlot] = 0; battleAiAdvance(h, turnSlot); }
      }
      else battleSpanEndArm(h, turnSlot);
    }
    // No re-aim here: a PC's facing after its action is whatever its script left (a plain attack's own op 72, C1/5FDE ->
    // C1/75CC), until the idle walk's re-aim latch C1/2F22 turns him and publishes the pose.
    s[0xA013] = 0;                                              // clear the action freeze: the tick gate + ATB unfreeze
                                                                //   ($95DB, the command sub-mode, is not touched)
    // FD/ACEE on the closing frame -- the caller's, after C1/AC57 returns: not for the revive's action 7A, whose caller
    // (the sweep) runs it after the message (C1/B38A).
    if (!tailWaits && !(statusFx && h->stActHandler == BATTLE_LL_HANDLER)) battleShowRecordsClear(s);
    h->actActive = 0; h->actAttacker = -1; h->actTarget = -1; h->fxAtkPal = -1; h->fxAtkPose = -1;
    h->actTgtN = 1; h->actTgtList[0] = -1; h->actTgtVal[0] = 0;  // battle_multitarget.md: consume the per-action victim list (no stale leak)
    h->fxEnemyRearup = 0; h->fxKnockTarget = -1;                    // the struck marker ended at animRel (above)
    battleTrace(h, "act-end");                                 // span end: HP applies and timers reload here
    // C1/4119 JSL CC/F06B, the close's wipe -- once per action: a script-ended tail ran it at C1/4116 already (above);
    // a second one would restart `$9931` (CC/F0E6) late.
    if (!h->actCloseWiped) { battleCloseRebase40FB(h); CtBattlePcLadderWipe(h);     // C1/40FB-4114, C1/4119
                             battleStatusCloseService(h); }      // C1/411D-4131: scan all eleven, dispatch after each
    h->actCloseWiped = 0;
    // The action loop's exit posts #FF, once per action: the frame C1/40CE `LDA $9876 / BEQ loop` falls through,
    // C1/40D3 posts `$1E01 = FF / $1E00 = 18` with no pan write, then tears the action down. (What id $FF means to the
    // sound driver is not derived.)
    if (!h->actEndByScript && !h->actScriptEnd) {             // (a script-ended window posted it on its own exit frame)
      if (battleSfxPostScriptNoPan(h, 0x18, 0xFF) || !gBattleSndOn)
        if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battlesfx f%d act-end id=FF (C1/40D3, no pan)\n", h->frames);
    }
    h->actEndByScript = 0; h->actEndRel = 0; h->actScriptEnd = 0; h->actEndHold = 0;
    if (statusFx) { h->actStatusFx = 0; battleStatusActClose(h); }   // C1/41BA's return: C1/AC85 -> C1/EC7F, the handler's tail
    if (h->actForced) { h->actForced = 0; s[0xAF23]++; }             // ...or FD/AB30's: FD/AB72 / AB9E `INC $AF23`
    h->actDropTech = 0;
  }
}

// XP level-up and stat growth for one PC battle block, C1/F623 (F7B9 threshold, F871 HP/MP growth, the F633 core-stat
// recompute; battle_victory_rewards.md). All writes are block-relative ($5E2D+seat*0x80), so the battle-end
// block -> sheet writeback carries them to $2600. apply == 0 = read-only prediction (the "level up!" message);
// apply != 0 = write the block. Returns the number of levels gained.
int CtBattleLevelUp(uint8_t* mem, const uint8_t* rom, long romLen,
                    uint32_t b, int id, int xpEarned, int apply) {
  if (!mem || id < 0 || id >= 8) return 0;
  if (mem[b + 0x1D] & 0x80) return 0;                    // dead PC -> no reward/level-up (C1/F7C1 block+0x1D bit7)
  if (!rom || romLen < (long)(ROM_XP_THRESH + 100 * 2)) return 0;   // ROM growth tables required
  // the 6 grown core stats: {base offset (block+0x2F..), growth-rate index (CC/25FA), current offset (+0x0B..)}.
  // Speed (+0x0D, rate index 2) is absent: its rate is 0 for every char, so the ROM never changes it.
  static const uint8_t SG[6][3] = {
    {0x2F,0,0x0B},{0x30,1,0x0C},{0x32,3,0x0F},{0x33,4,0x10},{0x34,5,0x0E},{0x35,6,0x11} };
  int lvl  = mem[b + 0x12];
  int next = mem[b + 0x2B] | (mem[b + 0x2C] << 8);
  int earned = xpEarned, gained = 0;
  while (earned > 0 && lvl < 99) {                        // C1/F950 re-calls F623 while earned XP ($B28C) remains
    if (earned >= next) {                                 // C1/F7F5: earned >= NEXT -> level up
      earned -= next; lvl++;                              // C1/F80E earned -= NEXT ; C1/F814 level++
      next = CtRomByte(rom, 0x400000L, (long)(ROM_XP_THRESH + lvl * 2)) | (CtRomByte(rom, 0x400000L, (long)(ROM_XP_THRESH + lvl * 2 + 1)) << 8);   // C1/F83D reload NEXT
      if (apply) {
        mem[b + 0x12] = (uint8_t)lvl;                     // C1/F818 level
        int mhp = mem[b + 0x5] | (mem[b + 0x6] << 8);     // maxHP += first-matching pair gain (C1/F871), clamp 999
        for (int k = 0; k < 8; k += 2) if (CtRomByte(rom, 0x400000L, (long)(ROM_HP_GROW + id * 8 + k)) >= lvl) { mhp += CtRomByte(rom, 0x400000L, (long)(ROM_HP_GROW + id * 8 + k + 1)); break; }
        if (mhp > 999) mhp = 999; mem[b + 0x5] = (uint8_t)mhp; mem[b + 0x6] = (uint8_t)(mhp >> 8);
        int mmp = mem[b + 0x9] | (mem[b + 0xA] << 8);     // maxMP += pair gain (C1/F8C0), clamp 99
        for (int k = 0; k < 8; k += 2) if (CtRomByte(rom, 0x400000L, (long)(ROM_MP_GROW + id * 8 + k)) >= lvl) { mmp += CtRomByte(rom, 0x400000L, (long)(ROM_MP_GROW + id * 8 + k + 1)); break; }
        if (mmp > 99) mmp = 99; mem[b + 0x9] = (uint8_t)mmp; mem[b + 0xA] = (uint8_t)(mmp >> 8);
        for (int j = 0; j < 6; j++) {                     // core stat = base + rate*(level-1)/100 (C1/F633), clamp 99
          int v = mem[b + SG[j][0]] + CtRomByte(rom, 0x400000L, (long)(ROM_STAT_RATE + id * 7 + SG[j][1])) * (lvl - 1) / 100;
          mem[b + SG[j][2]] = (uint8_t)(v > 99 ? 99 : v);
        }
      }
      gained++;
      if (lvl >= 99) { next = 0; break; }                 // C1/F85F: reaching level 99 zeroes NEXT
    } else {                                              // C1/F84F: earned < NEXT -> NEXT -= earned, sequence done
      next -= earned; earned = 0;
    }
  }
  if (apply) { mem[b + 0x2B] = (uint8_t)next; mem[b + 0x2C] = (uint8_t)(next >> 8); }
  return gained;
}
// ---- C1/F205: the victory's tech pass (single techs, then the dual and triple techs), on WRAM ----
// Called from C1/F9E3 after the level-ups, with $B2DB-$B2DD = the TP earned (FD/ABF6 sums each enemy's CC/5E06;
// FD/B758 clears it at the boot). The routines and the two odd ROM readings (F45F's pass past a char's last tech;
// C1/F533 marks the seat $B1F4 the loop left): disasm/notes/battle_tech_learn.md parts 1 and 7; `ct --sweeptechpass`
// checks it. $7F01E0 is passed in (the port's $7F page is the field's); every direct-page word the ROM writes is
// written.
static uint16_t tpW(const uint8_t* s, int a) { return (uint16_t)(s[a] | (s[a + 1] << 8)); }
static void tpWs(uint8_t* s, int a, int v) { s[a] = (uint8_t)v; s[a + 1] = (uint8_t)(v >> 8); }
static uint8_t tpCC(const uint8_t* rom, int x) { return CtRomByte(rom, 0x400000L, (long)(0x0C0000 + (x & 0xFFFF))); }
// C1/F45F
static void techF45F(uint8_t* s, const uint8_t* rom, uint8_t m7f) {
  int id = s[0xB2D1];
  s[0x3B] = tpCC(rom, 0x276A + ((id << 1) & 0xFF));                // F460 ASL (8-bit) / LDA $CC276A,X
  int t = (s[0x2830 + id] + s[0x3B]);                             // F46F LDA $2830,X / CLC / ADC $3B
  int cy = t > 0xFF;
  tpWs(s, 0x28, t & 0xFF); tpWs(s, 0x2A, 0x000B);                 // F475 TAX / STX $28 ; LDX #000B / STX $2A
  battleMul16(s, cy);                                             // F47D JSR C1/C90B
  int tid11 = tpW(s, 0x2C);
  if (tpCC(rom, 0x1BEB + tid11) & 0x80) {                         // F482 LDA $CC1BEB,X / AND #80
    int m = (1 << id) & 0xFF;                                     // F48F LDA #01 / ASL x id
    if (!(m & m7f)) return;                                       // F49A AND $7F01E0 / BNE / BRA ->F4DE
  }
  s[0xB2AF] |= 0x10;                                              // F4A2
  int x = tpW(s, 0x00);
  int cd = tpW(s, 0x5E5A + x), pool = tpW(s, 0xB2DB);            // F4AF LDA $5E5A,X / CMP $B2DB
  if (cd <= pool) {                                               // BEQ / BCS
    s[0xB2DA] = 0;                                                // F4BC
    tpWs(s, 0x5E5A + x, (pool - cd) & 0xFFFF);                    // F4C3-F4CC
  } else tpWs(s, 0x5E5A + x, (cd - pool) & 0xFFFF);               // F4D1-F4D8
}
// C1/F4DF
static void techF4DF(uint8_t* s, const uint8_t* rom) {
  int p = tpW(s, 0x02);                                           // $2830 + id
  int c = s[p];
  s[0x0A] = 0x80;
  for (int a = c; a != 0; a = (a - 1) & 0xFF) s[0x0A] >>= 1;      // F4E3-F4ED
  s[(p + 7) & 0xFFFF] |= s[0x0A];                                 // F4EF LDA $0007,X / ORA $0A / STA
  s[0xB2B3 + tpW(s, 0xB1F4)] |= 0x08;                             // F4F9-F501
  int id = s[0xB2D1];
  s[0xB3CE + tpW(s, 0xB3CC)] = (uint8_t)(s[0x2830 + id] + s[0x3B]);   // F504-F511
  s[0xB3CC]++;                                                    // F514 INC $B3CC (8-bit)
  c = (s[p] + 1) & 0xFF; s[p] = (uint8_t)c;                       // F517-F51D
  if (c >= tpCC(rom, tpW(s, 0x04) + 1)) s[0x5E2F + tpW(s, 0x00)] |= 0x10;   // F520-F52F
}
// C1/F39A
static void techF39A(uint8_t* s, const uint8_t* rom, uint8_t m7f) {
  tpWs(s, 0x30, tpW(s, 0xB2DB));                                  // F39A LDX $B2DB / STX $30
  for (int guard = 0; guard < 64; guard++) {
    s[0xB2DA] = 0xFF;                                             // F39F
    techF45F(s, rom, m7f);
    if (s[0xB2DA] == 0xFF) break;                                 // F3AB -> F419
    int id = s[0xB2D1];
    tpWs(s, 0x02, 0x2830 + id);                                   // F3AF-F3B8
    tpWs(s, 0x04, 0x276A + ((id << 1) & 0xFF));                   // F3BD-F3C7
    if (s[0x5E2F + tpW(s, 0x00)] & 0x10) break;                   // F3CC-F3D3
    techF4DF(s, rom);
    tpWs(s, 0x0A, (id << 4) & 0xFFFF);                            // F3D9-F3E2 (16-bit ASL x4)
    int x = ((s[tpW(s, 0x02)] << 1) & 0xFF) + tpW(s, 0x0A);       // F3E7 LDA $0000,X / ASL (8) / ADC $0A (16)
    int th = CtRomByte(rom, 0x400000L, (long)(0x0C0000 + ((0x26FA + x) & 0xFFFF))) | (CtRomByte(rom, 0x400000L, (long)(0x0C0000 + ((0x26FB + x) & 0xFFFF))) << 8);   // LDA $CC26FA,X
    int b = tpW(s, 0x00), cd = tpW(s, 0x5E5A + b);
    if (th < cd) {                                                // F3F9 CMP $5E5A,X / BCS
      tpWs(s, 0x28, th);                                          // F3FE STA $28
      tpWs(s, 0xB2DB, cd);                                        // F400-F403
      tpWs(s, 0x5E5A + b, th);                                    // F406-F408
    } else tpWs(s, 0x5E5A + b, (th - cd) & 0xFFFF);               // F40D-F411
  }
  tpWs(s, 0xB2DB, tpW(s, 0x30));                                  // F419 LDX $30 / STX $B2DB
  int b = tpW(s, 0x00);
  int sum = tpW(s, 0xB2DB) + tpW(s, 0x5E43 + b);                  // F421-F42A
  tpWs(s, 0x5E43 + b, sum & 0xFFFF);
  if (sum > 0xFFFF) s[0x5E45 + b]++;                              // F42D-F431
  if (tpW(s, 0x5E43 + b) >= 0x967F && s[0x5E45 + b] >= 0x98) {   // F43B-F44A
    s[0x5E43 + b] = 0x7F; s[0x5E44 + b] = 0x96; s[0x5E45 + b] = 0x98;
  }
}
// C1/F2DB
static void techF2DB(uint8_t* s) {
  s[0xB2D3] = 0; s[0xB2D4] = 0; s[0xB2D5] = 0;
  for (int i = 0; i < 3; i++) {                                   // F2E5-F32D, one arm per seat
    s[0x0A] = 0x80;
    int a = s[0xAEFF + i];
    if (a == 0xFF) continue;
    for (; a != 0; a = (a - 1) & 0xFF) s[0x0A] >>= 1;
    s[0xB2D3 + i] = s[0x0A];
  }
  #define TPSWAP(p, q) do { if (!(s[p] < s[q])) { uint8_t t_ = s[p]; s[p] = s[q]; s[q] = t_; } } while (0)
  TPSWAP(0xB2D3, 0xB2D4); TPSWAP(0xB2D3, 0xB2D5); TPSWAP(0xB2D4, 0xB2D5);   // F330-F36F (CMP / BCC: swap when >=)
  #undef TPSWAP
  s[0xB2D6] = s[0xB2D3] | s[0xB2D4]; s[0xB2D7] = s[0xB2D3] | s[0xB2D5];
  s[0xB2D8] = s[0xB2D4] | s[0xB2D5]; s[0xB2D9] = s[0xB2D3] | s[0xB2D4] | s[0xB2D5];
}
// C1/F533
static void techF533(uint8_t* s, const uint8_t* rom) {
  tpWs(s, 0x10, 0); tpWs(s, 0x12, 0);                             // F533-F537
  s[0x0C] = s[0xB2DE];
  do {                                                            // F53E-F557
    int c = s[0x0C] & 0x80; s[0x0C] <<= 1;
    if (c) { s[0xB2E1 + tpW(s, 0x10)] = s[0x2830 + tpW(s, 0x12)]; s[0x10]++; }
    s[0x12]++;
  } while (s[0x12] < 7);
  s[0xB2E1 + tpW(s, 0x10)] = 0xFF;                                // F559-F55D
  s[0xB2DF] = 0x80;
  for (int guard = 0; guard < 256; guard++) {                     // F565
    if (!(s[tpW(s, 0x00)] & s[0xB2DF])) {                         // F565-F56D
      tpWs(s, 0x0E, 0); tpWs(s, 0x10, 0);                         // F572-F576
      s[0xB2E9] = 0;
      int ok = 1;
      for (;;) {                                                  // F57D
        int lv = s[0xB2E1 + tpW(s, 0x10)];
        if (lv == 0xFF) break;
        s[0x0E] = (uint8_t)lv;
        if (lv < tpCC(rom, tpW(s, 0x04) + tpW(s, 0x10))) { s[0xB2E9] = 0xFF; ok = 0; break; }   // F593-F59D
        s[0x10]++;                                                // F5A2 INC $10
      }
      if (ok) {                                                   // F5A6
        tpWs(s, 0x28, s[0xB304]); tpWs(s, 0x2A, 0x000B);
        battleMul16(s, 1);                                        // (carry: F582's `CMP #FF` that ended the list: set)
        if (!(tpCC(rom, 0x1BEB + tpW(s, 0x2C)) & 0x80)) {         // F5B7-F5BD
          s[tpW(s, 0x00)] |= s[0xB2DF];                           // F5BF-F5C7
          if (s[0x10] == 2) {
            s[0xB305 + s[0xB30F]] = s[0xB304]; s[0xB30F]++;       // F5D0-F5DA
            s[0xB2B3 + tpW(s, 0xB1F4)] |= 0x04;
          } else if (s[0x10] == 3) {
            s[0xB310] = s[0xB304];
            s[0xB2B3 + tpW(s, 0xB1F4)] |= 0x02;
          }
        }
      }
    }
    s[0xB304]++;                                                  // F601
    tpWs(s, 0x04, (tpW(s, 0x04) + 3) & 0xFFFF);                   // F604-F60A (three 16-bit INCs)
    s[0xB2DF] >>= 1;
    s[0xB2E0]--;
    if (s[0xB2E0] == 0) break;                                    // F618-F61F
  }
}
// C1/F205
static void battleTechPass(uint8_t* s, const uint8_t* rom, uint8_t m7f) {
  for (int x = 0; x < 0x0A; x++) s[0xB305 + x] = 0xFF;            // F205-F210
  s[0xB310] = 0xFF; s[0xB30F] = 0;
  s[0xB2D0] = 0;
  do {                                                            // F21C
    int k = s[0xB2D0];
    if (s[0xAEFF + k] != 0xFF) {
      tpWs(s, 0xB3CC, (k << 3) & 0xFF);                           // F224-F22B (8-bit ASLs, STX)
      tpWs(s, 0xB1F4, k);                                         // F231 REP / STA $B1F4
      tpWs(s, 0x00, (k << 7) & 0xFFFF);                           // F236 XBA / LSR / STA $00
      if (!(s[0x5E2F + tpW(s, 0x00)] & 0x10)) {
        s[0xB2D1] = s[0x5E2D + tpW(s, 0x00)];                     // F245-F248
        techF39A(s, rom, m7f);
      }
    }
    s[0xB2D0]++;
  } while (s[0xB2D0] < 3);
  techF2DB(s);
  s[0xB2D0] = 0;
  do {                                                            // F25F
    tpWs(s, 0x02, 0x2778); s[0xB2D2] = 0;
    for (;;) {                                                    // F268
      int x = tpW(s, 0x02), m = tpCC(rom, x);
      if (m == 0xFF) break;
      s[0x08] = (uint8_t)m;
      if (m == s[0xB2D6 + s[0xB2D0]]) {                          // F277-F27D
        if (tpCC(rom, x + 1) != 0xFF) {                           // F28D
          tpWs(s, 0x00, 0x283E + s[0xB2D2]);                      // F295-F29F
          s[0xB2DE] = s[0xB2D6 + s[0xB2D0]];
          s[0xB304] = tpCC(rom, x + 1); s[0xB2E0] = tpCC(rom, x + 2);
          tpWs(s, 0x04, tpCC(rom, x + 3) | (tpCC(rom, x + 4) << 8));
          techF533(s, rom);
        }
        break;
      }
      tpWs(s, 0x02, (x + 5) & 0xFFFF); s[0xB2D2]++;              // F27F-F286
    }
    s[0xB2D0]++;
  } while (s[0xB2D0] < 4);
}
void CtBattleTechPass(uint8_t* mem, const uint8_t* rom, uint8_t m7f01e0) { battleTechPass(mem, rom, m7f01e0); }
// The victory's call: the pool $B2DB-$B2DD = the TP the battle earned (FD/ABF6's per-kill sum = the port's rewTp), then
// C1/F205 (C1/F9E3, after the level-ups).
void CtBattleVictoryTechPass(uint8_t* mem, const uint8_t* rom, int tp, uint8_t m7f01e0) {
  mem[0xB2DB] = (uint8_t)tp; mem[0xB2DC] = (uint8_t)(tp >> 8); mem[0xB2DD] = (uint8_t)(tp >> 16);
  battleTechPass(mem, rom, m7f01e0);
}


// Resolve the per-death drop candidates (h->dropPend[], in death order) into h->rewDrops[] (battle_drop_charm.md).
// FD/AC08: per candidate a rand(0..99) on the $26 stream (C1/FDCB = AF22), taken iff < 0x5A (90); identical ids
// deduplicated (FD/AC32). Called once at victory entry (battleBuildResults).
// Note: the port draws at victory, not at each death as the ROM does, so the draws sit elsewhere on the $26 stream.
void battleRollDrop(CtBattleHost* h, int id) {
  long rl = 0; const uint8_t* rr = CtBattleRom(&rl);
  int roll = battleRng(h->mem, rr, 99);                       // FD/AC1F-AC23 `LDA #64 / JSL C1/FDCB` -- rand(0..99)
  int took = (roll < 0x5A);                                   // FD/AC27 CMP #5A / BCS skip
  if (took) {
    int seen = 0;
    for (int di = 0; di < h->rewDropN; di++) if (h->rewDrops[di] == id) seen = 1;    // dedup (FD/AC2D-AC32)
    if (!seen && h->rewDropN < 3) h->rewDrops[h->rewDropN++] = id;
  }
  const char* tr = getenv("CT_BATTLE_TRACE");
  if (tr && *tr) fprintf(stderr, "battle-drop f%d drop%02X roll=%d(<90) took=%d dropN=%d\n", h->frames, id, roll, took, h->rewDropN);
}
static void battleResolveDrops(CtBattleHost* h) {
  long rl = 0; const uint8_t* rr = CtBattleRom(&rl);
  const char* tr = getenv("CT_BATTLE_TRACE");
  for (int k = 0; k < h->dropPendN; k++) {
    int id = h->dropPend[k];
    int roll = battleRng(h->mem, rr, 99);                     // rand(0..99) via C1/FDCB=AF22 -- one draw / eligible death
    int took = (roll < 0x5A);                                 // < 90 -> the drop lands (FD/AC27 CMP #5A / BCS skip)
    if (took) {
      int seen = 0;
      for (int di = 0; di < h->rewDropN; di++) if (h->rewDrops[di] == id) seen = 1;    // dedup (FD/AC32)
      if (!seen && h->rewDropN < 3) h->rewDrops[h->rewDropN++] = id;
    }
    if (tr && *tr) fprintf(stderr, "battle-drop k%d drop%02X roll=%d(<90) took=%d dropN=%d\n", k, id, roll, took, h->rewDropN);
  }
  h->dropPendN = 0;                                           // consumed (single-shot)
  // The guaranteed (drop == charm) half -- $B2AA[0..2], FD/AC4D: no roll, dedup within this half only
  // (FD/AC4F scans $B2AA,Y for Y=0..2; a rolled Tonic and a charm Tonic can both grant). Appended after
  // the rolled half, as the ROM's grant walk consumes the one 6-slot array in order.
  { int rolledN = h->rewDropN;
    for (int k = 0; k < h->charmPendN; k++) {
      int id = h->charmPend[k], seen = 0;
      for (int di = rolledN; di < h->rewDropN; di++) if (h->rewDrops[di] == id) seen = 1;
      if (!seen && h->rewDropN < rolledN + 3 && h->rewDropN < 6) h->rewDrops[h->rewDropN++] = id;
      if (tr && *tr) fprintf(stderr, "battle-drop charm%d drop%02X GUARANTEED dropN=%d\n", k, id, h->rewDropN);
    }
    h->charmPendN = 0; }
}

// Build the victory results line sequence from the accumulated totals (battle_results_window.md sec. V2), in the
// ROM's template order (XP -> TP -> Gold -> item(s) -> level-up(s)), skipping zero/absent lines. Called once when
// victory is entered; battleResultsTick then walks the sequence on the ROM's own cadence (CD/01B3): the lines
// auto-advance, they do not wait for A.
static void battleBuildResults(CtBattleHost* h) {
  battleResolveDrops(h);                                      // battle_drop_charm.md: roll the pending drops first
  h->resultN = 0; h->resultLine = -1; h->resultPhase = -1; h->resultPhaseT = 0;
  // The tech pass, read-only: C1/F205 on a copy of the WRAM -- what this victory will learn, single, dual and triple
  // (fieldBattleFinish applies it on the real one, from the same blocks and $2830.., untouched in between). It runs
  // first because it is also what decides the TP line (below).
  long rl = 0; const uint8_t* rr = CtBattleRom(&rl);
  static uint8_t tpv[0x10000];
  memcpy(tpv, h->mem, sizeof tpv);
  if (rr) CtBattleVictoryTechPass(tpv, rr, h->rewTp, h->glb ? h->glb[0x1E0] : 0);
  if (h->rewXp > 0) { h->resultKind[h->resultN] = 0; h->resultVal[h->resultN] = h->rewXp; h->resultN++; }  // XP
  // The TP line is FD/AD32's: `LDA $B2AF / BIT #10 / BEQ` before the total's own test (AD39-AD41), and bit 4 has one
  // writer, C1/F4A2 -- in the tech pass's C1/F45F, past `CC/1BEB[tech*11] bit 7 -> AND $7F01E0 / BNE` for each present
  // seat's next tech. A party whose next techs are all gated ($7F01E0 = 0 before Spekkio) earns the TP and shows no
  // line.
  if (h->rewTp > 0 && (tpv[0xB2AF] & 0x10)) { h->resultKind[h->resultN] = 1; h->resultVal[h->resultN] = h->rewTp; h->resultN++; }
  if (h->rewGp > 0) { h->resultKind[h->resultN] = 2; h->resultVal[h->resultN] = h->rewGp; h->resultN++; }  // Gold
  for (int d = 0; d < h->rewDropN && h->resultN < CT_BATTLE_RESULT_MAX; d++) {                             // items
    h->resultKind[h->resultN] = 3; h->resultVal[h->resultN] = h->rewDrops[d]; h->resultN++;
  }
  // The seats' lines, FD/AD8C-AE4E, seat 0 to 2 (`$AEFF,X = FF` skips a seat, FD/AD96), levels before techs: AD99 id 4
  // a level (`$B2B0,X` bit 7, `DEC $B311,X`), ADBF id 5 a tech of `$B3CE[seat*8 ..]` (`$B2B3,X` bit 3), AE05 / AE2D
  // ids 6 / 7 (bits 2 / 1, C1/F2DB's lists $B305 and $B310).
  // The predictions are read-only (apply=0): fieldBattleFinish applies the blocks from the same block+0x12 / +0x2B /
  // +0x2D and $2830 / $2837, untouched in between. glb = the $7F page for the magic-unlock gate.
  {
    for (int seat = 0; seat < 3; seat++) {
      uint8_t id = h->mem[0xAEFF + seat];                                        // FD/AD96 `LDA $AEFF,X / CMP #FF`
      if ((id & 0x80) || id >= 8) { h->rewLevels[seat] = 0; continue; }
      int g = CtBattleLevelUp(h->mem, rr, rl, kPcBlock[seat], id, h->rewXp, 0);   // predict (apply=0) = $B311,seat
      h->rewLevels[seat] = g;
      for (int k = 0; k < g && h->resultN < CT_BATTLE_RESULT_MAX; k++) {
        h->resultKind[h->resultN] = 4; h->resultVal[h->resultN] = id; h->resultN++;
      }
      if (id >= 7) continue;
      // Message 5 (FD/ADBF, `$B2B3,X` bit 3): the seat's techs, C1/F4DF's list $B3CE[seat*8 ..] -- the tech levels
      // the pass raised ($2830[id], each entry `base + the level before it`).
      int base = rr ? CtRomByte(rr, 0x400000L, (long)(0x0C276A + ((id << 1) & 0xFF))) : 0;
      for (int t = h->mem[0x2830 + id]; t < tpv[0x2830 + id] && h->resultN < CT_BATTLE_RESULT_MAX; t++) {
        h->resultKind[h->resultN] = 5; h->resultVal[h->resultN] = (id << 8) | ((base + t) & 0xFF); h->resultN++;
      }
      // Messages 6 and 7 (FD/AE05 / AE2D): the dual techs $B305[..] and the triple $B310, under the seat C1/F533 marked
      // (`$B2B3,X` bits 2 / 1 -- the last present seat, the $B1F4 its seat loop left).
      if (tpv[0xB2B3 + seat] & 0x04)
        for (int i = 0; i < 10 && tpv[0xB305 + i] != 0xFF && h->resultN < CT_BATTLE_RESULT_MAX; i++) {
          h->resultKind[h->resultN] = 6; h->resultVal[h->resultN] = tpv[0xB305 + i]; h->resultN++;
        }
      if ((tpv[0xB2B3 + seat] & 0x02) && h->resultN < CT_BATTLE_RESULT_MAX) {
        h->resultKind[h->resultN] = 7; h->resultVal[h->resultN] = tpv[0xB310]; h->resultN++;
      }
    }
  }
  { const char* t = getenv("CT_BATTLE_TRACE");   // results-box line sequence built at victory (kinds; 5=tech-learn)
    if (t && *t && h->resultN > 0) {
      fprintf(stderr, "battle-results seq=");
      for (int i = 0; i < h->resultN; i++) fprintf(stderr, "%s%d:%X", i?",":"", h->resultKind[i], h->resultVal[i]);
      fprintf(stderr, "\n");
    } }
  if (h->resultN > 0) h->resultLine = 0;                                                                   // first line
}

// ---- Results message machine (CD/01B3; disasm/notes/battle_results_box_timing.md 1.4) ----
// A phase counter per line: build + open (CD/01D2, $CCEC = 0x10), phase 0 = 16 frames, box up (CD/020A), phase 1 = the
// dwell CD/019D[($2991>>3)&7] (CD/01EE; A only cuts it, and a held A still costs a frame), close (CD/01FD), phase 2 =
// 16 frames, box down, phase 3 = the next line's build. Real-frame paced (CD/3E75 spins on $CA20, not on $993A).
// CF/FBE5-FCE9, the module's exit after its records: the FCB5 loop (`STZ $E5` / CF/FCFB / `INC $E5` / CF/FCFB) runs
// until `$A4` reads 3 (the NMI's CF/E477 steps it), then `LDA #FF / STA $0900`, CF/FCCF-FCE4 and FCE9 `JSL CD/0006` ->
// CD/03B4.
static void battleFbe5Begin(CtBattleHost* h) {
  h->mem[0x00E5] = 0;                                             // FCB5 STZ $E5 (then the first wait)
  h->fbe5St = 1; h->handoffLeft = 1;                               // (handoffLeft: "in the exit", for the gates above)
}
// CF/FCCF-FCE4: `REP #20 / LDY #000C / TYX / LDA $CCFC1E,X / TAX / LDA $2603,X / BNE / INC $2603,X / DEY / DEY / BPL` --
// CC/FC1E = the seven sheets' offsets (0000 0050 .. 01E0): a character whose curHP word is 0 leaves the fight with 1.
static void battleFbe5HpFloor(CtBattleHost* h) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  if (!rom) return;
  for (int y = 0x0C; y >= 0; y -= 2) {
    int a = 0x2603 + (CtRomByte(rom, 0x400000L, (long)(0x0CFC1E + y)) | (CtRomByte(rom, 0x400000L, (long)(0x0CFC1E + y + 1)) << 8));
    if (!(s[a] | (s[a + 1] << 8))) {
      s[a] = 1;                                                   // INC $2603,X (16 bits, from 0)
      if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battle-hpfloor f%d $%04X 0 -> 1 (CF/FCDF)\n", h->frames, a);
    }
  }
}
// One frame of CF/FBE5's waits, after this frame's NMI (battleUploadService). Returns 1 on the frame CF/FCCF runs.
static int battleFbe5Step(CtBattleHost* h) {
  uint8_t* s = h->mem;
  switch (h->fbe5St) {
    case 1: s[0x00E5]++; h->fbe5St = 2; return 0;                 // FCBA INC $E5 / FCBC JSR CF/FCFB
    case 2:
      if (s[0x00A4] != 3) { s[0x00E5] = 0; h->fbe5St = 1; return 0; }   // FCBF-FCC3 BNE ->FCB5: STZ $E5, wait
      // FCC9's `STA $0900` sets the X-high bit of OAM entries 0-3, so the bracket or the target hand is off screen from
      // the next NMI on (the entries' latches, shipped by battleNmiHead). MEASURED on the rule's cartridge, playthrough
      // leg 157: `$0900 = FF by CF/FCCC` on f21230 (the bracket) and f8904 (the hand), gone from the picture two later.
      s[0x00E5] = 0; s[0x0900] = 0xFF; h->brkOn = 0; h->handVis = 0; h->fbe5St = 3; return 0;   // FCC5-FCC9, FCCC JSR CF/FCFB
    case 3: battleFbe5HpFloor(h); h->fbe5St = 0; return 1;        // FCCF-FCE4, FCE9 JSL CD/0006
  }
  return 0;
}
void CtBattleVictoryRewards(CtBattleHost* h);   // C1/83D2-83F2 (with the module's end tails, below)
static void battleModuleTail(CtBattleHost* h, int path);
// One results line's text: FD/AD17 stages the line's arguments at $0200-$0202 (ids 0-7: AD26, AD43, AD5B, AD75, ADA6,
// ADE1 / ADEC, AE14, AE37) and `JSL CD/0021` (CD/01B3) builds it. The line's kind is the ROM's id. The window's band
// request, CD/028C `$CCEC := 10 / INC $CA24`, follows CD/027F's two waits (battleResultsTick, two frames after this
// post). battle_message_window.md.
static void battleResultLinePost(CtBattleHost* h, int line) {
  uint8_t* s = h->mem;
  if (line < 0 || line >= h->resultN) return;
  int kind = h->resultKind[line]; unsigned val = (unsigned)h->resultVal[line];
  switch (kind) {
    case 0: case 2: s[0x0200] = (uint8_t)val; s[0x0201] = (uint8_t)(val >> 8); s[0x0202] = 0; break;
    case 1: s[0x0200] = (uint8_t)val; s[0x0201] = (uint8_t)(val >> 8); s[0x0202] = (uint8_t)(val >> 16); break;
    case 3: g_btMsg7F[0x200] = (uint8_t)val; break;
    case 5: s[0x0200] = (uint8_t)(val >> 8); s[0x0201] = (uint8_t)val; break;
    case 4: case 6: case 7: s[0x0200] = (uint8_t)val; break;
    default: return;
  }
  s[0x020D] = 0x11; s[0x020E] = 0xEF; s[0x020F] = 0xCE;          // CD/01B6-01BE
  battleMsgPostTail(h, (uint8_t)kind);                           // CD/01D2 JSR CD/025E
  battleMsgVwfRun(h, 0x40);                                      // CD/01D5 JSR CD/027F
}
void CtBattleResultLineText(CtBattleHost* h, int line) { if (h && h->mem) battleResultLinePost(h, line); }
// CD/01C1-01CE, ahead of every line's build (the first one's as well): `PLA / TAX / LDA D1:EE99,X / CMP #FF / BEQ` and
// `LDX #0080 / JSR CD/3B71` -- the message's sound (ids 4-7: level up 89, learns / dual / triple 88), cmd 18, pan 80.
static void battleResultLineSfx(CtBattleHost* h, int line) {
  if (line < 0 || line >= h->resultN) return;
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  int id = h->resultKind[line];
  int snd = (rom && id >= 0 && rl > (long)(ROM_MSG_SND_TBL + id)) ? CtRomByte(rom, 0x400000L, (long)(ROM_MSG_SND_TBL + id)) : 0xFF;
  if (snd == 0xFF) return;
  battleSfxPost(h, 0x18, (uint8_t)snd, 0x80);                                  // CD/01CB LDX #0080 / JSR CD/3B71
  if (getenv("CT_BATTLE_TRACE"))
    fprintf(stderr, "battlesfx f%d result-line msg=%d cmd=18 id=%02X pan=80 (CD/01CB)\n", h->frames, id, snd);
}
static void battleResultsTick(CtBattleHost* h, int aHeld) {
  uint8_t* s = h->mem;
  // the 3+64+7 hold -- without the 64 when C1/35A9 returned early ($2989 bit 0: no celebration)
  int hold = (s[0x2989] & 0x01) ? CT_BATTLE_VICTORY_CELEBRATE - CT_BATTLE_VICTORY_LADDER : CT_BATTLE_VICTORY_CELEBRATE;
  // The stager returns four frames before the box: V+3 when C1/35A9 skipped the celebration, the hold's end otherwise; the
  // box's +4 is CD/01B3's own (`$CCEC = 10` two frames after `$5DC9 = 00`, the glyphs two after that). C1/83D2-83F2 apply
  // the rewards on that frame, and a victory with no reward line opens no box: FD/AD17 returns at once and C1/83F9 runs
  // there too. tools/battle_module_tail_cmp.py compares this tail with the ROM.
  if (!h->handoffLeft && h->resultPhase < 0 && h->victoryHold >= hold - 4 && h->victoryHold < hold - 2) {
    CtBattleVictoryRewards(h);                                   // C1/83D2-83F2 (once)
    if (h->resultN <= 0 || h->resultLine < 0) { h->resultPhase = 3; h->resultPhaseT = 0;
      battleTrace(h, "victory-dismiss"); battleModuleTail(h, 0); battleFbe5Begin(h); return; }
    // CD/01B3 on that frame: CD/01D2 `JSR CD/025E` and CD/027F's render, the line's text in the strip two waits before
    // the window is asked for (below).
    if (h->victoryHold == hold - 4) {
      battleResultLineSfx(h, h->resultLine);                     // CD/01C3-01CE: the first line's sound too
      battleResultLinePost(h, h->resultLine);
    }
  }
  // The first line's dwell takes a held A from post + 19, as every later line's does (CD/01B3: the post on frame 0, the box
  // on 2, CD/020A on 3-18): the model below counts 17 frames from the box's frame to the first A test, so the first box is
  // hold - 2's (the stager returned, and the post went out, at hold - 4).
  if (h->victoryHold < hold - 2 || h->handoffLeft > 0) return;
  CtBattleVictoryRewards(h);                                     // C1/83D2-83F2, then 83F5 JSL FD/AD17 (once)
  if (h->resultN <= 0 || h->resultLine < 0) {                    // no reward line at all -> straight to the handoff
    if (h->resultPhase < 0) { h->resultPhase = 3; h->resultPhaseT = 0;
      battleTrace(h, "victory-dismiss"); battleModuleTail(h, 0); battleFbe5Begin(h); }
    return;
  }
  if (h->resultPhase < 0) { h->resultPhase = 0; h->resultPhaseT = 0;
                            s[0xCCEC] = 0x10; s[0xCA24]++; return; }   // CD/028C-0291: this frame the box is asked for
  // Every frame of a line from here on is a CD/3E75 wait (CD/020A; the dwell CD/01EF): `JSR CD/3E7D` then `JSL
  // C1/0012` = C1/10E3, the menu pass on `$993A`. Not on the next line's build (resultPhase 3): CD/027F's waits
  // CD/0286 / CD/0289 are `JSR CD/3E7D`, the step without the pass; a request raised there waits for CD/020D (the
  // frame after `$CCEC = 10`).
  if (h->resultPhase != 3 && s[0x993A]) { s[0x993A] = 0; s[0x00E5] = 0; battleMenuPass(h, 0, "frozen"); }
  h->resultPhaseT++;
  switch (h->resultPhase) {
    case 0:                                                                          // 16f post-open hold
      if (h->resultPhaseT >= CT_BATTLE_RESULT_RAMP) { h->resultPhase = 1; h->resultPhaseT = 0; }
      break;
    case 1: {                                                                        // the dwell
      long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
      int idx = (s[0x2991] >> 3) & 7;                                                 // CD/01A5, Message Speed
      int dwell = (rom && rl > (long)(ROM_MSG_DWELL_TBL + idx)) ? CtRomByte(rom, 0x400000L, (long)(ROM_MSG_DWELL_TBL + idx)) : 0xA0;
      if (aHeld || h->resultPhaseT >= dwell) {
        h->resultPhase = 2; h->resultPhaseT = 0;
        s[0xCCEC] = 0; s[0xCCED] = 0; s[0xCA24]++;                                    // CD/01FD-0203: the window down
        if (getenv("CT_BATTLE_TRACE"))
          fprintf(stderr, "results f%d line%d dwell ends (%s)\n", h->frames, h->resultLine, aHeld ? "A held" : "timeout");
      }
      break; }
    case 2:                                                                          // 16f post-close hold
      if (h->resultPhaseT >= CT_BATTLE_RESULT_RAMP) {
        h->resultPhaseT = 0;
        if (h->resultLine < h->resultN - 1) {                                        // another line: build it
          h->resultPhase = 3;
          // CD/0209 RTL -> FD/AD17's next `JSL CD/0021` -> CD/01B3, in the frame CD/020A's 16th wait returned: the
          // line's sound goes out first (CD/01C3-01CE), ahead of CD/025E's build and CD/027F's open: 16 frames after the
          // previous line's `STZ $CCEC`.
          battleResultLineSfx(h, h->resultLine + 1);                                 // CD/01C3-01CE
          battleResultLinePost(h, h->resultLine + 1);                                // CD/01D2 JSR CD/025E, CD/027F's render
        }
        else { h->resultPhase = 3;                                                    // the last line: hand off
               battleTrace(h, "victory-dismiss"); battleModuleTail(h, 0); battleFbe5Begin(h); }   // FD/AD17 returns: C1/83F9
      }
      break;
    default:                                                                         // the next line's build
      if (h->resultPhaseT >= CT_BATTLE_RESULT_BUILD) {
        h->resultLine++; h->resultPhase = 0; h->resultPhaseT = 0; battleTrace(h, "results-advance");
        s[0xCCEC] = 0x10; s[0xCA24]++;                                              // CD/028C-0291, after CD/027F's two waits
      }
      break;
  }
}
// The loaders' pointers, CC/E97A-EA30 (the PC seats) and CC/EAC4-EB62 (each present enemy slot), X = cmb*3: the sheet
// $1C57,X, the assembly records $1C78,X, the pose windows $1C99,X, the dwells $1CBA,X and the window stride $966E,cmb
// / $A2C8,cmb, from E4:2000 / 2300 / 2600 / 2800 (a PC by $2980; an enemy by its record $29C4-$29CA and E4:F601 /
// F603). Staged here so the live gather C1/1C4A reads them from WRAM. battle_pose_staging.md.
static void battleLoaderPointers(uint8_t* s) {
  if (!gRom || gRomLen < 0x250000L) return;
  #define E4W(a) (CtRomByte(gRom, gRomLen, (long)(0x240000) + (long)((a) & 0xFFFF)) | (CtRomByte(gRom, gRomLen, (long)(0x240000) + (long)(((a) + 1) & 0xFFFF)) << 8))
  for (int y = 0; y < 3; y++) {                                   // CE97E-EA2E
    int c = s[0x2980 + y], a2 = (c << 1) & 0xFF, x = (a2 + c) & 0xFF, y3 = y * 3;
    for (int k = 0; k < 3; k++) { s[0x1C57 + y3 + k] = CtRomByte(gRom, gRomLen, (long)(0x240000) + (long)(0x2000 + x + k)); s[0x1C78 + y3 + k] = CtRomByte(gRom, gRomLen, (long)(0x240000) + (long)(0x2300 + x + k)); }
    int pa = E4W(0x2600 + a2), pb = E4W(0x2800 + a2);
    s[0x1C99 + y3] = (uint8_t)pa; s[0x1C9A + y3] = (uint8_t)(pa >> 8); s[0x1C9B + y3] = 0xE4;
    s[0x1CBA + y3] = (uint8_t)pb; s[0x1CBB + y3] = (uint8_t)(pb >> 8); s[0x1CBC + y3] = 0xE4;
    int nx = (((a2 >> 1) + 1) << 1) & 0xFF;                        // CE9EA-E9EE TXA / LSR / INC / ASL
    int st = ((E4W(0x2600 + nx) - pa) & 0xFFFF) >> 2;              // CEA07-EA10
    s[0x966E + y] = (uint8_t)st; s[0xA2C8 + y] = (uint8_t)(st >> 8);
  }
  for (int i = 0; i < 8; i++) {                                   // CEA5B-EC26
    const uint8_t* r = s + 0x29BF + CtRomByte(gRom, 0x400000L, (long)(0x0CF939 + i));
    if (r[6] & 0x80) continue;                                    // CEA62 LDA $29C5,X / BPL
    int y3 = i * 3;
    s[0x1C62 + y3] = r[11]; s[0x1C60 + y3] = r[9]; s[0x1C61 + y3] = r[10];   // CEAC4-EACF
    int t = ((r[5] | (r[6] << 8)) * 10) & 0xFFFF;                 // CEAD2-EADF
    int pidx = CtRomByte(gRom, gRomLen, (long)(0x240000) + (long)((0xF603 + t) & 0xFFFF)), ridx = CtRomByte(gRom, gRomLen, (long)(0x240000) + (long)((0xF601 + t) & 0xFFFF));
    int rx = (ridx * 3) & 0xFFFF;                                  // CEAE9-EAF6
    s[0x1C81 + y3] = CtRomByte(gRom, gRomLen, (long)(0x240000) + (long)((0x2300 + rx) & 0xFFFF)); s[0x1C82 + y3] = CtRomByte(gRom, gRomLen, (long)(0x240000) + (long)((0x2301 + rx) & 0xFFFF));
    s[0x1C83 + y3] = CtRomByte(gRom, gRomLen, (long)(0x240000) + (long)((0x2302 + rx) & 0xFFFF));
    int pa = E4W(0x2600 + pidx * 2), pb = E4W(0x2800 + pidx * 2);  // CEB0A-EB2A
    s[0x1CA2 + y3] = (uint8_t)pa; s[0x1CA3 + y3] = (uint8_t)(pa >> 8); s[0x1CA4 + y3] = 0xE4;
    s[0x1CC3 + y3] = (uint8_t)pb; s[0x1CC4 + y3] = (uint8_t)(pb >> 8); s[0x1CC5 + y3] = 0xE4;
    int st = ((E4W(0x2600 + (pidx + 1) * 2) - pa) & 0xFFFF) >> 2; // CEB2D-EB60
    s[0x966E + 3 + i] = (uint8_t)st; s[0xA2C8 + 3 + i] = (uint8_t)(st >> 8);
  }
  if (getenv("CT_BATTLE_TRACE")) {                               // the staged pointers, one combatant per field
    fprintf(stderr, "loaderptrs");
    for (int c = 0; c < 11; c++) {
      if (c < 3 ? (s[0x2980 + c] & 0x80) : (s[0x29BF + CtRomByte(gRom, 0x400000L, (long)(0x0CF939 + c - 3)) + 6] & 0x80)) continue;
      int y = c * 3;
      fprintf(stderr, " c%d=%02X%02X%02X/%02X%02X%02X/%02X%02X%02X/%02X%02X%02X/%02X%02X", c,
              s[0x1C59 + y], s[0x1C58 + y], s[0x1C57 + y], s[0x1C7A + y], s[0x1C79 + y], s[0x1C78 + y],
              s[0x1C9B + y], s[0x1C9A + y], s[0x1C99 + y], s[0x1CBC + y], s[0x1CBB + y], s[0x1CBA + y], s[0xA2C8 + c], s[0x966E + c]);
    }
    fprintf(stderr, CT_BATTLE_NL);
  }
  #undef E4W
}

// ---- Dead-flag refresh, C1/B223 -> C1/B279 (disasm/notes/battle_crit_beatb_flash.md, battle_status_pipeline.md) ----
// Re-derives each combatant's dead flag (block+0x1D bit 7) from its curHP (block+0x03): living -> B28B / B291; dead or
// hidden -> B2B9-B2D6 ($AEFF := FF), then the PC arm (B2E1, B30F the lifeline, B392) or the enemy tail C1/B3A0. The
// lifeline's stores up to C1/AC57 are here (`ct --sweepdeadflag`); its action 7A and message 9 are the host's.
// Called from C1/8130, C1/8626 and C1/8787. Returns the arm: 0 absent, 1 living, 2 dead-or-hidden PC, 3 dead-or-hidden
// enemy, 4 the lifeline's stores, 5 a lifeline left pending (`lifeline` 0: the boot's early sweep, C1/A452's
// resolver).
#define ROM_CMD_REC_TBL 0x3DA849u   /* FD/A849[cmb*2]: the command record of a seat, $93EE + 7*seat (C1/B2E9, C1/BD03) */
int battleDeadFlagOne(uint8_t* s, int i, int lifeline) {
  if (s[0xAF0A + i] == 0xFF) return 0;                                      // B27C/B27E (stageAll fills it)
  int blk = battleBlock(i);
  s[blk + 0x1D] &= 0x7F;                                                    // B283-B288
  s[0xAEFF + i] = s[0xAF0A + i];                                            // B28B-B28E
  s[0x24] = 0;                                                              // B291 STZ $24
  s[0xB03A + i] = (uint8_t)(s[0xB03A + i] | 0x01);                          // B293-B298
  int hidden = (i >= 3 && (s[0xAF12 + i] & 0x80));                          // B2A0-B2A5: hidden -> B2B9
  if (!hidden) {
    if ((s[blk + 0x03] | (s[blk + 0x04] << 8)) != 0) return 1;              // B2A9/B2AE: alive -> B3B7
    s[blk + 0x1D] = 0x80;                                                   // B2B4-B2B6 (the hidden arm
  }                                                                         //   skips this -- B2A5 BNE
  s[0xB03A + i] = 0;                                                        // B2B9-B2BB
  s[0xAEFF + i] = 0xFF;                                                     // B2BE-B2C0 -- the roster byte
  s[blk + 0x1E] = 0; s[blk + 0x1F] = 0;                                     // B2C3-B2CE: the four status
  s[blk + 0x20] = 0; s[blk + 0x21] = 0;                                     //   bytes $5E4B-$5E4E
  s[blk + 0x02] = (uint8_t)(s[blk + 0x02] & 0xFE);                          // B2D1-B2D6: $5E2F bit0
  if (i < 3) {                                                              // B2D9 BCC ->B2E1: the PC arm
    const uint8_t* rom = CtBattleRom(NULL);
    int rec = rom ? (CtRomByte(rom, 0x400000L, (long)(ROM_CMD_REC_TBL + 2 * i)) | (CtRomByte(rom, 0x400000L, (long)(ROM_CMD_REC_TBL + 2 * i + 1)) << 8)) : 0x93EE + 7 * i;   // B2E3-B2ED
    s[0x06] = (uint8_t)rec; s[0x07] = (uint8_t)(rec >> 8);                  // B2EE STA $06 (sixteen bits)
    if (s[(rec + 1) & 0xFFFF] & 0x10) {                                     // B2F3-B2FA
      s[0xB18B] = (uint8_t)i;                                               // B2FC-B2FD (then JSR C1/BC60 = BRA ->BCE0: RTS)
      s[(rec + 1) & 0xFFFF] &= 0xEF;                                        // B303-B30A
    }
    if (s[blk + 0x22] & 0x80) {                                             // B30F-B314: lifeline
      if (!lifeline) return 5;
      s[blk + 0x22] &= 0x7F;                                                // B316-B318
      s[0x28] = s[blk + 0x39]; s[0x29] = 0; s[0x2A] = 5; s[0x2B] = 0;       // B31B-B327 ($5E66,X; TDC first: 16-bit 0 high)
      battleMul16(s, 0);                                                    // B329 JSR C1/C90B
      s[0xAD89] = s[0x2C]; s[0xAD8A] = s[0x2D];                             // B32C-B333
      s[0xB1FD] = (uint8_t)i;                                               // B336-B338
      int x = battleRecIndexE89F(s, i);                                     // B33B JSR C1/E89F
      s[0xAD9C + x] = s[0xAD89]; s[0xAD9D + x] = s[0xAD8A];                 // B33E-B345 (16-bit)
      s[0xAD9E + x] = 1;                                                    // B34B-B34F
      s[0xB2C7] = 0;                                                        // B352
      s[0xB202] = 0x80;                                                     // B355-B357
      battleStatusStageEBF8(s, i);                                          // B35A JSR C1/EBF8 (negates $AD89: a heal)
      s[0xAE91] = 0; s[0xAE92] = 2; s[0xAE93] = 0x7A; s[0xAE94] = 0;        // B35D-B36A
      s[0xAECC] = s[0xB1FD];                                                // B36D-B370
      battleTargetMask(s);                                                  // B373 JSR C1/AD09
      return 4;                                                             // B376 JSR C1/AC57: the host's (the action)
    }
    s[0x9F22 + i] = s[0x99DD + i] = s[0xAFAB + i] = s[0xB158 + i];          // B392-B39E
    return 2;
  }
  // C1/B3A0 -- the enemy tail, five instructions. A slot already flagged, or a hidden one,
  // is left alone; anything else marks its own death byte and the battle-wide one.
  if (s[0xAE82 + i]) return 3;                                              // B3A3 LDA $AE82,Y / BNE
  if (s[0xAF12 + i] & 0x80) return 3;                                       // B3A8-B3AD: hidden
  s[0xAEB0 + i] = 1;                                                        // B3AF-B3B1
  s[0xAEB2] = 1;                                                            // B3B4
  return 3;
}
// The sweep, C1/B223: C1/B279 for each Y (the cursor $B2D3; X = Y * $80); B237: an enemy now off the roster ($AEFF =
// FF) whose move target $5E12,Y is off it too gets $B23F,Y = FF ($B242 + slot, the AI's re-eval mark) and $B2B3,Y = 0
// ($B2B6 + slot); B267: all three PCs fallen -> $24 = 1 (read by C1/8133 and C1/A455).
// `cont` names the caller, for the lifeline: on arm 4 the sweep stops at Y, waits for the revive (battleLifelineStage)
// and returns 1. `cont` 0 is the boot's early sweep: no revive there.
static void battleLifelineStage(CtBattleHost* h, int y, int cont);
static int battleDeadFlagSweep(CtBattleHost* h, int from, int cont) {
  uint8_t* s = h->mem;
  for (int y = from; y < 11; y++) {
    s[0xB2D3] = (uint8_t)y;                                                 // B224 / B25D INC $B2D3
    int arm = battleDeadFlagOne(s, y, cont != LL_CONT_BOOT);               // B227-B234
    if (arm == 4) { battleLifelineStage(h, y, cont); return 1; }            // B376 JSR C1/AC57: the sweep waits there
    if (y >= 3 && s[0xAEFF + y] == 0xFF) {                                  // B23C-B246
      int x = s[0x5E12 + y];                                                // B248-B24B
      if (s[0xAEFF + x] == 0xFF) { s[0xB23F + y] = 0xFF; s[0xB2B3 + y] = 0; }   // B24C-B25A
    }
  }
  s[0xB2D3] = 0x0B;                                                         // B260-B265
  for (int x = 0; x < 3; x++) if (!(s[0xAEFF + x] & 0x80)) return 0;        // B267-B272 BPL -> RTS
  s[0x24] = 1;                                                              // B274-B276
  return 0;
}
// The ATB handler's tail, C1/860D-883C: `$B186 &= FFFE` unless a PC command record is pending ($B188 | $B189 | $B18A),
// JSR C1/B223, and -- the counter path aside (C1/864B `LDA $B2C0`) -- C1/881C: `LDA $24 / BNE / JSR C1/8C09`, the eval
// of every enemy whose $B2B6 is 0, on every pass. `slot` = the enemy whose turn ran (its C1/8E4A step goes first), -1
// for none. Returns 1 when the sweep stopped on a lifeline revive (battleLifelineResume). battle_ai_interp.md.
static void battleH12TailRest(CtBattleHost* h, int slot) {
  if (slot >= 0) battleSpanEndArm(h, slot);                                 // C1/8E4A (the turn's) + C1/881C
  else if (slot == -1 && !battleCountersPending(h)) battleTail881C(h);   // C1/8822-8832 (-2: ran already)
}
static int battleH12Tail(CtBattleHost* h, int cont, int slot) {
  uint8_t* s = h->mem;
  if (!(s[0xB188] | s[0xB189] | s[0xB18A])) s[0xB186] &= (uint8_t)~0x01;   // C1/860D-8623
  if (battleDeadFlagSweep(h, 0, cont)) { h->llSlot = slot; return 1; }      // C1/8626 JSR C1/B223
  battleH12TailRest(h, slot);
  return 0;
}
// The sweep's entry point -- one combatant, as C1/A460/A469/A472 call it (the lifeline's stores included).
int CtBattleDeadFlagProbe(uint8_t* mem, int cmb) { return battleDeadFlagOne(mem, cmb, 1); }
// The boot wipe, CF/FB92-FB9C: 16-bit `STZ $2D00,X` from X = 7FEB down (X odd: $2D01..$ACEC; $2D00 is never touched)
// and `STZ $80,X` from X = 6A down, the DP scratch $80..$EB (host state here). It runs before any loader, so before
// stageAll. CT_BATTLE_WIPEAUDIT prints what a pre-battle seed carried in the range, before the wipe.
static void battleBootWipe(CtBattleHost* h) {
  uint8_t* s = h->mem;
  static int au = -1; if (au < 0) { const char* t = getenv("CT_BATTLE_WIPEAUDIT"); au = (t && *t) ? 1 : 0; }
  if (au) {
    int n = 0, a = 0x2D01, end = 0xACEC;
    fprintf(stderr, "wipeaudit f%d nonzero in $2D01..$ACEC before the wipe:", h->frames);
    while (a <= end) {
      if (!s[a]) { a++; continue; }
      int b = a; while (b + 1 <= end && s[b + 1]) b++;
      int allSame = 1; for (int k = a; k <= b; k++) if (s[k] != s[a]) { allSame = 0; break; }
      if (allSame) fprintf(stderr, " %04X-%04X=%02X", a, b, s[a]); else fprintf(stderr, " %04X-%04X=*", a, b);
      n++; a = b + 1;
      if (n >= 200) { fprintf(stderr, " ..."); break; }
    }
    fprintf(stderr, " (%d ranges)" CT_BATTLE_NL, n);
  }
  memset(s + 0x2D01, 0, 0x7FEC);                                   // $2D01..$ACEC, as CF/FB92
}
// CD/0CF6-0D27: the arena's persistent PPU-setting shadows, restaged from the $2C58.. pairs the field handed over -- run by
// the boot and by the effect teardown CD/0453 (battleFxTeardown), which puts back what an effect load (CD/0EFD-0F9C) and
// its programs (op 9D, op 90 ...) changed.
static void battleShadowStage(uint8_t* m) {
  m[0xBC87] = m[0x2C58];                                           // CD/0CF6-0CF9
  m[0xBE89] = m[0x2C66]; m[0xBE8A] = m[0x2C67];                    // CD/0CFC-0CFF (TM/TS)
  m[0xBE8B] = m[0x2C68]; m[0xBE8C] = m[0x2C69]; m[0xBE91] = m[0x2C6A]; m[0xBE92] = m[0x2C6B];
  m[0xBE99] = m[0x2C6E]; m[0xBE9A] = m[0x2C6F]; m[0xBE93] = m[0x2C6C]; m[0xBE94] = m[0x2C6D];
  m[0xBE93] = 0xE0; m[0xC866] = 0xE0; m[0xBB00] = 0x0F;              // CD/0D1A-0D24
}
// The boot's palette writes, in ROM order: the stager's CC/E6B7-E753 (C1/0023 `JSL CC/E2E4`: rows from $FF:9C68 /
// $FF:9C70 / $FF:9E0A, then E6EC the whole base page $2000 onto the live page $2200) and CC/ED87's CC/EF07-EF33. The
// boot reaches them only after the song's upload (CF/FB8E `JSL CD/0000`); through it the pages are the field's. A PC's
// row is the seat's, not a per-character table. battle_boot.md.
static void battleBootPalettes(CtBattleHost* h) {
  { uint8_t* s = h->mem;
    if (gRom) {
      for (int k = 0; k < 8; k++) if ((long)(0x3F9C68 + k) < gRomLen) s[0x2010 + k] = CtRomByte(gRom, 0x400000L, (long)(0x3F9C68 + k));
      for (int k = 0; k < 8; k++) if ((long)(0x3F9C70 + k) < gRomLen) s[0x2018 + k] = CtRomByte(gRom, 0x400000L, (long)(0x3F9C70 + k));
      for (int k = 0; k < 6; k++) if ((long)(ROM_BATTLE_OBJPAL1_TAIL + k) < gRomLen) s[0x213A + k] = CtRomByte(gRom, 0x400000L, (long)(ROM_BATTLE_OBJPAL1_TAIL + k));
    }
    for (int k = 0x1FF; k >= 0; k--) s[0x2200 + k] = s[0x2000 + k]; }
  // CC/E710-E753: per seat, `LDA $1C48,Y` (Y = seat*5, the equipped weapon FD/AF04 staged) / `LDA $CD6CEC,X` /
  // x6 / `LDA $D14B00,X / STA $23BA,Y` (Y = seat*32) for six bytes -- colours 13..15 of OBJ palette 5+seat, live page only.
  if (gRom)
    for (int seat = 0; seat < 3; seat++) {
      uint8_t* s = h->mem;
      long wi = 0x0D6CEC + s[0x1C48 + seat * 5];
      if (wi >= gRomLen) continue;
      long src = 0x114B00 + (long)CtRomByte(gRom, 0x400000L, (long)(wi)) * 6;
      for (int k = 0; k < 6; k++) if (src + k < gRomLen) s[0x23BA + seat * 32 + k] = CtRomByte(gRom, 0x400000L, (long)(src + k));
    }
  // CC/EE8C-EECB (the same JSL CC/ED87, before its palettes): the fight's common OBJ sheet into the wiped mirror --
  // sixteen 2bpp tiles `$D1:4C80` at $7E:2F00-$30FF, then `$D1:3900` x $800 at $7E:3100-$38FF. The boot NMI's step 3
  // (CC/E1B0, `$98CA`) ships $7E:2D00 x $0C00 to VRAM word $1800 (field.c fieldBootObjSheet). battle_boot.md.
  if (gRom && gRomLen > 0x114100L) {
    uint8_t* s = h->mem;
    for (int t = 0; t < 16; t++) {
      for (int k = 0; k < 16; k++) s[0x2F00 + t * 32 + k] = CtRomByte(gRom, 0x400000L, (long)(0x114C80 + t * 16 + k));
      memset(s + 0x2F00 + t * 32 + 16, 0, 16);
    }
    for (int x = 0; x < 0x800; x++) s[0x3100 + x] = CtRomByte(gRom, 0x400000L, (long)(0x113900 + x));
  }
  // CC/EF07-EF33, in the boot's JSL CC/ED87 (C1/0023, after CC/E2E4 above): `LDA $D14D80,X / STA $999F,X` for 16 bytes --
  // the damage digits' two 4-colour palettes, which ShowDamage's first visit (C1/5B03-5B1D) copies into OBJ rows 0 and 4
  // -- then `$D138F2 -> $235A` and `$D138FA -> $237A`, six bytes each: colours 13-15 of OBJ palettes 2 and 3, live page
  // only (they remain after the battle).
  if (gRom && gRomLen > 0x114D90L) {
    uint8_t* s = h->mem;
    for (int x = 0; x < 16; x++) s[0x999F + x] = CtRomByte(gRom, 0x400000L, (long)(0x114D80 + x));   // CC/EF07-EF14
    for (int x = 0; x < 6; x++) s[0x235A + x] = CtRomByte(gRom, 0x400000L, (long)(0x1138F2 + x));    // CC/EF16-EF23
    for (int x = 0; x < 6; x++) s[0x237A + x] = CtRomByte(gRom, 0x400000L, (long)(0x1138FA + x));    // CC/EF25-EF32
  }
}
// Boot head: stage the battle data (stageAll), then set up the ATB loop state.
static void battleOamReset(const CtBattleHost* h);              // (below, with the combatants' OAM mirror)
static int gPcTileHeld[3];                                         // (the ladder's, below)
void CtBattleBegin(CtBattleHost* h) {
  if (!h || !h->mem || !h->glb) return;
  // D1/F210-F29E, the module's HDMA/window init at the field-to-battle transition: the bytes the system-message box
  // reads, cleared of the field's leftovers -- `STZ $CCEA / STZ $CCEB / STX $CCEC` (16-bit), `STX $CD02`, `STZ $CD05`,
  // `STX $CD1D`, `LDA #FF / STA $CD06 / STA $CE16 / STA $CE17`. Its band bytes ($CA25, $CD27, $CE0C..$CE19) are the
  // HUD band's own staging, elsewhere.
  { uint8_t* m = h->mem;
    m[0xCCEA] = 0; m[0xCCEB] = 0; m[0xCCEC] = 0; m[0xCCED] = 0; m[0xCD02] = 0; m[0xCD03] = 0;
    m[0xCD05] = 0; m[0xCD06] = 0xFF; m[0xCD1D] = 0; m[0xCD1E] = 0;
    m[0xCE16] = 0xFF; m[0xCE17] = 0xFF;                             // D1/F28A-F28D: the same `LDA #FF` -- $CE17 is the name
                                                                    //   box's shown id (CD/02A5's dedup, battleNameBoxPost)
    // D1/F290 `LDA #08 / STA $CA25`: the preset base of the V-IRQ's service (D1/FE5E `LDA $CA25 / ADC $CA22 / ADC
    // $CCEC / JSL CE:EE6E`), which runs whenever `$CA24` is not zero -- and the init leaves `$CA24` alone (D1/F1F7 is
    // `STZ $CA23`), so the field's leftover there is a request on the boot's first IRQ. battle_boot.md.
    m[0xCA25] = 0x08;                                               // (THE BOOT'S PRESET BASE)
    m[0xCFFF] = 0; m[0xCE12] = 0;                                   // D1/F295 STZ $CFFF, D1/F277 STZ $CE12 (the effect lock)
    m[0xCA32] = 0; m[0xCA92] = 0;                                   // D1/F2BB (program slot 0 idle), D1/F253
    m[0xCD46] = 0xFF;                                               // D1/F2A9 (the colour-math mask of program ops 93/9B/9D/A0)
    // D1/F2A4-F2B8: `LDA #FF / STA $CA1D / STA $CD46 / STZ $CA1E / STZ $CA20 / STZ $CA26 / STZ $5D9B`. $CA1E is the HUD
    // band animator's mode (CD/05B5): a seed taken after an earlier fight carries that fight's close, and without this
    // clear the animator would run close steps instead of the open arm (`$CA1E == 0`).
    m[0xCA1D] = 0xFF; m[0xCA1E] = 0; m[0xCA20] = 0; m[0xCA26] = 0; m[0x5D9B] = 0; }
  // D1/F2C2-F37A, the same routine's HDMA data blocks -- the bytes the nine preset tables point channels 4/5/7 at: the
  // stores below, in ROM order (`$2A21` bit 0 gates `LDA #FD / STA $CD46`). D1/F2D5 `JSR D1/EA01` and D1/F2DD's
  // objslot pass: below. battle_boot.md.
  { uint8_t* m = h->mem;
    #define W16(a, v) do { m[(a)] = (uint8_t)(v); m[(a) + 1] = (uint8_t)((v) >> 8); } while (0)
    W16(0xBE9B, 0x7878); W16(0xBE9D, 0x7878);
    m[0xC863] = 0; m[0xC864] = 0; m[0xC865] = 0;
    W16(0xBE9F, 0); W16(0xBEA3, 0); W16(0xBEA7, 0); W16(0xBEAB, 0);
    W16(0xCA02, 0); W16(0xCA06, 0); W16(0xCA0A, 0); W16(0xCA0E, 0); W16(0xCA12, 0);
    for (int a = 0xC151; a <= 0xC15F; a += 2) W16(a, 0xFF00);
    m[0xC861] = 0; m[0xC862] = 0;
    if (m[0x2A21] & 1) m[0xCD46] = 0xFD;
    m[0xC14F] = 0x09; m[0xC150] = 0x00;
    W16(0xBEA1, 0x0077); W16(0xBEA9, 0x0077); W16(0xBEA5, 0xFFDF); W16(0xCA04, 0xFF27);
    W16(0xCA08, 0x00D7); W16(0xCA0C, 0x00D7); W16(0xCA10, 0x000D); W16(0xCA14, 0x00BD);
    W16(0xC02B, 0x0505); W16(0xC02D, 0x0505);
    // The per-line scroll buffers HDMA channels 1-3 read: C0/06CE-0712 copies the six scroll counters $1D87..$1D91 to
    // $2C70..$2C7B (and to $2C5A-$2C65); CD/0CC2-0CF0 fills the arena lines' $BC89/$BC8B, $BD09/$BD0B, $BD89/$BD8B
    // from them; D1/F388-F3C2 the HUD band's BG3 lines ($BEAB/$BEAD, $BF6B/$BF6D). CD/0CA1-0CBF: channel 0's map bases
    // `$BC85 := $2C56`, `$BC86 := $2C57`, `$BC88 := $2C59` (`$2A21` bit 0 clears $BC86's bit 0). battle_boot.md.
    for (int k = 0; k < 12; k++) { m[0x2C70 + k] = m[0x1D87 + k]; m[0x2C5A + k] = m[0x1D87 + k]; }
    m[0xBC85] = m[0x2C56]; m[0xBC86] = m[0x2C57]; m[0xBC88] = m[0x2C59];
    if (m[0x2A21] & 1) m[0xBC86] &= 0xFE;
    for (int X = 0; X < 0x80; X += 4)
      for (int k = 0; k < 4; k++) { m[0xBC89 + X + k] = m[0x2C70 + k]; m[0xBD09 + X + k] = m[0x2C74 + k]; m[0xBD89 + X + k] = m[0x2C78 + k]; }
    memcpy(gArenaFillWords, m + 0x2C70, sizeof gArenaFillWords); gArenaFillMem = m;   // (the staging is the records' first fill)
    { int n53 = 0x13, v = 0xFFFC;
      for (int X = 0; X < 0xC0; X += 4) {
        W16(0xBEAB + X, 0); W16(0xBF6B + X, 0); W16(0xBEAD + X, v); W16(0xBF6D + X, (v - 0x98) & 0xFFFF);
        if (--n53 == 0) { v = (v + 4) & 0xFFFF; n53 = 0x0C; }
      } }
    #undef W16
    memset(h->fxBg3Map, 0, sizeof h->fxBg3Map); memset(h->fxBg3Chr, 0, sizeof h->fxBg3Chr);
    memset(h->fxWinSel, 0, sizeof h->fxWinSel); h->fxWinTbl = 0xC9A2; }
  // ...and the same routine's HDMA staging: D1/F1DF `$CCA1 / $CA21 / $CA22 := $EC & 01` (the band layout), D1/F1F1
  // `STZ $CA17`, D1/F3C4 both window buffers `$C161,X / $C4E1,X := 00FF` (X < $380), D1/F3D8 `STZ $BB05,X` (X < $180),
  // D1/F3E2 `$CCEE,X := $2030,X` (X < $10: CGRAM words 24-31), D1/F3F4 `LDA #08 / JSL CE:EE6E`, the boot preset.
  // battle_boot.md.
  { uint8_t* m = h->mem;
    // CF/FB7D-FB8C, the bootstrap right before its `JSL CD/0000`: `STZ $9E / $9F / $A0 / $98CA`, then `LDA $2989 / AND #02 /
    // LSR A / STA $EC` -- the band layout this staging copies below comes from the battle's flags byte ($2989 bit 1 puts
    // the strip at the bottom).
    m[0x009E] = m[0x009F] = m[0x00A0] = 0; m[0x98CA] = 0;
    m[0x00EC] = (uint8_t)((m[0x2989] & 0x02) >> 1);
    m[0xCCA1] = m[0xCA21] = m[0xCA22] = (uint8_t)(m[0x00EC] & 1);
    m[0xCA17] = 0;
    // D1/F1EE-F244, the same run's effect-machine clears: the bytes zeroed below ($7C/$7D: the NMI counter CD/0AEE and
    // the window buffers' parity count from here). The band's and the NMI's own bytes of the run ($7E $7F $CA25 $CD27
    // $CE0A..$CE19) are not taken: the port's band keeps its own staging. battle_boot.md.
    m[0xCA16] = 0; m[0xCA23] = 0; m[0xCD23] = 0; m[0xCCB0] = 0; m[0xCD29] = 0; m[0xCD2D] = 0; m[0xCCB8] = 0; m[0xCCC0] = 0;
    memset(m + 0xCCA4, 0, 12);
    m[0xCD2E] = 0; m[0xCCE5] = 0; m[0xCD07] = 0; m[0x99D2] = m[0x99D3] = 0; m[0xCD0A] = m[0xCD0B] = 0;
    memset(m + 0xBB01, 0, 4);
    m[0xCD0C] = 0; m[0xCE11] = 0; m[0xCD1D] = m[0xCD1E] = 0; m[0xCAD3] = 0; m[0xCA92] = 0; m[0x007C] = m[0x007D] = 0;   // D1/F242-F256
                                                                   // ($CA92, D1/F250: CD/06B4's variant)
    m[0xCD44] = m[0xCD45] = 0; m[0xCDC7] = m[0xCDC8] = 0; m[0xCD3C] = 0; m[0xCD43] = 0;
    m[0xCE0A] = m[0xCE0B] = m[0xCE0D] = 0; m[0xCE0E] = 0; m[0xCE10] = 0; m[0xCE0C] = 0x08;   // D1/F262-F271 (X = 0), D1/F27A-F27F `LDA #08 / STA $CE0C`
    { long rl2 = 0; const uint8_t* rom2 = CtBattleRom(&rl2); int y = 0;       // D1/F2D5 JSR D1/EA01: `$CDC9` = the first of
      if (rom2) { int w0 = CtRomByte(rom2, 0x400000L, 0x10FBE2L) | (CtRomByte(rom2, 0x400000L, 0x10FBE3L) << 8);   // the 14
        for (y = 0; y < 14; y++) if ((m[0x20A2 + y * 2] | (m[0x20A3 + y * 2] << 8)) == w0) break;   // words at $20A2 equal to
        if (y == 14) y = 0; }                                                 // D0:FBE2's first, 0 with none
      m[0xCDC9] = (uint8_t)y; m[0xCE13] = 0x07; }                             // D1/F2D8-F2DA
    // D1/F2DD-F2F6, the objslot pass: unless `$2A21` bit 1, each of the first eight palette-effect records whose range
    // starts in the OBJ palettes (`LDA $0521,X / BPL`) is switched off (`STZ $0520,X`); the BG records go on.
    // battle_boot.md.
    if (!(m[0x2A21] & 0x02))
      for (int x = 0; x < 0x60; x += 0x0C) if (m[0x0521 + x] & 0x80) m[0x0520 + x] = 0;
    for (int x = 0; x < 0x380; x += 2) { m[0xC161 + x] = 0xFF; m[0xC162 + x] = 0x00; m[0xC4E1 + x] = 0xFF; m[0xC4E2 + x] = 0x00; }
    memset(m + 0xBB05, 0, 0x180);
    memcpy(m + 0xCCEE, m + 0x2030, 0x10);
    battleHdmaPreset(m, 8);
    battleHudBandRamps(m); }                                       // D1/F3FA JSL D1/F83D
  // CD/0CF6-0D27, the battle boot's own shadow staging (it enters at CD/0CF6): the persistent PPU-setting pairs
  // $2C66/$2C68/$2C6A/$2C6E/$2C6C -> $BE89/$BE8B/$BE91/$BE99/$BE93 and $2C58 -> $BC87 (then $BE93 := E0, $C866 := E0,
  // $BB00 := 0F). $BE99/$BE9A = BGMODE/MOSAIC is the pair HDMA channel 6 (CD/0A91: mode 1 indirect -> $2105, table
  // $7E:C975 -> $BE99) feeds the PPU from every frame -- the run-off program's op 90 writes $BE9A and the screen follows.
  battleShadowStage(h->mem);
  battleBootWipe(h);                                               // CF/FB92 -- before the loaders (stageAll)
  // (JSL FD/B223, the $AE6D identity, is C1/FDA5's: battleCombatStart, after FD/A982's clear in stageAll.)
  // CF/FBB8-FBE1, between the wipe and the loaders' `JML C1/8000`: `$A0A6 := $7F00BA & 01` (the feature gate); when
  // set, `$A09B,seat := $7F00B4[$2980,seat & 07]` (no presence test: an empty seat reads Crono's) and `$A0A7 :=
  // ($7F00BA & 02) ^ 02`. Its readers and writers, and what is not located: battle_pc_pose_ladder.md.
  { const uint8_t* g7f = h->glb; uint8_t* s = h->mem;             // the $7F plane (hh.glb = w + 0x10000)
    s[0xA0A6] = g7f ? (g7f[0xBA] & 0x01) : 0;
    if (s[0xA0A6]) {
      for (int seat = 2; seat >= 0; seat--) s[0xA09B + seat] = g7f[0xB4 + (s[0x2980 + seat] & 7)];
      s[0xA0A7] = (uint8_t)((g7f[0xBA] & 0x02) ^ 0x02);
    } }
  stageAll(h);
  for (int c = 0; c < 11; c++) { h->mem[0xA441 + c] = 0xFF; h->mem[0xA44C + c] = 0xFF; }   // CC/E360-E36D: LDA #FF, all eleven
  // $96F5,X -- the present flags the ROM tests everywhere (C1/34AF, C1/2E09, C1/308E, C1/35EB ...): the loader's
  // CC/E63D `INC $96F5,X` per staged combatant.
  for (int seat = 0; seat < 3; seat++) if (!(h->mem[0x2980 + seat] & 0x80)) h->mem[0x96F5 + seat] = 1;
  for (int slot = 0; slot < 8; slot++) if (!(h->mem[0x29BF + slot * 12 + 6] & 0x80)) h->mem[0x96F5 + 3 + slot] = 1;
  // No dead-flag sweep here: the ROM's first C1/B223 is past C1/8030-8127 -- the shuffles, which still count a fallen
  // PC, then C1/80E8's AI eval, whose resolver C1/A452 sweeps (battleAiTargetSeat), then C1/8130 on the first iteration.
  // $A0B3 = 0 (battle_span_emergence.md sec. 1.3): the anim-track loader's variant selector (C1/4562: 0 -> mask word 1,
  // != 0 -> word 2). The ROM never stores it non-zero (it is only cleared, in the five word-2 loader tails) and the
  // battle work-RAM init zeroes it; this clear stands in for that init, which the raw-WRAM staging lacks.
  h->mem[0xA0B3] = 0;
  // Test hook CT_BATTLE_CRONOHP=<n>: Crono's staged battle curHP ($5E30) := n, to exercise the PC-death path
  // (battle_end.md T3) headless. Inert unset.
  { const char* e = getenv("CT_BATTLE_CRONOHP");
    if (e && *e) { int hp = atoi(e); h->mem[0x5E30] = (uint8_t)hp; h->mem[0x5E31] = (uint8_t)(hp >> 8); } }
  // Test hook CT_BATTLE_PCHP=<n>: every present PC's staged curHP (block+0x03) := n (a party wipe for the C0/02A0
  // game-over path). Inert unset.
  { const char* e = getenv("CT_BATTLE_PCHP");
    if (e && *e) { int hp = atoi(e);
      for (int seat = 0; seat < 3; seat++) if (!(h->mem[0x2980 + seat] & 0x80)) {
        h->mem[kPcBlock[seat] + 3] = (uint8_t)hp; h->mem[kPcBlock[seat] + 4] = (uint8_t)(hp >> 8); } } }
  // Test hook CT_BATTLE_CRITRATE=<n>: every PC's crit rate (staged block+0x45) := n (battle_crit.md): 255 -> every PC
  // physical crits, 0 -> never (the crit stream is independent of the $26 damage stream). Inert unset.
  { const char* e = getenv("CT_BATTLE_CRITRATE");
    if (e && *e) { uint8_t r = (uint8_t)atoi(e);
      for (int seat = 0; seat < 3; seat++) if (!(h->mem[0x2980 + seat] & 0x80)) h->mem[kPcBlock[seat] + 0x45] = r; } }
  // Test hook CT_BATTLE_ENEMYEVADE=<n>: every alive enemy's evade (staged block+0x3B) := n, to exercise the physical
  // miss path (battle_miss_evade.md sec. 1, C1/DC64); applied after staging. Inert unset.
  { const char* e = getenv("CT_BATTLE_ENEMYEVADE");
    if (e && *e) { uint8_t ev = (uint8_t)atoi(e);
      for (int slot = 0; slot < 8; slot++) if (h->mem[0xAF02 + slot] != 0xFF) h->mem[ENEMY_BLOCK(slot) + 0x3B] = ev; } }
  // Test hook CT_BATTLE_FORCELVL=1: every present PC's staged block := level 10, next-XP 5, so a normal fight forces a
  // level-up (battle_victory_rewards.md). Inert unset.
  { const char* e = getenv("CT_BATTLE_FORCELVL");
    if (e && *e) for (int seat = 0; seat < 3; seat++) if (!(h->mem[0x2980 + seat] & 0x80)) {
      uint16_t b = kPcBlock[seat]; h->mem[b + 0x12] = 10; h->mem[b + 0x2B] = 5; h->mem[b + 0x2C] = 0; } }
  // Test hook CT_BATTLE_FORCETECH=1: every present PC's staged block+0x2D (TP to next tech) := 2, so a normal fight
  // forces a tech learn (battle_tech_learn.md part 3). Inert unset.
  { const char* e = getenv("CT_BATTLE_FORCETECH");
    if (e && *e) for (int seat = 0; seat < 3; seat++) if (!(h->mem[0x2980 + seat] & 0x80)) {
      uint16_t b = kPcBlock[seat]; h->mem[b + 0x2D] = 2; h->mem[b + 0x2E] = 0; } }
  h->frames = 0; h->pcAttacks = 0; h->enemyAttacks = 0; h->pcMisses = 0; h->missReported = 0; h->missPopupSpawned = 0; h->endReason = 0;
  h->aiTurnMsg = 0; h->nameBoxT = -1;                           // no name box in flight (CD/0295)
  h->sysMsgOpenT = 0; h->fleeTriggered = 0; h->fleeHeldPrev = 0; h->fleeMaskPrev = 0; h->demoMaskPrev = 0; h->resetReq = 0; h->padF8Prev = 0;   // the run-away counter's host-side scratch (its bytes are WRAM)
  battleOamReset(h);                                             // (another fight: no mirror of it composed or shipped yet)
  h->fleeStage = 0; h->fleeT = 0; h->fleeExitT = 0; h->actEndByScript = 0; h->actEndRel = 0; h->actScriptEnd = 0; h->actEndHold = 0; h->actCloseWiped = 0; h->actOpenWiped = 0; h->exitDemo = 0; h->exitCd0c = 0;
  h->fxTeardownT = 0; h->fxTeardownLong = 0; h->fxTeardownRuns = 0;
  for (int k = 0; k < 16; k++) { h->palK[k] = -1; h->palKind[k] = 0; }   // the live CGRAM page = the base page
  h->iterPh = -1; h->iterHead = 0; h->pendEdges = 0; h->navDir = 0; h->navRepeat = 0;   // no iteration yet; nav state
  h->mashaRelease = 0;                                                 // MASHA alternate press/release toggle
  h->holdBtnPrev = 0; h->menuPassHold = 0; h->pcThinkDelay = 0; h->dispOpenPend = 0;         // the pad latch's CT_HOLDBTN history; no action tail
  h->fxStageAct = -1; h->fxStageNext = 0;                                                    // no action's staging under way
  // Action feedback reset (battle_actionfx.md item 1): no window open, no live popups/flash/pose/knock.
  h->actActive = 0; h->actAttacker = -1; h->actTarget = -1; h->actValue = 0; h->actStart = 0; h->actApplied = 0;
  h->actTgtN = 1; h->actTgtList[0] = -1; h->actTgtVal[0] = 0;  // battle_multitarget.md: single-target until a dispatch expands it
  h->actSpan = 0; h->actIsTech = 0; h->popupSpawned = 0;      // per-attack span + late-popup one-shot (set at each dispatch)
  h->actCrit = 0; h->actCritFlash = 0; h->critFlashLeft = 0; h->critFlashDur = 0; h->critFlash2Done = 0;   // no crit / no flash
  h->actMiss = 0;                                             // battle_miss_evade.md: no miss pending at reset
  h->mem[0xB3E6] = h->mem[0x29AD];                             // crit RNG stream index: C1/800F `STA $B3E6`, the same
                                                               //   $29AD load as $26 -- see battleCombatStart
  h->rewXp = 0; h->rewGp = 0; h->rewTp = 0; h->rewDropN = 0;   // battle_results_window.md: no rewards accumulated yet
  h->dropPendN = 0; h->charmPendN = 0;                        // battle_drop_charm.md: no drop candidates pending
  for (int i = 0; i < 8; i++) h->charmTaken[i] = 0;          //   no enemy charmed yet (the $AE5A bit7/bit6 image)
  h->rewLevels[0] = h->rewLevels[1] = h->rewLevels[2] = 0;    // battle_victory_rewards.md: no level-ups yet
  h->resultN = 0; h->resultLine = -1; h->resultPhase = -1; h->resultPhaseT = 0;   // (no victory results sequence)
  h->schedN = 0;                                             // battle_confirm_queue.md sec. C.1: no committed-but-unanimated PC actions
  h->schedDispatchDelay = 0;                                 // the dispatch latency counter (CT_BATTLE_DISPATCH_LAT)
  for (int si = 0; si < 3; si++) { h->schedAtk[si] = -1; h->schedTgtSlot[si] = -1; h->schedTech[si] = 0; h->pcInTurn[si] = 0;
                                   h->schedItem[si] = 0; h->schedItemTgt[si] = -1; h->schedVoid[si] = 0; }  // turn latch + the item FIFO
  // battle_tech_slice.md: no Tech submenu open, no tech list built, no pending/dispatching tech (reset per battle).
  h->techOpen = 0; h->techSel = 0; h->techListN = 0; h->pendTechId = 0; h->actTechId = 0;
  for (int ti = 0; ti < 8; ti++) h->techListId[ti] = 0;
  // Stage the battle item list $1580 from the field inventory $2400/$2500 once at battle entry (FD/B01C;
  // battle_item_slice.md sec. 2.0), then reset the submenu state. It is a filtered copy: the field inventory stays
  // untouched all fight, and the consume DEC changes $1580 (sec. 2.5), so it is not rebuilt when the submenu opens.
  h->itemOpen = 0; h->pendItemId = 0; h->pendItemSlot = -1; h->actItemId = 0; h->actItemMp = 0; h->actItemMpAmt = 0;
  h->itemTgtSel = 0;
  battleItemBuildList(h);                                      // $1580 <- filter($2400/$2500)
  // CC/E39C-E3A9: the two cursor-memory switches of the Config ($2991): `$A0D4 := $2991 & 40` (the command row, read by
  // the X shortcut C1/118F, the L/R copy C1/1202 and the confirm C1/16B7) and `$A0D5 := $2991 & 80` (the Tech and Item
  // lists: the boot's CE8D2 loop below, the confirm's C1/163B and C1/169D).
  h->mem[0xA0D4] = h->mem[0x2991] & 0x40;
  h->mem[0xA0D5] = h->mem[0x2991] & 0x80;
  // C1/FB5D + CC/E755: every seat's tech records (singles, duals, the triple) and the display lists, once at the
  // boot, after stageAll's $AEFF / $B1BE / $B3BA (disasm/notes/battle_dual_triple_techs.md sec. 1-2).
  battleTechBootRecords(h);
  // The top box's boot bytes (battle_top_message_box.md sec. 2.1/2.3): `$A0DB := $2990 & 80` (CC/E3AC-E3B1, the
  // "Skill/Item Info." option), $9F34 = the seats wearing a SightScope (A4) or a Relic (B8) (CC/F034-F055, after FD/B0F8's
  // STZ), and $9F29,Y for an enemy = `(block +0x1A & 02) ^ 02` (FD/B0FB-B10C).
  { uint8_t* bm = h->mem;
    bm[0xA0DB] = bm[0x2990] & 0x80;
    bm[0x9F34] = 0;
    for (int seat = 0; seat < 3; seat++) { int a = bm[0x5E57 + seat * 0x80]; if (a == 0xA4 || a == 0xB8) bm[0x9F34]++; }
    for (int k = 0; k < 8; k++) bm[0x9F2C + k] = (uint8_t)((bm[battleBlock(3 + k) + 0x1A] & 0x02) ^ 0x02); }
  h->mem[0xA013] = 0;                                          // clear the $A013 action freeze (per-battle reset)
  h->pcEntranceArmed = 0; h->pcBandPrev = 0;                    // the entrance ladder is a per-battle one-shot
  BT_SCHEDA4(h) = 0; h->schedWalk = 0; h->mem[0x00E5] = 0;         // the $A4 group scheduler (per-battle)
  h->mem[0x9877] = 0; h->mem[0xAE93] = 0;                     // the anim selector; $AE93 is driven by the AI
                                                               //   interpreter's own actions (T1.C)
  h->mem[0xAEE3] = 0; h->mem[0xAEE4] = 0; h->mem[0xAEE5] = 0;  // AI-decoded action op/p1/p2 (T1.D cross-check)
  // FD/B78E-B799 `LDA #FF / STA $AECC,X / STA $AED8,X` for X < $0B: the resolved-target list and the eleven bytes after
  // it. `$AED8` is the literal path's replay (C1/AC24 `LDA $AED8 / STA $AECC`; its one writer in the fight is C1/AF13):
  // FF, no target, until a resolution has stored one. C1/80D8-80E2 `LDA #FF / STA $B242,X` for X < 8 closes the boot's
  // shuffles: every slot's re-eval mark.
  for (int x = 0; x < 0x0B; x++) { h->mem[0xAECC + x] = 0xFF; h->mem[0xAED8 + x] = 0xFF; }
  for (int x = 0; x < 8; x++) h->mem[0xB242 + x] = 0xFF;
  for (int ai = 0; ai < 8; ai++) {                             // bank-CC AI interpreter state (T1 + P2.A)
    // the action pointer (battleAiTurn): FD:A989 clears $B1D4/$B1E4/$B2B6 and FD:B7DB fills $B26B with FF (no
    // section chosen -- the boot eval's first choice is then always "another section"); $B16E is the boot
    // shuffle's taken-marker (C1/80BC), all FF once the shuffle has drawn the eight
    h->mem[0xB1D4 + 2 * ai] = 0; h->mem[0xB1D5 + 2 * ai] = 0;
    h->mem[0xB1E4 + 2 * ai] = 0; h->mem[0xB1E5 + 2 * ai] = 0;
    h->mem[0xB2B6 + ai] = 0; h->mem[0xB26B + ai] = 0xFF; h->mem[0xB16E + ai] = 0xFF;
    h->enCounterDelay[ai] = 0;                                // battle_counter_gating.md: no reactive counter armed
    h->enCounterBy[ai] = 0; h->enCounterK[ai] = 0; h->enCounterWait[ai] = 0;
    h->ctrPendSlot = -1; h->actCounter = 0; h->ctrMsgHold = 0; h->ctrDecodeF = -1;
    h->enThinkDelay[ai] = 0;                                   // battle_pacing_v2.md fix B: no think handshake pending
    h->enMsgHold[ai] = 0;                                      // no turn held by its message box (CD/0295)
    h->enGoneHold[ai] = 0;
    for (int bi = 0; bi < 2; bi++) for (int se = 0; se < 4; se++) h->aiCursor[ai][bi][se] = 0;
  }
  h->aiTurnHdr = 0; h->mvPendHdr = 0; h->mvPendAee3 = 0; h->msgHoldEndF = -1;
  h->fxAtkPal = -1; h->fxAtkPose = -1; h->fxAtkDX = 0; h->fxAtkDY = 0; h->fxEnemyRearup = 0;
  h->fxAtkWin = -1; h->fxAtkEnt = 0;                           // battle_pc_attack_sequencing.md: no window published
  h->pcAtkAnchored = 0; h->pcAtkArrRel = -1; h->pcAtkRetEndRel = -1;   // no PC route armed (the arrival anchor)
  h->pcAtkRunCur = -1; h->pcAtkRunDwell = 0; h->pcAtkRetHold = 0; h->pcAtkSnapHold = 0;
  h->flashTarget = -1; h->fxFlashPal = -1; h->flashLeft = 0;
  h->ascOwnsFlash = 0;
  for (int k = 0; k < 11; k++) { h->ascHopY[k] = 0; h->ascShadow[k] = 0; }   // $A4AF / $A5D8: nothing hops or casts a shadow at boot
  gPcTileHeld[0] = gPcTileHeld[1] = gPcTileHeld[2] = -1;        // (every seat's tiles are its published pose's)
  gTypeStepDue = 0; gTdSkipStep = 0; gTdExtraStep = 0; gOpenStepF = -1;
  // $9888/$993C boot fill (battle_hurt_flash_sync.md sec. 1.1, sec. A4). PCs: CC/E6F8 `LDA #0A / STA $9888 / STA $993C
  // / INC A / INC A / STA $9889 / ... / STA $988A` -- seat-indexed and unconditional: 0x0A/0x0C/0x0E whoever has the
  // seat. The boot's palettes around it (CC/E6B7-E753, CC/EF07-EF33) are battleBootPalettes, after the song's upload,
  // not here.
  for (int i = 0; i < 3; i++) { BT_OBJPALDEF(h, i) = (uint8_t)(0x0A + 2 * i); BT_OBJPAL(h, i) = BT_OBJPALDEF(h, i);
                                h->objPalCmp[i] = h->objPalShown[i] = BT_OBJPAL(h, i); }
  h->shadowAttrCmp = h->shadowAttrShown = (uint8_t)(h->mem[0xA5E3] | h->mem[0x9F46]);
  // Enemies: CC/EA5B `LDX $80 / LDA $CCF939,X / TAX` (the block table = i*12 from $29BF, which is exactly
  // this port's ENEMY_BLOCK stride), CC/EA62 `LDA $29C5,X / BPL` (bit7 set => slot absent, CC/EC26),
  // CC/EA6A `LDA $80 / ADC #03 / TAY` (slot = i+3), CC/EAAB `LDA $29C7,X / ASL A / STA $9888,Y / STA $993C,Y`.
  { const uint8_t* bm = h->mem;
    for (int i = 0; i < 8; i++) {
      const uint8_t* r = bm + 0x29BF + i * 12;                    // the staged slot record (same table as :616)
      int absent = (r[6] & 0x80) != 0;                            // $29C5,X bit7 -> CC/EA66 BMI, slot skipped
      BT_OBJPALDEF(h, 3 + i) = absent ? 0xFF : (uint8_t)(r[8] << 1); // $29C7,X (= rec+8) ASL A
      BT_OBJPAL(h, 3 + i)    = absent ? 0x00 : BT_OBJPALDEF(h, 3 + i);  // $9888 FF / $993C 00 on an absent slot
      h->objPalCmp[3 + i] = h->objPalShown[3 + i] = BT_OBJPAL(h, 3 + i);
      // ...and CC/EA70 `LDA $29C6,X / AND #07 / STA $967C,Y`: the cell-layout type, published once here and kept,
      // because the end-of-battle survivor pass (C1/B3E3 `LDA $29C6,Y / AND #40 / ORA #40 / STA $29C6,Y`) leaves
      // `$29C6,X & 7` = 0. Absent slots are skipped (CC/EA66 `BMI ->CC/EC26`).
      if (!absent) h->mem[0x967C + 3 + i] = (uint8_t)(r[7] & 7);
    } }
  battleLoaderPointers(h->mem);                                 // CC/E97A-EA30 + CC/EAC4-EB62: the gather's pointers
  h->fxKnockTarget = -1;                                        // no combatant struck (idle)
  h->hurtPoseLeft = 0; h->hurtPoseTgt = -1; h->critAnim = 0;   // battle_anim_polish2.md items 1/4: no hurt pose / no crit anim
  h->victoryHold = 0; h->handoffLeft = 0; h->endTeardownDone = 0;   // victory timer + field-handoff (not entered)
  h->rewardsApplied = 0; h->moduleTailDone = 0; h->fbe5St = 0;    // the module's end tails not run yet
  h->defeatT = 0;                                                   // no defeat sequence
  h->demoPass = 0;                                                   // no demo pass (C1/8461 -> C1/B725) in flight
  h->demoOpenAt = h->demoDispatchAt = -1;                            // ...and no synchronous C1/B967 pending
  h->actStatusFx = 0; h->stActOpenAt = -1; h->stActHandler = -1; h->stResumeX = -1;   // no timer handler's action
  h->stSweepAtEnd = 0; h->stActKind = 0; h->stForcedAtk = h->stForcedTgt = -1; h->actForced = 0; h->actDropTech = 0; h->h12TailPc = 0;
  h->llSeat = -1; h->llCont = 0; h->llSlot = -1; h->llMsgT = -1; h->llMsgClose = -1;   // no C1/B223 suspended on a revive
  h->resultPhase = -1; h->resultPhaseT = 0;                          // CD/01B3 per-line phase (not opened)
  for (int seat = 0; seat < 3; seat++) {          // the pose-window ladder starts disarmed (CC/F06B's
    h->pcLadderWin[seat] = -1; h->pcLadderCur[seat] = -1;          //   own $5D80..$5E0C wipe covers
    h->pcLadderDwell[seat] = 0; h->pcLadderPose[seat] = -1;        //   $5DBD/$5DC1/$5DF1 in the ROM)
    h->pcLadderFacing[seat] = 0;
  }
  h->pcLadderTick = 0; h->pcLadderDefeat = 0;
  for (int fi = 0; fi < CT_BATTLE_FX_POOL; fi++) h->popups[fi].active = 0;
  for (int di = 0; di < 8; di++) { h->dissolveActive[di] = 0; h->dissolveStep[di] = 0; h->deadStanding[di] = 0; h->deadStandFrame[di] = 0; h->deadNoCmd[di] = 0; }
  for (int di = 0; di < 8; di++) h->deathSfxDue[di] = h->dissolveStepShown[di] = h->dissolvePkt[di] = h->deathFxAfter[di] = 0;
  gDissolveOwe = 0;
  memset(h->dissolvePktShown, 0, sizeof h->dissolvePktShown);
  h->deathFxSlot = -1; h->deathFxId = 0; h->deathFxT = 0; h->deathFxW = 0; h->deathFxTd = 0;
  h->headPend = 0; h->deathHeadF = -1;
  gEarlyScan = 0; gCtrStashed = 0; for (int k = 0; k < 8; k++) gEarlyDeath[k] = 0;   // (C1/B762's scan: none pending)
  gTailPend = 0; battleBgSwapReset();
  h->dissolveRunning = -1;                                     // no corpse animating yet (serial queue)  // battle_dissolve.md + D.2 latch
  // C1/FCFE-FD24, the staging tail, in its order: FD/B0D5 (the timer flags and counts), FD/B4E7 (the timer bases and
  // timers), FD/B7EB (the ATB reloads, below), ... and C1/B093 for the three seats (the low-HP bit). battleStatusTimerStage.
  battleStatusTimerStage(h->mem);
  battleBootB555(h->mem);                                        // C1/FD0A JSL FD/B555
  battleBootFD27(h->mem);                                        // C1/FD27-FD52: the max HPs kept, FD/B363 per seat
  // ATB init. Every present combatant gets a speed reload $B158 (FD/B807); absent slots keep the 105 default. Turn
  // order $B163 = present combatants sorted by speed (block+0x38) descending, ties by ascending index (C1/808B).
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  int bs = s[0x2990] & 7;                                        // battle-speed config ($2990 & 7 = 4 here)
  uint8_t order[11]; int no = 0;
  for (int i = 0; i < 11; i++) {
    // FD/B7F1 `LDA $AEFF,X / CMP #FF / BEQ`: the seats' loop takes the seated characters only -- one C1/FB06 left out
    // ($A09B) keeps the FF timer and a clear flag.
    if (battlePresent(s, i) && (i >= 3 || s[0xAEFF + i] != 0xFF)) {
      int sp = s[battleBlock(i) + 0x38];                         // SPEED = block+0x38
      s[0xB158 + i] = (uint8_t)battleReload(rom, sp, bs);
      s[0xAFAB + i] = CT_BATTLE_TMR_INTRO;                       // intro hold: timer == max -> empty bar (see #define)
      if (i < 3) s[0x9F22 + i] = CT_BATTLE_TMR_INTRO;            //   the bar's max == timer during the intro
                                                                 //   ($9F22 is the PCs' three bytes -- FD:B935 mirrors
                                                                 //   PCs only; $9F25.. are the dual/triple flags)
      s[0xB03A + i] = 0x01;                                      // FD/B856-B858 (a seat) / FD/B8E7-B8E9 (an enemy): the ATB's
                                                                 //   flag, after FD/B0D5 zeroed all thirteen arrays' flags
      order[no++] = (uint8_t)i;
    } else if (i >= 3 && i - 3 < s[0xAEC6] && s[0xAF0D + i - 3] != 0xFF) {
      // FD/B867-B8DD: the enemies' loop is gated on the staged id ($AF0D,X != FF), not on $AF02 -- a hidden slot (FD/B2B1:
      // $AF02 = FF) gets its reload too, `STA $B15B,X / STA $AFAE,X`, and the normaliser (FD/B8F8-B935, $AEFF != FF) never
      // touches it: it comes out with its raw reload. FD/B8E0-B8E9: the flag $B03D,X only when $AF02 != FF.
      int sp = s[battleBlock(i) + 0x38];
      s[0xB158 + i] = s[0xAFAB + i] = (uint8_t)battleReload(rom, sp, bs);
    } else { s[0xB158 + i] = 0x69; s[0xAFAB + i] = 0xFF; if (i < 3) s[0x9F22 + i] = 0xFF; }  // absent: 105 reload, FF timer
    // FD/B8AF-B8BD: an enemy whose block +0x0A has bit 0 gets `$AF15,X |= 40` (the slot no target select offers).
    if (i >= 3 && i - 3 < s[0xAEC6] && s[0xAF0D + i - 3] != 0xFF && (s[battleBlock(i) + 0x0A] & 0x01)) s[0xAF15 + i - 3] |= 0x40;
  }
  for (int a = 1; a < no; a++) {                                 // insertion sort: speed desc, index asc (stable)
    uint8_t v = order[a]; int sp = s[battleBlock(v) + 0x38]; int b = a - 1;
    while (b >= 0 && s[battleBlock(order[b]) + 0x38] < sp) { order[b + 1] = order[b]; b--; }
    order[b + 1] = v;
  }
  for (int i = 0; i < 11; i++) s[0xB163 + i] = (i < no) ? order[i] : 0xFF;
  // The pre-charge / stagger is not applied here: during the intro window the bars render empty, so all present timers
  // hold == $9F22. battleCombatStart() applies the reset (first actor pre-charged 0, other PCs 30, enemies $B158) at
  // the intro boundary.
  battleQueueClear(s);                                          // PC ready-queue empty (per-seat $A6D9=FF, cursor/count 0, S1)
  s[0x95D5] = 0xFF; s[0x95DB] = 0; s[0x9609] = 0;               // no current actor (S2, sec. B)
  s[0x95DC] = s[0x95DD] = s[0x95DE] = 0;                          // every seat's command row (CF/FB97's clear of $2D00..)
  s[0x9614] = 0;   // the target cursor, an index into $99C0 (battle_target_nav_order.md sec. 5; T3): slot 0 is
                   // alive at battle start, so the first entry resolves to it. Not traced: the ROM's own $9614
                   // init path (C1/1F79's cursor builder vs a leftover value).
  // ATB mode (Active/Wait) unpack (CC/E387, battle_atbmode.md sec. 1.6): $99E1 = ($2990 & 0x40) ^ 0x40 (Active -> 0,
  // never freezes; Wait -> 0x40); $99E0, the live per-tick gate, starts cleared.
  // Test hook CT_BATTLE_WAITMODE: force Wait by clearing $2990 bit 6 as the new-game selector does (C2/E24C `TRB
  // $2990`, sec. 1.4). Inert unset.
  { static int wm = -1; if (wm < 0) { const char* e = getenv("CT_BATTLE_WAITMODE"); wm = (e && *e) ? 1 : 0; }
    if (wm) s[0x2990] &= (uint8_t)~0x40; }
  s[0x99E1] = (uint8_t)((s[0x2990] & 0x40) ^ 0x40);
  s[0x99E0] = 0;
  // CC/E391-E399: the strip's layout `$9F20 := CC/FBC5[$2992]` (00 02 01 01 02 02 ..) -- the
  // party rows' columns, the HP/MP headers and whether the gauges are drawn (C1/0299, C1/05A7).
  { long rl = 0; const uint8_t* rr = CtBattleRom(&rl);
    if (rr && 0x0CFBC5L + s[0x2992] < rl) s[0x9F20] = CtRomByte(rr, 0x400000L, (long)(0x0CFBC5L + s[0x2992])); }
  battleMoveInit(h);   // battle_enemy_move_target.md sec. A.2: stage the live positions ($1D0C/$1D23 = the staged
                       //   foot) + box extents; clear the mover (no walk pending). Render reads the live pos.
  memcpy(h->frontCmp, s + 0xA5CD, sizeof h->frontCmp);   // the draw list's flags as the loaders left them (CC/EB86's
                                                         //   airborne 80s), until the first compose snapshot
  memcpy(h->presCmp, s + 0x96F5, sizeof h->presCmp);     // (and the presence bytes, the same)
  // The boot tail's first publish, C1/34A7: for every present combatant $9907,X := $A4DC,X (`$967B = $A4DC,X / JSR
  // C1/1C55`), then $9689/A/B := 1/2/3. $A4DC is the loaders' copy of the staging record's byte +4 (CC/E965 for a PC,
  // CC/EA9E for an enemy): the object's live assembly frame `$0F01,X` (C0/0495), so the PCs show their field poses
  // until the ladder's first step. An absent seat's byte is never published ($96F5 = 0). battle_pc_pose_ladder.md.
  for (int seat = 0; seat < 3; seat++) {
    if (s[0x2980 + seat] & 0x80) continue;                         // C1/34AF LDA $96F5,X / BEQ
    s[0xA4DC + seat] = s[0x29B4 + seat * 5];                        // CC/E965-E968 (through the $96A4 copy)
    BT_PCPUB(h, seat) = s[0xA4DC + seat];                              // C1/34BA-34C0 -> C1/1C66 STA $9907,X
  }
  for (int slot = 0; slot < 8; slot++) {
    const uint8_t* r = s + 0x29BF + slot * 12;
    if (r[6] & 0x80) continue;
    s[0xA4DC + 3 + slot] = r[4];                                    // CC/EA9E-EAA1 (idlePub[slot] == r[4] already)
  }
  // The boot's FF stores the strip reads (CC/E30B-E376, A = FF): `$9920` (CC/E31E) and `$9919..$991F` (CC/E36F-E376) --
  // the item list's top and row last drawn, so its first open draws the arrows and the hand (C1/18B0).
  s[0x9920] = 0xFF;
  for (int x = 0; x <= 6; x++) s[0x9919 + x] = 0xFF;
  s[0xA112] = 0x08;                                                 // CC/E378-E37A: the low-HP blink's first period (CF/E58A)
  s[0xCE0F] = 0;                                                    // D1/F26E `STZ $CE0F` (CD/088D's gate on the strip upload)
  battleStripBoot(h);                                               // C1/0023-0027 + the boot NMI's CC/E0AF / CC/E1B0
  battleMirrorRefresh(h);                                           // C1/002A JSR C1/283D: the mirror and its box rows
}

// One module frame (CtBattleTick / battleTickBody, below), on the live field scene: the ATB scheduler after the intro,
// ended by victory ($7F01EC = 0, C1/817A), defeat ($7F01EC = 1, C1/813F) or the ROM's debug end C1/8357; returns 1 on
// the frame the battle ends. Timers $AFAB+idx count down at C1/8267; a ready PC enqueues into $A6D9 and the queue head
// is the actor $95D5. CtBattleTick also runs the HUD's ATB mirror C1/8290 ($AFAB.. -> $99DD.., read by the gauge
// builder C1/0700) on every path out. The idle-tick cursor walk ($9841, C1/10A9 -> C1/2D9F, C1/333D-3489) is
// battleIdleWalk. battle_loop.md, battle_facing_engine.md.
// battleUploadService -- CF/E3F8-E481, in every NMI: `LDA $A013 / BNE ->E401 / LDA $E5 / BNE ->E404`, the group upload
// (DMA channel 7 from the CC/F957 tables on $A4) and CF/E477 `INC $A4 / CMP #04 / BNE / STZ $A4`. The only net writer
// of $A4.
static void battleUploadService(CtBattleHost* h) {
  const uint8_t* s = h->mem;
  if (s[0xA013] || !s[0x00E5]) {                                   // CF/E3F8-E3FF -> CF/E401 `JMP CF/E481`
    if (!h->ascOn) battleAscPmBlockService(h);                     // CF/E481 (the interpreter's tick runs it while it is on)
    return;
  }
  if (BT_SCHEDA4(h) == 0) battlePcTileUploaded();                  // CF/E404-E473: group 0, the seats' tiles
  if (g_ctBattleObjUploadHook) g_ctBattleObjUploadHook(s, BT_SCHEDA4(h) & 3, -1);   //   (the group's two runs into VRAM)
  BT_SCHEDA4(h) = (BT_SCHEDA4(h) + 1) & 3;                               // CF/E477-E47F
  h->mem[0x00A4] = (uint8_t)BT_SCHEDA4(h);                            //   (the byte; C1/10A4-10B3 borrow and restore it)
  { static int st = -1; if (st < 0) { const char* t = getenv("CT_BATTLE_SCHEDTRACE"); st = (t && *t) ? 1 : 0; }
    if (st && BT_SCHEDA4(h) == 0) fprintf(stderr, "schedwrap f%d A4=0" CT_BATTLE_NL, h->frames); }
  if (!h->ascOn) battleAscPmBlockService(h);                       // CF/E481
}
// Frame A of the iteration (see the header above CT_BATTLE_NAV_DELAY): C1/109D's wait has returned. Decided at the frame
// top from the clock and the holds; the walk dispatch itself runs later in the frame (battleIdleWalk on schedWalk).
// ...and never while the demo pass is in flight (h->demoPass): from the demo's turn the ROM is inside C1/8461 -> C1/B725 ->
// C1/B967, which only returns once the action has run, into the loop tail C1/83AE whose `LDA $2989 / BIT #20` ends the
// fight -- no `JMP C1/8120`, so no idle tick C1/106E and no walk dispatch C1/10A9 after the demo's action.
static int battleIterFrameA(const CtBattleHost* h, int fxTd) {
  if (h->victoryHold || h->iterPh < 0 || (h->iterPh & 1) || h->mem[0xA013] || fxTd || battleDeathHold(h) || h->demoDispatchAt >= 0 ||
      h->demoPass || h->stActOpenAt >= 0 || h->llSeat >= 0) return 0;
  for (int slot = 0; slot < 8; slot++) if (h->enThinkDelay[slot] > 0) return 0;   // a turn inside C1/4058
  // ...a PC's too: C1/4058 (`INC $A0FD / JSL CC/F06B`) and its two waits C1/405F / C1/40A0 are the action state, which never
  // reaches the idle tick's dispatch C1/10A9 -- the enemies' published poses hold from there.
  if (h->pcThinkDelay > 0) return 0;
  for (int slot = 0; slot < 8; slot++) if (h->enMsgHold[slot] > 0) return 0;      // ...or inside its message's CD/0295
  // ...or the handler is still in its counter loop C1/8671-881C (a victim's block 2 decoding, its name box CD/0295, its
  // turn's C1/4058): the loop C1/8120 has not come round, so there is no C1/106E and no dispatch C1/10A9.
  // battle_loop.md.
  if (battleCounterPhase(h)) return 0;
  return 1;
}
// $96F8,X -- the slot's present flag itself, as C1/3349 / CC/ECC0 read it: staged by CC/EC23 `INC $96F8,X` (the boot),
// cleared by CF/FE7B `STZ $96F5,X` when a corpse's death routine ends (docs/SHADOW_PROPOSAL.md, S4).
int battleSlotStaged(const uint8_t* s, int slot) {
  return s[0x96F8 + slot] != 0;
}
// ---- One iteration of the battle main loop's turn machinery (C1/8120-8345) ----
// The head `C1/8120 TDC / INC $0027 / STA $B2C7 / LDA #03 / JSR C1/0003` (the idle tick C1/106E: one iteration is the
// port's logic tick), C1/8130 JSR C1/B223, the end tests, the Wait gate C1/81CA, the timer pass C1/8231 (143 timers
// $AF27, flags $AFB6, bases C1/B947) and, on an odd $0027 only, the cursor pass C1/82A2 ($B179,Y over $B163 -> $B186)
// and the dispatch C1/8313 `JSR ($B92D,X)`. Array 12 is the ATB (handler C1/8461), arrays 0..11 the status timers.
// battle_status_pipeline.md, "THE TIMER MACHINE".
#define ROM_TIMER_FLAG_BASES 0x01B947u   /* C1/B947: the thirteen flag arrays' bases $AFB6 .. $B03A (C1/82C5) */
uint16_t battleW16(const uint8_t* s, int a) { return (uint16_t)(s[a & 0xFFFF] | (s[(a + 1) & 0xFFFF] << 8)); }
void battlePutW16(uint8_t* s, int a, int v) { s[a & 0xFFFF] = (uint8_t)v; s[(a + 1) & 0xFFFF] = (uint8_t)(v >> 8); }
// FD/B555 (C1/FD0A, the staging tail after FD/B7EB): `$AEE6..$AEF6` and `$B19E..$B1BD` zeroed (the page FD/A982
// already cleared; `$5E0D..$5E2C` too, which the port's own walk staging owns -- left to it); then, per seat, the Hero
// Medal: an accessory ($B3BA,seat, FD/AE9F) of B3 runs FD/B3EB -- a weapon (block +0x29) of 3D or 42, the Masamune,
// gets the crit rate +0x45 = 32 (leg 94: Frog's 50% crit, the cartridge's 09 slash where the port played the 08);
// then each seat's two equipment status grants, armor +0x4A == 1 with the index +0x49 and helmet +0x72 == 1 with
// +0x71: X = index * 3, block[CC/2A05[X]] |= CC/2A06[X] (FD/B598-B653, seat 0, 1, 2 for the armor, then the helmet).
static void battleBootB555(uint8_t* s) {
  for (int x = 0; x < 0x11; x++) s[0xAEE6 + x] = 0;                // B555-B55E
  for (int x = 0; x < 0x20; x++) s[0xB19E + x] = 0;                // B560-B56C (and $5E0D,X: see above)
  for (int seat = 0; seat < 3; seat++) {                           // B56E-B594
    if (s[0xB3BA + seat] != 0xB3) continue;
    unsigned b = 0x5E2D + (unsigned)seat * 0x80;
    if (s[b + 0x29] == 0x3D || s[b + 0x29] == 0x42) s[b + 0x45] = 0x32;   // FD/B3EB-B3F8
  }
  const uint8_t* rom = CtBattleRom(NULL);
  if (!rom) return;
  static const int grant[2][2] = { { 0x4A, 0x49 }, { 0x72, 0x71 } };   // armor, then helmet
  for (int g = 0; g < 2; g++)
    for (int seat = 0; seat < 3; seat++) {
      unsigned b = 0x5E2D + (unsigned)seat * 0x80;
      if (s[b + grant[g][0]] != 0x01) continue;                    // `LDA $5E77 / CMP #01 / BNE`
      int x = s[b + grant[g][1]] * 3;                              // `LDA $5E76 / ASL / ADC $5E76 / TAX` (8-bit)
      int y = CtRomByte(rom, 0x400000L, (long)(0x0C2A05 + (x & 0xFF)));
      s[(b + y) & 0xFFFF] |= CtRomByte(rom, 0x400000L, (long)(0x0C2A06 + (x & 0xFF)));   // `LDA $5E2D,Y / ORA / STA`
    }
}
// C1/FD27-FD38: the three seats' max HP words (block +$05) kept in $B316/$B318/$B31A -- C1/83BB (the victory) and C1/8425
// (the common exit) put them back -- then C1/FD3E-FD52 `LDY #seat / JSL FD/B363` for seats 0, 1, 2. FD/B363, a seated
// character only (`LDA $AEFF,Y / CMP #FF / BEQ`): the accessory's status grant -- block +$4C bit 7: block[+$1D + +$4D] |=
// +$4E (B37D-B39E; Magus's FF into +$23, the status immunity) -- then the accessory (+$2A) A0 / A1: max HP + 1/4 / + 1/2,
// at most 999 (B3AA-B3E4). The direct page $00-$05 is its scratch: zeroed (B365-B369), $02 = the block offset, $00 / $04 =
// the grant's mask and index.
static void battleBootFD27(uint8_t* s) {
  for (int seat = 0; seat < 3; seat++) {                           // FD27-FD38 (16-bit)
    s[0xB316 + seat * 2] = s[0x5E32 + seat * 0x80]; s[0xB317 + seat * 2] = s[0x5E33 + seat * 0x80];
  }
  for (int seat = 0; seat < 3; seat++) {
    for (int k = 0; k < 6; k++) s[k] = 0;                          // B363 TDC / TAX / STX $00 / STX $02 / STX $04
    if (s[0xAEFF + seat] == 0xFF) continue;                        // B36B-B370 -> RTL
    unsigned b = 0x5E2D + (unsigned)seat * 0x80;
    s[0x02] = (uint8_t)(seat * 0x80); s[0x03] = (uint8_t)((seat * 0x80) >> 8);   // B374-B378 TYA / XBA / LSR / STA $02
    if (s[b + 0x4C] & 0x80) {                                      // B37D LDA $5E79,X / BIT #80
      s[0x00] = s[b + 0x4E]; s[0x04] = s[b + 0x4D];                // B385 / B38A
      s[(b + 0x1D + s[b + 0x4D]) & 0xFFFF] |= s[b + 0x4E];         // B38F-B39E LDA $5E4A,X / ORA $00 / STA
    }
    int acc = s[b + 0x2A], hp = s[b + 0x05] | (s[b + 0x06] << 8);  // B3AA LDA $5E57,X / B3B3 LDA $5E32,X
    if (acc == 0xA0) hp += hp >> 2;                                // B3AD CMP #A0 / LSR / LSR / ADC
    else if (acc == 0xA1) hp += hp >> 1;                           // B3CE CMP #A1 / LSR / ADC
    else continue;
    if (hp >= 0x03E7) hp = 0x03E7;                                 // B3BC / B3DC CMP #03E7 / BCC
    s[b + 0x05] = (uint8_t)hp; s[b + 0x06] = (uint8_t)(hp >> 8);   // B3C4 / B3E4 STA $5E32,X
  }
}
// C1/83BB-83CF / C1/8425-8434: the max HPs C1/FD27 kept go back into the blocks.
static void battleMaxHpRestore(uint8_t* s) {
  for (int seat = 0; seat < 3; seat++) {
    s[0x5E32 + seat * 0x80] = s[0xB316 + seat * 2]; s[0x5E33 + seat * 0x80] = s[0xB317 + seat * 2];
  }
}
// ---- The staging, C1/FCFE-FD24: FD/B0D5's first two loops, FD/B4E7, and C1/B093 for the three seats ----
//   FD/B0D5  TDC / TAX / STA $AFB6,X / INX / CPX #008F / BNE      every flag := 0 (arrays 0-12)
//   FD/B0E0  LDA #0A / STA $B045,X / INX / CPX #008F / BCC       every count := 10
//   FD/B4E7  for X = 0..10: `LDA #v / STA <base>,X / STA <timer>,X`, in this order -- array 0 3C, $B158 := 69 (the ATB
//            reload's default, before FD/B7EB), array 1 96, 2 5A, 6 3C, 7 3C, 8 1E, 4 5A, 9 19, 3 6E, 5 3C, 10 3C, 11 78
static void battleLowHpB093(uint8_t* s, int x);
static void battleStatusTimerStage(uint8_t* s) {
  for (int x = 0; x < 0x8F; x++) s[0xAFB6 + x] = 0;                // FD/B0D5-B0DE
  for (int x = 0; x < 0x8F; x++) s[0xB045 + x] = 0x0A;             // FD/B0E0-B0EB
  static const struct { uint16_t base, timer; uint8_t v; } k[] = {  // FD/B4E9-B54B, in the ROM's order
    { 0xB0D4, 0xAF27, 0x3C }, { 0xB158, 0x0000, 0x69 }, { 0xB0DF, 0xAF32, 0x96 }, { 0xB0EA, 0xAF3D, 0x5A },
    { 0xB116, 0xAF69, 0x3C }, { 0xB121, 0xAF74, 0x3C }, { 0xB12C, 0xAF7F, 0x1E }, { 0xB100, 0xAF53, 0x5A },
    { 0xB137, 0xAF8A, 0x19 }, { 0xB0F5, 0xAF48, 0x6E }, { 0xB10B, 0xAF5E, 0x3C }, { 0xB142, 0xAF95, 0x3C },
    { 0xB14D, 0xAFA0, 0x78 } };
  for (int x = 0; x < 11; x++)                                      // FD/B54E INX / CPX #000B
    for (size_t i = 0; i < sizeof k / sizeof k[0]; i++) {
      s[k[i].base + x] = k[i].v;
      if (k[i].timer) s[k[i].timer + x] = k[i].v;
    }
  for (int seat = 0; seat < 3; seat++) battleLowHpB093(s, seat * 0x80);   // C1/FD16-FD24 (X = 0, 80, 100)
}
// ---- Status timers (disasm/notes/battle_status_pipeline.md sec. S9) ----
// C1/B093: the low-HP bit (block +$02 bit 0), set when curHP <= maxHP / 8, for the three seats every iteration
// (C1/8195-81B3) and at the boot. The status scan's end (C1/302C) reads it: no status record matched and the bit
// set -> pose class $12 (the kneel).
static void battleLowHpB093(uint8_t* s, int x) {
  s[(0x5E2F + x) & 0xFFFF] &= 0xFE;                                 // B093-B098
  int maxHp = battleW16(s, 0x5E32 + x), curHp = battleW16(s, 0x5E30 + x);
  if ((maxHp >> 3) >= curHp) s[(0x5E2F + x) & 0xFFFF] |= 0x01;      // B09D-B0AF (BCC = maxHP/8 < curHP)
}
// C1/B0B6, per combatant Y (X = Y*$80), every iteration (C1/8198-81C5): skipped when dead (+1D bit 7); SLEEP (+1E bit 1)
// zeroes the ATB flag $B03A,Y (C1/B279 sets bit 0 again on the next sweep) and an enemy's move request; each status
// flag's bit 0 follows its block bit (table below; bit 7 is left alone). A seat's LOCK latch $A0D1,Y follows +1E bit 3;
// a changed CHAOS bit (+1E bit 2, latch $AE7A,Y) sets $B268,Y = FF so the AI re-runs the enemy's eval; STOP (+1E bit 7)
// sets the move request $5E0A,Y = 04 (stand).
static void battleStatusFlagsB0B6(CtBattleHost* h, int y) {
  uint8_t* s = h->mem;
  int x = (y << 7) & 0xFFFF;
  const int b1D = 0x5E4A + x, b1E = 0x5E4B + x, b20 = 0x5E4D + x, b21 = 0x5E4E + x, b25 = 0x5E52 + x, b26 = 0x5E53 + x;
  #define SB(a) s[(a) & 0xFFFF]
  if (!(SB(b1D) & 0x80)) {                                          // B0B6-B0BD
    if (SB(b1E) & 0x02) {                                           // B0C0-B0C5
      SB(0xB03A + y) = 0;                                           // B0C7-B0C9
      if (y >= 3) { SB(0x5E0A + y) = 0; if (y < 11) BT_MVREQ(h, y - 3) = 0; }   // B0CC-B0D2 ($5E0D + slot, the port's mvReq)
    }
    static const struct { uint16_t flag, a, b; uint8_t bit; } r[] = {
      { 0xB024, 0x5E4E, 0x5E53, 0x04 }, { 0xAFC1, 0x5E4B, 0,      0x40 }, { 0xB00E, 0x5E4B, 0,      0x10 },
      { 0xB019, 0x5E4E, 0x5E53, 0x20 }, { 0xB02F, 0x5E4D, 0x5E52, 0x02 }, { 0xAFCC, 0x5E4B, 0,      0x20 },
      { 0xAFED, 0x5E4E, 0x5E53, 0x40 }, { 0xAFD7, 0x5E4D, 0x5E52, 0x80 }, { 0xAFE2, 0x5E4D, 0x5E52, 0x40 },
      { 0xAFB6, 0x5E4B, 0,      0x80 } };                           // B0D5-B1CA, in the ROM's order
    for (size_t i = 0; i < sizeof r / sizeof r[0]; i++) {
      SB(r[i].flag + y) &= 0xFE;
      uint8_t v = SB(r[i].a + x); if (r[i].b) v |= SB(r[i].b + x);
      if (v & r[i].bit) SB(r[i].flag + y) |= 0x01;
    }
  }
  if (y < 3) {                                                      // B1CD CPY #0003 / BCS
    SB(0xA0D1 + y) = 0;                                             // B1D2-B1D4
    if (!(SB(b1D) & 0x80) && (SB(b1E) & 0x08)) { SB(0xA0D1 + y) = 1; return; }   // B1D7-B1EA -> B222
  }
  uint8_t chaos = SB(b1E) & 0x04;                                   // B1EC-B1F1
  if (chaos) {
    if (chaos != SB(0xAE7A + y)) { SB(0xAE7A + y) = chaos; SB(0xB268 + y) = 0xFF; }   // B1F3-B1FD
  } else if ((SB(b1E) ^ SB(0xAE7A + y)) & 0x04) { SB(0xB268 + y) = 0xFF; SB(0xAE7A + y) = 0; }   // B202-B213
  if (SB(b1E) & 0x80) { SB(0x5E0A + y) = 0x04; if (y >= 3 && y < 11) BT_MVREQ(h, y - 3) = 0x04; }   // B216-B21F
  (void)b20; (void)b21; (void)b25; (void)b26;
  #undef SB
}
// C1/8195-81C8: Y = 0..2 -> C1/B093 + C1/B0B6 (X = Y * $80); Y = 3..10 -> C1/B0B6 alone.
static void battleStatusFlagsPass(CtBattleHost* h) {
  for (int y = 0; y < 3; y++) { battleLowHpB093(h->mem, y * 0x80); battleStatusFlagsB0B6(h, y); }
  for (int y = 3; y < 11; y++) battleStatusFlagsB0B6(h, y);
}
// C1/8231-828E: the timer pass over all 143 timers. X = $B3C4 walks 0..8E and $B3C0 = X mod 11 is the combatant.
// An active, unexpired flag ($AFB6,X) counts its timer $AF27,X down (0 or reaching 0 -> bit 7, expired), except
// while array 0's flag (STOP) is up for that combatant: then every active timer of the combatant counts the stop
// timer $AF27,c instead, so the ATB stands still. The ROM leaves $B3C0 = 0 and $B3C4 = $008F.
static void battleTimerPass(uint8_t* s) {                          // C1/8231-828E
  s[0xB3C0] = 0; s[0xB3C1] = 0; s[0xB3C4] = 0; s[0xB3C5] = 0;      // C1/8233-8239 TDC / TAX / TAY / STY / STY
  for (int x = 0; x < 0x8F; x++) {
    int c = s[0xB3C0];
    uint8_t f = s[0xAFB6 + x];                                     // C1/823C-823F
    if (f != 0 && !(f & 0x80)) {                                   // C1/8242 BEQ / 8244 BMI
      if (s[0xAFB6 + c]) {                                         // C1/8246-824E
        uint8_t v = (uint8_t)(s[0xAF27 + c] - 1);                  // C1/8250-8254
        s[0xAF27 + c] = v;
        if (v == 0) s[0xAFB6 + c] |= 0x80;                         // C1/8257-825B -> 826F (X = $B3C0)
      } else {
        int expired = 1;
        if (s[0xAF27 + x]) {                                       // C1/825D-8265
          s[0xAF27 + x]--;                                         // C1/8267-826B
          expired = (s[0xAF27 + x] == 0);                          // C1/826D
        }
        if (expired) s[0xAFB6 + x] |= 0x80;                        // C1/826F-8274
      }
    }
    s[0xB3C0]++; if (s[0xB3C0] >= 0x0B) s[0xB3C0] = 0;             // C1/8277-8281
    s[0xB3C4] = (uint8_t)(x + 1);                                  // C1/8284-8288
  }
}
// C1/82A2-8311 (odd $0027 only): the cursor pass, for the thirteen arrays Y = 0..12, $AEC3 = $1000 >> Y. Each cursor
// $B179,Y walks the turn order $B163; the first combatant whose flag (C1/B947[Y] + cmb, 16-bit) has bit 7 sets the
// array's $B186 bit. Note: an FF entry is read, not skipped (battle_status_pipeline.md, "The cursor pass reads the FF
// turn-order entry").
static void battleCursorPass(uint8_t* s) {                         // C1/82A9-8311
  const uint8_t* rom = CtBattleRom(NULL);
  for (int y = 0; y < 13; y++) {                                   // C1/830D CMP #0D
    uint16_t base = rom ? (uint16_t)(CtRomByte(rom, 0x400000L, (long)(ROM_TIMER_FLAG_BASES + 2 * y)) | (CtRomByte(rom, 0x400000L, (long)(ROM_TIMER_FLAG_BASES + 2 * y + 1)) << 8))
                        : (uint16_t)(0xAFB6 + 11 * y);             // (the table is $AFB6 + 11Y, so no ROM gives the same)
    for (;;) {
      int cur = s[0xB179 + y];                                     // C1/82B4-82B9
      int cmb = s[(0xB163 + cur) & 0xFFFF];                        // C1/82BA LDA $B163,X
      if (s[(base + cmb) & 0xFFFF] & 0x80) {                       // C1/82C5-82D5
        battlePutW16(s, 0xB186, battleW16(s, 0xB186) | (0x1000 >> y));   // C1/82D7-82DF
        s[0xB179 + y] = (uint8_t)(cur + 1);                        // C1/82E5-82EE
        break;
      }
      s[0xB179 + y] = (uint8_t)(cur + 1);                          // C1/82F0-82F6
      if (s[0xB179 + y] >= 0x0B) { s[0xB179 + y] = 0; break; }     // C1/82F9-82FE
    }
  }
  s[0xAEC3] = 0; s[0xAEC4] = 0;                                    // C1/8307 LSR $AEC3 x13: $1000 -> 0
}
// ---- Status handlers, C1/B92D[k] (dispatched by C1/8318-8340 in array order, the ATB's C1/8461 last) ----
// Every handler opens with the combatant the cursor pass just found (the cursor already stepped past it; a cursor at 0
// means it wrapped: $AEC7).
static int battleStatusHandlerCmb(const uint8_t* s, int k) {
  int cur = s[0xB179 + k];
  if (!cur) cur = s[0xAEC7];
  return s[(0xB163 + ((cur - 1) & 0xFF)) & 0xFFFF];
}
// C1/E89F: $0E = $B1FD * 4 + $AD9B * $2C (the multiply through C1/C90B, whose $28/$2A/$2C/$2E it leaves).
int battleRecIndexE89F(uint8_t* s, int y) {
  s[0x0E] = 0; s[0x0F] = 0;                                        // E89F-E8A1 TDC / TAX / STX $0E
  s[0x0E] = (uint8_t)(y << 2);                                     // E8A3-E8A8
  s[0x2A] = s[0xAD9B]; s[0x2B] = 0; s[0x28] = 0x2C; s[0x29] = 0;   // E8AA-E8B3
  battleMul16(s, 0);                                               // E8B5 JSR C1/C90B
  s[0x0E] = (uint8_t)(s[0x2C] + s[0x0E]);                          // E8B8-E8BD (8-bit)
  return s[0x0E];
}
// C1/EBF8: $B203 := $B202; bit 7 negates $AD89 (a restore); the slot $B328 + $B2C7 * $2C + Y * 4 := $AD89, its flag byte
// $B32B := $B203 (bit 6 = the MP lane, bit 5 = no apply).
void battleStatusStageEBF8(uint8_t* s, int y) {
  s[0xB203] = s[0xB202];                                           // EBF8-EBFC
  if (s[0xB202] & 0x80) battlePutW16(s, 0xAD89, (0x10000 - battleW16(s, 0xAD89)) & 0xFFFF);   // EC03-EC0C
  s[0x28] = s[0xB2C7]; s[0x29] = 0; s[0x2A] = 0x2C; s[0x2B] = 0;   // EC12-EC1B
  battleMul16(s, 0);                                               // EC1D JSR C1/C90B
  int slot = (uint8_t)((y << 2) + s[0x2C]);                        // EC20-EC26 (8-bit)
  battlePutW16(s, 0xB328 + slot, battleW16(s, 0xAD89));            // EC27-EC2C
  s[0xB32B + slot] = s[0xB203];                                    // EC32-EC35
}
// C1/EC7F (from C1/AC85 after a status action, and from C1/8B0C directly): applies every staged slot of all three sets.
// A set whose flag byte has bit 5 is zeroed first (EC39). Set 0's bit 6 selects the MP lane alone (ED1D, clamped to
// [0, maxMP]); otherwise curHP -= each set without bit 6 (ECC7: <= 0 -> dead unless already dead or off the roster;
// > maxHP -> maxHP). ED84 clears $B328..$B3AB. Deaths go through battleApplyHpED1A (what C1/ED04 + FD/ABA2 do),
// without battleApplyDamage's when-hit counter: EC7F arms none.
void battleApplySlotsEC7F(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int c = 0; c < 11; c++) {                                   // EC39-EC7E
    int y = c * 4;
    if ((s[0xB32B + y] | s[0xB357 + y] | s[0xB383 + y]) & 0x20) {
      battlePutW16(s, 0xB328 + y, 0); battlePutW16(s, 0xB354 + y, 0); battlePutW16(s, 0xB380 + y, 0);
      if (c >= 3) { s[0xAEB2] = 0; s[0xAEB0 + c] = 0; s[0xAE82 + c] = 0; }
    }
  }
  for (int c = 0; c < 11; c++) {                                   // EC82-ED81
    int y = c * 4, tb = battleBlock(c), deadPath = 0;
    if (!(s[0xB32B + y] & 0x40)) {                                 // EC85-EC8C
      int d = 0;
      for (int k = 0; k < 3; k++) {
        int yy = y + k * 0x2C;
        if (!(s[0xB32B + yy] & 0x40)) d += (int16_t)battleW16(s, 0xB328 + yy);   // EC8F-ECC4
      }
      int hp = (battleW16(s, tb + 3) - d) & 0xFFFF;
      if ((hp & 0x8000) || hp == 0) {                             // ECC7-ECCF
        deadPath = 1;
        if ((s[tb + 0x1D] & 0x80) || s[0xAEFF + c] == 0xFF) battlePutW16(s, tb + 3, 0);   // ECDE-ECF0 -> ED0C
        else battleApplyHpED1A(h, c, d);                           // ECF2-ED12: FD/ABA2 (an enemy), +1D |= 80, HP 0
      } else battleApplyHpED1A(h, c, d);                           // ECD1-ED17 (the maxHP clamp inside)
      // ...for EVERY combatant, staged or not: ECD1 `CMP $5E32,X / BCC / LDA $5E32,X` follows the three subtractions
      // whatever they took, so a curHP above its maximum comes down at the next action's close. battle_status_pipeline.md.
    }
    if (!deadPath) {                                               // ED1D-ED65
      int mp = battleW16(s, tb + 7);
      for (int k = 0; k < 3; k++) {
        int yy = y + k * 0x2C;
        if (s[0xB32B + yy] & 0x40) mp = (mp - battleW16(s, 0xB328 + yy)) & 0xFFFF;
      }
      if (mp & 0x8000) mp = 0; else if (mp >= battleW16(s, tb + 9)) mp = battleW16(s, tb + 9);
      battlePutW16(s, tb + 7, mp);
    }
  }
  memset(s + 0xB328, 0, 0x84);                                     // ED84 JSL FD/ACFD
}
// C1/895B with A = 7F (C1/8943 / C1/8BAF): stages $AE91-$AE96, then C1/AC57 -> C1/BFA4 -> the action state C1/4058:
// `INC $A0FD / JSL CC/F06B` this frame, `STZ $E5 / JSL CC/F102` the next, `INC $A013` + CC/F156 + C1/4310 the one
// after (battleStatusActOpen). The script (CE/8288: `50 | 2E | 01`) shows the staged numbers; the close's C1/AC85
// applies them (battleStatusActClose).
static void battleStatusActStage(CtBattleHost* h, int handler) {
  uint8_t* s = h->mem;
  s[0xAE93] = 0x7F; s[0xAE91] = 0; s[0xAE92] = 2;                  // C1/895B-8966
  s[0xAE94] = 0; s[0xAE95] = 0; s[0xAE96] = 0x80;                  // C1/8966-8970
  s[0xA0FD]++;                                                     // C1/4058 INC $A0FD
  CtBattlePcLadderWipe(h);                                         // C1/405B JSL CC/F06B
  h->stActOpenAt = h->frames + 2; h->stActHandler = handler;
  if (getenv("CT_BATTLE_TRACE"))
    fprintf(stderr, "status-act f%d handler=%d AE93=7F tgt=%d AD9C=%02X%02X kind=%02X B202=%02X\n", h->frames, handler,
            s[0xB1FD], s[0xAD9D + s[0x0E]], s[0xAD9C + s[0x0E]], s[0xAD9E + s[0x0E]], s[0xB202]);
}
// The poison (C1/88C5) and MP (C1/8B86) handlers' shared tail up to the action: $B1FD = Y, C1/E89F, the record
// ($AD9C,X := $AD89, $AD9E,X := kind), $B202 := flag, C1/EBF8, C1/895B.
static void battleStatusActFromHandler(CtBattleHost* h, int y, int kind, int flag, int handler) {
  uint8_t* s = h->mem;
  s[0xB1FD] = (uint8_t)y;                                          // TYA / STA $B1FD
  int x = battleRecIndexE89F(s, y);                                // JSR C1/E89F
  battlePutW16(s, 0xAD9C + x, battleW16(s, 0xAD89));               // $AD9C,X := $AD89
  s[0xAD9E + x] = (uint8_t)kind;                                   // $AD9E,X := 3 (damage) / 2 (MP)
  s[0xB202] = (uint8_t)flag;                                       // $B202 := 00 / C0
  battleStatusStageEBF8(s, y);                                     // JSR C1/EBF8
  battleStatusActStage(h, handler);                                // LDA #7F / JSR C1/895B
}
static uint16_t battleStatusB186(const uint8_t* s) { return battleW16(s, 0xB186); }
static void battleStatusB186And(uint8_t* s, uint16_t m) { battlePutW16(s, 0xB186, battleStatusB186(s) & m); }
// The twelve status handlers (C1/B92D[0..11]); Y = the combatant, X = Y * $80 (its block). Each re-arms its flag and
// timer, clears its own $B186 bit and counts the expiries down from 10 (the tenth ends the status). Per-handler table:
// disasm/notes/battle_status_pipeline.md, "The twelve status handlers (C1/B92D)".
static void battleStatusHandler(CtBattleHost* h, int k) {
  uint8_t* s = h->mem;
  #define SB(a) s[(a) & 0xFFFF]
  int y = battleStatusHandlerCmb(s, k), x = (y << 7) & 0xFFFF;
  int tr = getenv("CT_BATTLE_TRACE") != NULL;
  if (tr) fprintf(stderr, "status-expire f%d array=%d cmb=%d timer=%02X count=%02X st=%02X/%02X/%02X/%02X\n", h->frames, k, y,
                  SB(0xAF27 + 11 * k + y), SB(0xB045 + 11 * k + y), SB(0x5E4B + x), SB(0x5E4D + x), SB(0x5E4E + x), SB(0x5E4F + x));
  switch (k) {
    case 0:                                                        // C1/8876
      SB(0xAFB6 + y) = 1; SB(0xAF27 + y) = SB(0xB0D4 + y);         // 8888-8890
      battleStatusB186And(s, 0x0FFF);                              // 8893-889B
      if (--SB(0xB045 + y) == 0) {                                 // 88A1-88A8
        SB(0xB045 + y) = 0x0A;                                     // 88AA-88AC
        SB(0x5E4B + x) &= 0x7F;                                    // 88B8-88BD: STOP ends
        SB(0xAFB6 + y) = 0;                                        // 88C0-88C1
      }
      break;
    case 1:                                                        // C1/88C5
      if (!(SB(0x5E4A + x) & 0x80) && (SB(0x5E4B + x) & 0x40)) {   // 88E1-88F2
        SB(0xAFC1 + y) = 1;                                        // 88F5-88F7
        SB(0xAF32 + y) = (uint8_t)(SB(0xB0DF + y) + SB(0x5E64 + x));   // 88FA-8901 (+37, 8-bit)
        s[0x2A] = (uint8_t)((SB(0x5E64 + x) >> 1) + 8);            // 8904-890C: `STA $2A` 8-bit, $2B kept
        s[0x28] = SB(0x5E32 + x); s[0x29] = SB(0x5E33 + x);        // 890E-8916: maxHP
        battleDiv32(s, 0);                                         // 8918 JSR C1/C92A (ADC #08 left the carry clear)
        s[0xAD89] = s[0x2C]; s[0xAD8A] = s[0x2D];                  // 891B-891D
        battleStatusActFromHandler(h, y, 3, 0x00, 1);              // 8920-8945 (the $B186 clear waits for the close)
        return;
      }
      battleStatusB186And(s, 0x17FF);                              // 894C-8954
      break;
    case 2: case 3: case 4: case 5: case 10: {
      static const struct { uint16_t flag, timer, base, count, blk; uint8_t keep; uint16_t mask; } t[11] = {
        [2]  = { 0xAFCC, 0xAF3D, 0xB0EA, 0xB05B, 0x0000, 0x00, 0x1BFF },   // C1/8975 (no block write)
        [3]  = { 0xAFD7, 0xAF48, 0xB0F5, 0xB066, 0x5E4D, 0x7F, 0x1DFF },   // C1/89B9
        [4]  = { 0xAFE2, 0xAF53, 0xB100, 0xB071, 0x5E4D, 0xBF, 0x1EFF },   // C1/8A05
        [5]  = { 0xAFED, 0xAF5E, 0xB10B, 0xB07C, 0x5E4E, 0xBF, 0x1F7F },   // C1/8A51
        [10] = { 0xB024, 0xAF95, 0xB142, 0xB0B3, 0x5E4E, 0xFB, 0x1FFB } }; // C1/8BB9
      SB(t[k].flag + y) = 1; SB(t[k].timer + y) = SB(t[k].base + y);       // the re-arm
      battleStatusB186And(s, t[k].mask);                                   // the handler's own bit
      if (--SB(t[k].count + y) == 0) {                                     // the tenth expiry
        SB(t[k].count + y) = 0x0A;
        if (t[k].blk) SB(t[k].blk + x) &= t[k].keep;                       // the status bit (Slow keeps its own)
        SB(t[k].flag + y) = 0;
      }
      break; }
    case 8: {                                                      // C1/8A9F
      SB(0xB00E + y) = 1; SB(0xAF7F + y) = SB(0xB12C + y);         // 8ABB-8AC3
      if ((SB(0x5E4D + x) | SB(0x5E52 + x)) & 0x80) SB(0xAF7F + y) = SB(0xB12C + y) >> 1;   // 8AC6-8AD4
      if (SB(0x5E4B + x) & 0x20) SB(0xAF7F + y) = (uint8_t)(SB(0xB12C + y) << 1);           // 8AD7-8AE2
      battleStatusB186And(s, 0x1FEF);                              // 8AE5-8AED
      if (SB(0x5E4B + x) & 0x10) {                                 // 8AF3-8AF8
        battlePutW16(s, 0xAD89, 1);                                // 8AFA-8AFD
        s[0xB1FD] = (uint8_t)y; s[0xB202] = 0;                     // 8B00-8B06
        battleStatusStageEBF8(s, y);                               // 8B09 JSR C1/EBF8
        battleApplySlotsEC7F(h);                                   // 8B0C JSR C1/EC7F
      }
      break; }
    case 9: {                                                      // C1/8B10
      SB(0xB019 + y) = 1; SB(0xAF8A + y) = SB(0xB137 + y);         // 8B2C-8B34
      if (SB(0x5E52 + x) & 0x80) SB(0xAF8A + y) = SB(0xB137 + y) >> 1;   // 8B37-8B45 (the +20 load is overwritten)
      if (SB(0x5E4B + x) & 0x20) SB(0xAF8A + y) = (uint8_t)(SB(0xB137 + y) << 1);   // 8B48-8B53
      battleStatusB186And(s, 0x1FF7);                              // 8B56-8B5E
      if (--SB(0xB0A8 + y) != 0) break;                            // 8B64-8B6B
      SB(0xB0A8 + y) = 0x0A;                                       // 8B6D-8B6F
      if (SB(0x5E4A + x) & 0x80) break;                            // 8B72-8B79
      if (!((SB(0x5E4E + x) | SB(0x5E53 + x)) & 0x20)) break;      // 8B7C-8B84
      battlePutW16(s, 0xAD89, 5);                                  // 8B86-8B89
      battleStatusActFromHandler(h, y, 2, 0xC0, 9);                // 8B8C-8BB1
      return; }
    default: break;                                                // 6 C1/8A9D, 7 C1/8A9E, 11 C1/8C08: RTS
  }
  #undef SB
}
// ---- Lifeline, run inside the dead-flag sweep (battle_status_pipeline.md sec. S9.5.1) ----
// battleDeadFlagOne's arm 4 staged everything up to C1/AC57; C1/B376 JSR C1/AC57 -> C1/4058 with $AE93 = 7A runs the
// status timers' action machinery (battleStatusActOpen; config CD/45A6[7A], script CE/81E0). Its close applies the
// staged heal (C1/AC85 -> C1/EC7F) and posts the message (battleLifelineMsgPost); the message's last frame resumes the
// sweep at the next seat and then its caller (battleLifelineResume).
static void battleLifelineStage(CtBattleHost* h, int y, int cont) {
  uint8_t* s = h->mem;
  s[0xA0FD]++;                                                     // C1/4058 INC $A0FD
  CtBattlePcLadderWipe(h);                                         // C1/405B JSL CC/F06B
  h->stActOpenAt = h->frames + 2; h->stActHandler = BATTLE_LL_HANDLER; h->stActKind = 0;
  h->llSeat = y; h->llCont = cont; h->llMsgT = -1;
  if (getenv("CT_BATTLE_TRACE"))
    fprintf(stderr, "lifeline f%d seat%d stage AD89=%02X%02X B328=%02X%02X AE95=%02X%02X cont=%d (C1/B30F -> C1/AC57)\n",
            h->frames, y, s[0xAD8A], s[0xAD89], s[0xB329 + 4 * y], s[0xB328 + 4 * y], s[0xAE96], s[0xAE95], cont);
}
// C1/B379-B386: `$0200 = $AF0A,$B1FD` (the revived PC's char id), `LDA #09 / JSL CD/0021` -> CD/01B3, the results
// message machine with id 9 (CE:EF11[9] = "<name> got up!"; D1:EE99[9] = FF, no sound).
static void battleLifelineMsgPost(CtBattleHost* h) {
  uint8_t* s = h->mem;
  s[0x0200] = s[0xAF0A + s[0xB1FD]];                               // B379-B381
  s[0x020D] = 0x11; s[0x020E] = 0xEF; s[0x020F] = 0xCE;            // CD/01B6-01BE
  { long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
    int snd = (rom && rl > (long)(ROM_MSG_SND_TBL + 9)) ? CtRomByte(rom, 0x400000L, (long)(ROM_MSG_SND_TBL + 9)) : 0xFF;
    if (snd != 0xFF) battleSfxPost(h, 0x18, (uint8_t)snd, 0x80); }  // CD/01C3-01CE
  s[0x020C] = 0x09; s[0xCCED] = 0; s[0x02A1] = 0;                  // CD/025E-0264
  s[0x0210] = 0x00; s[0x0211] = 0xB4; s[0x0212] = 0x7E; s[0x0214] = 0;   // CD/0267-0272
  memset(s + 0xB400, 0, 0x400);                                    // CD/0275 JSR CD/0239
  battleMsgVwfBegin(h);                                            // CD/0278 JSL C2/0003
  battleMsgVwfRun(h, 0x40);                                        // CD/027C-0282: `LDA #40 / STA $0213 / JSL C2/0009`
  h->llMsgT = 0; h->llMsgClose = -1;
  if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "lifeline f%d msg-post id=09 char=%02X (CD/0021)\n", h->frames, s[0x0200]);
}
static int battleDeadFlagSweep(CtBattleHost* h, int from, int cont);
// The sweep goes on after the revive (C1/B38A JSL FD/ACEE, STZ $24, RTS into C1/B237 for the next Y); when it ends,
// control returns to its caller: 1 = the iteration's C1/8133 on, 2 = the ATB handler's tail after an action (C1/8629 ->
// C1/881C), 3 = the dispatch's end. Returns 2 for the iteration's continuation, 1 when another revive stopped the
// sweep again, else 0.
static int battleLifelineResume(CtBattleHost* h) {
  uint8_t* s = h->mem;
  battleShowRecordsClear(s);                                       // B38A JSL FD/ACEE
  s[0x24] = 0;                                                     // B38E STZ $24
  int y = h->llSeat, cont = h->llCont;
  h->llSeat = -1; h->llCont = 0; h->llMsgT = -1;
  if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "lifeline f%d resume sweep at %d cont=%d\n", h->frames, y + 1, cont);
  if (battleDeadFlagSweep(h, y + 1, cont)) return 1;               // the next fallen PC with a lifeline
  if (cont == LL_CONT_ITER) return 2;
  { int k = h->llSlot; h->llSlot = -1; battleH12TailRest(h, k); }  // C1/8629 .. C1/881C (the step of the turn, the eval)
  s[0xAEC3] = 0; s[0xAEC4] = 0;                                    // C1/8339: the dispatch loop's end
  h->iterPh = 0; s[0x00E5] = 0;                                    // (C1/4062's STZ $E5 still stands)
  battleIterHead(h);                                               // C1/8345 .. C1/83AE JMP C1/8120: the next head
  return 0;
}
// CD/01B3's frames after the post: the box at frame 2, the dwell from frame 19 (cut by a held A), the close and 16
// more frames to the RTL. Frame by frame: battle_status_pipeline.md, "The lifeline's message timing (CD/01B3)".
static int battleLifelineMsgTick(CtBattleHost* h, int aHeld) {
  uint8_t* s = h->mem;
  int t = ++h->llMsgT;
  if (t == 2) { s[0xCCEC] = 0x10; s[0xCA24]++; }                   // CD/028C-0291
  if (t >= 3 && s[0x993A]) { s[0x993A] = 0; s[0x00E5] = 0; battleMenuPass(h, 0, "frozen"); }   // CD/3E78 JSL C1/0012 -> C1/10E3
  if (h->llMsgClose < 0 && t >= 19) {                              // CD/01DB-01FB: the dwell
    long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
    int idx = (s[0x2991] >> 3) & 7;                                // CD/01A5
    int dwell = (rom && rl > (long)(ROM_MSG_DWELL_TBL + idx)) ? CtRomByte(rom, 0x400000L, (long)(ROM_MSG_DWELL_TBL + idx)) : 0xA0;
    if (aHeld || t >= 18 + dwell) {
      s[0xCCEC] = 0; s[0xCCED] = 0; s[0xCA24]++;                   // CD/01FD-0203
      h->llMsgClose = t;
      if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "lifeline f%d msg-close\n", h->frames);
    }
    return 0;
  }
  if (h->llMsgClose >= 0 && t >= h->llMsgClose + 16) return battleLifelineResume(h);   // CD/0206 JSR CD/020A, CD/0209 RTL
  return 0;
}
// The close of a status action (C1/41BA's return into C1/AC57): C1/AC85 -> C1/EC7F applies the staged slot, then the
// handler's own tail (its FD/ACEE is the close's battleShowRecordsClear; its $B186 bit). The dispatch resumes at the
// next array (battleStatusResume). The revive's action 7A returns into the sweep instead (C1/B379): its message.
static void battleStatusActClose(CtBattleHost* h) {
  battleApplySlotsEC7F(h);                                         // C1/AC85 JSR C1/EC7F
  if (h->stActHandler == BATTLE_LL_HANDLER) { h->stActHandler = -1; battleLifelineMsgPost(h); return; }
  if (h->stActHandler == 1) battleStatusB186And(h->mem, 0x17FF);   // C1/8948 JSL FD/ACEE, C1/894C-8954
  h->stResumeX = h->stActHandler + 1;                              // back into C1/8339 INX
  h->stActHandler = -1;
}
static void battleTurnHandler12(CtBattleHost* h);                  // C1/8461 (the ATB's handler, with the turn machinery)
// C1/8313-8340 (odd $0027): X = 0..12, `LDA $AEC3 / BIT $B186 / BEQ` with $AEC3 = $1000 >> X, `JSR ($B92D,X)`. A status
// action suspends the loop inside its handler (the ROM runs the action there); battleStatusResume picks it up again.
static void battleStatusDispatch(CtBattleHost* h, int from) {
  uint8_t* s = h->mem;
  for (int x = from; x < 13; x++) {
    if (!(battleStatusB186(s) & (0x1000 >> x))) {                 // C1/8324-832A
      // The ROM keeps the ATB's bit set while any PC turn is pending ($B188 bit 7, C1/860D), so C1/8461 and its exit's
      // C1/883D run on every odd pass then. The port clears the bit on its own pass (it keeps no $B188 for a live PC),
      // so that pass's sweep is made here.
      if (x == 12 && h->schedN > 0) { battleTurnHandler12(h); if (h->stActOpenAt >= 0) { h->stResumeX = -1; return; } continue; }
      // ...and it is the WHOLE handler that runs then, its entry check included: C1/847E reads the combatant at the cursor
      // - 1 again (`$AEC7 - 1` once the cursor pass has walked off the end), so an enemy that sat ready behind the arrival
      // gate C1/84B8 takes its turn on the first odd pass after its walk's C1/3833 set `$9826,X`. battle_menu_pass.md.
      if (x == 12 && (h->pcInTurn[0] || h->pcInTurn[1] || h->pcInTurn[2])) {
        battleTurnHandler12(h); if (h->stActOpenAt >= 0) { h->stResumeX = -1; return; }
      }
      continue;
    }
    if (x == 12) battleTurnHandler12(h);                           // C1/B92D[12] = C1/8461
    else battleStatusHandler(h, x);
    if (h->stActOpenAt >= 0) { h->stResumeX = -1; return; }       // inside C1/4058: the rest waits for the close
  }
  s[0xAEC3] = 0; s[0xAEC4] = 0;                                    // C1/8339 LSR $AEC3: $1000 >> 13
}
static void battleStatusResume(CtBattleHost* h) {
  int from = h->stResumeX; h->stResumeX = -1;
  if (from >= 0) battleStatusDispatch(h, from);
}
// ---- A disabled PC loses its pending turn (C1/883D, from C1/8461's exit C1/860A on every odd pass) ----
// FD/A8A5 -> FD/A8B0, the one predicate: dead (+1D bit 7), BERSERK ((+21|+26) bit 7), or +1E & 86 (STOP, SLEEP, CHAOS).
static int battleDisabledA8B0(const uint8_t* s, int seat) {
  int x = (seat << 7) & 0xFFFF;                                    // FD/A8A8-A8AC XBA / LSR
  if (s[(0x5E4A + x) & 0xFFFF] & 0x80) return 1;                   // A8B0-A8B5
  if ((s[(0x5E4E + x) & 0xFFFF] | s[(0x5E53 + x) & 0xFFFF]) & 0x80) return 1;   // A8B7-A8BF
  return (s[(0x5E4B + x) & 0xFFFF] & 0x86) != 0;                   // A8C1-A8C6
}
// C1/B6D1 (JSL C1/FDCF): an item command's item goes back (`$93EF,X & 40` -> `INC $1583,X` on the $1580 entry holding
// $93F4,X). The port keeps the committed command in its sched FIFO (battleCommitPcAction), so the item is that entry's.
static void battleRefundItemB6D1(CtBattleHost* h, int itemId) {
  uint8_t* s = h->mem;
  if (itemId <= 0) return;
  for (int slot = 0; slot < 0x100; slot++)                         // B6F0-B702: the first of the 256 records with the id
    if (s[0x1580 + slot * 5] == (uint8_t)itemId) { s[0x1583 + slot * 5]++; return; }   // B704-B708
}
// C1/BCF8-BD6B, the close of a PC's turn (C1/BCE1 after the reload, C1/BC5A after C1/BDB3): the decoded seat's ($B3F4,
// C1/B9C1) command record FD/A849[seat] has its bytes +1 / +2 / +3 / +6 zeroed -- the flags with the item marker bit 6,
// the target, the item id -- then each co-actor the +5 nibbles name (0F none) gets +1 = 0 and +5 = FF, the actor's own
// +5 = FF, and `STZ $AF22`. Byte 0 stays. So an item used is no longer queued when the battle's end C1/B6D1 looks.
static void battleCloseRecordsBCF8(CtBattleHost* h, int seat) {
  uint8_t* s = h->mem;
  if (seat < 0 || seat > 2) return;
  const uint8_t* rr = CtBattleRom(NULL);
  #define BCF8_REC(k) (rr ? (CtRomByte(rr, 0x400000L, (long)(ROM_CMD_REC_TBL + 2 * (k))) | \
                             (CtRomByte(rr, 0x400000L, (long)(ROM_CMD_REC_TBL + 2 * (k) + 1)) << 8)) : 0x93EE + 7 * (k))
  int r = BCF8_REC(seat);                                           // BCF9-BD09 (X = FD/A849[$B3F4 * 2])
  s[r + 1] = s[r + 2] = s[r + 3] = s[r + 6] = 0;                    // BD0B-BD14
  int co = s[r + 5];                                                // BD17 `LDA $0005,X / CMP #FF / BEQ`
  if (co != 0xFF) {
    if ((co & 0x0F) != 0x0F) { int c = BCF8_REC(co & 0x0F); s[c + 1] = 0; s[c + 5] = 0xFF; }          // BD1E-BD33
    if (((co >> 4) & 0x0F) != 0x0F) { int c = BCF8_REC((co >> 4) & 0x0F); s[c + 1] = 0; s[c + 5] = 0xFF; }   // BD36-BD53
  }
  s[BCF8_REC(s[0xB18B] < 3 ? s[0xB18B] : seat) + 5] = 0xFF;          // BD56-BD68 ($B18B's record)
  #undef BCF8_REC
  s[0xAF22] = 0;                                                    // BD6B
}
// The pending turn's teardown shared by FD/A8CE (the executor's, C1/BA2C) and FD/A8FE (the sweep's, which first tests
// `LDA $B188,X / BEQ`; the port's pending latch is pcInTurn): the item back (C1/FDCF), $93EE = $93EF = 0, $93F3 = FF,
// the ATB from full ($AFAB = $99DD = $9F22 = $B158), $B188 = $B03A = 0; FD/A8FE alone then dequeues (C1/B961 ->
// C1/1BAA: the command window closes).
static void battleTurnCancelEx(CtBattleHost* h, int k, int dequeue, int poppedItem) {
  uint8_t* s = h->mem;
  int item = poppedItem;
  for (int i = 0; i < h->schedN; i++)                              // the committed command's record is zeroed ($93EE below);
    if (h->schedAtk[i] == k && !h->schedVoid[i]) {                 //   its seat stays in the FIFO $99D4 for the executor to
      if (!item) item = h->schedItem[i];                           //   pop with nothing to run (battleDispatchScheduled)
      h->schedVoid[i] = 1;
    }
  battleRefundItemB6D1(h, item);                                   // JSL C1/FDCF
  s[0x93EE + k * 7] = 0; s[0x93EF + k * 7] = 0; s[0x93F3 + k * 7] = 0xFF;
  s[0xAFAB + k] = s[0x99DD + k] = s[0x9F22 + k] = s[0xB158 + k];
  s[0xB188 + k] = 0; s[0xB03A + k] = 0;
  h->pcInTurn[k] = 0;
  if (dequeue) battleQueueRemoveTeardown(h, k);                    // JSL C1/B961
  if (getenv("CT_BATTLE_TRACE"))
    fprintf(stderr, "status-cancel f%d seat%d +1D=%02X +1E=%02X AFAB=%02X item=%02X (%s)\n", h->frames, k,
            s[battleBlock(k) + 0x1D], s[battleBlock(k) + 0x1E], s[0xAFAB + k], item, dequeue ? "FD/A8FE" : "FD/A8CE");
}
// C1/B575 + FD/A95F: each seat's command is a group (the seat, and the co-actors a dual/triple tech's record names in the
// nibbles of $93F3 / $93FA / $9401 -- FF, none, for every single command; FD/B7E1 stages the FF), and a group with any
// disabled member marks every member's $B3E7..$B3E9; FD/A95F then runs FD/A8FE for each marked seat.
static void battleDisabledSweepB575(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int i = 0; i < 9; i++) s[0xB3EB + i] = 0xFF;                // B575-B580
  s[0xB3EB] = 0; s[0xB3EE] = 1; s[0xB3F1] = 2;                     // B582-B58B
  s[0xB3E7] = s[0xB3E8] = s[0xB3E9] = 0;                           // B58E-B594
  static const struct { uint16_t rec; uint8_t v1; uint16_t a1; uint8_t v2; uint16_t a2; } nib[3] = {
    { 0x93F3, 1, 0xB3EC, 2, 0xB3ED },                              // B597-B5AD / B5E2-B5FC
    { 0x93FA, 0, 0xB3F0, 2, 0xB3EF },                              // B5B0-B5C6 / B5FF-B619
    { 0x9401, 0, 0xB3F2, 1, 0xB3F3 } };                            // B5C9-B5DF / B61C-B636
  for (int g = 0; g < 3; g++)                                      // the low nibbles, then the high ones: one pattern
    for (int hi = 0; hi < 2; hi++) {
      int n = hi ? (s[nib[g].rec] >> 4) & 0x0F : s[nib[g].rec] & 0x0F;
      if (n == 0x0F) continue;
      if (n == nib[g].v1) s[nib[g].a1] = (uint8_t)n; else if (n == nib[g].v2) s[nib[g].a2] = (uint8_t)n;
    }
  for (int g = 0; g < 3; g++) {                                    // B639-B6C9
    int hit = 0;
    for (int m = 0; m < 3 && !hit; m++) {
      uint8_t e = s[0xB3EB + g * 3 + m];
      if (!(e & 0x80) && battleDisabledA8B0(s, e)) hit = 1;        // BMI skip / JSL FD/A8A5
    }
    if (!hit) continue;
    for (int m = 0; m < 3; m++) {                                  // the group's own seat, then its co-actors
      uint8_t e = s[0xB3EB + g * 3 + m];
      if (!(e & 0x80) && e < 3) s[0xB3E7 + e] = 1;
    }
  }
  for (int k = 0; k < 3; k++)                                      // FD/A95F-A97E
    if (s[0xB3E7 + k] && (h->pcInTurn[k] || s[0xB188 + k])) battleTurnCancel(h, k, 1);   // FD/A8FE's `LDA $B188,X`
}
// ---- FD/AB30: a PC that cannot choose (C1/8526, the ATB handler's ready-PC path, before the enqueue) ----
// BERSERK ((+21|+26) bit 7): an enemy seat only raises $AF23; a PC draws rand [3, 11) until it names a combatant
// (a random living enemy). CHAOS (+1E bit 2): rand [0, 11) until it is neither itself nor off the roster (any
// combatant, the party included). Then $AD8E = the target, $B3C9 = 80, $B18B = Y and C1/BFAA runs the physical on the
// spot (header, hit roll, damage, action, FD/ACEE), then INC $AF23. Back in C1/8461, $AF23 != 0 -> C1/B575, C1/BCE1
// (the ATB reload), C1/860A: no command window opens.
static void battleForcedPhysicalStage(CtBattleHost* h, int y, int t);
static int battleCantActAB30(CtBattleHost* h, int y) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  s[0xAE4C] = 0; s[0xAF23] = 0;                                    // AB30-AB33
  int x = (y << 7) & 0xFFFF, t = -1;
  if ((s[(0x5E4E + x) & 0xFFFF] | s[(0x5E53 + x) & 0xFFFF]) & 0x80) {   // AB36-AB3E
    if (y >= 3) { s[0xAF23]++; return 1; }                         // AB49-AB4E -> AB72
    for (int guard = 0; guard < 4096 && t < 0; guard++) {          // AB50-AB5F (the ROM spins until one is found)
      int r = battleRngBase(s, rom, 0x0A, 3);
      if (s[0xAEFF + r] != 0xFF) t = r;
    }
  } else if (s[(0x5E4B + x) & 0xFFFF] & 0x04) {                    // AB40-AB45
    for (int guard = 0; guard < 4096 && t < 0; guard++) {          // AB77-AB8B
      int r = battleRngBase(s, rom, 0x0A, 0);
      if (r != y && s[0xAEFF + r] != 0xFF) t = r;
    }
  } else return 0;                                                 // AB47 -> ABA1
  if (t < 0) { s[0xAF23]++; return 1; }                            // (no candidate: the ROM would spin forever)
  s[0xAD8E] = (uint8_t)t; s[0xB3C9] = 0x80; s[0xB18B] = (uint8_t)y;   // AB61-AB6B / AB8D-AB97
  battleForcedPhysicalStage(h, y, t);                              // AB6E / AB9A JSL C1/FDC7 -> C1/BFAA
  return 1;                                                        // (AB72 / AB9E INC $AF23: after the action, at its close)
}
// C1/BFAA up to C1/AC57: the command bytes, $B18C = CC/2583[charId], C1/BF79 -> C1/D523 (the port's battleComputeDamage:
// header, roll, damage, rider), then C1/AC57 -> C1/4058: the wipe now, the clobber next frame, the open ($A013) the
// frame after (battleForcedPhysicalOpen).
static void battleForcedPhysicalStage(CtBattleHost* h, int y, int t) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  s[0xB1FC] |= 0x02;                                               // BFAB-BFB0
  s[0xAE93] = s[0xAE94] = s[0xAE95] = s[0xAE96] = 0;               // BFB3-BFBC
  s[0xAE99] = s[0xAE9A] = s[0xAE9B] = 0;                           // BFBF-BFC5
  s[0xAE97] = s[0xAE98] = 0xFF;                                    // BFC8-BFCD
  s[0xAE90] = 0; s[0xAE91] = (uint8_t)y; s[0xAE92] = 1;            // BFD0-BFDC
  s[0xAECC] = (uint8_t)t; s[0xAD8D] = 1; s[0xAECB] = 1;            // BFDF-BFEA
  battleTargetMask(s);                                             // BFED JSR C1/AD09
  s[0xAE94] = 0;                                                   // BFF0 STA $AE94 (AD09's TDC: 0)
  if (s[0xAEFF + y] != 0xFF && rom) s[0xB18C] = CtRomByte(rom, 0x400000L, (long)(ROM_PC_ACTION_SEL + s[0xAEFF + y]));   // BFF3-C003
  battleShowRecordsClear(s);                                       // (C1/D523's FD/ACFD + the command's FD/ACEE)
  h->actCrit = 0; h->actCritFlash = 0; h->actMiss = 0;
  h->actTechId = 0; h->actItemId = 0; h->actTgtN = 1;
  h->actValue = battleComputeDamage(h, y, &t);                     // C1/BF79 -> C1/D523 (D306: DE9E, DEF0, DC64, ...)
  h->actTgtList[0] = t; h->actTgtVal[0] = h->actValue; h->actTgtApply[0] = 1;
  battleShowRecordsHits(h);                                        // its ShowDamage record (C1/DE6A / C1/E904)
  s[0xA0FD]++;                                                     // C1/4058 INC $A0FD
  CtBattlePcLadderWipe(h);                                         // C1/405B JSL CC/F06B
  h->stActOpenAt = h->frames + 2; h->stActKind = 1; h->stForcedAtk = y; h->stForcedTgt = t;
  if (getenv("CT_BATTLE_TRACE"))
    fprintf(stderr, "cantact f%d seat%d +1E=%02X +21|26=%02X -> tgt=%d dmg=%d miss=%d (FD/AB30 -> C1/BFAA)\n", h->frames, y,
            s[(0x5E4B + (y << 7)) & 0xFFFF], s[(0x5E4E + (y << 7)) & 0xFFFF] | s[(0x5E53 + (y << 7)) & 0xFFFF], t,
            h->actValue, h->actMiss);
}
// C1/40A6 for it: the PC physical's open (the same lines as battleDispatchScheduled's physical), its script on the
// interpreter walking to the drawn target -- an ally as readily as an enemy (op 18's role 3).
static void battleForcedPhysicalOpen(CtBattleHost* h) {
  uint8_t* s = h->mem;
  int y = h->stForcedAtk, t = h->stForcedTgt;
  battleOpenPass40A3(h);                                           // C1/40A3 JSR C1/10FA
  s[0xAE91] = (uint8_t)y; s[0xAE92] = 1;
  h->actActive = 1; h->actAttacker = y; h->actTarget = t;
  h->actTgtN = 1; h->actTgtList[0] = t; h->actTgtVal[0] = h->actValue; h->actTgtApply[0] = 1;
  battlePcAtkArm(h);                                               // the physical's own script (actPhysScript)
  h->sfxAtkPosted = 0; h->actStart = h->frames; h->actApplied = 0; h->popupSpawned = 0; h->critFlash2Done = 0;
  h->ascLoaded = 0;
  h->actSpan = battleActionSpan(h, y, 0);
  battleFxStageCfg(h);                                             // C1/4693: $987A..$9886
  s[0xA013] = 1;                                                   // C1/40A6
  battleRolesAtOpen(s);                                            // CC/F156
  h->stForcedAtk = h->stForcedTgt = -1; h->actForced = 1;
  battleTrace(h, "cantact-open");
}
// C1/883D: for every present seat X ($AF0A,X != FF): C1/B575, then C1/B3F9 (the same predicate asked of X alone, whose
// teardown finds nothing once B575's has run).
static void battleDisabledSweep883D(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int x = 0; x < 3; x++) {
    if (s[0xAF0A + x] == 0xFF) continue;                           // 18842-18847
    battleDisabledSweepB575(h);                                    // 1884B JSR C1/B575
    if (battleDisabledA8B0(s, x) && (h->pcInTurn[x] || s[0xB188 + x])) {   // 18853 JSR C1/B3F9 (B402-B41F)
      s[0xB188 + x] = 0; s[0xB03A + x] = 0; s[0x93EE + x * 7] = 0;          // B421-B436
      h->pcInTurn[x] = 0;
      battleQueueRemoveTeardown(h, x);                             // B439 LDA #02 / JSR C1/0003
    }
  }
}
// C1/1C4A, the gather: a combatant's new pose into the WRAM sprite mirror (disasm/notes/battle_enemy_cells.md sec. 1),
// so the walk that publishes a pose leaves the WRAM as the ROM does (docs/SHADOW_PROPOSAL.md S4). Entered with
// $9679 = the combatant and $967B = the pose. Type 3 or the pose already published ($9907) -> no work; else the
// record's cells are copied per row from the sheet (bit 14 of a cell word routes it byte by byte through C0:FD00),
// the record's dx,dy bytes go sign-extended into $9F47 + CC:F917[cmb*2], and $9912 is incremented.
static uint8_t btBus(const uint8_t* s, int bank, int addr) {
  bank &= 0xFF; addr &= 0xFFFF;
  if (bank == 0x7E || bank == 0x7F) return s[((bank - 0x7E) << 16) | addr];
  if ((bank < 0x40 || (bank >= 0x80 && bank < 0xC0)) && addr < 0x2000) return s[addr];
  long o = ((long)(bank & 0x3F) << 16) | addr;
  return (gRom && o < gRomLen) ? CtRomByte(gRom, 0x400000L, (long)(o)) : 0;
}
static void battleCellGather(uint8_t* s, int cmb) {
  if (!gRom || gRomLen < 0x110000) return;
  int type = s[0x967C + cmb];
  if (type == 3) return;                                             // 1C50-1C54
  s[0x0088] = (uint8_t)cmb; s[0x0089] = 0;                           // 1C58 STX $88
  s[0x9922 + cmb] = 0;                                               // 1C5A STZ $9922,X
  int pose = s[0x967B];
  if (pose == s[0x9907 + cmb]) return;                               // 1C60-1C65
  s[0x9907 + cmb] = (uint8_t)pose;                                   // 1C66
  gGatherGen[cmb]++;
  int stride = CtRomByte(gRom, gRomLen, (long)(0x0C0000) + (long)(0xF40A + type * 2)) | (CtRomByte(gRom, gRomLen, (long)(0x0C0000) + (long)(0xF40B + type * 2)) << 8); // 1C6E-1C78
  s[0x00A7] = (uint8_t)stride; s[0x00A8] = (uint8_t)(stride >> 8); s[0x00A5] = (uint8_t)pose;
  long prod = (long)pose * stride;                                   // C1/00A7: $A9..$AB, $77 = $A5, $78 = $A8
  s[0x0077] = (uint8_t)pose; s[0x0078] = (uint8_t)(stride >> 8);
  s[0x00A9] = (uint8_t)prod; s[0x00AA] = (uint8_t)(prod >> 8); s[0x00AB] = (uint8_t)(prod >> 16);
  int x = CtRomByte(gRom, gRomLen, (long)(0x0C0000) + (long)(0xF92D + cmb));                                          // 1C84-1C88
  int rec = ((s[0x1C78 + x] | (s[0x1C79 + x] << 8)) + (int)(prod & 0xFFFF)) & 0xFFFF;   // 1C89-1C90 (CLC by REP #21)
  int recBank = s[0x1C7A + x];
  int sheet = s[0x1C57 + x] | (s[0x1C58 + x] << 8), sheetBank = s[0x1C59 + x];
  s[0x00BA] = (uint8_t)rec; s[0x00BB] = (uint8_t)(rec >> 8); s[0x00BC] = (uint8_t)recBank;
  s[0x00BD] = (uint8_t)sheet; s[0x00BE] = (uint8_t)(sheet >> 8);
  int layout = (type == 2 && cmb != 3) ? 5 : type;                   // 1CA6-1CB8
  int lo = layout * 0x0E;                                            // C1/0089: $AF = $AD * $AE, $77/$78 = the operands
  s[0x00AD] = (uint8_t)layout; s[0x00AE] = 0x0E; s[0x0077] = (uint8_t)layout; s[0x0078] = 0x0E;
  s[0x00AF] = (uint8_t)lo; s[0x00B0] = (uint8_t)(lo >> 8);
  int perRow = CtRomByte(gRom, gRomLen, (long)(0x0C0000) + (long)(0xF3C2 + lo)), rows = CtRomByte(gRom, gRomLen, (long)(0x0C0000) + (long)(0xF3C3 + lo));              // 1CC3-1CCF
  int rowPtr = 0xF3B6 + lo;
  s[0x0080] = s[0x0081] = (uint8_t)perRow; s[0x0085] = (uint8_t)rows;
  s[0x0082] = (uint8_t)rowPtr; s[0x0083] = (uint8_t)(rowPtr >> 8); s[0x0084] = 0xCC;
  s[0x0088] = (uint8_t)(cmb * 2); s[0x0089] = 0;                     // 1CD9 ASL $88
  s[0x00AF] = 0x7E;                                                  // 1CE2-1CE4
  int base = CtRomByte(gRom, gRomLen, (long)(0x0C0000) + (long)(0xF941 + cmb * 2)) | (CtRomByte(gRom, gRomLen, (long)(0x0C0000) + (long)(0xF942 + cmb * 2)) << 8);
  for (int row = 0; row < rows; row++) {                             // 1CE7: per row
    int off = CtRomByte(gRom, gRomLen, (long)(0x0C0000) + (long)((rowPtr + row * 2) & 0xFFFF)) | (CtRomByte(gRom, gRomLen, (long)(0x0C0000) + (long)((rowPtr + row * 2 + 1) & 0xFFFF)) << 8);
    int dst = (base + off) & 0xFFFF;
    for (int k = 0; k < perRow; k++) {                               // 1CF6: per word
      int w = btBus(s, recBank, rec) | (btBus(s, recBank, rec + 1) << 8);
      s[0x008C] = (uint8_t)w; s[0x008D] = (uint8_t)(w >> 8);
      if (!(w & 0x07FF)) memset(s + dst, 0, 32);                     // 1D01-1D3D: an empty cell
      else {
        int src = (((w & 0x07FF) << 5) + sheet) & 0xFFFF;            // 1D4A-1D52
        if (!(w & 0x4000))                                           // 1D5A-1DC6
          for (int b = 0; b < 32; b++) s[(dst + b) & 0xFFFF] = btBus(s, sheetBank, src + b);
        else {                                                       // 1DD3-1F1A, through C0:FD00
          s[0x008C] = (uint8_t)src; s[0x008D] = (uint8_t)(src >> 8);
          s[0x00AD] = (uint8_t)dst; s[0x00AE] = (uint8_t)(dst >> 8);
          for (int b = 0; b < 32; b++) s[(dst + b) & 0xFFFF] = CtRomByte(gRom, 0x400000L, (long)(0x00FD00 + btBus(s, sheetBank, src + b)));
        }
      }
      dst = (dst + 0x20) & 0xFFFF;
      rec = (rec + 2) & 0xFFFF;                                      // 1F23 INC $BA x2
    }
  }
  s[0x00BA] = (uint8_t)rec; s[0x00BB] = (uint8_t)(rec >> 8);
  s[0x0080] = 0; s[0x0085] = 0;                                      // the counters ran out
  int n = CtRomByte(gRom, gRomLen, (long)(0x0C0000) + (long)(0xF4FC + type));                                         // 1F3D-1F4A: $80 = the byte count
  s[0x0080] = (uint8_t)n; s[0x0081] = 0;
  int tab = CtRomByte(gRom, gRomLen, (long)(0x0C0000) + (long)(0xF917 + cmb * 2)) | (CtRomByte(gRom, gRomLen, (long)(0x0C0000) + (long)(0xF918 + cmb * 2)) << 8);      // 1F4C-1F58
  s[0x0082] = (uint8_t)tab; s[0x0083] = (uint8_t)(tab >> 8);
  for (int i = 0; i < n; i++) {                                      // 1F5F-1F73
    uint8_t v = btBus(s, recBank, rec + i);
    s[(0x9F47 + tab + i * 2) & 0xFFFF] = v;
    s[(0x9F48 + tab + i * 2) & 0xFFFF] = (v & 0x80) ? 0xFF : 0x00;
  }
  s[0x9912]++;                                                       // 1F75 INC $9912
}
// ---- The PC group ($A4 == 0): C1/2DA9 builds the roster from $9922..$9924 like the enemy groups, then
// C1/2DFD..2F1E visits the three seats (disasm/notes/battle_facing_engine.md, "THE PC GROUP"). Per seat: skip an
// absent seat; defer only when $9912 == 1; tick the dwell timer $9689; on expiry the window (C1/2F97, the status
// scan), the re-aim latch $A098 (C1/2F22), the icon sub-state (C1/308C), the entry, the dwell and the pose.
// C1/2EF2 publishes when the window changed, it is not the idle window, the facing just changed, or this seat is
// the active one ($95D5): a waiting PC's idle never re-publishes.
static void battlePcWalk(CtBattleHost* h) {
  uint8_t* s = h->mem;
  static int wt = -1; if (wt < 0) { const char* t = getenv("CT_BATTLE_WALKTRACE"); wt = (t && *t) ? 1 : 0; }
  int first = 0;
  s[0x84] = 0x03;                                                // C1/2DA9 LDA #03 / STA $84
  for (int k = 0; k < 3; k++) if (BT_PCDEFER(h, k)) { first = k; BT_PCDEFER(h, k) = 0; break; }   // C1/2DAD-2DFA
  for (int k = 0; k < 3; k++) s[0x992D + k] = (uint8_t)((first + k) % 3);   // the roster $992D-$992F
  int lx[11], ly[11];                                            // the live feet (host) or the staged ones (seed)
  for (int c = 0; c < 11; c++) { lx[c] = h->mvInited ? BT_LIVEX(h, c) : 0; ly[c] = h->mvInited ? BT_LIVEY(h, c) : 0; }
  if (!h->mvInited) {
    for (int c = 0; c < 3; c++) { const uint8_t* r = s + 0x29B0 + c * 5; lx[c] = 16 * r[0] + r[2]; ly[c] = 16 * r[1] + r[3]; }
    for (int sl = 0; sl < 8; sl++) { const uint8_t* r = s + 0x29BF + sl * 12; if (r[6] != 0) continue;
      lx[3 + sl] = 16 * r[0] + r[2]; ly[3 + sl] = 16 * r[1] + r[3]; }
  }
  s[0x9912] = 0;                                                 // C1/2D9F STZ $9912 (C1/1F75 INCs it per publish)
  if (wt) fprintf(stderr, "idlewalk f%d grp=0 order=%d,%d,%d" CT_BATTLE_NL, h->frames, first, (first + 1) % 3, (first + 2) % 3);
  for (int k = 0; k < 3; k++) {
    int seat = s[0x992D + k];
    s[0x92] = (uint8_t)k; s[0x93] = 0;                           // C1/2DFF STX $92 (C1/2F13 INC $92 per seat)
    s[0x94] = (uint8_t)seat; s[0x95] = 0;                        // C1/2E07 STX $94
    if (!battleMirrorPresent(s, seat)) continue;                 // C1/2E09 LDA $96F5,X / BEQ
    int uploads = s[0x9912];
    if (uploads == 1) {                                          // C1/2E11 LDA $9912 / CMP #01 / BNE
      BT_PCDEFER(h, seat)++;
      if (wt) fprintf(stderr, "pcdefer f%d seat=%d up=%d" CT_BATTLE_NL, h->frames, seat, uploads);
      continue;
    }
    BT_PCTIMER(h, seat) = (BT_PCTIMER(h, seat) - 1) & 0xFF;           // C1/2E20 DEC $9689,X
    if (BT_PCTIMER(h, seat) != 0) continue;
    // ---- C1/2F97: the window and the icon sub-state
    int cls = battleStatusScan2F97(h, seat);                     // C1/2E28 JSR C1/2F97: $A440, $A441,Y, $84, $A2, and
                                                                 //   the window cursor $968C,X where the scan restarts it
    int dead = s[0x5E4A + seat * 0x80] & 0x80;                   // (the re-aim's own test below, C1/2F46)
    // ($A09B,X, the "downed" gate of C1/2F99/3037, has no writer in the battle banks: it stays 0.)
    // ---- C1/2F22: the re-aim latch
    int aimed = 0;
    { int cur = BT_PCAIMLATCH(h) & 0x7F;
      s[0x80] = 0; s[0x81] = (uint8_t)cur;                       // C1/2F22 STZ $80 / C1/2F29 STA $81
      if (seat != cur) { if (!(BT_PCAIMLATCH(h) & 0x80)) BT_PCAIMLATCH(h) = seat | 0x80; }   // C1/2F31-2F3A
      else {
        BT_PCAIMLATCH(h) = cur;                                     // C1/2F3F-2F41
        if (!dead && !(s[0x5E4B + seat * 0x80] & 2)) {          // C1/2F46-2F52
          // C1/2F54-2F72: C1/2986 sub-mode 2 (the nearest enemy) leaves $9870 / $9872 / $9873 and the $A039 mirrors as
          // it found them, and `$99DA,X = $9873`. Those bytes outlive the call: an enemy's resolver 17 (C1/A709) with no
          // other enemy on the field compares the $9873 this scan left against itself.
          int f;
          if (h->mvInited) { f = battlePcScanFace(h, seat, lx, ly); s[0x99DA + seat] = s[0x9873]; s[0x80] = 0; }   // C1/2F54-2F86
          else f = battlePcAimFacing(s, lx[seat], ly[seat], lx, ly);   // (a seed with no staged host: no scan bytes)
          if (f != BT_PCFACING(h, seat)) { BT_PCFACING(h, seat) = f; aimed = 1; s[0x80]++; }   // C1/2F8C-2F94 INC $80
        } } }
    battleIconDispatch(h, seat);                                 // C1/2E2E JSR C1/308C
    int win = cls;
    if (win == 3 && (s[0x99CF] | s[0x99D0])) { win = 0x2B; s[0xA440] = 0x2B; BT_PCIDX(h, seat) = 0xFF; }   // C1/2E31-2E49
    // ---- C1/2E4C-2EEF: the window's two pointers, the facing's offset, the entry, the dwell, the pose, read as the ROM
    // reads them (bank E4, the pointers CE9BC / CE9D3 staged at $1C99 / $1CBA, the stride $966E / $A2C8)
    int charId = s[0x2980 + seat] & 7;
    long pa = 0, pb = 0; int stride = 0;
    CtBattlePcPoseStage(charId, 0, 0, &pa, &pb, &stride);
    int wofs = (win * 4) & 0xFFFF;                               // C1/2E6B-2E72 ASL / ASL / STA $82
    int ptrA = (int)((pa + wofs) & 0xFFFF), ptrB = (int)((pb + wofs) & 0xFFFF);   // C1/2E74-2E81
    s[0xA1E8] = (uint8_t)ptrA; s[0xA1E9] = (uint8_t)(ptrA >> 8);
    s[0xA1FE] = (uint8_t)ptrB; s[0xA1FF] = (uint8_t)(ptrB >> 8);
    int fac = BT_PCFACING(h, seat);                              // C1/2E89-2E96: $A5 / $A7 / $A8, C1/00A7
    long prod = (long)fac * (stride & 0xFFFF);
    s[0xA5] = (uint8_t)fac; s[0xA7] = (uint8_t)stride; s[0xA8] = (uint8_t)(stride >> 8);
    s[0x77] = (uint8_t)fac; s[0x78] = (uint8_t)(stride >> 8);
    s[0xA9] = (uint8_t)prod; s[0xAA] = (uint8_t)(prod >> 8); s[0xAB] = (uint8_t)(prod >> 16);
    s[0x82] = (uint8_t)prod; s[0x83] = (uint8_t)(prod >> 8);    // C1/2E9B LDX $A9 / STX $82
    s[0x9679] = (uint8_t)seat;                                   // C1/2E9F STA $9679
    int idx = (BT_PCIDX(h, seat) + 1) & 0xFF;                       // C1/2EA9-2EAE INC before the read
    int raw = CtRomByte(gRom, 0x400000L, (long)(0x240000 + ((ptrB + idx) & 0xFFFF)));          // C1/2EB1-2EBA LDA E4:($A1FE + idx)
    if (raw == 0) { idx = 0; raw = CtRomByte(gRom, 0x400000L, (long)(0x240000 + ptrB)); }      // C1/2EBE-2EC3 the terminator -> entry 0
    BT_PCIDX(h, seat) = idx;
    { int q = raw / 5, rm = raw % 5;                             // C1/2EC7-2ED7: $B1/$B2 / $B3, C1/00D7
      s[0xB1] = (uint8_t)raw; s[0xB2] = 0; s[0xB3] = 5;
      s[0x79] = (uint8_t)raw; s[0x7A] = 0; s[0x7B] = 5; s[0xA029] = 0;
      s[0xB5] = (uint8_t)q; s[0xB6] = 0; s[0xB7] = (uint8_t)rm; s[0xB8] = 0;
      BT_PCTIMER(h, seat) = q ? q : 1; }
    int pose = CtRomByte(gRom, 0x400000L, (long)(0x240000 + ((idx + (int)(prod & 0xFFFF) + ptrA) & 0xFFFF)));   // C1/2EDA-2EEB
    s[0x967B] = (uint8_t)pose;                                   // C1/2EEF STA $967B
    // ---- C1/2EF2-2F10: the publish rule
    int publish;
    if (win != BT_PCWINLAST(h, seat)) { BT_PCWINLAST(h, seat) = win; publish = 1; }   // C1/2EF4-2EFF
    else if (win != 3) publish = 1;                              // C1/2F01
    else if (aimed) publish = 1;                                 // C1/2F05
    else publish = (s[0x95D5] == seat);                          // C1/2F09-2F0E: the active seat only
    int chg = 0, prevPub = BT_PCPUB(h, seat);
    if (publish) {                                               // C1/2F10 JSR C1/1C4A: $9922, $9907, the cells, $9912
      chg = (pose != BT_PCPUB(h, seat));
      battleCellGather(s, seat);
      if (chg) h->pcLadderPose[seat] = -1;                       //   the STA $9907,X replaced the ladder's byte
    }
    if (wt) fprintf(stderr, "pcwalk f%d seat=%d win=%02X idx=%d pose=%02X prev=%02X pub=%d chg=%d tmr=%d aim=%d up=%d" CT_BATTLE_NL,
                    h->frames, seat, win, idx, pose & 0xFF, prevPub & 0xFF, publish, chg, BT_PCTIMER(h, seat), aimed, s[0x9912]);
  }
  s[0x92] = 3;                                                   // C1/2F13-2F19: the roster cursor ran out
}
static void battleIdleWalk(CtBattleHost* h) {
  uint8_t* s = h->mem;
  int grp = BT_SCHEDA4(h);                                            // A = $A4 (C1/2DA2); 0 = the PC group
  if (grp == 0) { battlePcWalk(h); return; }                       // C1/2DA4 BEQ -> C1/2DA9
  if (grp < 1 || grp > 3) return;
  static int wt = -1; if (wt < 0) { const char* t = getenv("CT_BATTLE_WALKTRACE"); wt = (t && *t) ? 1 : 0; }
  s[0x9841] = 0;                                                   // C1/3234 STZ $9841
  s[0xA4] = (uint8_t)(grp - 1);                                    // C1/323A / 3242 / 324A DEC $A4
  int base = (grp - 1) * 3, n = (grp == 3) ? 2 : 3, first = 0, order[3];
  for (int k = 0; k < n; k++)                                      // the roster: the first set defer flag goes
    if (BT_IDLEDEFER(h, base + k)) { first = k; BT_IDLEDEFER(h, base + k) = 0; break; }   //   first and is cleared
  for (int k = 0; k < 3; k++) order[k] = (k < n) ? base + (first + k) % n : -1;     // group 3 = {6,7,FF}
  for (int k = 0; k < 3; k++) s[0x992D + k] = (uint8_t)order[k];  // C1/3252-333A the roster $992D-$992F
  s[0x9912] = 0;                                                   // C1/2D9F STZ $9912 (C1/1F75 INCs it per publish)
  if (wt) fprintf(stderr, "idlewalk f%d grp=%d order=%d,%d,%d" CT_BATTLE_NL, h->frames, grp, order[0], order[1], order[2]);
  for (int k = 0; k < 3; k++) {
    int slot = order[k];
    s[0x9841] = (uint8_t)k;                                        // C1/333D LDA $9841 (C1/348C INC per entry)
    if (slot < 0) continue;                                        // C1/3344 BMI
    s[0x9C] = (uint8_t)slot; s[0x9D] = 0;                          // C1/3347 STX $9C
    if (!battleSlotStaged(s, slot)) continue;                      // C1/3349 LDA $96F8,X / BEQ
    int cmb = slot + 3;
    // ---- The change detector (C1/3351-3361): mode or facing differs from what the sprite was built with?
    if (BT_MVMODE(h, slot) != BT_MVREQ(h, slot) || BT_ENFACING(h, slot) != BT_ENFACINGPUB(h, slot)) {
      int prev = BT_MVMODE(h, slot);
      BT_MVMODE(h, slot) = BT_MVREQ(h, slot);                            // C1/3364 LDA $5E0D,X / STA $974A,X
      BT_ENFACINGPUB(h, slot) = BT_ENFACING(h, slot);                    // C1/336A LDA $96DE,X / STA $96E9,X
      { // ...and the direct page as the commit leaves it (C1/3370-3405), the bytes later code reads: D1/FE8A's multiply
        // takes $77/$78 as they stand, which C1/00A7 here sets.
        CtEnemyPoseStage st; int id0 = s[battleBlock(cmb) + 0];
        if (CtBattleEnemyPoseStage(id0, &st)) {
          int fac = BT_ENFACING(h, slot), cls0 = CtRomByte(gRom, 0x400000L, (long)(ROM_POSE_CLASS_TBL + (unsigned)(BT_MVMODE(h, slot) & 0xFF)));
          int off0 = (cls0 == 0) ? 0x0C : (cls0 == 1) ? 0x04 : 0x18;          // C1/33AE-33C6 -> $86
          long prod = (long)fac * st.stride;                                 // C1/33A5 JSR C1/00A7: $A5 * ($A8:$A7)
          int px = CtRomByte(gRom, 0x400000L, (long)(0x0CF82F + slot));                                    // C1/33D7 CC:F82F[slot]
          s[0x009C] = (uint8_t)slot; s[0x009D] = 0;                           // C1/3347 STX $9C
          s[0x00C0] = (uint8_t)st.ptrA; s[0x00C1] = (uint8_t)(st.ptrA >> 8); s[0x00C2] = (uint8_t)(st.ptrA >> 16);   // C1/3385-3392
          s[0x00C3] = (uint8_t)st.ptrB; s[0x00C4] = (uint8_t)(st.ptrB >> 8); s[0x00C5] = (uint8_t)(st.ptrB >> 16);   // C1/3376-3383
          s[0x00A5] = (uint8_t)fac; s[0x00A7] = (uint8_t)st.stride; s[0x00A8] = (uint8_t)(st.stride >> 8);
          s[0x0077] = (uint8_t)fac; s[0x0078] = (uint8_t)(st.stride >> 8);   // C1/00AD / C1/00C1
          s[0x00A9] = (uint8_t)prod; s[0x00AA] = (uint8_t)(prod >> 8); s[0x00AB] = (uint8_t)(prod >> 16);
          s[0x0086] = (uint8_t)off0;
          s[0x0082] = (uint8_t)(off0 + prod); s[0x0083] = (uint8_t)((off0 + prod) >> 8);   // C1/33C8-33CC
          s[0x0080] = 0;                                                     // the two 8-count loops ran out
          s[0x0084] = (uint8_t)(px + 8); s[0x0085] = 0;                       // C1/33EF STX $84, then 8 x INC $84
        } }
      { uint8_t ps[8], dw[8]; int id = s[battleBlock(cmb) + 0];    // C1/3370-3405: the $97D9 / $9799 rows
        if (CtBattleEnemyIdleWin(id, BT_MVMODE(h, slot) & 0xFF, BT_ENFACINGPUB(h, slot) & 3, ps, dw))
          for (int i = 0; i < 8; i++) { BT_IDLEPOSE(h, slot, i) = ps[i]; BT_IDLEDWELL(h, slot, i) = dw[i]; } }
      if (CtRomByte(gRom, 0x400000L, (long)(ROM_POSE_CLASS_TBL + (unsigned)(BT_MVMODE(h, slot) & 0xFF))) == 1)
        BT_ENARRIVE(h, slot) = 0;                                     // C1/33B8-33BD: a class-1 window -> STZ $9829,X
      // Nothing else is written at the commit: C1/3364-3405 touches $974A, $96E9, the two rows and (class 1) $9829,
      // not $98A7/$9737/$9819/$9791, so an in-flight segment and its cadence survive a mode change and the new
      // class's handler inherits them at its next pass.
      if (wt) fprintf(stderr, "idlecommit f%d slot=%d mode=%02X->%02X fac=%d cur=%d tmr=%d" CT_BATTLE_NL, h->frames,
                      slot, prev & 0xFF, BT_MVMODE(h, slot) & 0xFF, BT_ENFACINGPUB(h, slot), BT_IDLECUR(h, slot), BT_IDLETIMER(h, slot));
    }
    // ---- The tick (C1/3407-3489)
    BT_IDLETIMER(h, slot) = (BT_IDLETIMER(h, slot) - 1) & 0xFF;         // C1/3409 DEC $9694,X
    if (BT_IDLETIMER(h, slot) != 0) continue;                         // C1/340C BNE -> next slot
    int cur = BT_IDLECUR(h, slot);
    s[0x80] = (uint8_t)(slot * 8);                                 // C1/340E-3413 JSR C1/0112 / STA $80
    if (BT_IDLEDWELL(h, slot, cur) == 0) { cur = 0; BT_IDLECUR(h, slot) = 0; }   // C1/341A-341F: zero dwell -> cursor 0
    int pose = BT_IDLEPOSE(h, slot, cur);                            // C1/3425 LDA $97D9,Y / STA $967B
    s[0x967B] = (uint8_t)pose; s[0x9679] = (uint8_t)cmb;           // C1/3428 STA $967B / C1/3430 STA $9679
    int type = s[0x967C + 3 + slot];                               // C1/343C / 3456 LDA $967C,X: the published type (CC/EA70)
    int uploads = s[0x9912];
    if (uploads != 0) {                                            // C1/3434 LDA $9912 / BEQ
      int proceed = (uploads == 1 && type == 0 && (cmb == 4 || cmb >= 6));   // C1/3439-344A: the one exception
      if (!proceed) {                                              // C1/344C INC $9922,X / C1/3451 INC $9694,X
        BT_IDLEDEFER(h, slot)++; BT_IDLETIMER(h, slot)++;
        if (wt) fprintf(stderr, "idledefer f%d slot=%d pose=%02X up=%d" CT_BATTLE_NL, h->frames, slot, pose, uploads);
        continue;
      }
    }
    int chg = 0;
    if (type < 3) {                                                // C1/3456 CMP #03 / BCS -> skip C1/1C4A
      chg = (pose != BT_IDLEPUB(h, slot));
      battleCellGather(s, cmb);                                    // C1/345D JSR C1/1C4A: $9922, $9907, the cells, $9912
    }
    cur++; if (cur == 4) cur = 0;                                  // C1/3462-346C
    s[0x80] = (uint8_t)(slot * 8);                                 // C1/346F-3474 JSR C1/0112 / STA $80
    if (BT_IDLEDWELL(h, slot, cur) == 0) cur = 0;                    // C1/347B-3480
    BT_IDLECUR(h, slot) = cur; BT_IDLETIMER(h, slot) = BT_IDLEDWELL(h, slot, cur);   // C1/3489 STA $9694,X
    if (wt) fprintf(stderr, "idletick f%d slot=%d pose=%02X chg=%d cur=%d tmr=%d up=%d" CT_BATTLE_NL, h->frames,
                    slot, pose, chg, cur, BT_IDLETIMER(h, slot), s[0x9912]);
  }
  s[0x9841] = 3;                                                   // C1/348C-3494: the cursor ran out
  if (s[0xA4] != s[0x993B] && s[0xA4] < 3) s[0xA4]++;              // C1/3499-34A4 against the caller's borrow $993B
}
// C1/10A4-10B3, the idle tick's call of the dispatch: `LDA $A4 / STA $993B / JSR C1/2D9F / LDA $993B / CMP $A4 / BEQ /
// STA $A4` -- the group counter is borrowed around the dispatch (whose enemy groups DEC it and INC it back) and restored.
static void battleWalkDispatch(CtBattleHost* h) {
  uint8_t* s = h->mem;
  s[0x993B] = s[0xA4];                                             // C1/10A4-10A6
  battleIdleWalk(h);                                               // C1/10A9 JSR C1/2D9F
  if (s[0x993B] != s[0xA4]) s[0xA4] = s[0x993B];                   // C1/10AC-10B3
}
// C1/2D9F, the idle walk's dispatch, on a bare WRAM image: the routine-level shadow's entry point (ct_shadow.c). Both
// the enemy groups ($A4 = 1..3) and the PC group ($A4 = 0) run on the WRAM (the BT_* bytes, battle.h); a publish runs
// the gather C1/1C4A into the sprite mirror.
int CtBattleIdleWalkProbe(uint8_t* mem) {
  static CtBattleHost scratch;
  memset(&scratch, 0, sizeof scratch);
  scratch.mem = mem;
  scratch.mvInited = 1;                                            // the feet are the WRAM's ($1D0C/$1D23)
  int grp = BT_SCHEDA4(&scratch);
  if (grp > 3) return -1;
  battleIdleWalk(&scratch);
  return 0;
}
// CF/FC08-FC71: the battle's exit writes each combatant back into its staging record, which the field's epilogue reads
// (C0/080D for an enemy, C0/08A0 for a PC: the position, and `$0F01,Y := +4`). No presence test: PCs X = 0..2 into
// $29B0 (5 bytes each: X and Y as tile/sub-tile nibbles from $1D0C/$1D23, then $9907), enemies X = 0..7 into $29BF
// (12 bytes each, from $1D0F/$1D26 and $990A). It runs once, from the exit's tail C1/845E -> CF/FBE5
// (disasm/notes/battle_module_tail.md sec. 1).
void CtBattleStagerRecords(CtBattleHost* h) {
  if (!h || !h->mvInited) return;
  uint8_t* s = h->mem;
  for (int x = 0; x < 3; x++) {
    uint8_t* r = s + 0x29B0 + x * 5;
    int lx = BT_LIVEX(h, x) & 0xFF, ly = BT_LIVEY(h, x) & 0xFF;
    r[0] = (uint8_t)(lx >> 4); r[2] = (uint8_t)(lx & 0x0F);         // CF/FC0E JSR CF/FCF6: the high nibble
    r[1] = (uint8_t)(ly >> 4); r[3] = (uint8_t)(ly & 0x0F);
    r[4] = (uint8_t)BT_PCPUB(h, x);                                    // FC2D LDA $9907,X
  }
  for (int x = 0; x < 8; x++) {
    uint8_t* r = s + 0x29BF + x * 12;
    int lx = BT_LIVEX(h, 3 + x) & 0xFF, ly = BT_LIVEY(h, 3 + x) & 0xFF;
    r[0] = (uint8_t)(lx >> 4); r[2] = (uint8_t)(lx & 0x0F);
    r[1] = (uint8_t)(ly >> 4); r[3] = (uint8_t)(ly & 0x0F);
    r[4] = (uint8_t)BT_IDLEPUB(h, x);                                  // FC63 LDA $990A,X
  }
  // CF/FC74-FCB2: the cursor memory the next boot's CC/E8D2-E930 reads back. Per seat X = 2..0 with a character
  // ($2980,X not FF), Y = id * 4: with $A0D4 (the Config's command memory) `$2C7C,Y = $9916,X`; with $A0D5 (the list
  // memory) `$2C7D,Y = $A866,X / $2C7E,Y = $A863,X / $2C7F,Y = $A0D8,X`; then with $A0D5 the item list's
  // `$2C98 = $95E6 / $2C99 = $95E5`. (Leg 93: a later fight opened the item list on the row the previous one left.)
  for (int x = 2; x >= 0; x--) {
    if (s[0x2980 + x] & 0x80) continue;                                // FC77 BMI
    int y = (s[0x2980 + x] << 2) & 0xFF;                               // FC7C-FC7E ASL / ASL / TAY (8-bit)
    if (s[0xA0D4]) s[0x2C7C + y] = s[0x9916 + x];                      // FC7F-FC87
    if (!s[0xA0D5]) continue;                                          // FC8A-FC8D
    s[0x2C7D + y] = s[0xA866 + x]; s[0x2C7E + y] = s[0xA863 + x]; s[0x2C7F + y] = s[0xA0D8 + x];   // FC8F-FC9E
  }
  if (s[0xA0D5]) { s[0x2C98] = s[0x95E6]; s[0x2C99] = s[0x95E5]; }    // FCA4-FCB2
}
// The RENDERWRAM sweep's entry points (battle.h): seed the walk from a WRAM image, step it one frame.
void CtBattleIdleSeed(CtBattleHost* h, const uint8_t* w) {
  BT_SCHEDA4(h) = w[0xA4] & 3;
  BT_PCAIMLATCH(h) = w[0xA098];
  h->schedWalk = 0;
  h->mem[0x00E5] = w[0xE5];                                        // the seed's own $E5 says which wait the CPU sits in:
  h->iterPh = w[0xE5] ? 0 : 1;                                     //   1 = wait 1 (next frame A), 0 = wait 2 (next frame B)
  for (int i = 0; i < 8; i++) {
    BT_MVMODE(h, i) = w[0x974A + i]; BT_MVREQ(h, i) = w[0x5E0D + i];
    BT_ENFACING(h, i) = w[0x96DE + i]; BT_ENFACINGPUB(h, i) = w[0x96E9 + i];
    for (int k = 0; k < 8; k++) { BT_IDLEPOSE(h, i, k) = w[0x97D9 + i * 8 + k]; BT_IDLEDWELL(h, i, k) = w[0x9799 + i * 8 + k]; }
    BT_IDLETIMER(h, i) = w[0x9694 + i]; BT_IDLECUR(h, i) = w[0x969C + i];
    BT_IDLEPUB(h, i) = w[0x9907 + 3 + i]; BT_IDLEDEFER(h, i) = w[0x9925 + i]; h->idleDeathPose[i] = 0xFF; gGatherGen[3 + i]++;
    if (i < 3) {
      BT_PCTIMER(h, i) = w[0x9689 + i]; BT_PCIDX(h, i) = w[0x968C + i]; BT_PCPUB(h, i) = w[0x9907 + i];
      BT_PCWINLAST(h, i) = w[0xA103 + i]; BT_PCDEFER(h, i) = w[0x9922 + i];
      BT_PCFACING(h, i) = w[0x96DB + i];
    }
  }
}
void CtBattleMoverSeed(CtBattleHost* h, const uint8_t* w) {
  uint8_t* s = h->mem;
  for (int c = 0; c < 11; c++) { BT_LIVEX(h, c) = w[0x1D0C + c]; BT_LIVEY(h, c) = w[0x1D23 + c];
                                 BT_MIRX(h, c) = w[0xA039 + c]; BT_MIRY(h, c) = w[0xA050 + c];   // the C1/283D mirror as left
                                 BT_MVEXTENT(h, c) = 8; BT_MVEXTENTY(h, c) = 8; }
  for (int seat = 0; seat < 3; seat++) {
    if (s[0x2980 + seat] & 0x80) continue;
    BT_MVEXTENT(h, seat) = battleMoveExtent(seat, 0); BT_MVEXTENTY(h, seat) = battleMoveExtentY(seat, 0);
  }
  for (int i = 0; i < 8; i++) {
    int cmb = 3 + i, id = s[battleBlock(cmb) + 0];
    BT_MVTARGET(h, i) = (w[0x9752 + i] == 0xFF) ? -1 : w[0x9752 + i];
    BT_MVANGLE(h, i) = w[0x9786 + i]; BT_MVBASEX(h, i) = w[0x98AF + i]; BT_MVBASEY(h, i) = w[0x98B7 + i];
    BT_MVPHASE(h, i) = w[0x9737 + i]; BT_MVACTIVE(h, i) = w[0x98A7 + i]; BT_MVWALKING(h, i) = w[0x9791 + i];
    BT_MVSEGCAD(h, i) = w[0x9819 + i]; BT_MVSEGPERIOD(h, i) = w[0x9742 + i]; BT_MVPHASESTEP(h, i) = w[0x98C2 + i];
    BT_MVMODECAD(h, i) = w[0x9897 + i]; BT_MVMODERELOAD(h, i) = w[0x989F + i];
    BT_MVREFX(h, i) = w[0xA5E4 + i]; BT_MVREFY(h, i) = w[0xA5EC + i];
    BT_ENARRIVE(h, i) = w[0x9829 + i] != 0; BT_MVSAVEMODE(h, i) = w[0x5E1D + i];
    BT_MVRECX(h, i) = w[0x9831 + i]; BT_MVRECY(h, i) = w[0x9839 + i];
    h->mvFacing[i] = w[0x96DE + i] & 3;
    if (!battleSlotStaged(s, i)) continue;
    BT_MVEXTENT(h, cmb) = battleMoveExtent(cmb, id); BT_MVEXTENTY(h, cmb) = battleMoveExtentY(cmb, id);
  }
  h->mvPendAtk = -1; h->mvPendTgt = -1; h->mvPendTech = 0; h->mvPendDecoded = 0;
  h->mvInited = 1;                                                 // the render reads the walked host state
}
void CtBattleMoveStep(CtBattleHost* h) { battleMoveStepper(h); battleMoveTick(h, 1); }   // (the sweep host runs no turn)
int CtBattleIdleStep(CtBattleHost* h) {                           // one frame of the iteration, the sweep's host
  h->schedWalk = 0;
  if (h->fxTeardownT) return 0;
  battleUploadService(h);                                         // the NMI
  h->schedWalk = h->iterPh >= 0 && !(h->iterPh & 1) && !h->mem[0xA013];   // frame A (the sweep host runs no action,
  if (h->schedWalk) battleWalkDispatch(h);                                   //   teardown, death routine or turn)
  if (!h->mem[0xA013]) {
    h->iterPh++;
    if (h->iterPh & 1) h->mem[0x00E5] = 0; else h->mem[0x00E5]++;   // C1/10BB STZ $E5 / C1/10C4 INC $E5
  }
  return h->schedWalk;
}

static int battleTickBody(CtBattleHost* h, int endRequest, int input);


// =====================================================================================================================
// ---- The run-away end, C1/81EC-821E (disasm/notes/battle_flee.md sec. 5, 5.1, 5.2) ----
// Reached from the turn/end check when $99CD is set and $2989 bit 5 is clear; one blocking routine in the ROM (the
// turn machinery stands still until the module exits): the "Ran away!" box (CD/01B3 id 8), the run-off action $79
// (C1/895B -> C1/4058, the background program D1:6796), then the end tails FD/AAB0 and CF/FBE5 -> CD/03C9.
// =====================================================================================================================
#define ROM_FLEE_MSG_SND_TBL   ROM_MSG_SND_TBL   /* D1:EE99[id]: the results-message sound, FF = none (CD/01C3) */
#define ROM_FX_UPLOAD_VRAM     0x0D05FFu   /* CD:05FF[$CA16*2]: the tilemap quadrant's VRAM word address (CD/061A) */

// How many times a program slot has been killed by an opcode this port has not derived, over the whole run. It rides
// the `fleeprog ... done` line so a regression check can pin it at zero.
static int g_fxProgStops;
int CtBattleFxProgStops(void) { return g_fxProgStops; }
int battleFleeProgTraceOn(void) {
  static int on = -1; if (on < 0) { const char* t = getenv("CT_BATTLE_TRACE"); on = (t && *t) ? 1 : 0; }
  return on;
}
// C1/EA9D: for each of the three seats (C1/E9A3 -> the block base): block+$1E..+$26 := 0 (the nine status bytes),
// block+$1D &= $80 (only the dead bit survives), block+$02 &= $FE, $AE51,seat := 0.
static void battleStatusClearEA9D(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int seat = 0; seat < 3; seat++) {
    int b = battleBlock(seat);
    for (int k = 0x1E; k <= 0x26; k++) s[b + k] = 0;               // 1EAAD-1EAC5
    s[b + 0x1D] &= 0x80;                                           // 1EAC8-1EACD
    s[b + 0x02] &= 0xFE;                                           // 1EAD0-1EAD5
    s[0xAE51 + seat] = 0;                                          // 1EADB-1EADC
  }
}
// =====================================================================================================================
// ---- The module's end tails (disasm/notes/battle_module_tail.md) ----
// Run in the battle module on its own frames, with no wait in between: the victory's C1/83BB (the rewards C1/D0A2 /
// C1/F93E unless a demo or $2880, FD/AD17's messages, C1/EAE8, C1/B442, C1/B4E9, C1/D005), the defeat / demo / flee
// C1/8423 (C1/EA9D, C1/EAE8, C1/B442), and for all, the debug end too, C1/8443 (`$29AD = $26`, block +$29 from
// $1C48.., FD/AAB0, CF/FBE5, the exit tail CD/03B4). Not modelled: the max-HP restore (no fight changes it), FD/B201
// ($B3BD: $B2A5 += $B28C).
static void battleModuleTail(CtBattleHost* h, int path);
// C1/F908: the record's XP +$13 (three bytes) += the 16-bit award, then the cap: +$15 >= $98 -> +$15 = $98, and with
// it the low word >= $9680 -> $967F (9,999,999 at most).
static void battleXpAddF908(uint8_t* s, uint32_t b, int add) {
  int lo = (s[b + 0x13] | (s[b + 0x14] << 8)) + (add & 0xFFFF);  // F90A-F911 (16-bit)
  s[b + 0x13] = (uint8_t)lo; s[b + 0x14] = (uint8_t)(lo >> 8);
  if (lo > 0xFFFF) s[b + 0x15]++;                                 // F914-F918
  if (s[b + 0x15] >= 0x98) {                                      // F91E-F923
    s[b + 0x15] = 0x98;
    if ((s[b + 0x13] | (s[b + 0x14] << 8)) >= 0x9680) { s[b + 0x13] = 0x7F; s[b + 0x14] = 0x96; }   // F92A-F937
  }
}
// C1/F9EB, after the tech pass (C1/F9E6): each recruited character ($29AF, bit 7 = character 0) who is not in the fight
// (`$B1BE,X` bit 7) gets three quarters of the award on the sheet itself -- `$B28C * 15` (C1/C90B) `/ 20` (C1/C92A),
// the quotient's low word -- through C1/F908 and ONE C1/F623 step (the seats re-call it while `$B28C` lasts; here a
// level-up drops what is left over, as the ROM does).
static void battleReserveRewardsF9EB(CtBattleHost* h, const uint8_t* rr, long rl) {
  uint8_t* s = h->mem;
  uint8_t m = s[0x29AF];                                          // F9F8-F9FB $AE79
  for (int id = 0; id < 7; id++, m = (uint8_t)(m << 1)) {         // FA51-FA5E
    if (!(m & 0x80) || !(s[0xB1BE + id] & 0x80)) continue;        // F9FE-FA08
    uint32_t b = 0x2600 + (uint32_t)id * 0x50;                    // FA0A-FA1C (C1/C90B: id * $50)
    s[0x28] = (uint8_t)h->rewXp; s[0x29] = (uint8_t)(h->rewXp >> 8); s[0x2A] = 0x0F; s[0x2B] = 0;   // FA22-FA2B
    battleMul16(s, 0);                                            // FA2D
    s[0x28] = s[0x2C]; s[0x29] = s[0x2D]; s[0x2A] = 0x14; s[0x2B] = 0;   // FA30-FA37
    battleDiv32(s, 0);                                            // FA39
    int xp = s[0x2C] | (s[0x2D] << 8);                            // FA3C-FA3E $B28C
    battleXpAddF908(s, b, xp);                                    // FA44
    if (rr && xp) {                                               // FA47 JSR C1/F623 -- one step
      int next = s[b + 0x2B] | (s[b + 0x2C] << 8);
      CtBattleLevelUp(s, rr, rl, b, id, xp >= next ? next : xp, 1);
    }
  }
}
void CtBattleVictoryRewards(CtBattleHost* h) {      // C1/83D2-83F2
  uint8_t* s = h->mem;
  if (h->rewardsApplied) return;
  h->rewardsApplied = 1;
  battleMaxHpRestore(s);                             // C1/83BB-83CF, before the rewards' level-ups
  // ---- Victory rewards (battle_results_window.md P3.3, sec. S3; ROM C1/F950) ----
  // Applies the accumulated per-kill rewards (h->rewXp/Tp/Gp/Drops, from CC/5E00) to each surviving PC block, the
  // gold ($2C53) and the inventory ($2400/$2500) before the block -> sheet writeback, so the block's XP (+0x13) and
  // TP-to-next (+0x2D) reach the sheet (P3.4). Every survivor gets the full total. Level-up (C1/F623) and tech-learn
  // (C1/F205) also apply to the block and the persistent globals.
  int techLearned[3][8], techLearnedN[3] = {0,0,0};   // battle_tech_learn.md: learned tech ids per seat (for the trace)
  // A flee leaves $7F01EC = 0 as a victory does (C1/81F8), but its chain C1/8212-821E never calls the reward routine
  // (endReason 3, battleFleeStageTick). A demo battle (C1/83D2, $2989 bit 5) takes no reward, and $2880 != 0 (C1/83D9)
  // skips the items, gold, XP, TP and techs. No gate on the rewards themselves: C1/83E0-83F2 (`JSL FD/B201 / ... / JSR
  // C1/F93E`) runs whatever they are, so a fight with no reward still makes its tech pass. battle_module_tail.md.
  if (h->glb[0x1EC] == 0 && h->endReason != 3 && !(s[0x2989] & 0x20) && s[0x2880] == 0) {
    long rl = 0; const uint8_t* rr = CtBattleRom(&rl);   // ROM growth tables for the level-up (CC bank)
    for (int seat = 0; seat < 3; seat++) {
      // C1/F945 / F97B / F9B1 `LDA $AEFF,seat / BMI`: the seated characters only -- an empty seat, or one C1/FB06 left
      // out of the fight ($A09B), takes no XP (and, being in $B1BE, no reserve share either).
      uint8_t id = s[0xAEFF + seat];
      if ((id & 0x80) || id >= 8) continue;
      uint32_t b = 0x5E2D + (uint32_t)seat * 0x80;
      if (s[b + 0x1D] & 0x80) continue;                // a dead PC gets no reward (block+0x1D bit 7, P3.3)
      battleXpAddF908(s, b, h->rewXp);                 // XP block+0x13 (3B) += total (C1/F908)
      // XP level-up and stat growth on the block (battle_victory_rewards.md; C1/F623 -> F7B9/F871/F633), here so the
      // writeback carries the new level and stats to $2600. Reads CC/2632 (thresholds), CC/258A HP, CC/25C2 MP and
      // CC/25FA stat rates; a no-op while earned XP < NEXT.
      CtBattleLevelUp(s, rr, rl, b, id, h->rewXp, 1);
    }
    // C1/F9E3 `JSR C1/F205`, after the level-ups: the tech pass for every present seat at once ($AEFF), dual and triple
    // techs included (battleTechPass, --sweeptechpass). The trace lists the tech levels it raised (C1/F4DF's
    // `base + the level before`).
    { uint8_t lc0[7]; memcpy(lc0, s + 0x2830, 7);
      const uint8_t* g7f = h->glb;
      if (rr) CtBattleVictoryTechPass(s, rr, h->rewTp, g7f ? g7f[0x1E0] : 0);
      for (int seat = 0; seat < 3; seat++) {
        uint8_t id = s[0x2980 + seat];
        if (id >= 7) continue;
        int base = rr ? CtRomByte(rr, 0x400000L, (long)(0x0C276A + ((id << 1) & 0xFF))) : 0;
        for (int t = lc0[id]; t < s[0x2830 + id] && techLearnedN[seat] < 8; t++)
          techLearned[seat][techLearnedN[seat]++] = base + t;
      } }
    battleReserveRewardsF9EB(h, rr, rl);                                       // C1/F9E6 JSR C1/F9EB
    uint32_t g = s[0x2C53] | (s[0x2C54]<<8) | ((uint32_t)s[0x2C55]<<16);       // gold $2C53 (24-bit) += total (C1:D0B6)
    g += (uint32_t)h->rewGp; if ((g >> 16) > 0x98) g = 0x98FFFFu;              //   clamp $2C55 <= 0x98
    s[0x2C53]=(uint8_t)g; s[0x2C54]=(uint8_t)(g>>8); s[0x2C55]=(uint8_t)(g>>16);
    { const char* t = getenv("CT_BATTLE_TRACE");                 // reward-apply evidence (gold/XP/TP/items)
      if (t && *t) {
        uint32_t gold = s[0x2C53] | (s[0x2C54]<<8) | ((uint32_t)s[0x2C55]<<16);
        fprintf(stderr, "battle-reward xp=%d tp=%d gold+%d(now %u) drops=%d", h->rewXp, h->rewTp, h->rewGp, gold, h->rewDropN);
        for (int d = 0; d < h->rewDropN; d++) fprintf(stderr, " item%02X", h->rewDrops[d]);
        for (int seat = 0; seat < 3; seat++) { uint8_t id = s[0x2980+seat]; if (id==0xFF||id>=8) continue;
          uint32_t sb = 0x5E2D + (uint32_t)seat*0x80;
          fprintf(stderr, " pc%d(xp=%u tpnext=%u)", seat,
                  (unsigned)(s[sb+0x13]|(s[sb+0x14]<<8)|((uint32_t)s[sb+0x15]<<16)), (unsigned)(s[sb+0x2D]|(s[sb+0x2E]<<8)));
        }
        fprintf(stderr, "\n");
      } }
    { const char* t = getenv("CT_BATTLE_TRACE");                 // battle_victory_rewards.md: level-up evidence
      if (t && *t && (h->rewLevels[0] || h->rewLevels[1] || h->rewLevels[2])) {   // only when a PC actually leveled
        fprintf(stderr, "battle-levelup");
        for (int seat = 0; seat < 3; seat++) { uint8_t id = s[0x2980+seat]; if (id==0xFF||id>=8) continue;
          uint32_t sb = 0x5E2D + (uint32_t)seat*0x80;                              // post-apply block
          fprintf(stderr, " pc%d(g=%d L=%d hp=%d mp=%d next=%d st=%02X%02X%02X%02X%02X%02X%02X)", seat,
                  h->rewLevels[seat], s[sb+0x12], s[sb+0x5]|(s[sb+0x6]<<8), s[sb+0x9]|(s[sb+0xA]<<8),
                  s[sb+0x2B]|(s[sb+0x2C]<<8),
                  s[sb+0x0B],s[sb+0x0C],s[sb+0x0D],s[sb+0x0E],s[sb+0x0F],s[sb+0x10],s[sb+0x11]);
        }
        fprintf(stderr, "\n");
      } }
    { const char* t = getenv("CT_BATTLE_TRACE");                 // battle_tech_learn.md: tech-learn evidence
      if (t && *t && (techLearnedN[0] || techLearnedN[1] || techLearnedN[2])) {   // only when a PC learned a tech
        // Replays the battle tech-list staging scan (battleTechBuildList: `bits & (0x80>>k)`, tid = C2/BD40[cid]+k) on
        // the post-learn $2837+cid, so `list` is what the next battle's Tech submenu stages. Uses the raw seed (no
        // menu FF/F850 in-progress add).
        long ml = 0; const uint8_t* mr = CtBattleRom(&ml);
        fprintf(stderr, "battle-techlearn");
        for (int seat = 0; seat < 3; seat++) { uint8_t id = s[0x2980+seat]; if (id==0xFF||id>=8) continue;
          uint32_t sb = 0x5E2D + (uint32_t)seat*0x80;                              // post-apply
          fprintf(stderr, " pc%d(n=%d bits=%02X lc=%d next=%d tid=", seat,
                  techLearnedN[seat], s[0x2837+id], s[0x2830+id], s[sb+0x2D]|(s[sb+0x2E]<<8));
          for (int k=0;k<techLearnedN[seat];k++) fprintf(stderr, "%s%02X", k?",":"", techLearned[seat][k]);
          int bits = s[0x2837+id], start = mr?CtRomByte(mr, 0x400000L, (long)(0x02BD40+id)):0, endr = mr?CtRomByte(mr, 0x400000L, (long)(0x02BD40+id+1)):0, first=1;
          fprintf(stderr, " list=");
          for (int k=0; mr && (start+k)<endr && k<8; k++) if (bits & (0x80>>k)) {   // == battleTechBuildList scan
            fprintf(stderr, "%s%02X", first?"":",", start+k); first=0; }
          fprintf(stderr, ")"); }
        fprintf(stderr, "\n");
      } }
  }
}
// path: 0 = the victory's C1/83F9, 1 = C1/8423 (the defeat, the demo), 2 = C1/8443 alone (the debug end C1/8357 ->
// C1/83AB), 3 = the flee's C1/8212-821B (EAE8, B442, B4E9) and then its C1/8423.
static void battleModuleTail(CtBattleHost* h, int path) {
  uint8_t* s = h->mem;
  if (h->moduleTailDone) return;
  h->moduleTailDone = 1;
  if (path == 1 || path == 3) battleMaxHpRestore(s);             // C1/8423-8434
  if (path == 1 || path == 3) battleStatusClearEA9D(h);          // C1/843A JSR C1/EA9D (the flee: the second time)
  if (path != 2) {
    // C1/EAE8: the dead flag is cleared at battle end for every seat (`TDC / STA $5E4A,X`, the whole block+0x1D byte),
    // right before the writeback, which carries it out. The rewards (C1/F93E) ran before this, so a PC dead at the end
    // gets no rewards and leaves the fight with the flag clear (the field re-derives "down" from curHP == 0).
    for (int seat = 0; seat < 3; seat++) {
      uint32_t db = 0x5E2D + (uint32_t)seat * 0x80;
      uint8_t was = s[db + 0x1D];
      s[db + 0x1D] = 0;                                           // C1/EB01-EB02 TDC / STA $5E4A,X
      if (was && getenv("CT_BATTLE_TRACE"))
        fprintf(stderr, "battle-deadclear seat%d +0x1D %02X -> %02X (C1/EAE8)\n", seat, was, s[db + 0x1D]);
    }
    // C1/B442, the reverse of the boot's copy (FD/AE7D): each present PC's 0x50-byte block $5E2D+seat*0x80 back to its
    // sheet $2600+id*0x50.
    for (int seat = 0; seat < 3; seat++) {
      uint8_t id = s[0x2980 + seat];
      if (id == 0xFF || id >= 8) continue;                        // C1/B446 BEQ on 0xFF
      memcpy(s + 0x2600 + (size_t)id * 0x50, s + 0x5E2D + (size_t)seat * 0x80, 0x50);
    }
  }
  if (path == 0 || path == 3) {
    // C1/B4E9 (the victory's C1/83FF, the flee's C1/8218) -> C1/B6D1 per seat: a seat whose queued command is still an
    // item ($93EF + seat*7 bit 6) gets it back: the bit cleared and the count (+3) of the $1580 record holding the id
    // ($93F4 + seat*7) incremented. The consume happened at the confirm, so an item still queued was never used.
    for (int seat = 0; seat < 3; seat++) {
      uint8_t* q = s + 0x93EF + seat * 7;
      if (!(q[0] & 0x40)) continue;                               // 1B6DF BIT #40
      q[0] &= 0xBF;                                               // 1B6E3-1B6E5
      uint8_t iid = q[5];                                         // $93F4,X
      for (int rec = 0; rec < 0x100; rec++)                       // 1B6F0-1B702: the 256 records (a `< 8` lost a refund past the eighth)
        if (s[0x1580 + rec * 5] == iid) { s[0x1583 + rec * 5]++; break; }   // 1B704-1B708
      if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battle-itemrefund seat%d item%02X (C1/B6D1)\n", seat, iid);
    }
    // C1/B4FE-B574: the battle's item list goes back to the bag. Each of the 256 five-byte records $1580 + 5k with an id
    // (+0) finds that id in $2400[0..FF]: its count $2500,X := the record's +3, the id cleared too when that is 0
    // (B522-B52E); an id the bag lacks takes the bag's first empty slot (B533-B557), and a full bag ends the pass (B542).
    for (int rec = 0; rec < 0x500; rec += 5) {
      uint8_t iid = s[0x1580 + rec], cnt = s[0x1583 + rec];
      if (!iid) continue;                                         // B509 BNE / B50B JMP B55A
      int x = 0;
      while (x < 0x100 && s[0x2400 + x] != iid) x++;              // B50E-B51A
      if (x < 0x100) {
        if (!cnt) s[0x2400 + x] = 0;                              // B525 BNE / B529 STA $2400,X (A = 0)
        s[0x2500 + x] = cnt;                                      // B52E
        continue;
      }
      x = 0;
      while (x < 0x100 && s[0x2400 + x] != 0) x++;                // B533-B540
      if (x >= 0x100) break;                                      // B542 BRA ->B570
      s[0x2400 + x] = iid; s[0x2500 + x] = cnt;                   // B544-B557
      if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battle-itemback f%d new id %02X x%d at bag %02X (rec %d)\n", h->frames, iid, cnt, x, rec / 5);
    }
  }
  if (path == 0) {
    // C1/8402-841F: the drops, after the writeback.
    for (int d = 0; d < h->rewDropN; d++) {            // 8406 LDA $B2A7,X / BEQ: one per drop id
      if (!h->rewDrops[d]) continue;
      (void)ctVmC1Gate(s, 1, h->rewDrops[d]);          // 840D TAY / JSR C1/D005 (move.c's literal AddItem)
      s[0xB2AF] |= 0x20;                               // 8411 LDA $B2AF / ORA #20 / STA $B2AF
    }
  }
  // C1/8443-8445 `LDA $26 / STA $29AD`: the epilogue hands the advanced cursor to the byte the next battle's boot reads
  // (C1/800A). Nothing in bank C0 writes $29AD.
  s[0x29AD] = s[0x26];
  if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battle-rng-cursor handback $29AD=%02X (the final $26)\n", s[0x29AD]);
  // C1/845A JSL FD/AAB0: `$7F01EE` := the mask of the eight enemy slots whose `$AE85,X` is set (bit X), the killed list
  // the field keeps after the fight.
  battleKilledLatchAC5E(s);
  if (h->glb) {
    uint8_t m = 0;
    for (int x = 0; x < 8; x++) if (s[0xAE85 + x]) m |= (uint8_t)(1 << x);   // FD/AAB0-AACE
    h->glb[0x1EE] = m;
  }
  CtBattleStagerRecords(h);                                       // C1/845E -> CF/FBE5: CF/FC08-FC71
  if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battle-module-tail f%d path=%d\n", h->frames, path);
}
// C1/4093-40A6 + CC/F156 + C1/4310 -> C1/45BB: the run-off's action opens as a PC tech does, minus the queue. The WRAM
// half (the roles and the config) is shared with the status timers' action 7F (C1/895B too); returns the actor.
static int battleC1ActionRoles(CtBattleHost* h) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  s[0xA0B3] = s[0xAE94] & 0x40;                                    // C1/4093-4099 (0: the word-1 dispatch)
  s[0xA013] = 1;                                                   // C1/40A6
  // CC/F156-F1E6 with C1/895B's bytes: $A014 = $AE91 (seat 0); $A015/$A016 = $AE97/$AE98 (FF from C1/BFAA) -> for an
  // actor < 3 the co-actor table CC/FBC8[actor*2]; the 16-bit $AE95 = $8000 carries on the first ASL -> $A017 = 00,
  // $A018 = FF, and $AC5C/$AC5D the same; the $AE99 list is empty; the home file $99AF/$99B2 = the three roles' live feet.
  int actor = s[0xAE91];
  s[0xA014] = (uint8_t)actor; s[0xA015] = s[0xAE97]; s[0xA016] = s[0xAE98];
  if (actor < 3 && rom) {
    if (s[0xA015] & 0x80) s[0xA015] = CtRomByte(rom, 0x400000L, (long)(ROM_ROLE_COACTOR_TBL + actor * 2));
    if (s[0xA016] & 0x80) s[0xA016] = CtRomByte(rom, 0x400000L, (long)(ROM_ROLE_COACTOR_TBL + actor * 2 + 1));
  }
  battleRoleVictims(s);                                             // CF186-CF1C9
  for (int k = 0; k < 3; k++) { int c = s[0xA014 + k];             // CF1CC-CF1E5
    if (!(c & 0x80) && c < 11 && h->mvInited) { s[0x99AF + k] = (uint8_t)BT_LIVEX(h, c); s[0x99B2 + k] = (uint8_t)BT_LIVEY(h, c); } }
  // C1/4310 -> the $AE92 = 2 entry of C1/7A63 -> C1/45BB: the PC-tech config CD/45A6[$AE93*7] and the three table
  // words (D1/0060, CD/692C, CD/656E), then the script pointer CD/5EF0[$9877*2] -> $9878.
  int id = s[0xAE93];
  if (rom) {
    long cfg = (long)ROM_PC_TEC_ANIM_CFG + (long)id * 7;
    s[0x9877] = CtRomByte(rom, 0x400000L, (long)(cfg)); s[0x987A] = CtRomByte(rom, 0x400000L, (long)(cfg + 1)); s[0x987B] = CtRomByte(rom, 0x400000L, (long)(cfg + 2)); s[0x987E] = CtRomByte(rom, 0x400000L, (long)(cfg + 3));
    s[0x9881] = CtRomByte(rom, 0x400000L, (long)(cfg + 4)); s[0x9884] = CtRomByte(rom, 0x400000L, (long)(cfg + 5)); s[0x987C] = CtRomByte(rom, 0x400000L, (long)(cfg + 6));
    long a = (long)ROM_D1_ANIM_WORD_TBL + s[0x987E] * 2;  s[0x987F] = CtRomByte(rom, 0x400000L, (long)(a)); s[0x9880] = CtRomByte(rom, 0x400000L, (long)(a + 1));
    a = (long)ROM_CD_ANIM_WORD_TBL2 + s[0x9881] * 2;      s[0x9882] = CtRomByte(rom, 0x400000L, (long)(a)); s[0x9883] = CtRomByte(rom, 0x400000L, (long)(a + 1));
    a = (long)ROM_CD_ANIM_WORD_TBL3 + s[0x9884] * 2;      s[0x9885] = CtRomByte(rom, 0x400000L, (long)(a)); s[0x9886] = CtRomByte(rom, 0x400000L, (long)(a + 1));
    a = (long)ROM_PC_TEC_ANIM_TBL + s[0x9877] * 2;        s[0x9878] = CtRomByte(rom, 0x400000L, (long)(a)); s[0x9879] = CtRomByte(rom, 0x400000L, (long)(a + 1));
  }
  return actor;
}
static void battleFleeOpenAction(CtBattleHost* h) {
  uint8_t* s = h->mem;
  int actor = battleC1ActionRoles(h);
  int id = s[0xAE93];
  // The host's action record: the actor is role 0, the "victim" role 3 = $A017. No damage, popup or strike: the script
  // has no ShowDamage, and the flee end writes back through C1/8212's chain, not an action's hit path.
  h->actActive = 1; h->actAttacker = actor; h->actTarget = (s[0xA017] & 0x80) ? -1 : s[0xA017];
  h->actIsTech = 1; h->actTechId = id; h->actItemId = 0;
  h->actCrit = 0; h->actCritFlash = 0; h->actMiss = 0; h->actValue = 0;
  h->actTgtN = 1; h->actTgtList[0] = h->actTarget; h->actTgtVal[0] = 0;
  h->actApplied = 1; h->popupSpawned = 1; h->sfxAtkPosted = 2; h->critFlash2Done = 1;
  h->pcAtkAnchored = 0; h->pcAtkMvActive = 0; h->pcAtkArrRel = -1; h->pcAtkRetEndRel = -1;
  h->actStart = h->frames; h->actSpan = 0x7FFF; h->actEndByScript = 1; h->actEndRel = 0; h->ascLoaded = 0;
  battleTrace(h, "run-off-open");
}
// C1/40A6 for a status timer's action 7F (battleStatusActStage staged C1/895B two frames ago): the same roles and config
// as the run-off (actor $AE91 = 0, $A017 = 0 from $AE95 = $8000; CD/45A6[7F] = `7F 61 00 01 00 00 FF`). The action then
// runs as a PC tech's does: the script armed where the pre-roll ends (21 for a $987C = FF config), closed by its op 01
// plus C1/4138's walk of $AC5C (00 FF: a PC in the list, three more waits). No turn is taken: the close reloads no ATB.
static void battleStatusActOpen(CtBattleHost* h) {
  uint8_t* s = h->mem;
  battleOpenPass40A3(h);                                           // C1/40A3 JSR C1/10FA (C1/40A6 inside the roles)
  int actor = battleC1ActionRoles(h);
  h->actActive = 1; h->actAttacker = actor; h->actTarget = (s[0xA017] & 0x80) ? -1 : s[0xA017];
  h->actIsTech = 1; h->actTechId = s[0xAE93]; h->actItemId = 0; h->actPhysScript = 0;
  h->actCrit = 0; h->actCritFlash = 0; h->actMiss = 0; h->actValue = 0;
  h->actTgtN = 1; h->actTgtList[0] = h->actTarget; h->actTgtVal[0] = 0; h->actTgtApply[0] = 0;
  h->actApplied = 1; h->popupSpawned = 1; h->sfxAtkPosted = 2; h->critFlash2Done = 1;
  h->pcAtkAnchored = 0; h->pcAtkMvActive = 0; h->pcAtkArrRel = -1; h->pcAtkRetEndRel = -1;
  h->actStart = h->frames; h->actSpan = 0x7FFF; h->actEndByScript = 0; h->actScriptEnd = 0; h->actEndRel = 0;
  h->actEndHold = 0; h->ascLoaded = 0; h->actStatusFx = 1;
  battleTrace(h, "status-act-open");
}
// CD/11E4: one 64-tile 2bpp sheet built into $7E:2D00..$30FF (16 bytes a tile), from the 64 words at CF:8000 + X*64.
// Each word w names a pool tile at CF:0000 + ((w & 1FFF) << 3) (CD/12B8 copies its 8 words); bits 15-14 pick the
// handler through CD:1219: 00 copy, 01 H-flip (CD/127A: each byte through C0:FD00, the bit-reversal table), 10 V-flip
// (CD/1229: words 0<->E 2<->C 4<->A 6<->8), 11 V-flip then H-flip (CD/1221). The direct-page bookkeeping ($53-$55,
// $61, $67-$6A) is the loop's own scratch and CD/0FD0 rewrites $53 before anything reads it; not kept.
void battleFxSheetBuild(CtBattleHost* h, int X) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  #define FXW(a) ((long)((a) + 1) < rl ? (CtRomByte(rom, 0x400000L, (long)((a))) | (CtRomByte(rom, 0x400000L, (long)((a) + 1)) << 8)) : 0)
  int ptr = (((X & 0xFFFF) << 6) + 0x8000) & 0xFFFF;               // CD/11E8-11F5
  int y = 0;                                                       // CD/11F7
  for (int n = 0; n < 0x40; n++, ptr = (ptr + 2) & 0xFFFF) {       // CD/11F9 $67 = 40 .. CD/1213
    long wa = 0x0F0000L + ptr;                                     // CF:$53
    int w = FXW(wa);                                               // CD/11FE LDA [$53]
    int kind = (w >> 14) & 3;                                      // CD/1200-1206 XBA / LSR x5 / AND #0006
    int y0 = y;
    long src = 0x0F0000L + (((w & 0x1FFF) << 3) & 0xFFFF);          // CD/12B8-12C0: CF:0000 + X
    for (int k = 0; k < 16; k++) if (0x2D00 + y0 + k < 0x10000 && src + k < rl) s[0x2D00 + y0 + k] = CtRomByte(rom, 0x400000L, (long)(src + k));
    if (kind >= 2)                                                 // CD/1229 (and CD/1221 through it): V-flip
      for (int i = 0; i < 4; i++) {
        int lo = 0x2D00 + y0 + 2 * i, hi = 0x2D0E + y0 - 2 * i;
        uint8_t t0 = s[lo], t1 = s[lo + 1];
        s[lo] = s[hi]; s[lo + 1] = s[hi + 1]; s[hi] = t0; s[hi + 1] = t1;
      }
    if (kind & 1)                                                  // CD/127A (CD/1275, CD/1221): H-flip
      for (int k = 0; k < 16; k++) s[0x2D00 + y0 + k] = CtRomByte(rom, 0x400000L, (long)(0x00FD00 + s[0x2D00 + y0 + k]));
    y = y0 + 16;
  }
  #undef FXW
}
#undef FXPB
// CD/0607 (from CD/08A4 while the HUD band is still, `$CA1E == 0`): a program's block request ($CA17, source $CA18) goes
// up as 16 rows of 16 words to CD:05FF[$CA16*2] (+0x20 words per row) through D1/E8D9's DMA, unless it is the same
// quadrant ($CD1F) and the same source ($CD20) as the last upload. `INC $A01F` after one.
static void battleFxTilemapUpload(CtBattleHost* h) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom || !s[0xCA17]) return;                                  // CD/0607
  s[0xCA17] = 0;                                                   // CD/060C
  int a = (s[0xCA16] * 2) & 0xFF; s[0xCA16] = 0;                   // CD/060F-0614
  int va = CtRomByte(rom, 0x400000L, (long)(ROM_FX_UPLOAD_VRAM + a)) | (CtRomByte(rom, 0x400000L, (long)(ROM_FX_UPLOAD_VRAM + a + 1)) << 8);   // CD/061A
  int src = s[0xCA18] | (s[0xCA19] << 8);
  if (a == s[0xCD1F]) {                                            // CD/0624
    if (src == (s[0xCD20] | (s[0xCD21] << 8))) {                   // CD/062C BEQ -> skip
      if (battleFleeProgTraceOn()) fprintf(stderr, "fxupload f%d same block %04X: none\n", h->frames, src);
      return; }
  } else s[0xCD1F] = (uint8_t)a;                                   // CD/0636
  s[0xCD20] = (uint8_t)src; s[0xCD21] = (uint8_t)(src >> 8);       // CD/0631 / CD/063C
  for (int r = 0; r < 16; r++) {                                   // D1/E8D9: 16 transfers of 0x20 bytes
    long vb = ((long)va + r * 0x20) * 2 - 0xF800;
    for (int i = 0; i < 0x20; i++) {
      long from = (long)src + r * 0x20 + i;
      if (vb + i >= 0 && vb + i < (long)sizeof h->fxBg3Map && from < 0x10000) h->fxBg3Map[vb + i] = s[from];
    }
  }
  s[0xA01F]++;                                                     // CD/0648
  if (battleFleeProgTraceOn()) fprintf(stderr, "fxupload f%d vram=%04X src=%04X\n", h->frames, va, src);
}
// CD/064B-06AF, where CD/0607 ends on every NMI it runs: `LDX #0200 / STX $45 / INC $CE14`, then ONE HALF of the
// message window's text tiles, picked by the count's bit 0 -- the window up (`$CCEC` = 10): $200 bytes of the strip,
// $7E:B400 -> VRAM $5800 (odd) or $7E:B600 -> $5980 (even), through CD/3E8E; the window down (CD/065A-0693): CD:06B2's
// zero word to the same half. `$CE14` is never initialised. battle_message_window.md.
static int battleBootBandArm(const CtBattleHost* h);   // (below, with the boot)
static void battleOamCompose(CtBattleHost* h);                  // the combatants' OAM mirror (below, with the strip's upload)
static void battleOamUpload(const CtBattleHost* h);
static void battleOamComposeIfNone(CtBattleHost* h);
static void battleOamPosesBefore(const CtBattleHost* h);
static void battleOamPosesKeep(const CtBattleHost* h);
static void battleMsgStripUpload(CtBattleHost* h) {
  uint8_t* s = h->mem;
  s[0xCE14]++;                                                     // CD/0650
  int odd = s[0xCE14] & 1;
  uint8_t* v = h->msgStripVram + (odd ? 0 : 0x200);
  if (s[0xCCEC] == 0x10) memcpy(v, s + (odd ? 0xB400 : 0xB600), 0x200);   // CD/0694-06AF
  else memset(v, 0, 0x200);                                        // CD/065A-0693
  h->msgStripLive = 1;
}
// The battle NMI's part the effect layer needs, in its order (D1/E780 -> CD/0C95 -> CD/088D): D1/E7AF's staging commit
// ($BE8D/$BE8F := $BE89/$BE8B, $BE95/$BE97 := $BE91/$BE93), CD/08A4 (CD/0607 while $CA1E == 0), CD/08B8 ($2123 $2124
// $2125 $212A $212B := $C861..$C865, $BE93 := $C866, $C151/$C153 := $C155/$C157) and CD/08F1 (CD/0AEE: channel 7 reads
// $C9CF when $7C is odd, $C9A2 when even). The runner, the lock and the objslots follow in the same NMI, then
// D1/E7DE's `$7C++`. battle_effect_orbit.md.
static void battleNmiHead(CtBattleHost* h) {
  uint8_t* s = h->mem;
  s[0xBE8D] = s[0xBE89]; s[0xBE8E] = s[0xBE8A]; s[0xBE8F] = s[0xBE8B]; s[0xBE90] = s[0xBE8C];   // D1/E7AF-E7B8
  s[0xBE95] = s[0xBE91]; s[0xBE96] = s[0xBE92]; s[0xBE97] = s[0xBE93]; s[0xBE98] = s[0xBE94];   // D1/E7BB-E7C4
  if (getenv("CT_FXHEADDBG")) fprintf(stderr, "fxhead f%d CA17=%02X CA1E=%02X CA18=%02X%02X CD1F=%02X CD20=%02X%02X\n", h->frames, s[0xCA17], s[0xCA1E], s[0xCA19], s[0xCA18], s[0xCD1F], s[0xCD21], s[0xCD20]);
  if (s[0xCA1E] == 0) battleFxTilemapUpload(h);                    // CD/08A4
  else if (s[0xCA17] && battleFleeProgTraceOn()) fprintf(stderr, "fxupload f%d held: $CA1E=%02X\n", h->frames, s[0xCA1E]);
  // CD/0607's tail, the message window's text tiles: CD/088D is the service of `$7E` = 1 / 2 (D1/E7DA `JSL CD/0C95`'s
  // table CD:0C83 = 09F1, 088D, 088D) -- the boot's D1/F24B `STZ $7E` keeps CD/09F1 there until C1/0034's CD/0399, the
  // band's arm in the port's frames (battleStripNmiUpload) -- and its `LDA $7ECE0F / BEQ`, `LDA $CA1E / BNE` lead to it.
  if (h->frames >= battleBootBandArm(h) && s[0xCA1E] == 0 && !s[0xCE0F]) battleMsgStripUpload(h);
  for (int k = 0; k < 5; k++) h->fxWinSel[k] = s[0xC861 + k];      // CD/08B8-08D7
  s[0xBE93] = s[0xC866];                                           // CD/08DB
  s[0xC151] = s[0xC155]; s[0xC152] = s[0xC156]; s[0xC153] = s[0xC157]; s[0xC154] = s[0xC158];   // CD/08E1-08EA
  h->fxWinTbl = (s[0x7C] & 1) ? 0xC9CF : 0xC9A2;                   // CD/0AEE
  memcpy(h->fxCgram, s + 0x2200, sizeof h->fxCgram);             // CD/08B4 JSL C1/0009 -> CF/E3C0: the whole live page to CGRAM
  memcpy(h->trailShown, h->trailCmp, sizeof h->trailShown);       // the afterimage's OAM entries the compose wrote
  memcpy(h->trailXShown, h->trailXCmp, sizeof h->trailXShown); memcpy(h->trailYShown, h->trailYCmp, sizeof h->trailYShown);
  // The OAM DMA ships $7E:0700/0900 as the frame left them. The compose (CF/E8AF, vPos 13) rewrites entry 4 on with the
  // combatants every frame, so entries 4-19 hold a program's sprite cloud only when CD/2BFC ran after it (vPos 155).
  memcpy(h->fxOamCloud, s + 0x0710, sizeof h->fxOamCloud);
  memcpy(h->objPalShown, h->objPalCmp, sizeof h->objPalShown);    // the combatants' attributes the compose wrote
  h->shadowAttrShown = h->shadowAttrCmp;                          // ...and the shadows'
  battleOamUpload(h);                                             // ...and the mirror they are in: CF/E300-E330
  memcpy(h->dissolveStepShown, h->dissolveStep, sizeof h->dissolveStepShown);   // CD/3ED2's tiles: the corpse's dither level
  memcpy(h->dissolvePktShown, h->dissolvePkt, sizeof h->dissolvePktShown);      // ...and the next level's packets shipped
  if (h->dissolveRunning >= 0 && getenv("CT_BATTLE_DISSOLVETRACE"))            // the level and packets on the next picture
    fprintf(stderr, "dissolveshown f%d slot%d step=%d pkt=%d of %d type=%d\n", h->frames, h->dissolveRunning,
            h->dissolveStepShown[h->dissolveRunning], h->dissolvePktShown[h->dissolveRunning],
            battleDissolvePackets(h, h->dissolveRunning), h->mem[0x967C + 3 + h->dissolveRunning] & 7);
  memcpy(h->fxObjShown, h->fxObjCmp, sizeof h->fxObjShown);       // ...and the effect objects' cells
  memcpy(h->fxObjMatShown, h->fxObjMatCmp, sizeof h->fxObjMatShown);
  h->fxObjGateShown = h->fxObjGateCmp;
  memcpy(h->fxOamCloudHi, s + 0x0901, sizeof h->fxOamCloudHi);
  h->fxOamCloudOn = h->fxCloudRan; h->fxCloudRan = 0;
  memcpy(h->brkOamShown, h->brkOam, sizeof h->brkOamShown);       // entries 0-3 as the main loop last wrote them
  h->brkOnShown = h->brkOn;
  memcpy(h->handOamShown, h->handOam, sizeof h->handOamShown);   // ...or the target hand's, the same entries
  h->handVisShown = h->handVis;
  h->handPageShown = h->handPage;
                                                                   //   (written at vPos 235, before this NMI's FD/E39C fades it)
}
// C0/2C41: the field's layer scroll, still running under the battle (disasm/notes/battle_boot.md, "C0/2C41 is the
// field's layer scroll"): D1/E7E3 `JSL CD/0C89` -> `BRL C0/2C41` on C0/0918's copy of the field's $0920-$1DFF at
// $7F:2000; $7F:3415 bit 1 = BG2 drifts, bit 2 = BG3, each axis a 4.4 speed onto the 16-bit position and the battle's
// scroll word $2C74/$2C76 (BG2) or $2C78/$2C7A (BG3). Only BG2's X has the `BEQ` that skips a zero fraction (2C70).
static void battleFieldScrollAxis(uint8_t* f, uint8_t* s, int acc, int pos, int out) {
  uint8_t a = f[acc];
  int p = f[pos] | (f[pos + 1] << 8);
  if (!(a & 0x80)) p = (p + (a >> 4)) & 0xFFFF;                              // 2C74 LSR x4 / ADC
  else p = (p - ((uint8_t)((a ^ 0xFF) + 1) >> 4)) & 0xFFFF;                  // 2C8C EOR #FF / INC / LSR x4 / SBC
  f[pos] = (uint8_t)p; f[pos + 1] = (uint8_t)(p >> 8);                       // 2C81 / 2C9F
  s[out] = (uint8_t)p; s[out + 1] = (uint8_t)(p >> 8);                       // 2C84 / 2CA2 STA $7E2C74
  f[acc] = !(a & 0x0F) ? 0 : (a & 0x80) ? (uint8_t)(a | 0xF0) : (uint8_t)(a & 0x0F);   // 2CA8-2CBA
}
static void battleFieldScrollTick(uint8_t* s) {
  uint8_t* f = s + 0x10000;                                        // bank $7F (the flat image's upper half)
  if (f[0x3415] & 0x02) {                                          // 2C4F LDA $3415 / BIT #02
    f[0x341D] = (uint8_t)(f[0x3417] + f[0x341D]);                  // 2C59-2C60
    f[0x341E] = (uint8_t)(f[0x3418] + f[0x341E]);                  // 2C63-2C6A
    if (f[0x341D]) battleFieldScrollAxis(f, s, 0x341D, 0x346B, 0x2C74);   // 2C6D LDA / BEQ ->2CBD
    battleFieldScrollAxis(f, s, 0x341E, 0x346D, 0x2C76);           // 2CBD
  }
  if (f[0x3415] & 0x04) {                                          // 2D0B LDA $3415 / BIT #04
    f[0x341F] = (uint8_t)(f[0x3419] + f[0x341F]);                  // 2D15-2D1C
    f[0x3420] = (uint8_t)(f[0x341A] + f[0x3420]);                  // 2D1F-2D26
    battleFieldScrollAxis(f, s, 0x341F, 0x346F, 0x2C78);           // 2D29
    battleFieldScrollAxis(f, s, 0x3420, 0x3471, 0x2C7A);           // 2D77
  }
}
// The two frames before the fight's NMI (disasm/notes/battle_boot.md, "The fight's NMI starts on the third tick"):
// tick 1 is the field's C0/1895-18A4 (the drift, FD/C2C1, FD/E39C under the field's NMI), tick 2 is C1/0000's first
// frame (D1/F1B0 installs the fight's NMI and IRQ, zeroes $7C, drifts once; the NMI is still the field's). D1/E77C runs
// only from tick 3.
static int battleFightNmiOn(const CtBattleHost* h) { return h->frames >= 3; }
void CtMenuClockTick(uint8_t* mem);   // player.c: C2/85AE, the play clock
static int battleBootBandArm(const CtBattleHost* h);   // (below, with the boot)
static void battleNmiTail(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (!battleFightNmiOn(h)) {
    battleFieldScrollTick(s);                                      // C0/1895 JSL C0/2C41 (tick 1), D1/F1D7 (tick 2)
    if (h->frames == 1) {
      // C0/1899 `LDA #80 / TSB $53`, C0/189D JSR C0/00DE -> FD/C2C1, C0/18A0 `LDA #80 / TRB $53`: the build of the fight's
      // entry runs with $53 bit 7 set, so mode 0 ends in the battle tail (FD/C401 / C95D) and NOT in FD/C5E2 / C732 -- the
      // wave's phase $1DFB does not step. battle_boot.md.
      s[0x0153] |= 0x80; CtHdmaTableBuild(s); s[0x0153] &= 0x7F;
      // C0/18A4 JSR C0/EC60, the field's last wait before C0/18A7's `JSL C1:0000`: its head counts the idle counter
      // (`LDA $0158 / INC A / AND #83FF`). MEASURED on the rule's cartridge, playthrough leg 125: $0158 5C -> 5D at f324
      // (C0:EC6C) on the fight's entry; the port skipped it and every idle roll after the fight landed 2 frames late.
      int c = ((s[0x0158] | (s[0x0159] << 8)) + 1) & 0x83FF;
      s[0x0158] = (uint8_t)c; s[0x0159] = (uint8_t)(c >> 8);
    }
    // ...and both NMIs are the field's C0/EA63, which reaches C0/EC15 `JSL C2/8002` whatever $0152 says: the pad latch
    // and in it C2/85AE, the play clock (C0/0C70 seeds the $01F8 cursor from it;
    // disasm/notes/field_f8_cursor_play_clock.md).
    CtMenuClockTick(s);                                            // C0/EC15 `JSL C2/8002` -> C2/85AE
    return;
  }
  // D1/E7DA `JSL CD/0C95` = `LDA $7E / ASL / TAX / JSR ($0C83,X)`: with $7E = 1 or 2 that is CD/088D, the service that
  // ends in `JSL C2/8002` (the pad latch and the play clock). $7E is 0 (CD/09F1, no latch) until the boot's C1/0034
  // `JSL CD/0003` (CD/0399 `LDA #01 / STA $7E`), which lands the frame before the band's seed (CD:0512).
  if (h->frames >= battleBootBandArm(h)) CtMenuClockTick(s);
  if (s[0xCD02]) return;                                           // D1/E7DE
  battleFieldScrollTick(s);                                        // D1/E7E3 JSL CD/0C89 -> C0/0002 -> C0/2C41
  int v = ((s[0x7C] | (s[0x7D] << 8)) + 1) & 0xFFFF;               // D1/E7E7 `LDX $7C / INX / STX $7C`
  s[0x7C] = (uint8_t)v; s[0x7D] = (uint8_t)(v >> 8);
}
static void battleObjSlotFrame(CtBattleHost* h);
// A frame of the module's exit tail (disasm/notes/battle_boot.md, "The exit tail's NMI (D1/F4C0)"): CD/043E
// `JSL C0/000B` and CD/0444 run inside the battle, so its main loop sits in the SPC handshake while its NMI keeps
// coming. That NMI is D1/F4C0, not the fight's: the CGRAM page, C0/0005 -> C0/0AFF (the field's HDMA tables), the
// scrolls, `JSL CD/0C89` -> C0/2C41 with no $CD02 gate, and FD/E39C, the objslot records; no `$7C++`.
void CtBattleTailFrame(CtBattleHost* h, int db0) {
  if (!h) return;
  // D1/F4C0-F4DC: `STA $00420C` (long), `LDA $4210`, $4200 = A1, `STZ $47`, then D1/F4DE `JSL CD/09CE` -- and nothing of
  // the fight's NMI service. CD/09CE's stores are absolute and D1/F4C0 never sets DB, so they reach the PPU only when
  // the interrupted code runs with DB = 0 (inside C7, `db0`); under CD/0428-0436's fade poll and CD/044A's wait DB is
  // $7E and they land in WRAM. battle_exit_fade_poll.md.
  if (db0) memcpy(h->fxCgram, h->mem + 0x2200, sizeof h->fxCgram);   // the page $7E:2200 x 0200 to CGRAM 00
  else {
    static const uint8_t ch7[8] = { 0x02, 0x22, 0x00, 0x22, 0x7E, 0x00, 0x02, 0x00 };   // CD/09CE's channel-7 setup
    h->mem[0x2121] = 0x00; memcpy(h->mem + 0x4370, ch7, 8); h->mem[0x420B] = 0x80;
  }
  // D1/F4E2 JSL C0/0005 -> C0/0AFF: `LDA #80 / TSB $53`, FD/C2C1 twice (both table sets built; $0153 bit 0 back where
  // it was), `TRB $53`, FD/C1EE: the field's tables are live again under the tail, and its STA $420C (absolute: the
  // interrupted code's bank) decides whether they run (CtAudioSetRuleHdma, the exit's chain).
  h->mem[0x0153] |= 0x80; CtHdmaTableBuild(h->mem); CtHdmaTableBuild(h->mem); h->mem[0x0153] &= 0x7F;
  // D1/F4F5-F545: the six scroll registers take `$2C70..$2C7B` themselves -- no records any more -- with long stores,
  // BEFORE D1/F549's drift: the picture shows the counters as the last NMI left them (CtBattleArenaFillWords: these
  // words). battle_picture_lags.md.
  memcpy(gArenaFillWords, h->mem + 0x2C70, sizeof gArenaFillWords); gArenaFillMem = h->mem;
  battleFieldScrollTick(h->mem);                                   // D1/F549 JSL CD/0C89 -> C0/0002 -> C0/2C41
  battleObjSlotFrame(h);                                           // D1/F54D JSL FD/FFF7 -> FD/E39C
}
// CD/1654: one program slot's frame. Ops run until one costs the frame (a block request, the 7F idle) or the FF end;
// the pointer is committed to $CA35 only by those.
static void battleFleeProgSlotRun(CtBattleHost* h, int X) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  int tr = battleFleeProgTraceOn();
  int p = s[0xCA35 + X] | (s[0xCA36 + X] << 8);                    // D1655-165D ($40/$41; $42 = $CA37 = D1)
  for (int guard = 0; guard < 256; guard++) {
    int op = CtRomByte(rom, 0x400000L, (long)(ROM_BANK_D1 + (p & 0xFFFF)));                       // D165F LDA [$40]
    if (op < 0x80) {
      if (op == 0x7F) {                                            // D1663-1672: idle -- one byte, the frame is spent
        p++; s[0xCA35 + X] = (uint8_t)p; s[0xCA36 + X] = (uint8_t)(p >> 8);
        if (tr) fprintf(stderr, "fleeprog f%d slot%d idle ptr=%04X BE9A=%02X CFFF=%02X 9FFA=%02X loop=%d\n",
                        h->frames, X >> 4, p, s[0xBE9A], s[0xCFFF], s[0x9FFA], s[0xCA74 + X]);
        return;
      }
      int n = (op + s[0xCA3A + X]) & 0xFF;                          // D1674-1680: a BG3 tile-block request (CD/0607 uploads it)
      int a = (0xD000 + (n << 9)) & 0xFFFF;
      s[0xCA18] = (uint8_t)a; s[0xCA19] = (uint8_t)(a >> 8);
      p++; s[0xCA35 + X] = (uint8_t)p; s[0xCA36 + X] = (uint8_t)(p >> 8);   // D1683-1686
      s[0xCA17]++;                                                 // D168C
      if (tr) fprintf(stderr, "fleeprog f%d slot%d hdma=%02X ptr=%04X\n", h->frames, X >> 4, op, p);
      return;
    }
    if (op == 0xFF) {                                              // D1691-16A5: the slot goes inactive
      s[0xCA32 + X] = 0;
      if (tr) fprintf(stderr, "fleeprog f%d slot%d end ptr=%04X BE9A=%02X CFFF=%02X 9FFA=%02X\n", h->frames, X >> 4, p, s[0xBE9A], s[0xCFFF], s[0x9FFA]);
      return;
    }
    int at = p;
    p++;                                                           // D16AA-16AD: past the opcode
    if (battleFleeProgOp(h, X, op, &p)) {                          // JSR ($16B5,X)
      s[0xCA32 + X] = 0;
      g_fxProgStops++;   // (the count rides the run's `done` line, so a check can pin it at zero)
      if (tr) fprintf(stderr, "fleeprog f%d slot%d STOP unknown op %02X at D1/%04X\n", h->frames, X >> 4, op, at);
      return;
    }
    p++;                                                           // D1698-169B: the post-handler INY
    if (tr) fprintf(stderr, "fleeprog f%d slot%d op=%02X at=%04X next=%04X BE9A=%02X CFFF=%02X 9FFA=%02X loop=%d\n",
                    h->frames, X >> 4, op, at, p, s[0xBE9A], s[0xCFFF], s[0x9FFA], s[0xCA74 + X]);
  }
}
// CD/1609, in the frame service (CD/09AF), every frame: gated on $CCEA == 0 and $5D9B != 0; `$CA92 = CD/0E9D`
// (0 for $CCA2 in {86, 7B..7F}, else 1); each active slot's divider $CA39 counts down to its run; when both slots
// are idle `STZ $5D9B / INC $CCEA`. The sound the DC op staged is posted by the same service (CD/3B5F -> CD/3B71).
static void battleFleeProgramFrame(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (s[0xCCEA]) return;                                           // D1609
  if (!s[0x5D9B]) return;                                          // D160E
  { int a = s[0xCCA2];                                             // CD/0E9D
    s[0xCA92] = (a == 0x86 || (a >= 0x7B && a <= 0x7F)) ? 0 : 1; }
  int idle = 0;
  for (int X = 0; X < 0x20; X += 0x10) {                           // D161D-1646: the two slots
    if (!s[0xCA32 + X]) { idle++; continue; }                      // D1620-1623 -> D1637 INY
    if (--s[0xCA39 + X]) continue;                                 // D1625-1628
    s[0xCA39 + X] = s[0xCA38 + X];                                 // D162A-162D
    battleFleeProgSlotRun(h, X);                                   // D1631
  }
  if (idle == 2) {                                                 // D1648-1650
    s[0x5D9B] = 0; s[0xCCEA]++;
    if (battleFleeProgTraceOn()) fprintf(stderr, "fleeprog f%d done 5D9B=0 CCEA=%d stops=%d\n", h->frames, s[0xCCEA], g_fxProgStops);
  }
  if (s[0xCD23] && !gBgSwapGate) {                                 // CD/3B5F-3B6D: the staged sound (the exit's loop posts its own)
    s[0xCD23] = 0;
    if (battleSfxPost(h, 0x18, s[0xCD24], s[0xCD25]) || !gBattleSndOn)
      if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battlesfx f%d program id=%02X pan=%02X (CD/1923 -> CD/3B71)\n", h->frames, s[0xCD24], s[0xCD25]);
  }
}
// The effect teardown the main loop runs (C1/10A0 / C1/10BD `JSL CD/0009` -> CD/04AA): CD/04B5-04C4 sends it into
// CD/0453 when `$CE11 == 0`, `$CCEA != 0` and `$A013 == 0`. CD/0453 waits frames itself, so the main loop does not
// iterate while it runs: t 0..3 the four VRAM packets (CD/0453-0460), t 4 CD/0463-048C, t 5 CD/048F's CD/0CF6, fifteen
// frames, t 20 the tail CD/0497-04A2 (the short path: t 4 -> t 5). The frame table: battle_effect_orbit.md.
static void battleFxPalRestore(uint8_t* s) {                      // CD/0E23: colours 24-31 back from $CCEE
  for (int x = 0; x < 0x10; x++) { s[0x2030 + x] = s[0xCCEE + x]; s[0x2230 + x] = s[0xCCEE + x]; }
}
// CD/0E61 and CD/0E79, one body: CD/0E35 (CD/0E23's restore; `$55` = `$2C6B` bit 6; `$53` = CE:EFFA[$55]; X = $55 * 16,
// + $20 with `$2A21` bit 0), `$55` set -> RTS, else eight bytes from the table + X into `$CCDA`, `$CCD9` = `$53` and
// `$CCE5` bit 7; the NMI's CD/0C4F copies the record to `$0598` the frame after. The two tables differ only in their
// last pair: CD/0E79's CE:EFFE fades CGRAM $10-$1F down (the effect load's, CD/0F04 / CD/0F20), CD/0E61's CE:F006 fades
// them back up (CD/0453's).
#define ROM_FX_PALREC_MODE     0x0EEFFAu   /* CE:EFFA  50 50 50 50 */
#define ROM_FX_PALREC_LOAD     0x0EEFFEu   /* CE:EFFE  the load's fade-down (CD/0E81) */
#define ROM_FX_PALREC_TEARDOWN 0x0EF006u   /* CE:F006  the teardown's fade-up (CD/0E69) */
static void battleFxPalRecordArm(uint8_t* s, unsigned table) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  battleFxPalRestore(s);                                           // CD/0E35 JSR CD/0E23
  int f55 = (s[0x2C6B] & 0x40) ? 1 : 0;                            // CD/0E38-0E43
  if (!rom || f55 || (long)table + 0x28 >= rl) return;             // CD/0E64-0E66 / CD/0E7C-0E80: `$55` set -> RTS
  int x = (s[0x2A21] & 1) ? 0x20 : 0;                              // CD/0E4C-0E5D (X = $55 * 16, + 20 with $2A21 bit 0)
  for (int y = 0; y < 8; y++) s[0xCCDA + y] = CtRomByte(rom, 0x400000L, (long)(table + x + y));  // CD/0E69-0E75 / CD/0E81-0E8D
  s[0xCCD9] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_PALREC_MODE));                             // CD/0E46-0E4A + CD/0E8F-0E91 ($53 = CE:EFFA[$55])
  s[0xCCE5] |= 0x80;                                               // CD/0E94-0E99
}
void battleFxLoadPalArm(uint8_t* s) { battleFxPalRecordArm(s, ROM_FX_PALREC_LOAD); }   // CD/0E79
static void battleFxTeardownTail(uint8_t* s) {
  s[0xCCA2] = 0; s[0xCCA3] = 0; s[0xCCEA] = 0;                      // CD/0497-049C (X 16-bit: STX writes both bytes)
  battleFxPalRestore(s);                                           // CD/049F JSR CD/0E23
}
static int battleFxTeardownStep(CtBattleHost* h);
int battleFxTeardownDue(const CtBattleHost* h) {          // CD/0009 -> CD/04AA would enter CD/0453 now
  const uint8_t* s = h->mem;
  if (s[0xCE11] || !s[0xCCEA] || s[0xA013]) return 0;            // CD/04B5-04C2
  // CD/0009 is reached from the next iteration's idle state (C1/8121 INC $0027, C1/8127 JSR C1/0003 -> C1/107E wait ->
  // C1/10A0), i.e. only when the combat goes on. An action that ends the battle leaves through the end path instead,
  // whose own CD/0453 is CD/03B4's (the port's exitCd0c).
  // Not ported: C1/356D, the victory stager, also opens with `JSL CD0009`; a victory whose last action ran a program
  // would run the teardown there (none of the measured fights ends on such an action).
  if (h->victoryHold || h->fleeStage || h->exitDemo) return 0;
  if (h->demoPass) return 0;                                       // C1/83AE `LDA $2989 / BIT #20 / BNE ->83B8`: the demo's
                                                                   //   pass ends the battle instead of `JMP C1/8120` (G0)
  // Nor while the action's handler tail runs the counters (C1/8671-881C): the main loop does not iterate until C1/881C.
  // A counter's own window reaches CD/0009 itself (C1/4058's C1/40A3 `JSR C1/10FA` -> C1/1110 `JSL CD0009`, before
  // C1/40A6 `INC $A013`): battleFxTeardownAtOpen.
  if (battleCounterPhase(h)) return 0;                             // (the handler's tail: no main loop)
  return 1;
}
static void battleFxTeardownEnter(CtBattleHost* h) {              // CD/04C4 JSR CD/0453
  uint8_t* s = h->mem;
  h->fxTeardownT = 1; h->fxTeardownLong = 1; h->fxTeardownRuns++;
  if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battle-fx-teardown f%d enter CCA2=%02X 99D2=%02X CD07=%02X\n",
                                         h->frames, s[0xCCA2], s[0x99D2], s[0xCD07]);
}
int battleFxTeardown(CtBattleHost* h) {
  uint8_t* s = h->mem;
  // CD/03B4's own CD/0453 (the exit, h->exitCd0c) is stepped by the exit machine (battleFleeStageTick), once a frame;
  // this is the main loop's CD/0009 (and CD/0043's and CD/0E05's own `JSL CD04AA`, which reach the same CD/04AA).
  // Stepping it here as well would run the exit's teardown two steps a frame.
  // Nor inside CF/FBE5's waits (h->fbe5St): the module's exit is a blocking chain the main loop never leaves for its
  // CD/0009, so an effect's sheets wait for CD/03B4's own CD/0453 (`LDA $CD0C / BEQ`).
  if (h->exitCd0c || h->fbe5St || gLastEnd.on == 1) return 0;     // (...nor CD/0DD8's own `JSL CD04AA`: battleExitLastForm)
  if (!h->fxTeardownT) {
    if (!battleFxTeardownDue(h)) return 0;
    // (No end-of-fight skip: the main loop's C1/8120 runs C1/0003 #03, the idle tick and its CD/0009, before C1/8130's
    //  checks, C1/B223 -> C1/813F (defeat) and C1/8167 (victory).)
    battleFxTeardownEnter(h);
    gTdSkipStep = 1;                                               // (the step around the teardown: gTdSkipStep, above)
  }
  if (!battleFxTeardownStep(h)) gTdExtraStep = 2;
  return 1;
}
// A counter's window, C1/4058: its two C1/007E waits, then C1/40A3 `JSR C1/10FA` reaches C1/1110 `JSL CD0009` before
// C1/40A6 `INC $A013`, so an effect program the provoking action left loaded (`$CCEA` set, CD/04B5-04C2) is torn down
// here, inside the open. Returns 1 when the teardown was entered (the open waits for it). battle_counter_gating.md.
int battleFxTeardownAtOpen(CtBattleHost* h) {
  const uint8_t* s = h->mem;
  if (h->fxTeardownT || h->exitCd0c || h->fbe5St) return 0;
  if (s[0xCE11] || !s[0xCCEA] || s[0xA013]) return 0;            // CD/04B5-04C2
  battleFxTeardownEnter(h);
  battleFxTeardownStep(h);                                         // its first frame is the open's
  return 1;
}
static int g_fxTdPassDue;                                          // the main loop's CD/0453 frame owes its CD/3E75 pass
static int battleFxTeardownStep(CtBattleHost* h) {
  uint8_t* s = h->mem;
  int t = h->fxTeardownT++ - 1;
  // Every frame of CD/0453 after its first ends in CD/3E75: `JSR CD/3E7D` (the NMI) then `JSL C1/0012` = C1/10E3, the
  // menu pass when the frame service raised `$993A` -- AFTER that frame's NMI, as in every other blocking chain. The
  // main loop's CD/0009 is stepped at the head of the tick, ahead of its frame service (g_fxTeardownPreNmi), so its pass
  // is owed (g_fxTdPassDue) and made in battleTickBody's `fxTd` branch; the exit's own CD/0453 is stepped past the
  // service already. battle_picture_lags.md.
  if (t >= 1) {
    if (g_fxTeardownPreNmi) g_fxTdPassDue = 1;
    else if (s[0x993A]) { s[0x993A] = 0; s[0x00E5] = 0; battleMenuPass(h, 0, "frozen"); }
  }
  // CD/0460's CD/3ED2 ships the $0F80 bytes in $400 packets, four frames -- or in one of $1000 when `$CE0F` is set
  // (CD/3EF8; program op 80 17's `INC $CE0F`): P = its frames.
  static int P = 4;
  if (t <= 0) P = s[0xCE0F] ? 1 : 4;
  if (t == P) {
    s[0xCD0C] = 0; s[0xCA92] = 0;                                   // CD/0463-0466
    if ((s[0x99D2] & 0x80) || s[0xCD07]) h->fxTeardownLong = 0;    // CD/0469-0471 -> CD/0497
    else {
      int a = s[0xCCA2];                                           // CD/0E9D
      int sec = !(a == 0x86 || (a >= 0x7B && a <= 0x7F));
      if (sec && ((s[0x2A21] & 1) || ((s[0x2C66] | s[0x2C67]) & 0x04)))   // CD/0476-0487 -> CD/0E61
        { battleFxPalRecordArm(s, ROM_FX_PALREC_TEARDOWN); if (g_fxTeardownPreNmi && (s[0xCCE5] & 0x80)) g_fxPalArmedPreNmi = 1; }
    }
  }
  // CD/048F JSR CD/0CF6, after CD/048C's `JSR CD/3E75` -- a wait, so the NMI that copies the staging into the live
  // records (D1/E7AF) is the next frame's: a step run ahead of this tick's NMI head stages after it.
  // battle_picture_lags.md.
  if (h->fxTeardownLong && t == P + 1) { if (g_fxTeardownPreNmi) g_fxShadowStageDue = 1; else battleShadowStage(s); }
  // CD/0497-04A1 follow CD/0492-0494's wait (`JSR CD/3E75`), so on the main loop's CD/0453 they run after that frame's
  // NMI: its CF/E3C0 uploads the page before CD/0E23 puts colours 24-31 back, and its CD/1609 still sees `$CCEA`.
  // battle_picture_lags.md.
  if (t == (h->fxTeardownLong ? P + 16 : P)) { if (g_fxTeardownPreNmi) g_fxTdTailDue = 1; else battleFxTeardownTail(s); }
  if (t + 1 >= (h->fxTeardownLong ? P + 17 : P + 1)) {
    h->fxTeardownT = 0;                                            // CD/04A2's frame done: CD/0009 returns
    if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battle-fx-teardown f%d done (%s path)\n", h->frames, h->fxTeardownLong ? "full" : "short");
    return 0;
  }
  return 1;
}
// D1/F426 (JSL from CD/09BB, every frame): the effect lock. While $CFFF is set the first pass saves the eight objslot
// mode bytes ($0520 + 12k -> $CD2F + k, D1/F411) and parks every record whose mode has bit 7 or is 1x (mode := 0,
// D1/F43C-F453), once ($CE12); when it drops, the modes are restored from the save (D1/F457).
// battle_effect_lock_park.md.
static void battleObjSlotPark(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (s[0xCFFF]) {
    if (s[0xCE12]) return;                                         // D1/F431-F434
    s[0xCE12]++;                                                   // D1/F436
    for (int k = 0; k < 8; k++) s[0xCD2F + k] = s[0x0520 + k * 12];          // D1/F411-F423
    for (int k = 0; k < 8; k++) { int m = s[0x0520 + k * 12];                 // D1/F43C-F453: `LDA $0520,X / BMI ->F449 /
      if ((m & 0x80) || (m & 0xF0) == 0x10) s[0x0520 + k * 12] = 0; }         //   AND #F0 / CMP #10 / BNE ->F44C / F449 STZ $0520,X`
  } else {
    if (!s[0xCE12]) return;                                        // D1/F457-F45A
    s[0xCE12] = 0;                                                 // D1/F45C
    for (int k = 0; k < 8; k++) s[0x0520 + k * 12] = s[0xCD2F + k];          // D1/F45F-F470
  }
}
// FD/E39C (JSL FD/FFF7 from CD/09BF), every frame: the objslot records $0520..$05AF. The body is shared (src/objslot.c,
// CtObjSlotService, the one the field's VM pass ticks for op 0x88's `88 4x` / `88 5x` records). What stays here is the
// battle's view of it: the arena composite has no per-word identity, so it reads the live page $7E:2200 as one factor
// per 16-word palette (h->palK / h->palKind), taken for any palette a record's range covers whole (the attract's Zombor
// flash `80 12 B0`, CGRAM $10..$7F, is covered by records 8 and 9 together).
static void battleObjSlotRange(void* ctx, int dst, int cnt, int k, int kind) {
  CtBattleHost* h = (CtBattleHost*)ctx;
  // Mode 4's sub-modes 1-6 (CT_OBJSLOT_KIND_WHITE) write the live page itself, which the arena reads word for word, but
  // are no single factor of the base page: the view below is read only for the OBJ palettes (battleFleeObjPal), and no
  // PC action's program puts such a record on them. Reported once if one ever does, rather than drawn as a guess.
  if (k >= 0 && (kind & CT_OBJSLOT_KIND_WHITE)) {
    static int said = 0;
    if (dst + cnt > 0x80 && !said) { said = 1;
      fprintf(stderr, "objslot: mode 4 sub-mode %d over CGRAM %02X+%02X reaches the OBJ palettes -- not in the one-factor view\n",
              kind & 7, dst, cnt); }
    return;
  }
  for (int p = 0; p < 16; p++)
    if (p * 16 >= dst && p * 16 + 16 <= dst + cnt) { h->palK[p] = k; h->palKind[p] = (k < 0) ? 0 : kind; }
}
// The colour modes run here too: FD/E39C dispatches modes 1, 2, 3 and 8 (FD/E437 / E532 / E4E8 / E485) on the wrap with
// no gate (3DE3ED-3DE422), in the fight as on the field. E.g. Lucca's Hypno Wave arms record 11 `30 19 02 10 .. 04`
// (mode 3, CGRAM $19-$1B up one every four frames: the BG3 rings widening outwards).
static void battleObjSlotFrame(CtBattleHost* h) {
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  CtObjSlotIo io = { h->mem, battleObjSlotRange, h, battleFleeProgTraceOn() ? "fleeobj" : NULL, h->frames, 1, rom, romLen };
  CtObjSlotService(&io);
}
// The stage machine: one frame of C1/81EC-821E's blocked main loop. The defeat sequence C1/813F-8164 blocks like the
// flee's (the frame service and the ladder copier run, the turn machinery does not): `$7F01EC = 1`, C1/B7F2, `$A10E =
// 1` on the check's frame D; eight C1/106E idle ticks (D+1 .. D+16); C1/354D and the copier C1/35DD, 64 frames (D+17
// .. D+81); JMP C1/8423. battle_defeat_flow.md.
static int battleFleeStageTick(CtBattleHost* h);
// (G0)'s end, C1/85D1 -> C1/83AE -> 83B8 -> 8423 -> 8443 -> CF/FBE5, on the frame the demo's action drops `$A013` (the
// pass returns there: C1/B967 contains the action, and no wait stands between C1/41BA and CF/FBE5's first). The idle
// tick C1/0003 #03 does not run first: the demo's pass never runs it.
static void battleDemoEnd(CtBattleHost* h) {
  uint8_t* s = h->mem;
  s[0xB188 + h->demoSeat] = 0; s[0x93EE + h->demoSeat * 7] = 0;                    // C1/85D1-85D5
  for (int slot = 0; slot < 8; slot++)                                             // C1/B3D2-B3F6
    if (s[0xAF0D + slot] != 0xFF && !(s[0xAF15 + slot] & 0x80)) {
      uint8_t* f = s + 0x29C6 + slot * 12;
      *f = (uint8_t)((*f & 0x40) | 0x40);
    }
  h->demoPass = 0; h->endReason = 4; h->exitDemo = 1;
  battleEndTeardown(h);
  battleTrace(h, "demo-end");
  battleModuleTail(h, 1);                                          // C1/83D2 -> C1/8423
  battleFbe5Begin(h);                                              // C1/845E -> CF/FBE5 (battleExitFbe5Tick)
}
// CF/FBE5's waits for the exits that block the main loop outside the victory (the defeat, the demo), then CD/03B4 (the
// run-off's stage 2 from its CF/FCCF frame). Returns -1 while not in CF/FBE5, else the tick's result.
static int battleExitFbe5Tick(CtBattleHost* h) {
  if (!h->fbe5St || h->victoryHold) return -1;
  if (!battleFbe5Step(h)) return 0;
  h->handoffLeft = 0; h->defeatT = 0;
  battleTrace(h, h->exitDemo ? "demo-handoff" : h->endReason == 2 ? "defeat-handoff" : "flee-handoff");
  h->fleeStage = 2; h->fleeExitT = 5; h->exitCd0c = 0;            // e == 5: CD/03B4's first frame (CF/FCCF's)
  return battleFleeStageTick(h);
}
static void battleWalkDispatch(CtBattleHost* h);                  // C1/10A4-10B3 (below)
static int battleDefeatStageTick(CtBattleHost* h) {
  uint8_t* s = h->mem;
  int t = h->defeatT++;
  battleMoveStepper(h);                                            // the NMI's CF/EFAF runs through the whole sequence
  if (!h->composeHeld) { battleOamCompose(h); battleOamPosesKeep(h); }   // CF/E778 JSR CF/E83A (the ladder's poses: the main thread's)
  // The eight idle ticks are whole ones (C1/106E with $A10E set: C1/1071 skips the head): frame A (the walk dispatch
  // C1/10A9, C1/3714 + C1/283D, `STZ $E5`) and frame B (`INC $E5`, the menu pass, C1/3714 + C1/283D), so the walkers
  // keep moving.
  if (t <= 16) {
    if (t & 1) {
      battleWalkDispatch(h);                                       // C1/10A4-10B3
      battleMoveTick(h, !battleThinkPending(h));                   // C1/10B5 JSR C1/3714 / C1/10B8 JSR C1/283D
      s[0x00E5] = 0;                                               // C1/10BB STZ $E5 (then C1/10BD's wait)
    } else {
      s[0x00E5]++;                                                 // C1/10C4 INC $E5
      if (s[0x993A]) { s[0x993A] = 0; battleMenuPass(h, 0, "defeat"); s[0x00EE] = 0; }   // C1/10C6-10DA
      battleMoveTick(h, !battleThinkPending(h));                   // C1/10DC JSR C1/3714 / C1/10DF JSR C1/283D
    }
  }
  if (t == 16) {
    s[0xA10E] = 0;                                                 // C1/815C
    s[0xA0FE]++;                                                   // C1/354D JSL CD/0009 / C1/3551 INC $A0FE
  }
  if (t == 17) {                                                   // C1/3557-356B, after C1/3554's wait
    for (int k = 0; k < 3; k++) { s[0x5DF1 + 2 * k] = 0x20; s[0x5DF2 + 2 * k] = 0x00; }
    s[0x5DDD] = 0; s[0x5DDE] = 1;
    CtBattlePcLadderArm(h, 0x20, 1);                               // BRA C1/35DD: the copier, from the next frame
  }
  if (t >= 17 + 0x40) {                                            // C1/368D's 64 frames done, C1/8164 JMP C1/8423
    battleTrace(h, "defeat-end");
    battleModuleTail(h, 1);                                       // C1/8423 -> 8443 -> C1/0006 -> JML CF/FBE5
    battleFbe5Begin(h);                                           // CF/FBE5's waits, the victory's (battleFbe5Step)
  }
  return 0;
}
// CD/03EE-040A, in the exit after CD/03EB's wait: `$2A21 & 11` -- bit 0 with `$7F01EC` 0 -> CD/0DB1, the last form's
// end; either bit with `$7F01EC` set -> CD/0D93 (both through CD/039E, CD/0D62's effect load and CD/0DD8's `JSL
// CD04AA` waits). Returns 1 while it runs. battle_module_tail.md.
static int battleExitLastForm(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (gLastEnd.on == 2) return 0;
  if (!gLastEnd.on) {
    int f = s[0x2A21] & 0x11, ec = h->glb ? h->glb[0x1EC] : 0;
    int which = !f ? 0 : ec ? 2 : (f & 1) ? 1 : 0;
    if (!which) { gLastEnd.on = 2; return 0; }
    gLastEnd.on = 1; gLastEnd.which = which; gLastEnd.ph = 0; gLastEnd.t = 0; gLastEnd.tdw = 0;
    if (which == 2) s[0x99D2] = 0;                                 // CD/0D93
    battleSfxPost(h, 0x81, 0x10, 0x00);                            // CD/039E
    if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "exit-last-form f%d CD/%s\n", h->frames, which == 1 ? "0DB1" : "0D93");
    return 1;
  }
  int t = ++gLastEnd.t;
  switch (gLastEnd.ph) {
    case 0:                                                        // CD/039E's fifteen waits, then one, then the poll
      if (t < 16) return 1;
      if (gBattleSnd.port && gBattleSnd.port(gBattleSnd.ctx, 1)) return 1;
      if (gLastEnd.which == 2) { gLastEnd.ph = 3; gLastEnd.t = 0; goto post80; }
      s[0xCE13] = 0x03; s[0xCE0E] = 0x80;                          // CD/0DBD-0DC4
      gLastEnd.ph = 1; gLastEnd.t = 0; gBgSwapGate = 1;
      return 1;
    case 1: case 5:                                                // CD/0DD8
      if (gBgSwap.on) { gLastEnd.t--; gLastEnd.sw = 1; return 1; } // (inside CD/04AA's D1/ECF3)
      if (gLastEnd.sw) gLastEnd.sw = 0;                            // D1/ECF3 returned in this frame: the loop's test, its waits
      else if (gLastEnd.tdw) gLastEnd.tdw = 0;                     // CD/04A2's wait returned: on to CD/0DE2's test
      // CD/0453 ends `CD/0497-04A1 / CD/04A2 JSR CD/3E75 / RTS`: the frame of its tail ends in that wait, and CD/0DE2's
      // test (and CD/040D's `$CA25` = 08, the exit tail's install) comes after it, on the next frame.
      // battle_module_tail.md.
      else if (h->fxTeardownT) { gLastEnd.t--; battleFxTeardownStep(h); if (!h->fxTeardownT) gLastEnd.tdw = 1; return 1; }
      else {
        if (t < 2) return 1;
        if (s[0xCD23]) { s[0xCD23] = 0; battleSfxPost(h, 0x18, s[0xCD24], s[0xCD25]); }   // CD/04AF JSR CD/3B5F: the staged sound
        if (!s[0xCE11] && s[0xCCEA] && !s[0xA013]) {               // CD/04B5-04C4 JSR CD/0453
          gLastEnd.t = 0; battleFxTeardownEnter(h); battleFxTeardownStep(h); if (h->fxTeardownT) return 1; }
        gBgSwapGate = 2; battleBgSwapFrame(h); gBgSwapGate = 1;    // CD/04C7-04D8
        if (gBgSwap.on) { gLastEnd.t = 0; gLastEnd.sw = 1; return 1; }
      }
      gLastEnd.t = 0;
      if (s[0xCE0B] >= 2 || (s[0xCE0A] | s[0xCCEA] | s[0xA013] | s[0x5D9B])) return 1;
      if (gLastEnd.ph == 5) { gBgSwapGate = 0; gLastEnd.on = 2; return 0; }
      gLastEnd.ph = 2;
      return 1;
    case 2:                                                        // CD/0DCA-0DD0: 0x80 waits
      if (t < 0x80) return 1;
      gLastEnd.ph = 3; gLastEnd.t = 0;
    post80:
      battleSfxPost(h, 0x80, 0x00, 0xFF);                          // CD/0D63-0D70, then CD/0D74's wait
      return 1;
    case 3: {                                                      // CD/0D77-0D8F
      // (The song's `JSL C7/0004` stalls the main thread for the frames it crosses: the load goes on from the tick after.
      //  MEASURED on the rule's cartridge, the last form's end: `$1E00` = 10 from f104478 to f104482, `$CCA2` = 84 on f104483.)
      if (t == 1) { battleSfxPostNoPan(h, 0x10, 0x3A); if (h->sndStall > 0) { h->sndStall--; return 1; } gLastEnd.t = t = 2; }   // (the JSL returns inside the last frame it crosses)
      int fx = gLastEnd.which == 1 ? 0x84 : 0x87, f = t - 2;
      int gfx = battleFxHasGraphics(battleFxLoadRemap(s, fx));
      int w = !gfx ? 0 : (s[0x2A21] & 0x01) ? 31 : ((s[0x2C66] | s[0x2C67]) & 0x04) ? 15 : 0;
      if (!gfx) { battleFxLoadBegin(h, fx); battleFxLoadHead(h, fx); battleFxArmSlots(h, fx); s[0x5D9B]++; }
      else {
        if (f == 0) { battleFxLoadBegin(h, fx); if (w) battleFxLoadPalArm(s); }
        if (f == w) battleFxLoadRegs(h);
        if (f == w + 1) battleFxLoadRegs2(h);
        if (f == w + 2) battleFxLoadHead(h, fx);
        if (f >= w + 2 && f <= w + 5) battleFxLoadSheet(h, f - w - 2);
        if (f == w + 6) battleFxLoadFill(h);
        if (f == w + 7) battleFxLoadMap2(h);
        if (f < w + 8) return 1;
        battleFxLoadEnd(h); battleFxArmSlots(h, fx); s[0x5D9B]++;
      }
      gLastEnd.ph = gLastEnd.which == 1 ? 5 : 4; gLastEnd.t = 0;
      return 1; }
    case 4:                                                        // CD/0DA8-0DAE: a wait while `$5D9B`
      if (s[0x5D9B]) return 1;
      gLastEnd.on = 2; return 0;
  }
  return 0;
}
static int battleFleeStageTick(CtBattleHost* h) {
  uint8_t* s = h->mem;
  h->fleeT++;
  int t = h->fleeT;
  // The frame service's walk stepper and part link run under the blocked main loop as under any other (CF/EFAF-EFBA, its
  // own gate `$A013 | $A0FD`; CF/E75C -> CF/F9D3): the segments in flight at the trigger walk on to their ends under the
  // "Ran away" box, until C1/4058 counts `$A0FD` up (the cartridge's forest flee: the post f849, CF:F9CE's feet stepping
  // on to f881, the last segment's end). No new segment starts -- C1/3714 is main-loop work.
  battleMoveStepper(h); battleLinkParts(h);                        // (the frame service's, under the flee's waits)
  if (!h->composeHeld) { battleOamCompose(h); battleOamPosesKeep(h); }   // CF/E778 JSR CF/E83A (the ladder's poses: the main thread's)
  if (h->fleeStage == 1) {
    // The offsets from the post at t 0 (C1/8201 `JSL CD/0021`, `$020D` := 11 EF CE) are the rule's: the box at +2
    // (CD/3E7D x2, then CD/028C-0291; C2/0009's render is NMI-on CPU work, free under the rule), its close at +78, the
    // run-off's C1/895B at +94 and `$A013` at +96 (disasm/notes/battle_flee.md sec. 7).
    if (t == 2)  { s[0xCCEC] = 0x10; s[0xCA24]++; battleFleeTrace(h, "ranaway-open"); }          // CD/028C-0291
    // CD/01B3's waits from its third frame are CD/3E75 (`JSL C1/0012` -> C1/10E3): the menu pass on the frame service's
    // `$993A`, whose `STZ $E5` stops the NMI's `$A4` steps the blocked main loop left running (battleLifelineMsgTick's
    // rule; the cartridge's forest flee: the post f849, $A4 steps f850-f852, C1/10ED f852).
    if (t >= 3 && t < 94 && s[0x993A]) { s[0x993A] = 0; s[0x00E5] = 0; battleMenuPass(h, 0, "frozen"); }
    if (t == 78) { s[0xCCEC] = 0; s[0xCCED] = 0; s[0xCA24]++; battleFleeTrace(h, "ranaway-close"); }   // CD/01FD-0203
    if (t == 94) {
      battleStatusClearEA9D(h);                                        // C1/8207 JSR C1/EA9D
      battleEndTeardown(h);                                        // C1/820A JSR C1/B7F2
      s[0xAE93] = 0x79; s[0xAE91] = 0; s[0xAE92] = 2;              // C1/895B
      s[0xAE94] = 0; s[0xAE95] = 0; s[0xAE96] = 0x80;
      s[0xA0FD]++;                                                 // C1/4058 INC $A0FD
      CtBattlePcLadderWipe(h);                                     // C1/405B JSL CC/F06B
      battleFleeTrace(h, "run-off-dispatch");
    }
    if (t == 95) battleOpen409C(h);                        // C1/409C JSL CC/F102 (after the first C1/007E)
    if (t == 96) battleFleeOpenAction(h);                          // C1/40A6 INC $A013 + CC/F156 + C1/4310
    if (t == 96 + CT_FLEE_FX_ARM) battleFxActionLoad(h, h->mem[0x987C]);   // C1/4833: sheets, CD/0F2C/CD/15D5, frames
  }
  battleAdvanceAction(h);                                          // C1/40B0-40CE: the pose engine, the interpreter, the close
  // The run-off is an action like any other: its loops call the menu pass themselves (C1/10FA at C1/40A3, after the
  // pre-roll's waits and in the script loop's C1/40B6 / C1/40E4), so a request the frame service raises under it is
  // consumed on its frame -- and with `$95D5` = FF from C1/820A's teardown the pass repaints the strip with no chooser:
  // the command menu comes down four frames into the run-off. (From C1/4116 on there is none: menuPassHold.)
  if (h->fleeStage == 1 && t >= 96 && !h->menuPassHold && s[0x993A]) { s[0x993A] = 0; s[0x00E5] = 0; battleMenuPass(h, 0, "frozen"); }
  if (h->fleeStage == 1 && t > 96 && !h->actActive) {
    battleFleeTrace(h, "run-off-end");
    battleModuleTail(h, 3);                                        // C1/8212-821E -> C1/8423
    // C1/845E -> CF/FBE5: the waits until the NMI has stepped $A4 to 3 (battleFbe5Step, as the defeat and the demo):
    // as many frames as $A4's phase asks, not a fixed count. CD/03B4 follows from CF/FCCF's frame (fleeExitT 5).
    h->fleeStage = 0; battleFbe5Begin(h);
    return 0;
  }
  if (h->fleeStage == 2) {
    int e = h->fleeExitT++;
    // CD/03B4 (romdis.py D03B4), in its order: `LDA $CD0C / BEQ / JSR CD/0453`, the effect layer's teardown, only when an
    // effect load put sheets up (CD/0FDD `INC $CD0C`): 21 frames (the four packets, one, fifteen, CD/0E23 + one), and
    // `STZ $CD0C`; then `STZ $CD23`, CD/039E's sound only with $2A1F bit 6 clear (its wait is 15 frames), then CD/0516.
    // CD/0453 runs whole here, not only its frames: the effect's colours 24-31 come back from $CCEE at its t 20
    // (CD/0E23), the shadows at t 5, `$CCEA` clears, so an effect that ended the battle does not leave its palette in
    // the field.
    if (e == 4) { s[0x0900] = 0xFF; h->brkOn = 0; h->handVis = 0; }   // CF/FCC7-FCC9 (then CF/FCCC's wait): entries 0-3 off
    if (e == 5) battleFbe5HpFloor(h);                             // CF/FCCF-FCE4, then FCE9 JSL CD/0006 -> CD/03B4
    // CD/03B4's head: `LDA $2A21 / BPL ->03C1 / LDA $2A1F / AND #BF / STA $2A1F` -- a fight with $2A21 bit 7 gives up
    // $2A1F bit 6 (the field's music kept through the fight) as it ends, so its exit posts CD/039E's fade, waits its
    // fifteen frames and polls the driver's fade count (CD/042B) like any other. battle_exit_fade_poll.md.
    if (e == 5 && (s[0x2A21] & 0x80)) s[0x2A1F] &= 0xBF;
    if (e == 5 && s[0xCD0C]) { h->fxTeardownT = 1; h->fxTeardownLong = 1; h->exitCd0c = 21; }   // CD/03C1-03C6 -> CD/0453
    if (h->exitCd0c && h->fxTeardownT && e >= 5) {
      battleFxTeardownStep(h);                                     //   ($CD0C cleared at its t 4, CD/0463)
      if (!h->fxTeardownLong) h->exitCd0c = 5;                     //   the short arm: CD/0497 at t 4
    }
    if (e == 5 + h->exitCd0c) {                                    // CD/03C9-03D3
      s[0xCD23] = 0;
      if (!(s[0x2A1F] & 0x40)) {
        if (battleSfxPost(h, 0x81, 0x10, 0x00 /* CD/039E */) || !gBattleSndOn)
          if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battlesfx f%d %s id=10 cmd=81 pan=00 (CD/039E)\n", h->frames,
                                                 h->endReason == 1 ? "victory" : h->endReason == 2 ? "defeat" : "flee-exit");
      }
      battleFleeTrace(h, "exit-sound");
    }
    int b = 5 + h->exitCd0c + ((s[0x2A1F] & 0x40) ? 0 : 15);       // CD/0516's frame
    // CD/039E is the post and `LDA #0F / JMP CD/3E3B`: its fifteen waits are CD/3E75's, each the NMI and then `JSL
    // C1/0012` = C1/10E3 -- the menu pass on the request the frame service goes on raising every fourth frame. CF/FBE5's
    // waits before it (CF/FCFB) and CD/0516's after it (CD/3E7D) have none. battle_picture_lags.md.
    if (e > b - 15 && e <= b && !(s[0x2A1F] & 0x40) && s[0x993A]) { s[0x993A] = 0; s[0x00E5] = 0; battleMenuPass(h, 0, "frozen"); }
    if (e == b) s[0xCE16] = 1;                                     // CD/0516-0518 (then CD/3E7D)
    if (e == b + 1) { s[0xCA25] = 0x0C; s[0xCA24]++; }             // CD/051E-0523 (then CD/3E7D)
    if (e == b + 2) { s[0xCA1F] = 0x17; s[0xCA1E] = 0x80; h->hudClosePosted = 1; battleFleeTrace(h, "hud-close-arm"); }   // CD/0529-0530
    if (e > b + 2 && h->hudClosePosted && s[0xCA1E] == 0) {        // CD/03DA-03E1: CD/0534 reports the band shut
      h->hudClosePosted = 0;
      s[0xCA25] = 0x0E; s[0xCA24]++;                               // CD/03E3-03E8
      h->fleeStage = 3; battleFleeTrace(h, "hud-closed");
    }
    return 0;
  }
  if (h->fleeStage == 3) {                                         // CD/03EB's wait, then CD/040D-0412
    if (battleExitLastForm(h)) return 0;                           // CD/03EE-040A
    s[0xCA25] = 0x08; s[0xCA24]++;
    h->fleeStage = 4;                                              // CD/0415 JSR CD/3E7D: the frame's wait
    return 0;
  }
  if (h->fleeStage == 4) {
    // CD/0418-0428 (romdis.py D0418), on the frame after: `$0503 = D1 / $0501 = F4C0` (the exit's NMI D1/F4C0, which the
    // host runs from the next frame on, CtBattleTailFrame), `LDA $BB00 / STA $45` (its INIDISP), then `JSR CD/044A`:
    // `$47 = 1` and a wait. The poll that follows is CtBattleExitPoll's, one per frame.
    s[0x45] = s[0xBB00];
    h->fleeStage = 0; if (h->endReason != 1 && h->endReason != 2) h->endReason = h->exitDemo ? 4 : 3; h->exitDemo = 0; h->exitCd0c = 0;
    battleFleeTrace(h, "module-exit");
    return 1;                                                      // the host: CtBattleExitPoll, then C0/1BE6's chain
  }
  return 0;
}
// CD/042B-0438, one frame after each CD/044A wait (D1/F4C0's NMI has run, CtBattleTailFrame): a fight whose location
// set $2A1F bit 6 (the attract's demos) goes straight on; else the SPC's port 1 (`LDA $002141 / BNE ->0428`) until it
// reads 0 (CD/039E's `81 10 00`, the battle song's fade, counting down), each round another CD/044A wait. Then
// `STZ $2A21` and CD/043E `JSL C0/000B` (the host's C0/1BE6 chain). disasm/notes/battle_exit_fade_poll.md.
int CtBattleExitPoll(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (!(s[0x2A1F] & 0x40) && gBattleSndOn && gBattleSnd.port) {
    int p1 = gBattleSnd.port(gBattleSnd.ctx, 1);
    if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "exitpoll f%d $2141=%02X" CT_BATTLE_NL, h->frames, p1 & 0xFF);   // CD/0432's read
    if (p1) return 0;
  }
  s[0x2A21] = 0;                                                   // CD/0438
  return 1;
}

static int battleBootIntro(const CtBattleHost* h);            // (below, with the boot's band arm)
static void battleOamPrioBefore(const CtBattleHost* h);       // (below, with the mirror)
int CtBattleTick(CtBattleHost* h, int endRequest, int input) {
  CtBattlePictureTables(h, 0);                                  // (a compose that did not hand the page back)
  int r = battleTickBody(h, endRequest, input);
  if (h && h->mem) battleTypeStepAfterPass(h);                 // (a frame that left before its pass: the step all the same)
  if (h && h->mem && gDeathSfxN) battleDeathSfxFlush(h);       // (...and a death's post: this frame's, pass or no pass)
  // The head (below) is the main thread's: it runs before the V-IRQ D1/FE97 of the same NMI-to-NMI interval, so a band the
  // head's flee consumer posts (C1/1099 -> CD/0332 `$CCEC = 10 / INC $CA24`) is installed by that interval's D1/FE4C when
  // `$7C` is even (leg 102's "Can't run away": C1/1099 at line 228, D1/FE6D at line 211 of the next interval).
  if (h && h->mem && h->iterHead) {                            // frame B's tail is done: the next head, unless the tail
    h->iterHead = 0;                                           //   is inside an action (the head then waits for its end)
    // ...not once the fight is over: C1/8133's defeat and C1/817A's victory leave the loop for good (C1/8143 / C1/8186),
    // so no C1/8120 follows them. Note: one more head would flip the iteration parity ($0027) of every later fight, and
    // the turn scanner (C1/82A2) runs on odd iterations only.
    // ...nor once the flee has triggered: C1/81F3 `LDA $99CD / BEQ` falls into the run-away chain C1/81F8-821E, which
    // ends `JMP C1/8423` -- the loop is left there too (leg 62: one head too many per fled fight, $0027's parity flipped).
    if (!h->mem[0xA013] && h->demoDispatchAt < 0 && !r && !battleThinkPending(h) && !h->victoryHold && !h->defeatT
        && !h->fleeTriggered)
      battleIterHead(h);
  }
  battleIrqFrame(h);                                           // D1/FE97, at the bottom of the frame's picture
  // (a frame whose path made no compose of its own -- the boot, a blocked exit, a stalled main thread: the service ran
  //  it all the same, with the state the frame leaves)
  battleOamComposeIfNone(h);
  { static int pt = -1; if (pt < 0) { const char* t = getenv("CT_BATTLE_POSTRACE"); pt = (t && *t) ? 1 : 0; }
    if (pt && h && h->mvInited) {                              // debug: every combatant's live foot ($1D0C/$1D23's
      fprintf(stderr, "bpos f%d", h->frames);                  //   counterpart) at the frame's end, for the oracle's
      for (int c = 0; c < 11; c++) fprintf(stderr, " %02X%02X", BT_LIVEX(h, c) & 0xFF, BT_LIVEY(h, c) & 0xFF);   //   --monitor
      fprintf(stderr, " pose");                                // ...and each enemy's pose: the published $990A,slot (idlePub)
      for (int c = 0; c < 8; c++) fprintf(stderr, " %02X/%02X", BT_IDLEPUB(h, c) & 0xFF,   //   / the action script's (FF none)
                                          (h->ascOn && h->ascPmPose[3 + c] >= 0) ? h->ascPmPose[3 + c] & 0xFF : 0xFF);
      fprintf(stderr, "\n"); } }
  if (h && h->mem) battleShakeTrace(h);                        // the frame's end (the script ran inside the body): --monitor's side
  if (h && h->mem) battleFxObjTrace(h);                        // the effect objects' animation state, the same side
  if (h && h->mem) {
    uint8_t* m = h->mem;
    m[0x99DD] = m[0xAFAB]; m[0x99DE] = m[0xAFAC]; m[0x99DF] = m[0xAFAD];   // C1/8290-829F
    // (The menu pass, C1/10C6 / C1/10FA consuming $993A, runs inside the body, where its loops are: battleMenuPass. The
    //  boot's loops before the first turn never test the request.)
    // The strip's VRAM: the next frame's NMI uploads what this tick posted (battleStripNmiUpload). The images themselves
    // are written only by the menu pass's ROM routines.
    battleStripNmiUpload(h);
    // CT_BATTLE_MEMMON="C861:6,BE89:4,...": the port's side of the oracle's `--monitor 7EC861:6,...` -- the named $7E
    // regions after every tick, one line per frame whose bytes changed (`*` marks the changed regions).
    // CT_BATTLE_FXDUMP="<path>,<frame>": at that tick, write the $7E page (64 KB) then the effect layer's VRAM window
    // (fxBg3Map 0x800 = VRAM $F800.., fxBg3Chr 0x1000 = VRAM $A000..) -- beside an oracle --peek's .wram/.vram.
    { static const char* fd = (const char*)1;
      if (fd == (const char*)1) fd = getenv("CT_BATTLE_FXDUMP");
      if (fd && *fd) {
        const char* comma = strrchr(fd, ',');
        if (comma && atoi(comma + 1) == h->frames) {
          char path[512]; size_t pl = (size_t)(comma - fd); if (pl >= sizeof path) pl = sizeof path - 1;
          memcpy(path, fd, pl); path[pl] = 0;
          FILE* fo = fopen(path, "wb");
          if (fo) { fwrite(m, 1, 0x10000, fo); fwrite(h->fxBg3Map, 1, sizeof h->fxBg3Map, fo);
                    fwrite(h->fxBg3Chr, 1, sizeof h->fxBg3Chr, fo); fclose(fo);
                    fprintf(stderr, "fxdump f%d -> %s\n", h->frames, path); }
        }
      } }
    static const char* mm = (const char*)1;
    if (mm == (const char*)1) mm = getenv("CT_BATTLE_MEMMON");
    if (mm && *mm) {
      static uint8_t prev[0x10000]; static int primed = 0;
      char line[4096]; int n = snprintf(line, sizeof line, "memmon f%d rel=%d", h->frames, h->actActive ? h->frames - h->actStart : -1);
      int changed = !primed;
      for (const char* q = mm; *q && n < (int)sizeof line - 64; ) {
        char* e; long a = strtol(q, &e, 16); long len = 1;
        if (*e == ':') len = strtol(e + 1, &e, 16);
        if (a < 0 || a > 0xFFFF) break;
        if (a + len > 0x10000) len = 0x10000 - a;
        int ch = !primed || memcmp(prev + a, m + a, (size_t)len) != 0;
        changed |= ch;
        n += snprintf(line + n, sizeof line - (size_t)n, "  %04lX=", a);
        for (long i = 0; i < len && n < (int)sizeof line - 8; i++) n += snprintf(line + n, sizeof line - (size_t)n, "%02X", m[a + i]);
        if (ch) n += snprintf(line + n, sizeof line - (size_t)n, "*");
        memcpy(prev + a, m + a, (size_t)len);
        q = e; while (*q == ',') q++;
      }
      primed = 1;
      if (changed) fprintf(stderr, "%s\n", line);
    }
  }
  return r;
}

// The boot's frames (disasm/notes/battle_boot_turns.md sec. 1; oracle_logical_frames.md): C1/0000 one frame after the
// field's D8, C0/1BAB's `JSL C7:0004`, the setup, C1/0038 -> CD/000C -> CD/04FD (the band's arm, the battle-start
// sound #08 the frame before the seed); then the band's 13 frames, C1/3681's 64-frame entrance loop (ended seed + 76),
// C1/8030-8127 and the main loop's first `C1/8120 INC $0027` at seed + 76 + k. Not derived: k, the CPU work of
// C1/8030-8127 (CT_BATTLE_BOOT_CPU takes the 0 of GATO and the 0AD).
#define CT_BATTLE_BOOT_CPU 0      // C1/8030-8127, frames of CPU past the entrance loop: not derived (logical 0/0/1/4)
// Under the rule (NMI-on work never costs frames, see docs/DECISIONS.md, 2026-09-30; CT_ORACLE_NMION_HOLD=0 turns it off
// for measurement): C1/0000's setup CPU (CF/FB97's clear .. CC/EECB) costs nothing, and what is left is the ROM's own
// wait: CC/F058 `INC $98CA`, then CC/F05B waits for $98CA = 4 (the NMI's staged uploads CC/E000, steps 1-3, one an
// NMI), then the #08 post and the seed: 1 + apu + 3 frames. A --battletest fixture (no post priced) moves by 11 frames.
int battleRuleNmiOnHold(void) {
  static int v = -1; if (v < 0) { const char* e = getenv("CT_ORACLE_NMION_HOLD"); v = !(e && *e == '0'); } return v;
}
// The combatants' OAM, as the compose built it and as the NMI uploaded it (disasm/notes/battle_picture_lags.md). The
// frame service runs the walk stepper, the part link, then the compose (CF/E748 `JSR CF/EFAF`, CF/E761 `JSR CF/F9D3`,
// CF/E778 `JSR CF/E83A` behind `$A028`) before the frame's main-loop iteration, and the next NMI ships the mirror
// $0700 (CF/E300-E330): a foot the stepper moves in frame F is on the screen in F + 1, a pose the main loop sets in F
// + 2. The port keeps the fight's state at the compose (battleOamCompose) and hands that copy over at the next NMI
// head (battleOamUpload); CtBattleOamShown gives the picture the uploaded copy, with the host's own "as uploaded"
// members taken from the live host (the afterimage's entries stay the copy's).
static CtBattleHost gOamCmpHost, gOamShownHost;
static uint8_t gOamCmpMem[0x10000], gOamShownMem[0x10000];
static const CtBattleHost* gOamOwner;
static int gOamCmpOn, gOamShownOn, gOamCmpF = -1;
static void battleOamReset(const CtBattleHost* h) { gOamOwner = h; gOamCmpOn = gOamShownOn = 0; gOamCmpF = -1; }
// The cells' OBJ priority (`$99B5 + cmb`, CF/EB1E's `$9930,X | $99A9,X`) is written after the compose in the
// cartridge's frame by both of its writers -- a background program's op 0F (CD/2B5C `LDX $CD00 / STZ $99B5,X`, the
// runner CD/1609) and the anim-script's D9 / DA (the main loop) -- so the page's copy takes the bytes the tick began
// with (battleOamPrioBefore). So does the action gate the compose's per-combatant entry tests before the status icons
// (CF/EDB8-EDC0 `LDA $A013 / BNE / LDA $A0FE / BNE / JMP CF/EE2C`; the main loop's C1:40A9 `INC $A013`): the tick's
// head keeps the two bytes. battle_picture_lags.md.
static uint8_t gOamPrio[11]; static int gOamPrioF = -1; static const CtBattleHost* gOamPrioOwner;
static uint8_t gOamGateA013, gOamGateA0FE;
// ...and the hidden flags `$9FF7,X` the compose reads (CF/EAD7 `LDA $9FEB,X`, the shadow's CF/EA8F, the afterimage's
// CF/E9CB; X = cmb + $0C). Their writers all come after the compose in the cartridge's frame -- a script's ops 29 / 2A
// / 5E / 5D (C1/5844, C1/5879, C1/5D12, C1/5CF1) and the background program's op 80 1B (CD/2A8B, after the NMI's
// line-64 wait CD/09AA; the compose is CD/0997's `JSL C1/000C`) -- so the mirror of a frame holds the flags the frame
// before left. battle_picture_lags.md.
static uint8_t gOamGateHid[11];
static void battleOamPrioBefore(const CtBattleHost* h) {
  memcpy(gOamPrio, h->mem + 0x99B5, sizeof gOamPrio); gOamPrioOwner = h; gOamPrioF = h->frames;
  gOamGateA013 = h->mem[0xA013]; gOamGateA0FE = h->mem[0xA0FE];
  memcpy(gOamGateHid, h->mem + 0x9FF7, sizeof gOamGateHid);
}
static void battleOamCompose(CtBattleHost* h) {                    // CF/E778 JSR CF/E83A (the caller tests `$A028`)
  if (gOamOwner != h) battleOamReset(h);                           // (another host: nothing of it shipped yet)
  gOamCmpHost = *h; memcpy(gOamCmpMem, h->mem, sizeof gOamCmpMem); gOamCmpOn = 1; gOamCmpF = h->frames;
  if (gOamPrioOwner == h && gOamPrioF == h->frames) {
    memcpy(gOamCmpMem + 0x99B5, gOamPrio, sizeof gOamPrio);
    gOamCmpMem[0xA013] = gOamGateA013; gOamCmpMem[0xA0FE] = gOamGateA0FE;   // (CF/EDB8's gate: the frame before's)
    memcpy(gOamCmpMem + 0x9FF7, gOamGateHid, sizeof gOamGateHid);   // (the hidden flags: the frame before's)
  }
}
// battleAdvanceAction is both halves of an action's frame: the service's engines (CF/EC78's feet, the trail, the
// effect objects) and the main loop's script with its pose machine (C1/423A -> C1/42C4, whose C1/4307 `JSR C1/1C4A`
// publishes `$9907,X`). The script's poses are the main loop's, so the mirror of this frame holds the ones the frame
// before left: battleOamPosesBefore keeps them from ahead of the action's step and battleOamPosesKeep puts them back
// into the compose's copy. So is the ground shadow's flag `$A5D8,X` (ops D0 / D1, h->ascShadow; the compose's
// CF/EA8A); the hop's offset `$A4AF` is the service's own (CF/F158-F18B) but for a script's ops C4 / C5.
// battle_picture_lags.md.
static uint8_t gOamPrePub[0x26]; static int gOamPreAscOn; static int gOamPreAscPose[11]; int gOamPreF = -1;
static uint8_t gOamPreShadow[11]; static CtFxPopup gOamPrePopups[CT_BATTLE_FX_POOL]; uint8_t gOamPreX[11], gOamPreY[11];
static int gOamPreLadder[3];
const CtBattleHost* gOamPreOwner;
static void battleOamPosesBefore(const CtBattleHost* h) {
  if (gOamPreOwner == h && gOamPreF == h->frames) return;          // (the frame's first caller: the state its main thread found)
  gOamPreOwner = h;
  memcpy(gOamPrePub, h->mem + 0x9907, sizeof gOamPrePub);          // $9907.. the published poses, $9922.. their deferrals
  gOamPreAscOn = h->ascOn; for (int c = 0; c < 11; c++) gOamPreAscPose[c] = h->ascPmPose[c];
  for (int c = 0; c < 11; c++) gOamPreShadow[c] = (uint8_t)h->ascShadow[c];
  memcpy(gOamPrePopups, h->popups, sizeof gOamPrePopups);
  memcpy(gOamPreX, h->mem + 0x1D0C, 11); memcpy(gOamPreY, h->mem + 0x1D23, 11); gOamPosScript = 0;
  gOamHopScript = 0;                                               // (its pre-step values: taken at the op)
  for (int c = 0; c < 3; c++) gOamPreLadder[c] = h->pcLadderPose[c];   // (the ladder's own copy of what it published)
  gOamPreF = h->frames;
}
static void battleOamPosesKeep(const CtBattleHost* h) {
  if (gOamOwner != h || !gOamCmpOn || gOamPreOwner != h || gOamPreF != h->frames) return;
  memcpy(gOamCmpMem + 0x9907, gOamPrePub, sizeof gOamPrePub);
  gOamCmpHost.ascOn = gOamPreAscOn; for (int c = 0; c < 11; c++) gOamCmpHost.ascPmPose[c] = gOamPreAscPose[c];
  for (int c = 0; c < 11; c++) gOamCmpHost.ascShadow[c] = gOamPreShadow[c];   // D0 / D1: the script's
  for (int c = 0; c < 3; c++) gOamCmpHost.pcLadderPose[c] = gOamPreLadder[c];  // C1/36F6: the entrance / victory ladder's publish
  // The numbers are a frame behind as well, spawn and rise: the script's ShowDamage spawns them (C1/5B3B-5CD4, the main
  // loop) and the animator CF/E781 steps their rows in the staging table `$922E..`, not in the mirror -- a step of
  // row r is on picture r + 3 like a pose (the forest's hit on Crono: `$A3D2` 01 on row f520, the number first on the
  // cartridge's f522 and still there on f523; its bounce on f527-f533; gone on f579).
  memcpy(gOamCmpHost.popups, gOamPrePopups, sizeof gOamPrePopups);
  // ...and the foot a script's teleport writes (ops 19 / 1A / 1B end in C1/561F `STA $1D0C,X / STA $1D23,X`): the main
  // loop's, where a slide's steps are the service's (CF/F13F / CF/F149) and stay the frame's. battle_picture_lags.md.
  for (int c = 0; c < 11; c++)
    if (gOamPosScript & (1 << c)) { gOamCmpMem[0x1D0C + c] = gOamPreX[c]; gOamCmpMem[0x1D23 + c] = gOamPreY[c]; }
  // ...and the offset `$A4AF` a script's op C4 / C5 steps (C1/6F9A: `LDA $A4AF,X / CMP $80 / BEQ / CLC / ADC $81 / STA
  // $A4AF,X`, C1/6FC9 and its target-list twin C1/6FE1): the main loop's too, where a slide's hop is the service's
  // (CF/F158-F18B) and stays the frame's. battle_picture_lags.md.
  for (int c = 0; c < 11; c++)
    if (gOamHopScript & (1 << c)) { gOamCmpHost.ascHopY[c] = gOamPreHop[c]; gOamCmpMem[0xA4AF + c] = (uint8_t)gOamPreHop[c];   // (THE SCRIPT'S HOP)
                                    gOamCmpMem[0xA4A4 + c] = gOamPreHopX[c]; }                                                     // (and op 2B's X)
  // (the hidden flags `$9FF7,X` are the tick head's, battleOamPrioBefore: a script's ops and the runner's op 80 1B alike)
}
static void battleOamComposeIfNone(CtBattleHost* h) {
  if (h && h->mem && !h->composeHeld && !(gOamOwner == h && gOamCmpF == h->frames)) { battleOamCompose(h); battleOamPosesKeep(h); }
}
static void battleOamUpload(const CtBattleHost* h) {               // CF/E300-E330, the NMI's
  if (gOamOwner != h || !gOamCmpOn) return;
  gOamShownHost = gOamCmpHost; memcpy(gOamShownMem, gOamCmpMem, sizeof gOamShownMem); gOamShownOn = 1;
  // (the fade factors the sprites' colours are scaled by -- palK, the page FD/E39C rewrote -- are the copy's own: the
  //  port's compose comes after its objslot service, and CF/E3C0 uploads that page at this NMI)
}
int CtBattleOamShown(const CtBattleHost* live, CtBattleHost* out, const uint8_t** mem) {
  if (!live || !out || !mem || gOamOwner != live || !gOamShownOn) return 0;
  *out = gOamShownHost; out->mem = gOamShownMem; *mem = gOamShownMem;
#define OAM_LIVE(m) memcpy(&out->m, &live->m, sizeof out->m)
  OAM_LIVE(fxWinSel); OAM_LIVE(fxWinTbl); OAM_LIVE(fxCgram);
  OAM_LIVE(fxOamCloud); OAM_LIVE(fxOamCloudHi); OAM_LIVE(fxOamCloudOn);
  OAM_LIVE(objPalShown); OAM_LIVE(shadowAttrShown); OAM_LIVE(fxScriptFlashMask); OAM_LIVE(dissolveStepShown); OAM_LIVE(dissolvePktShown);
  OAM_LIVE(fxObjShown); OAM_LIVE(fxObjMatShown); OAM_LIVE(fxObjGateShown);
  OAM_LIVE(brkOamShown); OAM_LIVE(brkOnShown); OAM_LIVE(handOamShown); OAM_LIVE(handVisShown); OAM_LIVE(handPageShown);
  OAM_LIVE(stripVram); OAM_LIVE(msgStripVram); OAM_LIVE(msgStripLive);
  // The single-victim view of a script's flash (flashTarget / fxFlashPal / flashLeft) is a projection of objPalShown
  // like the mask: as uploaded. Left the copy's, the white outlived the mask by a picture (the forest's Hetake on
  // Crono: `$993C` 08 on row f457 and 0A on row f473, both sides; white on the cartridge's f460-f475, and through
  // the port's f475 where its diagonal ends it on f474). A flash no script owns keeps the copy's timing.
  if (live->ascOwnsFlash || out->ascOwnsFlash) { OAM_LIVE(flashTarget); OAM_LIVE(fxFlashPal); OAM_LIVE(flashLeft); }
#undef OAM_LIVE
  return 1;
}
static int battleBootBandArm(const CtBattleHost* h) {
  if (h->bootPostPending) return 0x7FFF;                           // C1/0000 not reached yet: nothing armed
  int priced = h->bootApuFrames > 0 || h->bootSyncFree;          // (free: the upload cost none, the boot's own frames stay)
  if (battleRuleNmiOnHold()) return priced ? 2 + h->bootApuFrames + 3 + 1 : CT_BHUD_ARM_FRAME - 11;
  return priced ? 1 + h->bootApuFrames + 18 : CT_BHUD_ARM_FRAME;
}
// The frame the boot's main thread is back from the song's upload (CF/FB8E's `JSL CD/0000` returns) and runs on to its
// next wait: the WRAM clears, C1/8000, the stager C1/0023 `JSL CC/E2E4`, C1/0299, C1/283D, CC/ED87. Under the rule it
// is the frame after the upload's last, four before the band's arm (the NMI's step machine `$98CA` reads 1, 2, 3, 4 on
// the frames between). battle_boot.md.
static int battleBootResumeFrame(const CtBattleHost* h) {
  return battleBootBandArm(h) - (battleRuleNmiOnHold() ? 4 : 18);
}
// ...for the picture: the frame the fight's NMI and its frame service begin on (`$7E` = 1, C1/0034's JSL CD/0003) -- the
// band's seed and the compose's first store of the OAM mirror (CF:EB60). Before it the screen keeps the field's OAM.
int CtBattleBootArmFrame(const CtBattleHost* h) { return h ? battleBootBandArm(h) : 0; }
// ...the fight's own NMI installed (D1/F1B0, the module's third tick): until then the field NMI C0/EA63 still runs.
int CtBattleFightNmiOn(const CtBattleHost* h) { return h && battleFightNmiOn(h); }
// ...the frame the boot NMI's step 3 (CC/E1B0: $7E:2D00 x $0C00 to VRAM word $1800) ships the fight's OBJ sheet: the
// step machine ($98CA 1 -> 4, CC/E000) runs one step an NMI from the resume (C1/002D's CC/ED87 spin).
int CtBattleBootSheetFrame(const CtBattleHost* h) { return h ? battleBootResumeFrame(h) + 3 : 0; }
// The strip's NMI upload (disasm/notes/battle_hud_upload_pipeline.md sec. 1): D1/E77C -> CD/0C95 -> CD/088D with the
// fight's NMI (`$7E` = 1 / 2), `$CE0F` = 0 and no Start pause (`$CD02`, CD/08AF): CD/08B4 JSL C1/0009 = JML CF/E300,
// whose CF/E334-E37D DMAs the posted text image x $180 to VRAM $7820, `STZ $A0`, and CF/E37F-E3C0 with the flag
// `$99E2` $00:0B40 x $180 to $7A00. A post of main-loop frame P is on the port's picture of frame P. Rows 0 and 7..8
// keep the boot's image.
static const CtBattleHost* g_stripHost;
static void battleStripNmiUpload(CtBattleHost* h) {
  uint8_t* s = h->mem;
  g_stripHost = h;
  if (h->frames < battleBootBandArm(h)) return;                    // `$7E` = 0: CD/09F1
  if (s[0xCE0F] || s[0xCD02]) return;                              // CD/088D-0890 / CD/08AF-08B2
  if (s[0x00A0]) {                                                 // CF/E334
    int src = s[0x9EF6] | (s[0x9EFC] << 8);                        // bank $00 ($0CC0 / $0E80, the WRAM mirror) or $7E ($A6E1)
    for (int i = 0; i < 0x180; i++) h->stripVram[0x40 + i] = s[(src + i) & 0xFFFF];
    s[0x00A0] = 0;                                                 // CF/E37D
  }
  if (s[0x99E2]) {                                                 // CF/E37F
    memcpy(h->stripVram + CT_BSTRIP_FRAME_OFS, s + 0x0B40, 0x180);
    s[0x99E2] = 0;                                                 // CF/E3C0
  }
}
// The strip at the boot: C1/0023-0027 (`JSL CC/E2E4`, the stager, then `JSR C1/0299`, the rebuild: names, HP, MP, the
// gauges and the enemy names, before any seat is queued), and the boot NMI's step machine (`$98CA`, CC/F058) uploading
// the result: CC/E0AF step 2 ($0CC0 x $780 to $7820 and $7E:81BD x $40 to $7800, row 0), CC/E1B0 step 3 ($0B40 x $180
// to $7A00). Also the stager's party names CC/E5F3-E6B3 (`$2C23 + CC/F846[char]` x 5 into $9403 + 5 x seat; Frog's
// seat x 5 in `$A0FF`, Magus' seat in `$A115` with `INC $A117`), each seat's name through C1/01A9 into $9412 +
// CC/F837[seat] (five codes and the five above them), and FD/B93B-B953: `$99DD,X := $AFAB,X`, `$9F22,X := $AFAB,X`.
static void battleStripBoot(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int seat = 0; seat < 3; seat++) {                           // CC/E5F3-E64B
    uint8_t c = s[0x2980 + seat];
    if (c & 0x80) continue;                                        // CC/E5FE BMI
    c &= 7;
    if (c == 4) { s[0xA0FF] = (uint8_t)seat; s[0xA100] = 0; }      // CC/E604-E606 STX $A0FF
    else if (c == 6) { s[0xA115] = (uint8_t)seat; s[0xA116] = 0; s[0xA117]++; }   // CC/E60B-E612
    int x = bsRom8(ROM_BS_CC(0xF846) + c);                         // CC/E615-E61A
    for (int i = 0; i < 5; i++) s[0x9403 + seat * 5 + i] = s[0x2C23 + x + i];   // CC/E61B-E638
  }
  s[0xA0FF] = (uint8_t)((uint8_t)(s[0xA0FF] << 2) + s[0xA0FF]);    // CC/E64D-E656 (x5, 8-bit)
  for (int seat = 0; seat < 3; seat++) {                           // CC/E659-E6B5
    int y = bsRom8(ROM_BS_CC(0xF83F) + seat);
    for (int i = 0; i < 5; i++) s[0x94A0 + i] = s[0x9403 + y + i];
    s[0x94A5] = 0;
    bsNameRows(s);                                                 // CC/E686 JSR CC/F063
    int d = bsRom8(ROM_BS_CC(0xF837) + seat);
    for (int i = 0; i < 5; i++) s[0x9412 + d + i] = s[0x94A0 + i];
    for (int i = 0; i < 5; i++) s[0x9412 + d + 5 + i] = s[0x94B0 + i];
  }
  for (int seat = 0; seat < 3; seat++) { s[0x99DD + seat] = s[0xAFAB + seat]; s[0x9F22 + seat] = s[0xAFAB + seat]; }   // FD/B93B-B953
  bsRebuild(s);                                                    // C1/0027 JSR C1/0299
  memcpy(h->stripVram, s + 0x81BD, 0x40);                          // CC/E0AF: row 0
  memcpy(h->stripVram + 0x40, s + 0x0CC0, CT_BSTRIP_TEXT_SIZE - 0x40);   //   rows 1..8 (of the $780)
  memcpy(h->stripVram + CT_BSTRIP_FRAME_OFS, s + 0x0B40, 0x180);   // CC/E1B0
}
const uint8_t* CtBattleStripVram(const CtBattleHost* h) { return h ? h->stripVram : NULL; }
// Whether the NMI at the head of the next frame makes its uploads: CD/088D `LDA $7E:CE0F / BEQ` (set: CD/0893, no
// upload), CD/08AF `LDA $CD02 / BNE` (the Start pause), else CD/08B4 `JSL C1/0009` = `JML CF/E300` -- the OAM mirror
// (CF/E300-E330), the strip's image (battleStripNmiUpload). The boot's NMI (`$7E` = 0, CD/09F1) has no such call.
int CtBattleNmiUploads(const CtBattleHost* h) {
  if (!h || !h->mem || h->frames < battleBootBandArm(h)) return 0;
  return !(h->mem[0xCE0F] || h->mem[0xCD02]);
}
const uint8_t* CtBattleStripVramLive(void) { return g_stripHost ? g_stripHost->stripVram : NULL; }
// A WRAM-only fixture has no VRAM: the image is what the NMI would upload from it (the record's source, CF/E338, and
// $0B40, CF/E384), with row 0 from $81BD and rows 7..8 the boot's 2900 (CC/E4DC; the item list's $0E80 is row 8's
// source only at the boot).
void CtBattleStripVramSeed(const uint8_t* mem, uint8_t* out) {
  if (!mem || !out) return;
  memcpy(out, mem + 0x81BD, 0x40);
  int src = mem[0x9EF6] | (mem[0x9EFC] << 8);
  if (src != 0x0CC0 && src != 0xA6E1 && src != 0x0E80) src = 0x0CC0;   // (a record never posted: the command level)
  memcpy(out + 0x40, mem + src, 0x180);
  for (int i = 0x1C0; i < CT_BSTRIP_TEXT_SIZE; i += 2) { out[i] = 0x00; out[i + 1] = 0x29; }
  memcpy(out + CT_BSTRIP_FRAME_OFS, mem + 0x0B40, 0x180);
}
static int battleBootIntro(const CtBattleHost* h) {
  return battleBootBandArm(h) + 76 + CT_BATTLE_BOOT_CPU;
}
// The render layer's clock: field.c draws GATO's pose cursor (ctAnimengPoseIdx, deadStandFrame), the low-HP digits'
// blink (C1/0620's `$A110`, CF/E58A's 12-frame countdown) and the combat-live gate CT_BATTLE_COMBAT_LIVE_F on the
// module's frames, calibrated on the pinned fixture boot (CT_BHUD_ARM_FRAME). When a fixture's pinned boot moves
// (battleBootBandArm) the clock moves with the fight; a boot whose upload is priced (bootApuFrames) keeps the module's
// frames. battle_boot_turns.md.
int CtBattleRenderClock(const CtBattleHost* h) {
  if (!h) return 0;
  if (h->renderFramesAbs || h->bootApuFrames > 0 || h->bootSyncFree || h->bootPostPending) return h->frames;   // (a seed rendered at a chosen frame: no boot ran)
  return h->frames + CT_BHUD_ARM_FRAME - battleBootBandArm(h);
}
// C1/8461, the ATB's handler (C1/B92D[12]), run by the dispatch (battleStatusDispatch) on $B186 bit 0, after the status
// handlers of the same pass, and after a status handler's action when one ran (battleStatusResume).
static void battleTurnHandler12(CtBattleHost* h) {
  uint8_t* s = h->mem;
  // The ready scanner (battle_ai_interp.md sec. 7, C1/847E-84E9): an enemy at ATB 0 sits ready until the cursor pass
  // (C1/82A2 + C1/847E, battleCursorPass12) lands on its entry of the boot-shuffled $B163 turn order, on an odd
  // iteration and at most once. A ready enemy opens an action window at once, independent of any open PC menu, but only
  // if no window is already animating (battle_actionfx.md item 1); battleOpenAction computes the damage now (applied at
  // the strike, battleAdvanceAction), and an enemy never owns $95D5. A lethal strike can kill a PC, so dead seats are
  // purged from the queue before the head is picked.
  int cmbSeen = -1, tookTurn = 0;                                       // (for the C1/860A exit's C1/883D, below)
  h->stSweepAtEnd = 0;
  if (!h->actActive && h->mvPendAtk < 0 && h->scanTotal > 0) {
    int cur = s[0xB185] ? s[0xB185] : s[0xAEC7];                        // C1/847E-8486
    int cmb = s[0xB163 + ((cur - 1) & 0xFF)];                           // C1/8489-848B: the entry at cursor - 1
    cmbSeen = cmb;
    { static int sg = -1; if (sg < 0) { const char* t = getenv("CT_BATTLE_SCANTRACE"); sg = (t && *t) ? 1 : 0; }
      if (sg) fprintf(stderr, "scan f%d cur=%d cmb=%d afab=%02X flag=%02X mode=%d arr=%d act=%d\n", h->frames,
                      cur - 1, cmb, cmb < 11 ? s[0xAFAB + cmb] : 0xEE, cmb < 11 ? s[0xB03A + cmb] : 0xEE,
                      (cmb >= 3 && cmb < 11) ? BT_MVMODE(h, cmb - 3) : -1,
                      (cmb >= 3 && cmb < 11) ? BT_ENARRIVE(h, cmb - 3) : -1, h->actActive); }
    // The PC path (C1/8511): a ready PC's enqueue is scan-timed too. The cursor landing on his $B163 entry sets the $93EE
    // turn latch (pcInTurn) and enqueues (the C1/0003 mode-1 call). Ready is the flag's bit 7 (C1/8511 `LDA $B03A,X /
    // BMI`), which the timer pass sets when the countdown runs out.
    // C1/851B JSL FD/AB30 comes first, for any ready PC (a waiting one included: its `$93EE` test, C1/8541, is after): a
    // berserk or confused PC (+1E bit 2, chaos) takes no command; FD/AB30 draws a target and runs the physical on it,
    // and C1/852A-853E then run C1/B575, C1/BCE1 (the reload) and C1/860A.
    int ready = (cmb >= 0 && cmb < 3 && battleAlive(s, cmb) && (s[0xB03A + cmb] & 0x80));
    if (ready && battleCantActAB30(h, cmb)) {
      tookTurn = 1;
      if (h->stActOpenAt < 0) { battleAtbLoad(s, cmb); battleAtbRearm(s, cmb); }   // (no target drawn: C1/BCE1 at once)
    } else if (ready && !battleQueued(s, cmb) && !h->pcInTurn[cmb]) {
      if (s[0x2989] & 0x20) {                                  // C1/8555 `LDA $2989 / BIT #20 / BEQ`: the demo
        if (!s[0x93EE + cmb * 7]) battleDemoTurn(h);           //   battle's arm (C1/854F's record gate first) --
                                                               //   no enqueue, no chime, C1/B725's commands
      } else {
        s[0x93EE + cmb * 7] = 0x01;                            // C1/8562-8564 `LDA #01 / STA $93EE,X` (C1/1B2B ORs 80: 81,
        battleEnqueue(s, cmb); h->pcInTurn[cmb] = 1;           //   oracle C1:1B2E) -- the $93EE latch (C1/8562-856D)
        // The ready chime (disasm/notes/battle_ui_sfx_sites.md part 1/1.1): C1/856D `LDA #01 / JSR C1/0003` -> C1/0051
        // entry [1] = C1/1B19, the ready-enqueue routine, whose `INC $95DA` (C1/1B3E) falls through into C1/1B41's chime
        // post (`$1E01 = 42 / $1E00 = 19 / $1E02 = 80 / JSL C7/0004`). The enclosing `!battleQueued && !pcInTurn` is
        // C1/854F's `LDA $93EE,X / BNE` edge, and battleEnqueue's own `$A6D9,X != 0xFF -> return` is C1/1B1C's re-entry
        // bail.
        if (battleSfxPost(h, 0x19, 0x42, 0x80) || !gBattleSndOn)
          if (getenv("CT_BATTLE_TRACE"))
            fprintf(stderr, "battlesfx f%d ready-chime seat%d id=42 pan=80 (C1/1B41) A013=%d\n",
                    h->frames, cmb, s[0xA013]);
      }
    }
    if (cmb >= 3 && cmb < 11 && battleAlive(s, cmb) && s[0xAFAB + cmb] == 0) {
      int slot = cmb - 3;
      // The turn gate, C1/84A3-84BD, on the requested mode ($5E0A,X = $5E0D+slot): modes 0, 4, 6 and 0x0A..0x10 take the
      // turn outright; every other mode (1 = approach among them) takes it only once the arrival latch $9826,X
      // ($9829+slot, enArrive) is set; otherwise the scan moves on. Either way the turn's first act is `STZ $9826,X`
      // (C1/84BD).
      int req = BT_MVREQ(h, slot) & 0xFF;
      int proceeds = (req == 0 || req == 4 || req == 6 || (req >= 0x0A && req < 0x11));   // C1/84A6-84B6
      // No mover test: C1/8461-84D6 reads the mode request and the arrival latch, never $98A7.
      if (!proceeds && !BT_ENARRIVE(h, slot)) {                    // C1/84B8 LDA $9826,X / BEQ -> skip the turn
        // not arrived: the scan passes over him (the $9826 gate) -- stays ready
      } else if (BT_ENARRIVE(h, slot) = 0, s[0xB247 + cmb]) {              // STZ $9826 (184BD), then C1/84C0 `LDA $B247,X /
        // BNE ->184EC`: $B247,X = $B24A + slot, the $AF24 its last walk left (C1/B025), 2 when no section of block 1
        // held. The enemy keeps its ready ATB (00) and the scan moves on, every pass, until an eval commits.
      } else {
        int idBefore = s[battleBlock(cmb) + 0];
        tookTurn = 1;                                                    // C1/84D6 JSR C1/8CF9 ... 184E9 JMP C1/860A
        battleOpenAction(h, cmb, 0);
        if (h->actActive) {
          char evbuf[32];
          snprintf(evbuf, sizeof evbuf, "enemy-act id%02X#%d op%02X", idBefore, slot, s[0xAEE3]);
          battleTrace(h, evbuf);
        }
      }
    }
  }
  // C1/8570, a committed PC command's dispatch. Reached from a ready PC's entry that FD/AB30 did not take (C1/854F: in
  // its turn already, or enqueued just now) and from an enemy entry (or the FF one) that did not take its turn while a
  // PC is pending (C1/84EC: `$B188 | $B189 | $B18A` bit 7). `LDA $99D4 / BMI` (the confirm FIFO's head), then C1/B967
  // runs that command: C1/4058's `INC $A0FD` and its two waits, `$A013` rising on the second (battleThinkTick). A PC
  // entry that is not ready leaves by C1/8518 -> C1/860A, no dispatch.
  int pcCmd = 0;
  if (!tookTurn && h->schedN > 0 && !h->actActive && !battleThinkPending(h) && h->mvPendAtk < 0 && cmbSeen >= 0) {
    int pcEntry = (cmbSeen < 3);
    int readyPc = pcEntry && battleAlive(s, cmbSeen) && (s[0xB03A + cmbSeen] & 0x80);
    if ((pcEntry && readyPc) || !pcEntry) {
      // C1/B967 decodes the command on this frame (its checks, the target, the MP, `$AE91-$AE96`, the effect) and only
      // then calls C1/4058 (`INC $A0FD / JSL CC/F06B` and the two waits before C1/40A6's `INC $A013`); a command it drops
      // (C1/B9B8's cancel, C1/C1DD's dropped target, C1/D74F's tech) never reaches C1/4058 and returns into C1/85D1 at once.
      if (h->demoDispatchAt < 0) { h->schedDispatchDelay = 0; battleDispatchScheduled(h); }
      if (h->dispOpenPend || h->demoDispatchAt >= 0) {             // C1/4058: `INC $A0FD / JSL CC/F06B`, its two waits
        h->pcThinkDelay = CT_BATTLE_ENEMY_THINK; battleOpenWipe(h); }
      pcCmd = 1; }
  }
  // C1/860D-8620, the handler's tail: $B186 bit 0 stays set while any PC command record is pending (bit 7 of
  // $B188/$B189/$B18A, copied from $93EE/$93F5/$93FC at C1/8570), so the handler runs again on the next odd
  // iteration whether or not the cursor finds anyone; with none pending it is cleared.
  // C1/860A JSR C1/883D -- reached from a PC entry (C1/8518, C1/853E, the ready path's C1/8592), from an enemy's turn
  // (C1/84E9, after the action C1/8CF9 ran: here, when that action returns -- stSweepAtEnd, battleAdvanceAction), and from
  // an unready enemy entry while a PC turn is pending (C1/84F6 -> C1/8570); an unready enemy with none pending leaves by
  // C1/850E JMP C1/881C without it. (The pass that executes a committed command, C1/85CE, skips it: C1/B967's own C1/B9B8
  // check covers that command, battleDispatchScheduled.)
  { int anyPending = h->pcInTurn[0] || h->pcInTurn[1] || h->pcInTurn[2];
    if (tookTurn && (h->actActive || battleThinkPending(h) || h->mvPendAtk >= 0)) h->stSweepAtEnd = cmbSeen + 1;
    else if ((cmbSeen >= 0 && cmbSeen < 3) || tookTurn || anyPending) battleDisabledSweep883D(h); }
  // C1/860D-8626: when the handler ran an action (the enemy's C1/84D6 JSR C1/8CF9, FD/AB30's forced physical), they come
  // after it (C1/84E9 / C1/853E JMP C1/860A is reached only once the action has returned), so they wait for its close
  // with the C1/883D sweep (stSweepAtEnd, battleH12Tail at the span end). So does the committed command C1/85CE's
  // C1/B967 runs: its C1/85D1 -> C1/860D comes when the command has run (h12TailPc: the command's close, or
  // battleThinkTick when C1/B967 ran no action).
  if (h->stSweepAtEnd) {}
  else if (pcCmd && h->pcThinkDelay > 0) h->h12TailPc = 1;
  else if (pcCmd) battleH12Tail(h, LL_CONT_DISPATCH, -1);        // C1/B967 ran no action: C1/85D1 -> C1/860D at once
  else if (!tookTurn && cmbSeen >= 3 && !(h->pcInTurn[0] || h->pcInTurn[1] || h->pcInTurn[2])
           && !((s[0xB188] | s[0xB189] | s[0xB18A]) & 0x80))
    // An enemy entry that took no turn (gone, ATB not 0, the C1/84B8 arrival gate, $B247) with no PC record pending:
    // C1/84EC-84F6 -> C1/850E JMP C1/881C, the eval only. C1/860D's `$B186 &= FFFE` and C1/8626's sweep are not on that
    // path, so the ATB's bit stays set and the next odd pass runs this handler again on the entry at the cursor - 1
    // ($AEC7 - 1 once the cursor pass has walked off the end).
    battleH12TailRest(h, -1);
  else battleH12Tail(h, LL_CONT_DISPATCH, tookTurn ? -2 : -1);   // (-2: a no-action turn ran its C1/881C already)
}
static int battleTickBody(CtBattleHost* h, int endRequest, int input) {
  int mvDefer = -1;                                               // the frame-B C1/3714 kept for after the menu pass (below)
  if (!h || !h->mem || !h->glb) return 1;
  uint8_t* s = h->mem;
  // No cap of the game's own: the ROM's fight runs until it resolves (a boss grind past 36000 frames, leg 122's Golem
  // Twins, ended here with no victory). A harness may still set one (maxFrames > 0).
  int cap = h->maxFrames > 0 ? h->maxFrames : 0x7FFFFFFF;
  h->frames++;
  battleOamPrioBefore(h);                                        // (the cells' priority as the frame before left it)
  // The rule's frame NMI, as the main thread will find it (battleSndPostJsl): the action frame's line wait CD/09AA (the
  // program's op C1 adds its own, battleFleeProgOp), and the pad latch from the band's arm on ($7E = 1/2).
  gBattleNmiLine = 0; gBattleNmiPad = battleFightNmiOn(h) && h->frames >= battleBootBandArm(h);
  if (!s[0xCD2E] && s[0xA013] && !s[0xA028]) battleNmiWaitLine(0x40);
  // ...and a JSL C7/0004 the SPC kept past the vblank (sndStall, the rule only): this frame's NMI runs its service, the
  // main thread is still inside the JSL, so nothing of it runs (the frame A dispatch, the boot's loops, the turns).
  int sndStalled = 0;
  if (h->sndStall > 0) { h->sndStall--; sndStalled = 1; }
  // ---- The HUD band (battle_hud_band_anim.md). The arm is the battle boot: C1/0038 `JSL CD/000C` -> CD/04FD
  // `LDA #$17 / STA $CA1F / LDA #$FF / STA $CA1E`, and C1/003C-0040 then block on CD/0012 until the 23 steps are done.
  // The arm frame is battleBootBandArm; CtBattleHudRender reads the band out of $CA1E/$CA1F.
  // The battle-start sound comes one frame before the seed: CD/04FD posts `LDA #08 / LDX #0080 / JSR CD/3B71` first and
  // seeds the band after it, and the post's APU handshake carries it over the frame boundary.
  if (h->frames == battleBootBandArm(h) - 1 && !h->hudLiveOpen && s[0xCA1E] == 0) {
    if (battleSfxPost(h, 0x18, 0x08, 0x80) || !gBattleSndOn)
      if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battlesfx f%d battle-start id=08 pan=80 (CD/04FD)\n", h->frames);
  }
  // (the seed itself is the main thread's, after this frame's NMI: below, past battleHudBandFrame)
  const int bandSeed = h->frames == battleBootBandArm(h) && !h->hudLiveOpen && s[0xCA1E] == 0;
  // ---- The $A4 group scheduler (battle_facing_engine.md): CF/E477 `INC $A4 / LDA $A4 / CMP #04 / BNE / STZ $A4`, the
  // tail of the NMI's upload service CF/E3F8-E481 (`LDA $A013 / BNE skip / LDA $E5 / BNE upload`), so it runs on every
  // NMI with no action open and $E5 set -- under the rule once per two-frame iteration, on its frame A. The walk
  // dispatch C1/10A9 is frame A's (battleIterFrameA); the teardown frames hold it, because CD/0453 runs inside the
  // CD/0009 that C1/10A0 calls between the wait and the dispatch.
  h->schedWalk = 0;
  // ...and it does not run before the main loop: the entrance loop's tail C1/3711 is `STZ $E5 / STZ $A4`
  // (battleCombatStart) and nothing sets $E5 again before the first iteration's C1/10C4.
  g_fxTeardownPreNmi = 1; g_fxTdPassDue = 0;                   // (battleFxPalCommit: its t 4 record waits a frame)
  int fxTd = (h->mvInited && h->frames > battleBootIntro(h) && !sndStalled) ? battleFxTeardown(h) : 0;
  g_fxTeardownPreNmi = 0;
  if (h->mvInited && h->frames > battleBootIntro(h)) {
    battleUploadService(h);                                    // the NMI's CF/E3F8, every frame from the main loop on
    if (!sndStalled) h->schedWalk = battleIterFrameA(h, fxTd); // frame A: C1/109D's wait has returned
  }
  battleNmiHead(h);                                            // D1/E7AF + CD/08A4-08F1 (the effect layer's NMI head)
  if (g_fxShadowStageDue) { g_fxShadowStageDue = 0; battleShadowStage(h->mem); }   // (the teardown's CD/048F, above)
  // C0/0409, the tail of the field's staging C0/039B (C0/038F, in C0/024C): `LDX #2000 / LDY #2200 / LDA #01FF / MVN
  // $7E,$7E` -- the whole base page onto the live page, in the iteration that ends at C0/18A4 (tick 1 here), before its
  // C0/00DE steps the colour records. battle_boot.md.
  if (h->frames == 1) memcpy(h->mem + 0x2200, h->mem + 0x2000, 0x200);   // (THE STAGING'S PAGE)
  // The NMI's pad: C2/84D2's decoded held word of the auto-read, then CD/0340's edge latch into $EE/$EF (battlePadLatch).
  static int masha = -1, script = -1, absMode = -1;
  if (masha  < 0) { const char* m = getenv("CT_BATTLE_MASHA");  masha  = (m && *m) ? 1 : 0; }
  if (script < 0) { const char* q = getenv("CT_BATTLE_SCRIPT"); script = (q && *q) ? 1 : 0; }
  // CT_BATTLE_SCRIPT counts from the first post-intro render frame, or with CT_BATTLE_SCRIPT_ABS=1 from the battle's own
  // frame 0, so a harness can replay the cartridge's input frames (field frame - the `battlephase: begins at field fN`).
  if (absMode < 0) { const char* e = getenv("CT_BATTLE_SCRIPT_ABS"); absMode = (e && *e == '1'); }
  battlePadLatch(h, CtJoypadHeldWord(s, battlePadWord(h, script, absMode)));
  // The OAM compose (CF/E8AF) reads $993C as the previous main loop's script left it, and the next NMI uploads what it
  // wrote. It is gated on $A028 (CF/E764 `LDA $A028 / BNE ->E77B` over CF/E775 `DEC $A012` and CF/E778 `JSR CF/E83A`)
  // and runs in CD/0997's `JSL C1/000C` -> CF/E58A, ahead of the runner and CD/09B2's `$A028 := $CD29`: it reads the
  // value the previous frame left, and while it is set (program op DE 01) the OAM shadow keeps what the last compose
  // wrote. battle_picture_lags.md.
  h->composeHeld = h->mem[0xA028];
  if (!h->composeHeld) memcpy(h->objPalCmp, &BT_OBJPAL(h, 0), sizeof h->objPalCmp);
  if (!h->composeHeld) h->shadowAttrCmp = (uint8_t)(h->mem[0xA5E3] | h->mem[0x9F46]);   // CF/EA8A's attribute
  // ...and the always-front flags the same CF/E83A builds its draw list from (CF/E855 `LDA $A5C1,Y / STA $1D39,Y / BEQ`,
  // $A5C1 + object = $A5CD + cmb, after CF/E84A took the sort key from `$1D17,Y`, the foot the movers left this frame).
  // Ops 27/28 write them from the script, so the list sees a write one frame later, while it sorts the feet of its own
  // frame: battle_draw.c battleObjOrder draws the live feet and these flags.
  if (!h->composeHeld) memcpy(h->frontCmp, h->mem + 0xA5CD, sizeof h->frontCmp);
  // ...and the presence bytes it gates each combatant on (CF/E845 `LDA $96E9,Y / BEQ`, Y = $0C + cmb: $96F5 + cmb): a
  // combatant the main loop makes present is in the list of the next frame's compose and on the picture after its
  // upload. battle_picture_lags.md.
  if (!h->composeHeld) memcpy(h->presCmp, h->mem + 0x96F5, sizeof h->presCmp);
  if (!h->composeHeld) { const uint8_t* m = h->mem;                // ...and the effect objects' cells (CF/EDB8-EEEB)
    for (int o = 0; o < 8; o++) {
      h->fxObjCmp[o].on = (uint8_t)(m[0xA1D8 + o] && m[0xA1B0 + o]);   // CF/EDDF `LDA $A1D8,X` + CF/EF13 `LDA $A1B0,X`
      h->fxObjCmp[o].frame = (uint8_t)(m[0xA2C0 + o] & 0x3F);          // CF/EF1B-EF1E
      h->fxObjCmp[o].attr = m[0xAB5F + o];                             // CF/EEF8
      h->fxObjCmp[o].ox = (int16_t)(m[0xA260 + 2 * o] | (m[0xA261 + 2 * o] << 8));   // the record's offsets, as the
      h->fxObjCmp[o].oy = (int16_t)(m[0xA270 + 2 * o] | (m[0xA271 + 2 * o] << 8));   //   previous iteration left them
      h->fxObjCmp[o].x = (int16_t)(((m[0xA240 + 2 * o] | (m[0xA241 + 2 * o] << 8)) + h->fxObjCmp[o].ox) & 0xFFFF);
      h->fxObjCmp[o].y = (int16_t)(((m[0xA250 + 2 * o] | (m[0xA251 + 2 * o] << 8)) + h->fxObjCmp[o].oy) & 0xFFFF);
    }
    memcpy(h->fxObjMatCmp, m + 0xA3DF, sizeof h->fxObjMatCmp);
    h->fxObjGateCmp = (uint8_t)(((!m[0xA3D1] && (m[0xA013] || m[0xA0FE])) ? 1 : 0)      // CF/EDB8-EDCA
                              | ((m[0xA013] && !m[0xA3D1]) ? 2 : 0)); }                  // CF/EDF7-EDFF
  battleHudBandFrame(h);                                       // CD/08F5 + CD/08F8, every frame
  // CD/04FD whole: `LDA #08 / LDX #0080 / JSR CD/3B71` (the post), `JSR CD/3E7D` (a frame's wait), `LDA #17 / STA $CA1F
  // / LDA #FF / STA $CA1E` (the seed), `JSR CD/3E7D`, `RTL`. The seed is written by the main thread when its wait
  // returns -- after that frame's NMI has made its two animator calls on an idle band -- so the animator first meets it
  // in the NEXT frame's NMI (FF -> 01 on the first call, one step on the second). battle_hud_band_anim.md.
  if (bandSeed) { s[0xCA1F] = 0x17; s[0xCA1E] = 0xFF; }        // CD/0507-050F
  // ---- The entrance pose ladder, the last thing the boot does ----
  // C1/0023's boot ends `JSL CD/000C / JSL CD/0012 / BNE ->1003C / JMP C1/34DB`: the entry-fade loop blocks until the
  // band's steps are done, and the fall-through arms the ladder with window 0x30 (C1/34F7 `LDA #30 / STA $5DF1,Y`; per
  // seat on `$A09B,X`: non-zero -> window 0). The copier's loop (the only caller of C1/369A) begins on the frame after
  // the arm and blocks the boot or the end-of-fight code, so it is placed ahead of every gate below. The stepper is the
  // main thread's (C1/3686-3693, publishing through C1/1C66): its pose is in the NEXT frame's mirror
  // (battleOamPosesBefore / battleOamPosesKeep). battle_boot_turns.md.
  if (h->pcLadderLoop > 0) battleOamPosesBefore(h);
  CtBattlePcLadderTick(h);                                     // C1/3686-3693: frame-wait / service / C1/369A
  int cfPass = h->frames >= battleBootBandArm(h);              // the bank-CF frame-service pass, from the band's arm on
  battleDemoAbortFrame(h, cfPass);                             // CF/E6D9-E705: the demo battle's button -> RESET
  if (h->resetReq) return 0;                                   //   ...and nothing after the JML runs (the host reboots)
  battleFleeCounterFrame(h, input, cfPass);                    // CF/E706-E73A: the run-away counter, every pass, !$A013
  if (cfPass) {                                                // the same pass:
    battleRebuildReqFrame(h);                                  //   CF/E73B-E745: $9931 -> the $993A rebuild request
    battlePulseFrame(h);                                       //   CF/E5AA-E5DB: $A4EF -> the bracket's grey
    battleFxPalRotateFrame(h);                                 //   CF/E602: op 6B's rotation, right after it
    // CF/E6AA-E6D3, every pass (both of E5AA's paths reach it, FE607 / FE60F / FE637 / the fall-through): OAM entries
    // 0-3's attribute `LDA $0703 / AND #F1 / ORA $9F46 / STA $0703` (and $0707 / $070B / $070F) -- the palette field
    // follows `$9F46` (op C9's EOR #08 sets palette 5) whatever the four entries hold, the bracket or the hand. The main
    // loop's own writes (C1/1115's bracket, C1/1992's 32 for the hand) come after it in the frame.
    // battle_multitarget_cursor.md.
    for (int k = 0; k < 4; k++) {
      h->brkOam[k].attr = (uint8_t)((h->brkOam[k].attr & 0xF1) | s[0x9F46]);
      h->handOam[k].attr = (uint8_t)((h->handOam[k].attr & 0xF1) | s[0x9F46]);
    }
  }
  battleSysMsgFrame(h);                                        // D1/E7EC + CD/04DF: a posted system box's open and close
  battleIconBuildFrame(h);                                     // CF/EDC0 -> CF/EE2C: the status icons' timer/cursor
  if (!h->mem[0xCD02]) {                                       // CD/0902-0905: a system box's NMI skips both (CD/0907-0921)
    battleScrollFill(h);                                       // CD/0929 JSR CD/06B4: the per-line scroll records, shaken
    battleFxPalCommit(h);                                      // CD/092C JSR CD/0B51 -> CD/0C48: the shake, then staged fade records go live
    battleWindowSideFrame(h);                                  // CD/092F-0972: Y moves the battle windows to the other side
  }
  h->padF8Prev = (uint16_t)(h->mem[0x00F8] | (h->mem[0x00F9] << 8));   // CD/09C6 / CD/091A: the NMI's pad latch, for the next frame
  // The bank-CD frame service's tail, in its order (CD/09AF-09BF): the background-program runner CD/1609, the effect
  // lock D1/F426, the objslot service FD/E39C (JSL FD/FFF7). The runner is gated on $5D9B (a script's op 34) and $CCEA,
  // the lock on $CFFF (ops 2D/2E, program op E6); the objslot records tick every frame of every fight.
  // CD/099B-09AC: during an action ($CD2E == 0, $A013 != 0, $A028 == 0) the NMI waits for line 64 (CD/3B82) before the
  // service below, and under the rule its writes land on line 64 (see docs/DECISIONS.md, 2026-09-30): the lines above
  // keep the per-line tables as they stand here, and the compositor reads this copy for them.
  if (battleFightNmiOn(h) && h->frames >= battleBootBandArm(h) && !h->mem[0xCD02])   // (the service CD/088D: `$7E` 1 / 2)
    battleLastFormNmi(h->mem);                                 // CD/0973-0985
  { static int on = -1; if (on < 0) { const char* e = getenv("CT_ORACLE_LINE64"); on = !(e && *e == '0'); }
    gBattleFxCutN = 0; gBattleLineAt = 0; gBattleLineCutOn = on;
    if (on && !h->mem[0xCD2E] && h->mem[0xA013] && !h->mem[0xA028]) battleLineCut(h, 0x40); }   // CD/09AA `LDA #40`
  battleFleeProgramFrame(h);                                   // (op C1 cuts again: battleFleeProgOp)
  gBattleLineCutOn = 0;
  h->mem[0xA028] = h->mem[0xCD29];                             // CD/09B2 `LDA $CD29 / STA $A028` (program op DE)
  battleFxPalClamp(h);                                         // CD/09B8 JSR CD/0B1E
  battleObjSlotPark(h);
  if (h->frames != 2) battleObjSlotFrame(h);                   // (tick 1: C0/00DE's FD/E39C; tick 2 runs none, battleNmiTail)
  if (battleFightNmiOn(h) && !h->mem[0xCD02] && !h->mem[0x0524]) { h->mem[0xCDC9]--; if (h->mem[0xCDC9] & 0x80) h->mem[0xCDC9] = 0x0D; }   // CD/09C3 JSR CD/0ADE
  battleNmiTail(h);                                            // D1/E7DE-E7EA: $7C++
  if (g_fxTdTailDue) { g_fxTdTailDue = 0; battleFxTeardownTail(h->mem); }   // (the teardown's CD/0497-04A1, above)
  battleBgSwapFrame(h);                                        // CD/04C7 (the main thread, after the NMI)
  // (THE STAGER'S PALETTES) The boot's main thread goes on from the song's upload after this frame's NMI -- the colour
  // records above have stepped -- and its stager and CC/ED87 run before the next wait: battleBootPalettes.
  if (h->frames == battleBootResumeFrame(h)) battleBootPalettes(h);
  // C1/003C-0042: `JSL CD/0012 / BNE ->003C / JMP C1/34DB`, and CD/0012 is `JMP CD/0534` = `LDA $CA1F / BEQ / LDA #01`:
  // the boot waits on the band's step count, which the last open step zeroes; $CA1E only clears on the animator's next
  // call (CD/05BC), a frame later.
  { int band = h->mem[0xCA1F];
    if (!h->pcEntranceArmed && h->pcBandPrev && !band) {         // the BNE's exit edge
      h->pcEntranceArmed = 1;
      CtBattlePcLadderArm(h, 0x30, 0);                           // C1/0042 JMP C1/34DB
    }
    h->pcBandPrev = band; }
  // (A) debug/instant-end has absolute priority (F8 / DEBUGEND / cap -> C1/8357).
  int end = 0;
  if (endRequest) end = 1;
  if (h->debugEndAfter >= 0 && h->frames >= h->debugEndAfter) end = 1;
  if (h->frames >= cap) {
    fprintf(stderr, "[battle] frame cap (%d) reached with no resolution -- forcing C1/8357 exit\n", cap);
    end = 1;
  }
  if (end) { debugEnd(h); h->endReason = 0; battleTrace(h, "end-debug"); battleModuleTail(h, 2); return 1; }   // C1/83AB -> 8443
  // Under the rule the main thread may still be inside a `JSL C7/0004` the SPC kept past this vblank (battleSndPostJsl):
  // only the frame service above ran. (Its writes after the JSL were made on the posting frame: the port's iteration is
  // not split at the JSL.)
  if (sndStalled && h->frames > battleBootIntro(h)) return 0;
  // C1/81EC-821E is a blocking sequence: from the trigger to the module exit the ROM's main loop is inside it (its waits
  // run only the frame service above), so nothing of the turn machinery below runs until it hands back.
  if (h->fleeStage) return battleFleeStageTick(h);
  { int r = battleExitFbe5Tick(h); if (r >= 0) return r; }        // CF/FBE5-FCE9 (the defeat, the demo), then CD/03B4
  if (h->defeatT) return battleDefeatStageTick(h);               // C1/813F-8164, the same: blocking
  // ...and the same while the dead-flag sweep waits in CD/01B3 for a lifeline revive's message (battleLifelineMsgTick):
  // only the frame service above and C1/10E3's menu pass run. On its last frame the sweep goes on and, when the iteration
  // was its caller (C1/8130), the iteration with it -- from C1/8133 on, below.
  if (h->llMsgT >= 0) {
    int r = battleLifelineMsgTick(h, ((input & CT_BIN_AH) != 0) || masha);
    if (r != 2) return 0;
    h->iterHead = 1;                                           // (this frame is the iteration's, its head closes it)
    goto iterAfterSweep;
  }
  // (B) the intro: combat has not started, and the HUD shows the enemy-name phase with empty ATB bars (CtBattleBegin).
  //     At the intro boundary the combat-start reset runs once (battleCombatStart), and combat begins on the next tick.
  if (h->frames < battleBootIntro(h)) return 0;
  if (h->frames == battleBootIntro(h)) {
    // The main loop's start (C1/8030-8127: the shuffles, the AI init C1/8C09, the demo arm C1/80EB, then `C1/8120 INC
    // $0027` and the first idle tick). The battle-start sound is the band's (above).
    battleCombatStart(h); battleIterHead(h); return 0;           // ...and the first head: C1/8121, C1/1076-1099
  }

  // The input is the NMI's latch above ($EE/$EF), taken by the menu pass (battleMenuPass): C1/10FA in the action loops
  // (the freeze below), C1/10C6 in the idle loop's frame B. wasFrozen = $A013 at the frame's top, before
  // battleAdvanceAction can clear it at a span end: that frame is still the action loop's.
  int wasFrozen = s[0xA013];
  if (!wasFrozen) h->menuPassHold = 0;                          // (the action tail's no-pass stretch ends with $A013)

  // ===== Action feedback (battle_actionfx.md item 1 and part 2): the action window (skeleton offset, strike apply,
  // popup, flash, window-end reload) and the popups/flash advance every render frame, ahead of the logic-tick gate below:
  // the dossier's timings are in render frames, independent of the scheduler's cadence.
  if (h->demoOpenAt == h->frames) { s[0xA0FD]++; CtBattlePcLadderWipe(h); }   // C1/4058-405B (battleCommitDemoTech)
  if (h->demoOpenAt >= 0 && h->frames == h->demoOpenAt + 1) s[0x00E5] = 0;   // C1/4062 STZ $E5, after C1/405F's wait
  if (h->demoDispatchAt == h->frames) {                             // C1/40A6: the command opens now, not a queue
    h->demoOpenAt = h->demoDispatchAt = -1;                         //   latency later -- battleDispatchScheduled
    h->schedDispatchDelay = 0; battleDispatchScheduled(h);          //   with its delay already spent, and C1/40A6
    battleDispatchOpen(h);                                          //   at once (the waits were the demo's own)
  }
  // A status timer's action 7F (battleStatusActStage): C1/4058's second frame (`STZ $E5`, C1/4062, and CC/F102's latch
  // clobber, C1/409C), then C1/40A6 on the third.
  if (h->stActOpenAt >= 0 && h->frames == h->stActOpenAt - 1) { s[0x00E5] = 0; battleOpen409C(h); }
  if (h->stActOpenAt >= 0 && h->frames == h->stActOpenAt) {
    h->stActOpenAt = -1;
    if (h->stActKind == 1) battleForcedPhysicalOpen(h);            // FD/AB30's physical (C1/BFAA -> C1/AC57)
    else battleStatusActOpen(h);                                   // a status timer's action 7F (C1/895B)
    h->stActKind = 0;
  }
  battleOamPosesBefore(h);                                         // (the action's script is the main loop's: below)
  if (gScriptSfxN) battleScriptSfxFlush(h);                        // (a frame that left before its pass)
  if (gDeathSfxN) battleDeathSfxFlush(h);
  gScriptSfxDefer = wasFrozen ? 1 : 0;                             // an action's frame: the script's sounds after C1/10FA
  battleAdvanceAction(h);
  if (!wasFrozen) battleScriptSfxFlush(h);
  if (!battleDeathHold(h)) {
    battleReactiveCounterTick(h, 1);   // the close's counter loop, before C1/881C's scan (below)
    // C1/881C -> C1/AC75 -> CF/FE20: the deaths with no routine, after the loop -- after each counter's whole action
    // (C1/8780 `JSR C1/8CF9` plays it), not at its decode (`$A0AB` by CF/FE30, `$AEB3` by CF/FE33).
    // battle_counter_gating.md.
    if (!battleCounterPhase(h))                                   // (the counters' actions over: C1/881C)
      for (int c = 3; c < 11; c++)
        if (gDeathScanPend[c]) { gDeathScanPend[c] = 0; battleDeathScanStores(h, c); }
  }
  battleAdvanceDissolves(h);   // battle_dissolve.md part 2: the dying enemy's corpse dither-clears (paced per render
                                //   frame like the popups). Runs first of the simulation ticks because it owns the
                                //   death freeze below.
  // The death-routine freeze (battle_death_dissolve_order.md addendum): while a corpse is still running its routine the
  // ROM holds the battle's whole simulation -- the enemy walk, the deferred think dispatch and the reactive counter
  // stall with the ATB; the dissolve and the action-window FX go on.
  // The idle tick's walk (C1/10A9 -> C1/2D9F) visits the $A4 group on a dispatch frame, but not while the demo's C1/B967
  // is between its turn and C1/40A6. The NMI's stepper comes first (a frame is its NMI, then the main loop's iteration
  // up to the next wait), so the walk dispatch finds the feet this frame's CF/F978 wrote; a PC's re-aim reads them
  // (C1/2F54 -> C1/2986 and C1/0222 over $1D0C / $1D23). battle_facing_engine.md.
  if (!wasFrozen) battleMoveStepper(h);                            // CF/EFAF: the NMI's, whatever the main loop is doing
  battleLinkParts(h);                                              // CF/E75C -> CF/F9D3, every frame
  // ...and the compose, the service's last step (CF/E778 JSR CF/E83A): everything above this line is the service's in
  // the ROM too -- the action's engines CF/EC78 / CF/ECC2 / CF/E781 (battleAdvanceAction), the stepper, the link --
  // and what follows is the main loop's iteration, whose poses the next frame's compose reads.
  if (!h->composeHeld) { battleOamCompose(h); battleOamPosesKeep(h); }   // CF/E778 JSR CF/E83A: the service's last step
  if (h->schedWalk && !battleDeathHold(h) && h->demoDispatchAt < 0) battleWalkDispatch(h);
  // C1/106E-1099 is the main loop's iteration head: it runs in the same frame as the previous iteration's tail, after
  // that frame's service (the INC) and its walk dispatch, before `JSR C1/007E` waits for the next NMI (the port's marker
  // is schedWalk). The stall also holds while the main loop's CD/0009 is inside the effect teardown: C1/3714 runs from
  // the idle state (C1/10B5 / C1/10DC), behind it.
  // The idle loop's two frames call C1/3714 at different places: frame A after the walk dispatch (C1/10A9 -> C1/10B5),
  // frame B AFTER the menu pass (C1/10C4 INC $E5, C1/10C6-10DA, then C1/10DC), which can confirm a command ($99E0 back
  // to 0, C1/3714's own `LDA $99E0 / BNE`). So a frame that will be a frame B (iterPh odd now) keeps its C1/3714 for
  // after the menu pass; every return before that runs it where it stood (mvDefer). `handlers` is read here, before the
  // confirm. battle_loop.md.
#define BT_MV_FLUSH() do { if (mvDefer >= 0) { battleMoveTick(h, mvDefer); mvDefer = -1; } } while (0)
  if (!battleDeathHold(h) && !fxTd) {
    if (!wasFrozen && !h->victoryHold) {  // (the victory is C1/8186's blocking chain: no idle tick, no C1/3714)
                               // (the action's last frame: the NMI's CF/F978 saw $A013 = 1; inside it, $A0FD (C1/4058)
                               //   stops the walkers and a turn inside its handler the C1/3714 pass)
      int mvHandlers = !battleThinkPending(h);
      if (h->iterPh & 1) mvDefer = mvHandlers;                     // frame B: C1/10DC, after the menu pass (below)
      else battleMoveTick(h, mvHandlers);   // battle_enemy_move_target.md sec. A: advance any enemy walk (approach /
                                //   return), paced per render frame, self-gated outside the action span ($A013 == 0).
                                //   Fires the deferred walk-in dispatch on arrival; inert until a walk is armed.
    }
    battleThinkTick(h);        // battle_pacing_v2.md fix B: drain the enemy think handshake (arrival/ready -> window
                                //   open); fires battleArrive on expiry.
    battleReactiveCounterTick(h, 0); // battle_counter_gating.md fix C: drain and dispatch the reactive when-hit counter
                                //   (attack-B, ~4f after a qualifying hit, cond-1F gated); inert when none is armed.
  }

  // ===== Victory celebration and handoff (sec. K), paced per render frame (the $993A clock is not the victory clock),
  //       so advanced before the freeze/tick gates. victoryHold counts render frames since the win; the handoff after
  //       the A-dismiss then ends the battle (return 1 -> fieldBattleFinish). The scheduler stays frozen throughout
  //       (the tick-gated victory check returns 0 while victoryHold != 0), so step G cannot re-enter victory.
  if (h->victoryHold > 0) h->victoryHold++;                    // celebration/handoff elapsed real frames
  // battle_end_ui_teardown.md (1): the target hand closes the moment the eligible-target set empties, a general rule
  // (C1/1561 re-runs the C1/1F79 builder every tick). It runs on the render frame, ahead of both the $A013-freeze return
  // and the logic-tick gate, because the killing blow lands at a span end inside the acting PC's freeze (while another
  // PC holds the cursor) and because once victoryHold is set step F never runs again.
  battleTargetSetRevalidate(h);
  // battle_end_ui_teardown.md (2): the queue/command-menu teardown (C1/1BAA x3 + the C1/35A3 $95D5 force). The ROM
  // reaches it from the victory scan (C1/8167 -> C1/8186 -> C1/356D) and runs it at once; the gap between the $AF02
  // delist and the teardown is the scan waiting for the dying enemy's death routine (CD/0043's 43 frames,
  // battleAdvanceDissolves), which the death-routine freeze models. So the gap depends on the enemy: an enemy whose
  // death stands instead of dissolving (GATO, battle_death_dissolve_gate.md) freezes nothing.
  if (h->victoryHold > 1 && !h->endTeardownDone) battleVictoryTeardownFrame(h);   // V+1..V+3 (V's is step G's)
  if (h->handoffLeft > 0 && battleFbe5Step(h)) {               // CF/FBE5's waits done: CF/FCE9 JSL CD/0006 -> CD/03B4
    h->handoffLeft = 0;
    battleTrace(h, "victory-handoff");
    // CD/03B4 is one routine for every exit, and the victory takes all of it (the run-off's machine below, stage 2/3):
    // CD/03C1 the effect teardown CD/0453 when $CD0C, CD/03C9 `STZ $CD23 / JSR CD/039E` (the sound, then fifteen
    // waits), CD/0516 (`$CE16 = 1`, a wait, `$CA25 = 0C`, a wait, the 23-step close), the band's poll, `$CA25 = 0E`,
    // `$CA25 = 08`, the APU handshake.
    h->fleeStage = 2; h->fleeExitT = 5; h->exitCd0c = 0;         // e == 5: CD/03B4's first frame (CF/FCCF's)
    BT_MV_FLUSH(); return battleFleeStageTick(h);
  }
  // The results message machine (CD/01B3), paced per render frame here beside victoryHold, because CD/3E75 spins on the
  // NMI's $CA20 and not on the $993A logic tick. The dwell's A gate is the ROM's held copy ($00F8 bit 7, CD/01F2
  // `LDA $F8 / BPL`), not an edge: this frame's $F8 as CD/0348 latched it into $CC99 (battlePadLatch), whatever drives
  // the pad. CT_BATTLE_MASHA counts as held (a continuous masher; its toggle is tick-level).
  if (h->victoryHold > 0) battleResultsTick(h, (s[0xCC99] & 0x80) != 0 || masha);

  // ===== $A013 action freeze (battle_loop.md addendum sec. E-H and part 2). While an action animates ($A013 = 1) the
  // ROM's action routine C1/4090 owns the frame: CF/E745 does not run, $993A is never produced and the battle tick
  // C1/10E3 (`LDA $993A / BEQ`) never fires -- the whole post-intro scheduler freezes, in Active and Wait mode alike.
  // Only the scheduler: the action loops call the menu pass themselves (C1/10FA from the pre-roll's C1/4943 x8, C1/40A3,
  // the script loop's C1/40B6 and the $5D9B wait's C1/40E4), so a request raised in an action frame is consumed on that
  // frame; from C1/4116 on (the close's CC/F06B, C1/305C, the waits at C1/414B / 41B4 / 41B7) there is none and a
  // request waits for the idle loop's frame B. A confirm made here is queued; the dispatch runs it after.
  if (wasFrozen) {
    if (!h->menuPassHold && s[0x993A]) {                         // C1/10FA
      s[0x993A] = 0; s[0x00E5] = 0;
      // ...at C1/40B6, before this frame's tracks: it reads the feet of the tracks' entry (gPassFeet).
      uint8_t now[22]; int pre = gPassFeetHost == h && gPassFeetFrame == h->frames;
      if (pre) { memcpy(now, s + 0x1D0C, 11); memcpy(now + 11, s + 0x1D23, 11);
                 memcpy(s + 0x1D0C, gPassFeet, 11); memcpy(s + 0x1D23, gPassFeet + 11, 11); }
      battleMenuPass(h, 0, "frozen");
      if (pre) { memcpy(s + 0x1D0C, now, 11); memcpy(s + 0x1D23, now + 11, 11); }
    }
    battleTypeStepAfterPass(h);                                  // 11110 `JSL CD0009`: the step, after the pass
    battleScriptSfxFlush(h);                                     // ...and the script goes on: its sound ops (above)
    battleDeathSfxFlush(h);                                      // ...and CD/0043's post, after its wait's pass
    if (!s[0xA013]) {                                           // C1/41BA STZ $A013 ran this frame: the handler returns,
      h->iterPh = 0; s[0x00E5] = 0;                             //   the next head runs here ($E5 still C1/4062's 0)
      // ...into a status timer's handler, whose dispatch loop (C1/8339 INX) goes on with the next arrays and the ATB's
      // C1/8461 in the same frame; the head waits if one of them opened an action of its own. (While the handler's tail
      // sweep is stopped on a lifeline revive, nothing returns yet: battleLifelineResume runs the head.)
      if (h->llSeat >= 0) { /* inside C1/B223 */ }
      else if (h->demoPass && h->schedN == 0) battleDemoEnd(h);  // the demo's pass returns: C1/85D1 -> C1/83AE (G0)
      // (While C1/B762's scan runs the handler stands ahead of C1/8640: its counter loop and C1/881C are still to come, so
      // the action's return into C1/8120 is too -- ONE head, after the last counter's end. battle_counter_gating.md.)
      else if (h->stResumeX < 0) { if (!battleCounterPhase(h) && !gEarlyScan) battleIterHead(h); }   // (a counter the action provoked
                                                                  //   plays first: C1/881C, then the head -- below)
      else {
        battleStatusResume(h);
        if (!s[0xA013] && !battleThinkPending(h) && h->demoDispatchAt < 0) battleIterHead(h);
      }
    }
    BT_MV_FLUSH(); return 0;
  }  // sec. C.3: wasFrozen (frame-top), not live s[0xA013]: it owns the span-end frame's confirm

  // ===== The death-routine freeze (disasm/notes/battle_death_dissolve_order.md addendum). While any corpse is still
  //       running its death routine the ROM's whole battle tick is held: $993A is not produced, so the ATB, the
  //       scheduler, the dispatch and the end check all stall, the same shape as the $A013 freeze above with a
  //       different owner. It is per death, not per kill event: the tick resumes the frame after the last $96F5
  //       clears. dissolveRunning is held while corpses are queued (battleAdvanceDissolves), so this one test covers
  //       the whole sequence, and the victory entry lands where the ROM's scan does. The render-frame work above goes on.
  if (battleDeathHold(h)) { BT_MV_FLUSH(); return 0; }
  // ...and the same hold while the demo's C1/B967 is on its way to C1/40A6 (battleCommitDemoTech): the main loop that
  // would run the next pass is the caller of that call. The logic-tick accumulator holds, as in the freeze above.
  if (h->demoDispatchAt >= 0) { BT_MV_FLUSH(); return 0; }
  // ...and while the main loop's CD/0009 is inside the effect teardown CD/0453 (battleFxTeardown): no iteration at all.
  if (fxTd) {
    if (g_fxTdPassDue && s[0x993A]) { s[0x993A] = 0; s[0x00E5] = 0; battleMenuPass(h, 0, "frozen"); }   // CD/3E78 -> C1/10E3
    g_fxTdPassDue = 0;
    BT_MV_FLUSH(); return 0;
  }

  // ===== The iteration gate. On a frame with no iteration the post-intro scheduler is frozen (the ROM's `LDA $993A /
  //       BEQ` skip) and the HUD holds the previous state; h->frames still advances, so the render-frame clocks go on.
  if (s[0xA013] || battleThinkPending(h)) { BT_MV_FLUSH(); return 0; }             // the handler is inside C1/4058 / C1/4090: no iteration
  if (h->msgHoldEndF == h->frames) { BT_MV_FLUSH(); return 0; }                    // ...or its message box returned this frame (the head ran)
  // The victory is a blocking chain (C1/8186 #08 -> C1/356D's copier -> C1/83BB -> FD/AD17's messages -> C1/83F9 ->
  // CF/FBE5): no idle tick runs in it; its $E5 is the copier's (C1/369A) and then CF/FBE5's.
  if (h->victoryHold) { BT_MV_FLUSH(); return 0; }
  h->iterPh++;
  if (h->iterPh & 1) { s[0x00E5] = 0; BT_MV_FLUSH(); return 0; }               // frame A ends: C1/10BB STZ $E5 / C1/10BD's wait
  s[0x00E5]++;                                                  // frame B: C1/10C4 INC $E5, then the tail below
  h->iterHead = 1;                                              //   ...and the next head closes the frame (CtBattleTick)

  // ===== The victory sequence. Once combat is won (step G below set victoryHold) the surviving PCs hold the victory
  //       pose (field.c battleEndPoseRender) and the battle stays running (return 0) while the render-frame machinery
  //       above runs the ROM's sequence: the 3+64+7 hold (CT_BATTLE_VICTORY_CELEBRATE), battleResultsTick walking the
  //       reward lines (CD/01B3), then the handoff (return 1 -> fieldBattleFinish). None of it is input-gated: C1/356D
  //       reads no joypad and CD/01B3 only lets a held A cut the dwell (battle_results_box_timing.md trap 1). A bare
  //       debug end (step A) skips the sequence. The scheduler (steps C0..G) is frozen throughout.
  if (h->victoryHold) { BT_MV_FLUSH(); return 0; }
  // C1/10C6-10DA, the idle loop's menu pass: frame B, right after C1/10C4 INC $E5, before C1/8130's sweep and the
  // timers (C1/8129 `JSR C1/0003` runs the iteration first). Consumes the $993A the NMI raised, on this frame or on the
  // frame A before it, then `STZ $EE`.
  if (s[0x993A]) { s[0x993A] = 0; battleMenuPass(h, masha, "live"); s[0x00EE] = 0; }
  battleDeathSfxFlush(h);                                        // (CD/0043's post, after the frame's pass)
  BT_MV_FLUSH();                                                // C1/10DC JSR C1/3714 / C1/10DF JSR C1/283D (frame B)
#undef BT_MV_FLUSH

  // (C0) The Wait-mode freeze (battle_atbmode.md part 2, ROM C1/1167 -> C1/81CA): $99E0 = $99E1 while a PC Tech/Item
  // submenu is open ($95DB in {1,2}), else 0; while $99E0 != 0 the whole pass below is skipped, cursors included.
  // (C) The iteration's timers and cursors (battleTimerPass / battleCursorPass12, C1/8130-8311). The parity the cursor
  // pass tests is the one `C1/8121 INC $0027` wrote at this iteration's head. The ATB counts on its flag; a dead
  // combatant stops because its flag is 0 (C1/B2BB, by the dead-flag sweep C1/8130 JSR C1/B223 on every iteration).
  // Before it, C1/812C JSL FD/ACFD: the delta slots $B328..$B3AB := 0 at every iteration, so what a status handler
  // stages below (C1/EBF8) is all C1/EC7F finds. battle_loop.md.
  memset(s + 0xB328, 0, 0x84);
  // (A fallen PC with a lifeline is revived inside this sweep: its action and message run first, and the iteration goes
  //  on from here when they are done: battleLifelineMsgTick's last frame jumps back to iterAfterSweep.)
  if (battleDeadFlagSweep(h, 0, LL_CONT_ITER)) return 0;
 iterAfterSweep:
  // The end tests come right after the sweep (C1/8130 JSR C1/B223, then C1/8133 the defeat and C1/8167-818B the
  // victory), before C1/8195's status flags and the timer pass with its turn scanner (C1/8461): a turn that kills its
  // own actor (op 0A, C1/9CB3) opens its death action first, and only the iteration after it ends reaches the victory.
  // (G) end check each tick (C1/817A victory / C1/813F defeat).
  int anyEnemy = 0, anyPc = 0;
  for (int slot = 0; slot < 8; slot++)
    if (s[0xAF02 + slot] != 0xFF && !(s[0xAF15 + slot] & 0x40)) anyEnemy = 1;   // skip $AF15 bit6 hidden
  for (int seat = 0; seat < 3; seat++)
    if (!(s[0x2980 + seat] & 0x80) && !(s[0x5E2D + seat * 0x80 + 0x1D] & 0x80)) anyPc = 1;
  // The defeat is tested first (C1/8133 `LDA $24 / BEQ -> 8167`, then C1/8167's enemy scan): a fight where the last PC
  // and the last enemy fall together is a defeat.
  // Defeat (C1/813F -> $7F01EC = 1): C1/8143 `JSR C1/B7F2` tears the command UI down too, dispatching C1/1BAA for
  // seats 0/1/2 as the victory path does (battle_end_ui_teardown.md (2)), at once, with no death-routine wait.
  if (!anyPc) {                                                 // C1/8133 `LDA $24 / BEQ`
    battleStatusClearEA9D(h);                                     // C1/8137 JSR C1/EA9D
    h->glb[0x1EC] = 1; h->endReason = 2;                          // C1/813D-8142 `STA $7F01EC` (1)
    battleEndTeardown(h);                                         // C1/8143 JSR C1/B7F2
    s[0xA10E] = 1;                                                // C1/8146-814B
    h->defeatT = 1;                                               // the sequence's frames (battleDefeatStageTick)
    battleTrace(h, "defeat");
    return 0;
  }
  if (!anyEnemy) {                                            // victory (C1/817A -> $7F01EC = 0): enter the hold
    h->glb[0x1EC] = 0; h->endReason = 1;
    s[0xA5A9] = 0xFF;                                         // C1/817E-8183
    battleStatusClearEA9D(h);                                 // C1/8183 JSR C1/EA9D
    // C1/8186 #08 -> C1/356D opens with `JSL CD0009` (CD/04AA), before any wait: when no program is to be taken down
    // (CD/04B5-04C2: `$CE11` = 0, `$CCEA` != 0 and `$A013` = 0 would enter CD/0453 first) it reaches CD/04DB `JSR
    // CD/04DF`, one more typewriter step after the main loop's own this frame. battle_message_window.md.
    if (s[0xCD05] && !(!s[0xCE11] && s[0xCCEA] && !s[0xA013])) battleTypewriterStep(h);
    s[0xA0FE]++;                                              // C1/356D: INC $A0FE (C1:3574)
    for (int x = 7; x >= 0; x--) BT_MVACTIVE(h, x) = 0;       // C1/3574-357B `LDX #0007 / STZ $98A7,X / DEX / BPL`: every
                                                              //   segment in flight ends -- the NMI's stepper has nothing left
    // C1/357D-3587 `LDX #0002 / STX $94 / JSR C1/30B6 / DEC $94 / BPL`: the three seats' icon arms cleared and, for
    // each, its OBJ palette row put back from the base page ($2100 -> $2300, 26 bytes), which ends a status colour cycle
    // (CF/E7D7: Slow, Haste, Protect, Magic Wall) with the fight; the field keeps those words after the ack.
    for (int seat = 2; seat >= 0; seat--) battleIconClear(h, seat);
    // battle_end.md T1: enter the celebration hold rather than end at once. Any open action window (the killing swing)
    // is closed so the PC snaps to the victory pose; the killing-blow popup keeps aging out.
    h->victoryHold = 1;
    // C1/8186 `LDA #08 / JSR C1/0003` -> C1/0051[8] -> C1/356D, the victory stager. After the `JSL CD0009 / INC $A0FE /
    // STZ $98A7,X x8 / JSR C1/30B6 x3` above come three per-seat queue removals, each followed by a whole rendered frame
    // (`STZ $A1 / JSR C1/1BAA / JSR C1/007E`, `INC $A1` x2), and only then C1/35A1's `$95D5 = FF`, the C1/0C2D repaint
    // and the ladder's arm (window +0x28): battleVictoryTeardownFrame. Seat 0's removal is this frame's.
    battleVictoryTeardownFrame(h);
    battleBuildResults(h);                                     // battle_results_window.md sec. V2: the reward line sequence
    h->actActive = 0; h->actAttacker = -1; h->actTarget = -1; s[0xA013] = 0;   // ($A013 already 0 past the freeze gate)
    h->fxAtkPal = -1; h->fxAtkPose = -1; h->fxFlashPal = -1; h->flashTarget = -1; h->flashLeft = 0;
    h->fxKnockTarget = -1; h->fxEnemyRearup = 0;
    battleTrace(h, "victory"); return 0;                     // hold: render victory poses, dismiss on the A-edge above
  }
  // C1/8195-81C8: C1/B093 (the low-HP bit) + C1/B0B6 (the status flags' bit 0, sleep's ATB stop, lock, chaos, stop),
  // after the sweep and the end tests, before the Wait gate: they run on every iteration (battleStatusFlagsPass).
  battleStatusFlagsPass(h);
  // C1/81EC-81F6: `LDA $2989 / BIT #20 / BNE skip / LDA $99CD / BEQ skip` -> the flee end (battleFleeStageTick). The
  // trigger frame itself: `$7F01EC = 0` (C1/81F8), FD/AA98 (every enemy block's +$1D := $80), and the "Ran away!" post
  // CD/01B3 with id 8 (D1:EE99[8] = FF, no sound; the table $020D/E/F = CE:EF11; CD/025E's `$020C / STZ $CCED / STZ
  // $02A1 / STZ $0214`; CD/027C-027F `LDA #40 / STA $0213`). The window preset follows in the stage machine.
  // It runs before the timers (C1/81CA `LDA $99E0 / BEQ ->81EC`, the flee test, then C1/8221 ($AF25), C1/8231 the timer
  // pass, C1/8313 the turns), so a turn the timers would start on the trigger's iteration is never dispatched.
  if (!s[0x99E0] && !(s[0x2989] & 0x20) && s[0x99CD] && !h->fleeTriggered) {
    h->fleeTriggered = 1; battleFleeTrace(h, "flee-trigger");
    h->glb[0x1EC] = 0;                                              // C1/81F8-81FA
    for (int slot = 0; slot < 8; slot++) s[ENEMY_BLOCK(slot) + 0x1D] = 0x80;   // FD/AA98-AAAC
    { long rl = 0; const uint8_t* rom = CtBattleRom(&rl);           // CD/01B6-01CF
      s[0x020D] = 0x11; s[0x020E] = 0xEF; s[0x020F] = 0xCE;
      int snd = (rom && rl > (long)(ROM_FLEE_MSG_SND_TBL + 8)) ? CtRomByte(rom, 0x400000L, (long)(ROM_FLEE_MSG_SND_TBL + 8)) : 0xFF;
      if (snd != 0xFF) battleSfxPost(h, 0x18, (uint8_t)snd, 0x80); }
    s[0x020C] = 0x08; s[0xCCED] = 0; s[0x02A1] = 0; s[0x0214] = 0;  // CD/025E-0272
    s[0x0210] = 0x00; s[0x0211] = 0xB4; s[0x0212] = 0x7E;           // CD/0267-026F
    memset(s + 0xB400, 0, 0x400);                                   // CD/0275 JSR CD/0239
    battleMsgVwfBegin(h);                                           // CD/0278 JSL C2/0003
    battleMsgVwfRun(h, 0x40);                                       // CD/027C -> CD/027F: `STA $0213 / JSL C2/0009`
    h->fleeStage = 1; h->fleeT = 0;
    battleFleeTrace(h, "ranaway-post");
    return 0;
  }
  if (!s[0x99E0]) {                                              // C1/81CA LDA $99E0 / BEQ ->81EC
    battleTimerPass(s);                                          // C1/8231-828E, all thirteen arrays
    if (s[0x0027] & 1) {                                         // C1/82A2 / C1/8313: odd iterations only
      battleCursorPass(s);                                       // C1/82A2-8311, all thirteen arrays
      battleStatusDispatch(h, 0);                                // C1/8313-8340: the status handlers, then C1/8461
    }
  }
  battleRemoveDead(h);                                        // Target 2(a): drop dead PCs from queue+FIFO (Q2)
  // (battle_queue_death.md Q1, the hand re-resolving off a dead target, is the non-empty branch of
  //  battleTargetSetRevalidate, run every render frame above.)
  // (E) The PC turn is the ready scanner's (C1/8511, battleTurnHandler12): the cursor's $B163 walk sets the $93EE latch
  //     and enqueues (battle_atb_reload.md sec. D, battle_status_pipeline.md sec. 5b).
  // (F) No new turn dispatches while any window animates (battle_actionfx.md item 1: $95D5 reads FF through the whole
  //     action span); the head PC stays queued until the window closes (battleAdvanceAction).
  if (!h->actActive) {
    // (F) The chooser between passes: the command row's $95DB = 0. The keys are the menu pass's (battleMenuPass, C1/10C6
    //     above, before the timers, as C1/8129 runs the iteration first); `$95D5` is that pass's C1/0C4E rebuild's
    //     (battleMenuPassHead), not a per-frame copy of the queue head.
    int cur = battleQueueHead(s);
    if (cur >= 0 && !h->techOpen && !h->itemOpen) s[0x95DB] = 0;
  }
  // (F.5) The committed PC command is dispatched by the handler (C1/8461 -> C1/8570, battleTurnHandler12) on an odd
  // pass, then C1/4058's two waits (battleThinkTick).
  // (G0) The demo pass returns: its tail C1/83AE is `LDA $2989 / BIT #20 / BNE ->83B8` where every other fight `JMP
  // C1/8120`s. The demo ends instead: C1/83B8 JSR C1/B3D2 (each present, unhidden enemy slot's staging record +7 = `AND
  // #40 / ORA #40`) and C1/83D2's second bit-5 test skips to the common exit C1/8423 -- no kill, no victory, no rewards.
  // The max-HP words come back from $B316/$B318/$B31A at C1/83BB-83CF and C1/8425-8434 (battleMaxHpRestore).
  if (h->demoPass && !h->actActive && h->schedN == 0) { battleDemoEnd(h); return 0; }
  return 0;
}

// Synchronous convenience (headless): Begin, then a Tick loop. Input comes from the CT_BATTLE_MASHA / CT_BATTLE_SCRIPT
// env hooks read inside CtBattleTick. With no hook and no debug end, a stalled battle ends on the cap.
int CtBattleRun(CtBattleHost* h) {
  if (!h || !h->mem || !h->glb) return 0;
  CtBattleBegin(h);
  for (;;) {
    int req = h->frame ? h->frame(h->ctx) : 0;
    int done = CtBattleTick(h, req, 0);
    // Under the rule (the sink's frameSpc, installed only then) a headless fight runs inside one host frame, but its SPC
    // runs a frame per battle frame like the game's: the slice after the tick, as the host loop runs it.
    if (gBattleSndOn && gBattleSnd.frameSpc) gBattleSnd.frameSpc(gBattleSnd.ctx);
    if (done) break;
  }
  return h->glb[0x1EC];
}
