// obj_load.c - an object loaded: its record, its sheet, its palette and its tiles' slot.
#include "rom_tables.h"
#include "romview.h"     // the ROM's small tables from ct_assets.dat (CT_ASSET_TABLE)
#include "draw_list.h"   // whose each OAM entry is, recorded at the copy
#include "bank7f_ram.h"
#include "field_vm.h"   // the field's work-RAM bytes by name (P1)
#include "battle_ram.h"
#include "field_ram.h"
#include "menu_ram.h"
#include "world_ram.h"
#include "lz.h"          // ct_lz_decompress = the ported JSL C3/0002 the object loader calls
#include "move_priv.h"

// ---- C0/4557 + C0/4590: the object loader's WRAM-field half (disasm/notes/object_loader.md) ----
// It fills the tables the C0/CAD9 tree reads, walking the sprite id's 5-byte descriptor through four bank-$E4 pointer
// tables whose bases C0/0BB0-0C0E load from $E4:FFE0 into $AF / $B2 / $B5 / $B8 ($E4:2000 / 2300 / 2600 / 2800).
// Descriptors live at $E4:F000; records 0..6 are the seven PCs, so the NPC path indexes from $E4:F023 = $F000 + 7*5.

// `[$dp],Y` on one of the four base pointers: a 24-bit add that can carry out of the base bank.
int ctLoaderTbl(const uint8_t* r, const uint8_t* rom, int romLen, int dp, int y, int wide) {
  int base = ((r[FV_DIRECT_PAGE + dp + 2] & 0xFF) << 16) | r[FV_DIRECT_PAGE + dp] | (r[FV_DIRECT_PAGE + dp + 1] << 8);
  int lo = romRead24Flat(r, rom, romLen, base + y);
  return wide ? (lo | (romRead24Flat(r, rom, romLen, base + y + 1) << 8)) : lo;
}

// C0/4639-4663 and C0/4686-46AE: the same three-way store, once per arm. LDA $73 / CMP #01 / BMI / BEQ is a signed
// compare, so the $29C8 arm is ($73 - 1) & $80, which $73 = $81 takes as well as $73 = 0.
static void ctLoaderPartySlot(uint8_t* r, int cur) {
  int p = r[FV_OP82_LOAD_COUNT];
  int dst = (((p - 1) & 0x80) != 0) ? 0x29C8 : (p == 1 ? 0x29D4 : 0x29E0);
  r[dst] = (uint8_t)cur; r[dst + 1] = (uint8_t)(cur >> 8);
}

// The descriptor walk, shared by the NPC loader (C0/45A3-4620), the PC loader (C0/449B-4518) and op 0x83 (C0/46E4).
// The record base and the stride are the only parameters: $E4:F023 for NPCs, $E4:F000 for PCs, $E4:F600 (stride 10)
// for op 0x83. Returns the record's flat ROM offset (the NPC tail's dedup key). object_loader.md.
int ctLoaderWalk(uint8_t* r, const uint8_t* rom, int romLen, int idx, int id, int recBase,
                        int stride) {
  int bf = (id * stride) & 0xFFFF;                         // 4595 LDA #05 (op 0x82) / 46E4 LDA #0A
  int rec = recBase + bf;                                  // $E4:F023 (NPC) or $E4:F000 (PC)
  r[FV_LOADER_REC_OFFSET] = (uint8_t)bf; r[FV_LOADER_REC_OFFSET + 1] = (uint8_t)(bf >> 8); // 45A3 LDX $4216 / 45A6 STX $BF (16-bit)

  int f1 = (romLen > rec + 1) ? MR(rec + 1) : 0;          // 45A8 $E4F024,X
  // 45B1 STA $D9 is 16-bit after 45AE AND #00FF, so $01DA is zeroed. $01BF/$01C0, $01D9/$01DA and $01E3 are all C0/4590
  // writes to the shared direct page.
  PUT16(r, TMP_TABLE_ENTRY, f1);
  int y1 = f1 * 3;                                         // 45B3-45B6: *3 (a 3-byte pointer table)
  int a1 = ctLoaderTbl(r, rom, romLen, 0xB2, y1, 1);       // 45B9 LDA [$B2],Y -- the 16-bit address
  r[FV_OBJ_ASM_ADDR + idx] = (uint8_t)a1; r[FV_OBJ_ASM_ADDR + 1 + idx] = (uint8_t)(a1 >> 8);
  r[FV_OBJ_ASM_BANK + idx] = (uint8_t)ctLoaderTbl(r, rom, romLen, 0xB2, y1 + 2, 0);   // 45C4: the bank

  int f2 = (romLen > rec + 2) ? MR(rec + 2) : 0;          // 45CB $E4F025,X
  int v2 = (f2 * 0x18) & 0xFFFF;                           // 45D2 LDA #18 -> $4216
  r[FV_OBJ_PAL_OFFSET + idx] = (uint8_t)v2; r[FV_OBJ_PAL_OFFSET + 1 + idx] = (uint8_t)(v2 >> 8);       // 45E5 (16-bit)

  int f3 = (romLen > rec + 3) ? MR(rec + 3) : 0;          // 45EC $E4F026,X
  int y3 = f3 * 2;                                         // 45F5 ASL A -- a word table
  int w0 = ctLoaderTbl(r, rom, romLen, 0xB5, y3, 1);       // 45F9/45FE: [$B5],Y and [$B5],Y+2
  int w1 = ctLoaderTbl(r, rom, romLen, 0xB5, y3 + 2, 1);
  int d = ((w1 - w0) & 0xFFFF) >> 2;                       // 45FD-4601: (next - this) >> 2, a
  r[FV_OBJ_ANIM_FACING_STRIDE + idx] = (uint8_t)d; r[FV_OBJ_ANIM_FACING_STRIDE + 1 + idx] = (uint8_t)(d >> 8);         //   difference, not a
  r[FV_OBJ_ANIM_SEQ_BASE + idx] = (uint8_t)w0; r[FV_OBJ_ANIM_SEQ_BASE + 1 + idx] = (uint8_t)(w0 >> 8);       //   table value
  int w2 = ctLoaderTbl(r, rom, romLen, 0xB8, y3, 1);       // 460C LDA [$B8],Y
  r[FV_OBJ_ANIM_DUR_BASE + idx] = (uint8_t)w2; r[FV_OBJ_ANIM_DUR_BASE + 1 + idx] = (uint8_t)(w2 >> 8);

  r[FV_OBJ_CLASS + idx] = (uint8_t)((romLen > rec + 4) ? MR(rec + 4) : 0);        // 4615: the class byte
  return rec;
}

