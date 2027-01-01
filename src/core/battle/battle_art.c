// battle_art.c - a fight's art read from the ROM and the staged memory: sheets, poses, cells, palettes, the status icon.
#include "battle_ram.h"
#include "romview.h"
#include <stdlib.h>
#include <string.h>
#include "lz.h"          // ct_lz_decompress: the CT LZ, used for the enemy sprite sheet (battle_sheet_decomp.md)
#include "rom_verify.h"
#include "rom_census.h"
#include "battle_core_priv.h"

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
    const char* tries[2] = { getenv("CT_ROM"), CT_ROM_FILE };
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

const uint8_t* CtBattleFieldEnemyRecs(void) {
  return gRom ? CtRomPtr(gRom, gRomLen, ROM_FIELD_RECS, 256 * 10) : NULL;   // (the table: CT_ASSET_TABLE)
}

// ---------------------------------------------------------------- Enemy sheet
// Enemy `gfxid`'s compressed sheet: E4:F600[id*10 + 0] = the sheet index -> E4:2000[idx*3] = a 24-bit pointer to the LZ
// data (battle_sheet_decomp.md). Returns the HiROM file offset, or -1 (no ROM, entry out of range).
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
    if (!hit && (mem[BR_COMBATANT_BLOCK + 2 + (uint32_t)cmb * 0x80u] & 0x01) && !mem[BR_EQUIP_STOLEN + cmb]) {   // C1/302C-303A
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

// CF/EE60-EE8F: the record the OAM builder draws for an armed icon, CC/F6D4[$A4D0,X + $A4DB,X * 4] (the
// handler's group offset plus the builder's 4-step cursor). Returns 0 when there is nothing to draw: the icon
// is not armed ($A48E), or $A4DB still holds the arm's $FF (the build pass runs before the main loop's arm in
// a frame, so an icon armed this frame is first drawn the next).
int CtBattleStatusIconLive(const uint8_t* mem, int cmb, int* dx, int* dy, int* tile, int* pal) {
  if (!gRom || !mem || cmb < 0 || cmb > 10) return 0;
  if (!mem[BR_STATUS_ICON_ARMED + cmb]) return 0;
  int cur = mem[BR_STATUS_ICON_FRAME + cmb];
  if (cur > 3) return 0;
  uint32_t r = ROM_STATUS_ICON_TBL + (uint32_t)mem[BR_STATUS_ICON_GROUP + cmb] + (uint32_t)cur * 4u;
  if ((long)(r + 4) > gRomLen) return 0;
  if (dx)   *dx   = (int)(int8_t)CtRomByte(gRom, 0x400000L, (long)(r));
  if (dy)   *dy   = (int)(int8_t)CtRomByte(gRom, 0x400000L, (long)(r + 1));
  if (tile) *tile = 0x100 | CtRomByte(gRom, 0x400000L, (long)(r + 2));
  if (pal)  *pal  = ((CtRomByte(gRom, 0x400000L, (long)(r + 3)) | mem[BR_OBJ_PRIORITY_BASE]) >> 1) & 7;      // FEE88 ORA $A5E3 (0x30: priority bits only)
  return 1;
}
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
    case 0x00: case 0x01: a = ROM_HAND_TILES_TOP + (name - 0x00) * 32; break;
    case 0x10: case 0x11: a = ROM_HAND_TILES_BOTTOM + (name - 0x10) * 32; break;
    case 0x02: case 0x03: a = (long)ROM_BATTLE_SHADOW_TILE + (name - 0x02) * 32; break;
    case 0x06: case 0x07: a = ROM_BRACKET_TILES + (name - 0x06) * 32; break;
    case 0x12: case 0x13: a = ROM_BLANK_UI_TILES + (name - 0x12) * 32; break;
    case 0x16: case 0x17: a = ROM_BLANK_UI_TILES + (name - 0x16) * 32; break;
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
// The icon's 4bpp tile data, mirroring CtBattlePcSheetTile's shape; vramTile is the full 0x1xx name. The ground shadow
// (CF/EA8A): one 16x16 OAM entry, name $02, attribute $A5E3 | $9F46; names $02/$03 match D1/5E82, palette 1's colours
// 13-15 are the boot's copy CC/E6D5. battle_sprite_zorder.md, "Source notes".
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
// A pose's record: C1/1C89-1C9B adds pose x stride to the 16-bit address alone (`REP #21 / LDA $1C78,X / ADC $A9 / STA $BA`; the
// bank `$BC` is $1C7A's own), so a pose past the end wraps inside the bank: pose FF of id DC is E3:0770.
static uint32_t poseRecAt(long base, int pose, int stride) {
  return (uint32_t)((((base >> 16) - 0xC0) << 16) | ((base + (long)pose * stride) & 0xFFFF));
}
// Without the ROM only the player's tables are here, and a record none of them holds reads as zeros: the piece is not drawn,
// and one line says which. (Of the enemies, pose FF of ids CE and F4 alone: docs/ROM.md, "To go in with the next change of the data".)
static int poseRecHere(uint32_t fl, int len, int id, int pose) {
  if ((long)fl + len > gRomLen) return 0;
  if (!gRomEmpty || (CtRomViewHas((long)fl) && CtRomViewHas((long)fl + len - 1))) return 1;
  static uint8_t said[0x107][32];
  if (id >= 0 && id < 0x107 && !(said[id][(pose & 0xFF) >> 3] & (1 << (pose & 7)))) {
    said[id][(pose & 0xFF) >> 3] |= (uint8_t)(1 << (pose & 7));
    fprintf(stderr, "battle: pose %02X of %02X is not in the player's data: not drawn\n", pose & 0xFF, id);
  }
  return 0;
}
int CtBattlePcE3Rec(int charId, int idx, uint16_t cw[16], int8_t pos[8]) {
  long e3;
  if (!CtBattlePcPoseStage(charId, &e3, 0, 0, 0, 0)) return 0;
  uint32_t fl = poseRecAt(e3, idx, 0x28);
  if (!poseRecHere(fl, 0x28, charId, idx)) return 0;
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
  return mem && cmb >= 0 && cmb < 11 && mem[BR_SHEET_PTR + 2 + cmb * 3] >= 0xC0;
}
const uint8_t* CtBattleCmbRawSheetTile(const uint8_t* mem, int cmb, int src) {
  if (!gRom || src <= 0 || !CtBattleCmbSheetRaw(mem, cmb)) return NULL;
  long fl = (((long)mem[BR_SHEET_PTR + 2 + cmb * 3] - 0xC0) << 16) | ((long)mem[BR_SHEET_PTR + 1 + cmb * 3] << 8) | mem[BR_SHEET_PTR + cmb * 3];
  fl += (long)src * 0x20;
  if (fl + 0x20 > gRomLen) return NULL;
  return CtRomPtr(gRom, gRomLen, fl, 0x20);
}
int CtBattleEnemyE3Rec(int id, int idx, int type, uint16_t cw[96], int8_t pos[48]) {
  CtEnemyPoseStage st;
  if (!CtBattleEnemyPoseStage(id, &st)) return 0;
  // Staged rec +7 & 7 -> $967C (CC/EA70-EA75); C1/1C69 `LDA $967C,X / ASL / LDA $CCF40A,X` reads the record
  // stride: CC:F40A = 0028 0050 0078 00F0 for types 0..3 = 4/8/12/24 cells * 10 bytes.
  if (type < 0 || type > 3 || (long)(ROM_POSE_RECORD_STRIDE + type * 2 + 1) >= gRomLen) return 0;
  int rs = CtRomByte(gRom, 0x400000L, (long)(ROM_POSE_RECORD_STRIDE + type * 2)) | (CtRomByte(gRom, 0x400000L, (long)(ROM_POSE_RECORD_STRIDE + type * 2 + 1)) << 8);
  int ncell = rs / 10;                                            // record = [ncell*4 words][ncell dx,dy]
  if (ncell > 24) return 0;                                       // (the caller's buffers hold 24 cells)
  uint32_t fl = poseRecAt(st.e3base, idx, rs);
  if (!poseRecHere(fl, rs, id, idx)) return 0;
  for (int i = 0; i < ncell * 4; i++) cw[i] = (uint16_t)(CtRomByte(gRom, 0x400000L, (long)(fl + i * 2)) | (CtRomByte(gRom, 0x400000L, (long)(fl + i * 2 + 1)) << 8));
  for (int i = 0; i < ncell * 2; i++) pos[i] = (int8_t)CtRomByte(gRom, 0x400000L, (long)(fl + (uint32_t)(ncell * 8) + i));
  return ncell;
}
// A combatant's cells, for every record type: the gather C1/1C4A-1F3C (rows at CC:F941 / CC:F3B6; type 2 outside
// combatant 3 takes layout 5, C1/1CA9-1CB8), the upload CF/E414 (CC:F957 -> CC:F967) and the names CF/EB94 (CC:F84D,
// CC:FAF3). A cell this combatant never wrote returns word 0; one past the 44 entries is dropped. battle_enemy_cells.md.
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
// The NMI's OBJ uploads, for the picture's VRAM image of the fight's OBJ tiles (the host): CF/E3F8 ships group `group`
// (`$A4`, cmb -1), CF/E481 the one combatant `cmb` (group -1); a corpse's dissolve ends (group -2, cmb); CD/3ED2 ships an
// effect OBJ sheet from `$7E:2D00` to VRAM word `cmb` (group -3, battleFxObjSheetPack); the boot NMI's step `cmb` (1, 2) of
// CC/E000 ships the UI's OBJ tiles (group -4); CD/3ED2 has shipped a corpse's dither levels (group -5: `cmb` = the
// combatant | the levels shipped whole << 8 | the next level's packets shipped << 16). NULL: nobody keeps the image.
void (*g_ctBattleObjUploadHook)(const uint8_t* mem, int group, int cmb) = NULL;
// A combatant's gathers (C1/1C4A past its C1/1C60 equality test): the boot's (C1/34BA), an anim script's (C1/4307), the
// walks' (C1/2F10 / C1/345D) -- counted, so the picture knows when a dissolved corpse's mirror was built again.
uint32_t gGatherGen[11];
uint32_t CtBattleGatherGen(int cmb) { return (cmb >= 0 && cmb < 11) ? gGatherGen[cmb] : 0; }
// A corpse's dissolve region: CE:F17C[cmb] (its VRAM word) and CE:F156[type] (the bytes a level ships, CD/00D4-00ED).
int CtBattleDissolveRegion(int cmb, int type, int* vramWord, int* bytes) {
  if (!gRom || cmb < 0 || cmb >= 11 || (long)(ROM_DISSOLVE_VRAM + 0x24) > gRomLen) return 0;
  *vramWord = CtRomByte(gRom, 0x400000L, (long)(ROM_DISSOLVE_VRAM + cmb * 2)) | (CtRomByte(gRom, 0x400000L, (long)(0x0EF17D + cmb * 2)) << 8);
  *bytes = CtRomByte(gRom, 0x400000L, (long)(ROM_DISSOLVE_BYTES + (type & 7) * 2)) | (CtRomByte(gRom, 0x400000L, (long)(0x0EF157 + (type & 7) * 2)) << 8);
  return 1;
}
// Run k (0-7) of CF/E3F8's table: group k & 3's first (k < 4) or second run -- its VRAM word (CC:F967[k]) and its byte
// count (CC:F977[k]; 0 = no run, CF/E45B). Returns 0 when unreadable.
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