int ctObjLoadS(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int idx, int ip, int state) {
  // C0/4557, the shared prologue.
  r[FV_OBJ_STATE + idx] = (uint8_t)state;                        // 4559: 4 = NPC (4590), 5 = enemy (46E1)
  ip = (ip + 1) & 0xFFFF;                                  // 455C INY
  int id = script[ip];                                     // 455E LDA $7F2001,X -- the script byte
  r[FV_OBJ_LOAD_ID + idx] = (uint8_t)id;                           // 4564
  r[FV_OBJ_GFX_ADDR + idx] = r[FV_SPRITE_HEAP_CURSOR];                             // 456C LDA $71 / STA $1280,X (16-bit) --
  r[FV_OBJ_GFX_ADDR + 1 + idx] = r[FV_SPRITE_HEAP_CURSOR + 1];                             //   the graphics staging address
  r[FV_OBJ_PRIO + idx] = 0x20; r[FV_OBJ_PRIO + 1 + idx] = 0x20;          // 4571 LDA #2020 / STA $0C00,X
  r[FV_OBJ_GFX_BANK + idx] = 0x7F;                                  // 4579: the graphics bank
  r[FV_OBJ_FACING + idx] = 0x01;                                  // 457E: facing
  r[FV_OBJ_ANIM_MODE + idx] = 0x00; r[FV_OBJ_ANIM_PHASE + idx] = 0x00;          // 4583 / 4588
  ip = (ip + 1) & 0xFFFF;                                  // 458D INY
  // C0/4590, the descriptor walk. 459A STY $C7 (16-bit) keeps the only copy of the advanced IP: Y is clobbered from
  // 45B8 on and both exits reload LDX $C7 (4667 / 46DB).
  r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);
  r[FV_OBJ_SOLID + idx] = 0x01;                                  // 459E
  int rec = ctLoaderWalk(r, rom, romLen, idx, id, ROM_NPC_SPRITE_RECS, 5);   // C0/45A3-4620

  // C0/5C90, the per-scene graphics dedup. $0920[0..15] holds the sprite ids loaded this scene and $0930[0..15] the
  // owner's $6D. A hit returns the owner with carry set and the caller copies its $1280 (4631); a miss claims the
  // first $FF slot, records id and owner and returns carry clear, and the caller queues a decompression and advances
  // the cursor.
  int e3 = (romLen > rec) ? MR(rec) : 0;                  // 4620 $E4F023,X
  r[TMP_SPRITE_ID] = (uint8_t)e3;                          // 4624 STA $E3 -- DP is $0100, so $01E3
  int k;
  for (k = 0; k < 16; k++) if (r[FV_GFX_SLOT_SPRITE_ID + k] == (uint8_t)e3) break;          // 5C95 CMP $0920,X
  if (k < 16) {                                            // HIT (5CC2 LDA $0930,X / SEC)
    int owner = r[FR_GFX_SLOT_OWNER + k];
    r[FV_OBJ_GFX_ADDR + idx] = r[FV_OBJ_GFX_ADDR + owner];                   // 4631-4636
    r[FV_OBJ_GFX_ADDR + 1 + idx] = r[FV_OBJ_GFX_ADDR + 1 + owner];
    // 4639-4663: the hit arm records the current cursor, not the owner's address, as the ROM does.
    ctLoaderPartySlot(r, r[FV_SPRITE_HEAP_CURSOR] | (r[FV_SPRITE_HEAP_CURSOR + 1] << 8));
  } else {
    // The miss arm, C0/466B-46DE: queue the decompression and advance the cursor.
    for (k = 0; k < 16; k++) if (r[FV_GFX_SLOT_SPRITE_ID + k] == 0xFF) break;               // 5CA5 CMP #FF
    if (k >= 16) return ip;   // ROM: LDX #4010 / BRL C0/2E1E, a diagnostic halt (SEI, force blank, NMI and DMA
                              // off) that never returns. The port stops instead.
    r[FV_GFX_SLOT_SPRITE_ID + k] = (uint8_t)e3;                           // 5CB6-5CBD: claim the slot
    r[FR_GFX_SLOT_OWNER + k] = (uint8_t)idx;
    // The 6-byte request record: a 24-bit source from the 3-byte packet table [$AF], and a 24-bit destination, the
    // cursor in bank $7F.
    PUT16(r, TMP_TABLE_ENTRY, e3);                         // 4672 STA $D9 -- the second spill, which
    int y = e3 * 3;                                        // 466D-4679: *3   overwrites 45B1's
    int sLo = ctLoaderTbl(r, rom, romLen, 0xAF, y, 1);     // 467A LDA [$AF],Y / STA $0300
    int sBk = ctLoaderTbl(r, rom, romLen, 0xAF, y + 2, 0); // 46B2 (after INY INY) / STA $0302
    int cur = r[FV_SPRITE_HEAP_CURSOR] | (r[FV_SPRITE_HEAP_CURSOR + 1] << 8);
    r[WR_LZ_SRC_PTR] = (uint8_t)sLo; r[WR_LZ_SRC_PTR + 1] = (uint8_t)(sLo >> 8);
    r[WR_LZ_SRC_PTR + 2] = (uint8_t)sBk;
    r[WR_LZ_DEST_PTR] = (uint8_t)cur; r[WR_LZ_DEST_PTR + 1] = (uint8_t)(cur >> 8);               // 467F LDA $71
    r[WR_LZ_DEST_PTR + 2] = 0x7F;                                      // 46B7 LDA #7F / STA $0305
    ctLoaderPartySlot(r, cur);                             // 4686-46AE: the pre-advance cursor
    // JSL $C3:0002, the shared LZ (ct_lz_decompress): the sheet goes to $7F:cur and the byte count to $0306, which
    // is what moves $71. Only a HiROM packet bank ($C0..) is decompressed.
    if (sBk >= 0xC0) {
      static uint8_t scratch[BANK_BYTES];
      int src = ((sBk - 0xC0) << 16) | (sLo & 0xFFFF);
      if (src + 2 <= romLen) {
        int sz = (int)ct_lz_decompress_bounded(rom, (size_t)romLen, scratch,
                                               sizeof scratch, (size_t)src);
        // The load's black window also covers this decompression ($0305 = $7F, C3/0557's odd-bank arm); the host
        // zeroes the accumulator before a load.
        g_ctLzSpriteCycles += ct_lz_rom_cycles(rom, (size_t)romLen, (size_t)src, 1);
        r[BR_LZ_OUTPUT_LENGTH] = (uint8_t)sz; r[BR_LZ_OUTPUT_LENGTH + 1] = (uint8_t)(sz >> 8);             // C3/0002's report
        for (int q = 0; q < sz && cur + q < BANK_BYTES; q++)                 // ... to $7F:cur
          r[B7_IMAGE(cur) + q] = scratch[q];
        cur = (cur + sz) & 0xFFFF;                         // 46C2-46C8: $71 += $0306
        r[FV_SPRITE_HEAP_CURSOR] = (uint8_t)cur; r[FV_SPRITE_HEAP_CURSOR + 1] = (uint8_t)(cur >> 8);
      }
    }
    // 46CA CMP #8000 / BPL: the staging heap is $7F:8000-$FFFF, so a cursor below $8000 has wrapped past $FFFF, and
    // that arm is LDX #7C1F / BRL C0/2E1E, the same diagnostic halt.
    if (cur < 0x8000) return ip;
  }
  r[FV_OP82_LOAD_COUNT] = (uint8_t)((r[FV_OP82_LOAD_COUNT] + 1) & 0xFF);           // 4665 / 46D9 INC $73
  return ip;
}
int CtObjLoad(uint8_t* r, const uint8_t* rom, int romLen, int idx, int ip, int state) {
  return ctObjLoadS(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, idx, ip, state);
}

// C0/448D: the PC descriptor loader, op 0x80's worker: the walk above with record base $E4:F000; its tail reads the
// graphics pointer from the packet table [$AF] and stops. It does not write $1B01,X. `yIn` is Y at the JSR (4490 INY;
// 4496 STY $C7; 4552 LDY $C7): ip+1 from op 0x80, ip from its seven siblings. pc_loader_op80.md.
int ctPcLoad(uint8_t* r, const uint8_t* rom, int romLen, int idx, int id, int yIn) {
  int ip = (yIn + 1) & 0xFFFF;                             // 4490 INY -- this routine's own, only
  r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8); // 4496 STY $C7 (16-bit)
  int rec = ctLoaderWalk(r, rom, romLen, idx, id, ROM_PC_SPRITE_RECS, 5);       // C0/449B-4518
  // The PC tail, C0/4518-4551.
  int e0 = (romLen > rec) ? MR(rec) : 0;                  // 4518 LDA $E4F000,X
  PUT16(r, TMP_TABLE_ENTRY, e0);                           // 4521 STA $D9 -- 16-bit, so $01DA is
  int y = e0 * 3;                                          // 4523-4528: *3   zeroed
  int a = ctLoaderTbl(r, rom, romLen, 0xAF, y, 1);         // 4529 LDA [$AF],Y
  r[FV_OBJ_GFX_ADDR + idx] = (uint8_t)a; r[FV_OBJ_GFX_ADDR + 1 + idx] = (uint8_t)(a >> 8);  // 452D (16-bit)
  r[FV_OBJ_GFX_BANK + idx] = (uint8_t)ctLoaderTbl(r, rom, romLen, 0xAF, y + 2, 0);   // 4534/4536: the bank
  r[FV_OBJ_PRIO + idx] = 0x20; r[FV_OBJ_PRIO + 1 + idx] = 0x20;          // 453B LDA #2020 / STA $0C00,X
  r[FV_OBJ_ANIM_MODE + idx] = 0x00;                                  // 4543
  r[FV_OBJ_ANIM_PHASE + idx] = 0x00;                                  // 4548
  r[FV_OBJ_FACING + idx] = 0x01;                                  // 454D
  return ip;                                               // 4552 LDY $C7 / TYX / SEC / RTS
}

// C0/42BA-430F, C0/438A-43C2 and C0/443D-4472: one default placement, identical in op 0x80's three party arms. Its
// inputs $0102/$0103/$0104 are the arrival staging of the location change C0/3B1B (3B30 STA $02, 16-bit: the
// arrival tile; 3B34-3B3F build $0104 from the destination word's high byte: facing in bits 0-1, bit 7 separately).
// The $FF / $80 literals are the tile-foot / tile-centre convention of op 0x8B.
void ctPcPlaceDefault(uint8_t* r, int idx) {
  r[MR_FIELD_OBJ_X + 1 + idx] = r[MR_FIELD_LEAD_TILE_X];                                          // 42BA / 438A / 443D
  r[MR_FIELD_OBJ_Y + 1 + idx] = r[MR_FIELD_LEAD_TILE_Y];                                          // 42BF / 438F / 4442
  r[FV_OBJ_FACING + idx] = (uint8_t)(r[MR_FIELD_LEAD_FACING] & 3);                           // 42E1 / 4394 / 4447
  r[MR_FIELD_OBJ_Y + idx] = (uint8_t)((r[MR_FIELD_LEAD_FACING] & 0x08) ? 0x7F : 0xFF);        // 42E8 BIT #08
  r[MR_FIELD_OBJ_X + idx] = (uint8_t)((r[MR_FIELD_LEAD_FACING] & 0x04) ? 0x00 : 0x80);        // 42FA BIT #04
}

// ---- C0/6F9A / 6FBA / 7008 / 7056: the OBJ slot allocator and release ----
// $0B88 is the slot table: bit 7 set = free, else the owner's $6D. It fills $1700 (the OBJ template base) and $0D00
// (the OAM tile base) for the CAD9 tree.

// C0/6F9A: LDA $1100,X / BMI -> RTS / ASL A / TAX / JSR ($6FA7,X). The 9-entry table at $6FA7 is B9 6F B9 6F B9 6F BA
// 6F BA 6F B9 6F B9 6F B9 6F B9 6F, and $6FB9 is an RTS, so only states 3 and 4 allocate; the others return with the
// carry untouched, hence -1 ("no verdict") rather than 0.
// Returns 1 = SEC (granted, $0D00/$1700 written), 0 = CLC (table full, nothing written).
int CtObjSlotAlloc(uint8_t* r, int idx) {
  static const uint8_t kArm[9] = { 0, 0, 0, 1, 1, 0, 0, 0, 0 };             // $6FA7 table
  int st = r[FV_OBJ_STATE + idx];
  if (st & 0x80) return -1;                                                 // 6F9E BMI ->6FA6
  // 6FA1 ASL A / TAX is 8-bit (bit 7 goes to the carry); the BMI above has already rejected bit-7 states, so the
  // & 0xFF only documents the width.
  int e = (st << 1) & 0xFF;                                                 // 6FA1 ASL A / TAX
  if (e >= 18) return -1;                       // port-side guard: past the nine entries the ROM would read
                                                // $6FB9/$6FBA as a pointer
  if (!kArm[e >> 1]) return -1;                                             // -> C0/6FB9 = RTS
  int slot = -1, x;
  if ((r[FV_OBJ_CLASS + idx] & 3) == 0) {                                         // 6FBD AND #03 / BEQ
    for (x = 0x19; x != 0; x--)                                             // 6FC5 LDX #19 .. 7003 DEX/BNE
      if (r[FV_OBJ_SLOT_OWNER + x] & 0x80) { slot = x; break; }                        // 6FC7 BPL = occupied
    if (slot < 0) return 0;                                                 // 7006 CLC
    r[FV_OBJ_SLOT_OWNER + slot] = (uint8_t)idx;                                        // 6FCC
  } else {                                                                  // 6FC3 BRA ->7008
    for (x = 0x0C; x < 0x18; x += 2)                                        // 7008 LDX #0C .. 7050 CPX #18
      if ((r[FV_OBJ_SLOT_OWNER + x] & 0x80) && (r[FV_OBJ_SLOT_OWNER + 1 + x] & 0x80)) { slot = x; break; }
    if (slot < 0) return 0;                                                 // 7054 CLC
    r[FV_OBJ_SLOT_OWNER + slot] = (uint8_t)idx;                                        // 7016
    r[FV_OBJ_SLOT_OWNER + 1 + slot] = (uint8_t)idx;                                        // 7019
  }
  // One formula on both paths (6FD1-6FE6 and 701C-7031): the even part of the slot * 16, plus 8 for an odd slot, so
  // a pair shares a 16-tile row.
  int tile = (((slot & 0xFE) << 4) + ((slot & 1) << 3)) & 0xFFFF;
  r[FV_OBJ_TILE_BASE + idx] = (uint8_t)tile; r[FV_OBJ_TILE_BASE + 1 + idx] = (uint8_t)(tile >> 8);  // 6FEB / 7036
  int tmpl = (slot & 0xFF) << 5;                                            // 6FF7 / 7042 ASL x5
  r[FV_OBJ_TEMPLATE_OFFSET + idx] = (uint8_t)tmpl; r[FV_OBJ_TEMPLATE_OFFSET + 1 + idx] = (uint8_t)(tmpl >> 8);  // 6FFC / 7047
  return 1;                                                                 // 7001 / 704C SEC
}

// ---- C0/B1B2: the VRAM upload ----
// The consumer of the queue C0/CAD9 fills (ctAnimAppend) and the only clear of $09A0; called from C0/B111 and C0/EB8C
// (the NMI). DMA channel 7, mode 1 to $2118 from bank $7F, VMAIN $80; per entry pair A ($0950 / $0940 / $0980) and
// pair B ($0970 / $0960 / $0990). `vram` = a 64 KB VRAM image, or NULL to walk the queue and clear the gate.
// frame_wiring.md.

// One STA $420B with channel 7 set as above. Mode 1 alternates the two data ports and VMAIN $80 advances the word
// address after the second of each pair. A DMA size of 0 means 0x10000 bytes.
static void ctVramDma(const uint8_t* r, uint8_t* vram, int vmaddr, int src, int len) {
  // No image of its own: a host that keeps the field's VRAM (g_ctVramSink, the host's) takes the upload -- the objects'
  // frames, which a native stage drawn over the field's VRAM shows (entry 5's party: their tiles at $0080 / $0200 / $0280 /
  // $1880 are the field's until a record's frame changes).
  if (!vram) {
    if (!g_ctVramSink) return;
    int n = (len == 0) ? BANK_BYTES : len, a = src & 0xFFFF, first = n < BANK_BYTES - a ? n : BANK_BYTES - a;
    vmVramDma(vmaddr, r + B7_IMAGE(0) + a, first);                // (the source bank $7F, its 16-bit wrap kept)
    if (n > first) vmVramDma((vmaddr + first / 2) & 0x7FFF, r + B7_IMAGE(0), n - first);
    return;
  }
  // VMADD is a word address into 32K words; the byte index below masks to 0xFFFF, which folds word $8000 onto $0000
  // as the hardware does.
  int w = vmaddr;
  int n = (len == 0) ? BANK_BYTES : len;
  int i, hi = 0;
  for (i = 0; i < n; i++) {
    uint8_t b = r[B7_IMAGE((src + i) & 0xFFFF)];          // the source bank is $7F, fixed at B1C9
    if (!hi) { vram[(w * 2) & 0xFFFF] = b; hi = 1; }      // $2118
    else     { vram[(w * 2 + 1) & 0xFFFF] = b; hi = 0;    // $2119
               w = w + 1; }
  }
}

// C0/CB0A, the drain's twin, reached only by the battle epilogue's two BRLs (C0/086E, C0/0902): the drain's four
// gates (CB0C-CB1C), then by class CDC8 / D124 / DD28 -- the record set of the current `$0F01,X` written straight
// into the live buffer `$7F:4BC0 + $1700,X`, and `$1B00,X = $80`; class 3 `CLC / RTS` (CB2F). `$6D` is the caller's.
// anim_drain_cad9.md sec. 2.
void CtObjRebuildLive(uint8_t* r, const uint8_t* rom, int romLen, int idx) {
  if ((r[FV_OBJ_STATE + idx] & 0x80) || !r[FV_OBJ_VISIBLE + idx] || (r[FV_OBJ_VISIBLE + idx] & 0x80) || !r[FV_OBJ_ACTIVE + idx]) return;
  int cls = r[FV_OBJ_CLASS + idx] & 3;
  if (cls == 3) return;
  static const int STRIDE[3] = { 0x28, 0x50, 0x78 }, PIECES[3] = { 4, 8, 12 }, OFF[3] = { 0x20, 0x40, 0x60 };
  int rec = ((r[FV_OBJ_ASM_ADDR + idx] | (r[FV_OBJ_ASM_ADDR + 1 + idx] << 8)) + r[FV_OBJ_FRAME + idx] * STRIDE[cls]) & 0xFFFF, bk = r[FV_OBJ_ASM_BANK + idx];
  r[FR_CURRENT_OBJECT] = (uint8_t)idx; r[FR_CURRENT_OBJECT + 1] = 0;
  ctAnimTemplateTo(r, rom, romLen, idx, rec, bk, PIECES[cls], OFF[cls], cls == 0,
                   cls == 2 ? (((r[FV_OBJ_TILE_BASE + idx] & 0xFF) == 0x68) ? 4 : 8) : -1, 0x4BC2, 0);
  r[MR_FIELD_OBJ_STAGED_PASSES + idx] = 0x80;                                          // CEEE / D283 / DF28
}

// A MODEL, not a ROM routine: the OBJ tiles a fight leaves in an object's VRAM slot (the chips of the last pose, the
// `$9907` the epilogue copies into `$0F01,X`: C0/0837 / C0/08CB). The port's fight writes no VRAM, so the epilogue
// puts them there with the drain's own blit and uploads, into the VRAM image only. Graded by
// tools/field_objdata_cmp.py. anim_drain_cad9.md.
void CtObjFightPoseTiles(uint8_t* r, const uint8_t* rom, int romLen, int idx) {
  int cls = r[FV_OBJ_CLASS + idx] & 3;
  if (cls == 3) return;
  static const int STRIDE[3] = { 0x28, 0x50, 0x78 }, SPAN[3] = { 0x200, 0x400, POSE_BYTES_MAX };
  int a = r[FV_OBJ_ARENA_BASE + idx] | (r[FV_OBJ_ARENA_BASE + 1 + idx] << 8), span = SPAN[cls];
  int v68 = ((r[FV_OBJ_TILE_BASE + idx] & 0xFF) == 0x68);
  static uint8_t save[POSE_BYTES_MAX], chips[POSE_BYTES_MAX];
  for (int i = 0; i < span; i++) save[i] = r[B7_IMAGE((a + i) & 0xFFFF)];
  int rec = ctAnimRec(r, idx, STRIDE[cls]), bk = r[FV_OBJ_ASM_BANK + idx];
  //                                            dOff   wOff  n  word
  static const CtBlitSeg C0S[1]  = { { 0x000, 0x00, 16, 0 } };                                          // CC17
  static const CtBlitSeg C1S[1]  = { { 0x000, 0x00, 32, 0 } };                                          // CF6B
  static const CtBlitSeg C2A[5]  = { { 0x000, 0x00, 8, 0 }, { 0x200, 0x10, 8, 1 },                      // D546 / D5C4
                                     { 0x100, 0x20, 8, 0 }, { 0x300, 0x30, 8, 1 },                      // D68F / D6F4
                                     { 0x400, 0x40, 16, 0 } };                                          // D7E7
  static const CtBlitSeg C2B[5]  = { { 0x000, 0x00, 16, 0 },                                            // D608
                                     { 0x200, 0x20, 8, 0 }, { 0x400, 0x30, 8, 1 },                      // D73C / D7A1
                                     { 0x300, 0x40, 8, 0 }, { 0x500, 0x50, 8, 1 } };                    // DA6B / DACE
  const CtBlitSeg* segs = cls == 0 ? C0S : cls == 1 ? C1S : v68 ? C2B : C2A;
  int nseg = cls == 2 ? 5 : 1;
  for (int k = 0; k < nseg; k++) ctAnimBlit(r, rom, romLen, idx, rec, bk, &segs[k]);
  for (int i = 0; i < span; i++) { chips[i] = r[B7_IMAGE((a + i) & 0xFFFF)]; r[B7_IMAGE((a + i) & 0xFFFF)] = save[i]; }
  // the upload, as ctAnimAppend queues it: A = lenA bytes from the arena to the slot, B = lenB bytes from the arena +
  // srcBOff to the slot + dstBOff (words)
  int dstBOff, srcBOff, lenA, lenB;
  if (cls == 0)      { dstBOff = 0x100; srcBOff = 0x100; lenA = 0x100; lenB = 0x100; }             // CC78
  else if (cls == 1) { dstBOff = 0x100; srcBOff = 0x200; lenA = 0x200; lenB = 0x200; }             // CFA8
  else if (v68)      { dstBOff = 0x100; srcBOff = 0x100; lenA = 0x100; lenB = 0x500; }             // DB07
  else               { dstBOff = 0x300; srcBOff = 0x500; lenA = 0x500; lenB = 0x100; }             // D848
  int dstA = ((r[FV_OBJ_TILE_BASE + idx] | (r[FV_OBJ_TILE_BASE + 1 + idx] << 8)) & 0x01FF) << 4;
  vmVramDma(dstA, chips, lenA);
  vmVramDma((dstA + dstBOff) & 0x7FFF, chips + srcBOff, lenB);
}

// C0/E12A, a 24-piece sprite's (class 3) staging, called by the enemy loader (C0/47E5) and the reload chain
// (C0/0212): frame 0's 0x60 tiles staged at $7F:3800 and DMA'd to VRAM word $0400 (E196-E1C0), then the live records
// at $7F:4BC0 + $1700,X (E1C3-E52F). anim_drain_cad9.md.
void CtObjStageBig(uint8_t* r, const uint8_t* rom, int romLen, int idx) {
  r[FV_OBJ_ARENA_BASE + idx] = 0x00; r[FV_OBJ_ARENA_BASE + 1 + idx] = 0x38;                // E140-E143
  r[FV_OBJ_FRAME + idx] = 0x00;                                         // E14A-E14C
  int rec = r[FV_OBJ_ASM_ADDR + idx] | (r[FV_OBJ_ASM_ADDR + 1 + idx] << 8), recBank = r[FV_OBJ_ASM_BANK + idx];
  CtBlitSeg seg = { 0, 0, 0x60, 0 };
  ctAnimBlit(r, rom, romLen, idx, rec, recBank, &seg);           // E16E-E194
  ctVramDma(r, NULL, 0x0400, 0x3800, 0x0C00);                     // E196-E1C0
  int base = r[FV_OBJ_TEMPLATE_OFFSET + idx] | (r[FV_OBJ_TEMPLATE_OFFSET + 1 + idx] << 8);
  for (int k = 0; k < 24; k++) {
    int o = B7_IMAGE((B7_OBJ_PIECES_LIVE + base + k * 8) & 0xFFFF);
    int xd = romRead24(r, rom, romLen, recBank, rec + 0xC0 + k * 2), yd = romRead24(r, rom, romLen, recBank, rec + 0xC1 + k * 2);
    r[o + 2] = (uint8_t)xd; r[o + 3] = (uint8_t)((xd & 0x80) ? 0xFF : 0x00);   // E1D2-E1E0
    r[o + 4] = (uint8_t)yd;                                                       // E1E5-E1E7
    r[o + 6] = (uint8_t)(0x40 + (k >> 3) * 0x20 + (k & 7) * 2);                 // E441-E4CD
    r[o + 7] = 0x22;                                                              // E4D1-E52F
  }
}

int CtAnimUploadFlush(uint8_t* r, uint8_t* vram) {
  int n = 0, x;
  // The ROM has no bound here (B1FD INX INX / BRA ->B1D1) and trusts ctAnimAppend's terminator; 0x80 bytes = 64
  // entries is a port-side backstop.
  for (x = 0; x < 0x80; x += 2) {
    if (r[FR_OBJ_UPLOAD_USED + x] == 0) break;                                         // B1D1 8-bit / B1D3 BEQ
    ctVramDma(r, vram, r[FR_OBJ_UPLOAD_DST_A + x] | (r[FR_OBJ_UPLOAD_DST_A + 1 + x] << 8),               // B1D5 dst A
                       r[FR_OBJ_UPLOAD_SRC_A + x] | (r[FR_OBJ_UPLOAD_SRC_A + 1 + x] << 8),               // B1DA src A
                       r[FR_OBJ_UPLOAD_LEN_A + x] | (r[FR_OBJ_UPLOAD_LEN_A + 1 + x] << 8));              // B1DF len A
    ctVramDma(r, vram, r[FR_OBJ_UPLOAD_DST_A + 32 + x] | (r[FR_OBJ_UPLOAD_DST_A + 33 + x] << 8),               // B1E9 dst B
                       r[FR_OBJ_UPLOAD_SRC_A + 32 + x] | (r[FR_OBJ_UPLOAD_SRC_A + 33 + x] << 8),               // B1EE src B
                       r[FR_OBJ_UPLOAD_LEN_A + 16 + x] | (r[FR_OBJ_UPLOAD_LEN_A + 17 + x] << 8));              // B1F3 len B
    n++;
  }
  r[FR_OBJ_UPLOAD_USED] = 0;                    // B201 STZ $A0 -- 8-bit, entry 0 only: the next append restarts the
                                    // queue at cursor $79, so entry 0's terminator is all C0/CA76 needs.
  return n;
}

// ---- C0/56B0's scene-entry init of the animation tree's tables ----
// C0/56B0 runs 6F79 / 7155 / E935 / 5929 / B204 / A7E9 / 5709 / 595C; four of those are the fills below. They are a
// precondition: C0/A9CD links only when $0E01,X is already negative, which only C0/B204 sets. Three of them write
// through the WRAM port ($2180, DP = $2100); only the destinations and values matter here.
void CtObjSceneInit(uint8_t* r, int nobj) {
  int k;
  for (k = 0; k < 64; k++) { g_ctAnimShown[k] = 0xFF; g_ctAnimShownOk[k] = 0; }   // (no template yet: CtAnimShownFrame / Prio)
  ctRecordsForget(); CtDrawListClear();              // (no record is anyone's yet, nor an OAM entry)
  for (k = 0; k < 0x1E; k++) r[FV_OBJ_SLOT_OWNER + k] = 0x80;   // C0/6F79: 30 OBJ slots, all free
  for (k = 0; k < 8;    k++) r[FV_ARENA_OWNER + k] = 0x80;   // C0/E935: the arena owner table -- eight bytes
                                                     //   cleared, though C0/E952 hands out only four
  // C0/B204: $0E00..$0E1F written directly, then three chained MVNs ($20, $40, $80 bytes from $0E00) double the fill
  // out to $0EFF. Every head, flag, prev and next starts at $80 ("none" / unlinked).
  for (k = 0; k < 0x100; k++) r[FV_DRAW_BUCKET_HEAD + k] = 0x80;
  // C0/A7E9: one (00, FF) pair per object from $0F00 (the activation latch and the "no frame yet" sentinel),
  // counted by the object count.
  for (k = 0; k < nobj; k++) { r[FV_OBJ_ACTIVE + k * 2] = 0x00; r[FV_OBJ_FRAME + k * 2] = 0xFF; }
}

// C0/7056: recovers the slot from $1700,X >> 5 and releases it. It never consults the class: it frees the pair iff
// the neighbour is also ours (like the arena's C0/EA42). Returns 1 = SEC (released), 0 = CLC (not this object's).
int CtObjSlotFree(uint8_t* r, int idx) {
  int slot = ((r[FV_OBJ_TEMPLATE_OFFSET + idx] | (r[FV_OBJ_TEMPLATE_OFFSET + 1 + idx] << 8)) >> 5) & 0xFF;      // 705A LSR x5 / TAX
  if (r[FV_OBJ_SLOT_OWNER + slot] != (uint8_t)idx) return 0;                           // 7067 CMP / 706C CLC
  if (r[FV_OBJ_SLOT_OWNER + 1 + slot] == (uint8_t)idx) {                                   // 706E CMP $0B89,X
    r[FV_OBJ_SLOT_OWNER + 1 + slot] = 0x80;                                                // 7075
    r[FV_OBJ_SLOT_OWNER + slot] = 0x80;                                                // 7078
  } else {
    r[FV_OBJ_SLOT_OWNER + slot] = 0x80;                                                // 707F
  }
  return 1;                                                                 // 707B / 7082 SEC
}

// ---- C0/571A-58AA: the per-object default fill of a location load ----
// Written through the WRAM port between the DMA clears (5717; 58B9/58CA). `$1000,X = 4` clears bit 7, the object
// pause (op 0x0B); `$1080` is the anim FIFO's link pair. The count is $7F2000 for every array but `$1100`. Not
// ported: 5876 / 5892 ($7F:0B00,X / $7F:0B80,X), which 58BC-58CA's clear covers. wram_load_census.md.
void CtObjSceneDefaults(uint8_t* r, const uint8_t* body16, int nobj) {
  int o;
  if (nobj < 0) nobj = 0;
  if (nobj > 64) nobj = 64;                            // the arrays are 64 objects wide (obj*2, 128 bytes)
  // 5731-5758: `$1180,X` := the object's fn0 pointer, read from the script's own 32-byte-per-object
  // pointer table at $7F2001 (16 word entries; slot 0 is fn0). `CPX $01D9 / BMI` with $01D9 = nobj<<5.
  if (body16)
    for (o = 0; o < nobj; o++) {
      r[FV_OBJ_IP + o * 2] = body16[o * 32];               // 5740 LDA $7F2001,X / 5744 STA $80
      r[FV_OBJ_IP + 1 + o * 2] = body16[o * 32 + 1];           // 5746 LDA $7F2002,X / 574A STA $80
    }
  for (o = 0; o < nobj; o++) { r[FV_OBJ_LEVEL + o * 2] = 0x07; r[FV_OBJ_CALL_BUSY + o * 2] = 0x00; }   // 575A-576E
  for (o = 0; o < nobj; o++) { r[FV_OBJ_SCHED_PERIOD + o * 2] = 0x04; r[FV_OBJ_SCHED_COUNTDOWN + o * 2] = 0x00; }   // 5772-5786 (clears the pause)
  for (o = 0; o < nobj; o++) { r[FV_OBJ_RUN_QUEUE_NEXT + o * 2] = 0x80; r[FV_OBJ_ANIM_QUEUE_NEXT + o * 2] = 0x80; }   // 578A-579C
  for (o = 0; o < 0x3F; o++) { r[FV_OBJ_STATE + o * 2] = 0x80; r[FV_OBJ_LOAD_ID + o * 2] = 0x00; }   // 57A0-57B2 (63, not 64)
  for (o = 0; o < nobj; o++) { r[FV_OBJ_STATE + o * 2] = 0x07; r[FV_OBJ_LOAD_ID + o * 2] = 0x00; }   // 57B6-57CA
  for (o = 0; o < nobj; o++) { r[MR_FIELD_OBJ_X + o * 2] = 0x00; r[MR_FIELD_OBJ_X + 1 + o * 2] = 0xFF; }   // 57CE-57E2
  for (o = 0; o < nobj; o++) { r[MR_FIELD_OBJ_Y + o * 2] = 0x00; r[MR_FIELD_OBJ_Y + 1 + o * 2] = 0xFF; }   // 57E6-57FA
  for (o = 0; o < nobj; o++) { r[FV_OBJ_SPEED + o * 2] = 0x10; r[FV_OBJ_STEP_TICKET + o * 2] = 0x00; }   // 57FE-5812
  for (o = 0; o < nobj; o++) { r[FV_OBJ_LEG_ARMED + o * 2] = 0x00; r[FV_OBJ_VISIBLE + o * 2] = 0x01; }   // 5816-582A
  for (o = 0; o < nobj; o++) { r[FV_OBJ_ANIM_PLAY + o * 2] = 0x00; r[FV_OBJ_ANIM_ONCE_ID + o * 2] = 0x00; }   // 582E-5842
  for (o = 0; o < nobj; o++) { r[FV_OBJ_COLLISION_FLAGS + o * 2] = 0x03; r[FV_OBJ_SNAP_FLAGS + o * 2] = 0x00; }   // 5846-585A
  for (o = 0; o < nobj; o++) { r[FV_OBJ_PRIO_MODE + o * 2] = 0x80; r[FV_OBJ_PALETTE + o * 2] = 0x00; }   // 585E-5872
}
