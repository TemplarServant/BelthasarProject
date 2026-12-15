// ct_vm_objload.c -- the OBJ palette allocator (C0/7170 / C0/734C) and the object loaders' WRAM mirrors (ops 0x57-0x6D, 0x80-0x83), out of ct_vm.c (D8).
#include <stdio.h>
#include "romview.h"     // the ROM's small tables from ct_assets.dat (CT_ASSET_TABLE)
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stddef.h>   // offsetof: the CtWram layout assert
#include <stdlib.h>
#include <math.h>
#include "move.h"
#include "seq_xlat.h"      // CtXlatWipeCall: the window wipe C3/01E4 translated
#include "ct_vm.h"
#include "field_vm.h"
#include "ct_vm_textbox.h"
#include "ct_vm_bridge.h"
#include "ct_vm_camera.h"
#include "ct_vm_follow.h"
#include "ct_vm_window.h"
#include "ct_vm_priv.h"   // Mem, its accessors, struct CtScene: shared by the ct_vm*.c files
#include "hdma_table.h"     // FD/C2C1, the field's HDMA table builder (CtHdmaTableBuild)
#include "rom_verify.h"
#include "objslot.h"       // FD/E39C, the palette-effect records op 0x88 arms (the battle's body)
#include "lz.h"
#include "field_cost.h"     // ct_vm_op_cycles: the load's object pass, op by op
#include "tables/ct_regroup.h"          // baked ROM battle-RETURN regroup script templates (tools/_gen_regroup.py)
#include "wipe.h"                     // CtWipeRoutine: the window wipe C3/01E4 and its seed C3/02DD, native
#define CTPI 3.14159265358979323846
#include "ct_vm_priv.h"
#include "ct_vm_objload.h"

static uint32_t romU16(uint32_t off) { return (uint32_t)CtRomByte(gRomImg, gRomImgLen, (long)(off)) | ((uint32_t)CtRomByte(gRomImg, gRomImgLen, (long)(off + 1)) << 8); }

// ---- OBJ palette allocator, C0/7170 / C0/734C (disasm/notes/objpal_allocator.md) ----
// RAM: $0B80-$0B87 the 8 slot owners (0x80 = free; init C0/7155), $0B00,X / $0B01,X the sharer links, $0F81,X the OAM
// palette attribute ((slot<<1)&0x0E), $1400,X the share key (paletteId*24), $0154 bit7 = the script owns the table. The
// dispatch is the 12-entry table at $7181..$7198; the ROM has no bounds check (C0/717B), so class >= 12 is a tripwire
// below.
static const struct { int kind, a, b; } kPalDispatch[12] = {   // kind 0 = fixed slot a; 1 = scan [a,b)
  { 0, 5, 0 },  { 0, 6, 0 },  { 0, 7, 0 },              // 0,1,2 -> C0/7199 / 7212 / 7217
  { 1, 0, 5 },  { 1, 0, 5 },                            // 3,4   -> C0/721C  LDX #00 / CPX #05
  { 1, 1, 4 },  { 1, 1, 4 },                            // 5,6   -> C0/72B4  LDX #01 / CPX #04
  { 1, 0, 5 },  { 1, 0, 5 },                            // 7,8   -> C0/721C
  { 1, 0, 5 },  { 1, 0, 5 },  { 1, 0, 5 },              // 9,10,11 -> C0/721C
};

// C0/7324-732C (and the copies at 728A / 71F2): a 16-bit compare of $1400.
static int palShareKeyEq(Mem* m, int aX, int bX) {
  return r8(m, 0x7E1400u + (uint32_t)aX) == r8(m, 0x7E1400u + (uint32_t)bX)
      && r8(m, 0x7E1401u + (uint32_t)aX) == r8(m, 0x7E1401u + (uint32_t)bX);
}

// The 48-byte palette upload of every claim and share tail (C0/71BC / 724B / 72E3, MVN `54 7E E4`).
// Note: both MVNs copy the same 24 source bytes (the PHX/PLX around the first restores the source), so the
// second block is a re-copy at +0x200, not source[24..47].
// dest = 0x2100 + attr*16 + 2 = 0x2100 + slot*32 + 2; src = ROM $E4:0000 + the $1400 word.
static void palUpload(Mem* m, int objX, int attr) {
  if (!gRomImg || gRomImgLen < 0x250000) return;                 // no ROM image -> leave as-is
  uint32_t dst = 0x2100u + (uint32_t)attr * 16u + 2u;            // 72E5-72EF
  uint32_t src = 0x240000u + (uint32_t)(r8(m, 0x7E1400u + (uint32_t)objX)
                                     | (r8(m, 0x7E1401u + (uint32_t)objX) << 8));
  if (src + 24 > (uint32_t)gRomImgLen) return;
  for (int k = 0; k < 24; k++) {
    w8(m, 0x7E0000u + dst + (uint32_t)k, CtRomByte(gRomImg, gRomImgLen, (long)(src + (uint32_t)k)));                 // MVN #1
    w8(m, 0x7E0000u + dst + 0x200u + (uint32_t)k, CtRomByte(gRomImg, gRomImgLen, (long)(src + (uint32_t)k)));        // MVN #2
  }
}

// The claim tail, identical in all three copies (C0/71A0-71B9 / 722F-7248 / 72C7-72E0).
static void palClaim(Mem* m, int objX, int slot) {
  w8(m, 0x7E0B00u + (uint32_t)objX, 0x80);                       // 72CD: PREV := nil
  w8(m, 0x7E0B01u + (uint32_t)objX, 0x80);                       // 72D0: NEXT := nil
  w8(m, 0x7E0B80u + (uint32_t)slot, (uint8_t)objX);              // 72D7: slot owner := me
  int attr = (slot << 1) & 0x0E;                                 // 72DA-72DC
  w8(m, 0x7E0F81u + (uint32_t)objX, (uint8_t)attr);              // 72E0
  palUpload(m, objX, attr);
}

int palAllocScan(Mem* m, int objX, int lo, int end);
// C0/7170: the gate, the dispatch, and the two passes. Returns 1 if a slot was assigned.
int palAlloc7170(Mem* m, int obj) {
  if (r8(m, 0x7E0154) & 0x80) return 0;                          // 7170-7172: script owns the table
  int objX = obj * 2, cls = r8(m, 0x7E1100u + (uint32_t)objX);
  if (cls & 0x80) return 0;                                      // 7176-7179: class bit7
  if (cls >= 12) return 0;                                       // tripwire: the ROM would dispatch
                                                                 // through $7199; never emitted
  int kind = kPalDispatch[cls].kind, lo = kPalDispatch[cls].a, end = kPalDispatch[cls].b;
  if (kind == 0) {                                               // C0/7199: one fixed slot; no
    int slot = lo, own = r8(m, 0x7E0B80u + (uint32_t)slot);      //   other slot is tried
    if (own & 0x80) { palClaim(m, objX, slot); return 1; }       // 719E BPL not taken -> claim
    if (!palShareKeyEq(m, own, objX)) return 0;                  // 71F2-71FC mismatch -> 71EB CLC/RTS
    // Note: the ROM's anomaly is kept. C0/7210 (`80 9E`) branches to C0/71B0, two bytes past `71AE LDX $C3`,
    // so X still holds the occupant's obj*2 from 720B: the ROM writes $0B80 + occupant*2 (anywhere in
    // $0B80..$0BFE) and derives the attribute from the occupant index. Do not unify the three tails.
    w8(m, 0x7E0B00u + (uint32_t)objX, (uint8_t)own);             // 7202: my PREV := occupant
    w8(m, 0x7E0B01u + (uint32_t)objX, 0x80);                     // 7207: my NEXT := nil
    w8(m, 0x7E0B01u + (uint32_t)own,  (uint8_t)objX);            // 720D: occupant's NEXT := me
    w8(m, 0x7E0B80u + (uint32_t)own,  (uint8_t)objX);            // 71B0 with X = occupant (!)
    int attr = ((own * 2) & 0x0E);                               // 71B4/71B5, from the occupant idx
    w8(m, 0x7E0F81u + (uint32_t)objX, (uint8_t)attr);            // 71B9
    palUpload(m, objX, attr);                                    // 71B7 keeps $1400[me] as source
    return 1;
  }
  return palAllocScan(m, objX, lo, end);
}
// The scan itself, C0/721C (slots 0-4) and C0/72B4 (slots 1-3): the share pass, then the claim pass.
int palAllocScan(Mem* m, int objX, int lo, int end) {
  for (int s = lo; s < end; s++) {                               // pass 1 share (72B6 / 721E).
    int own = r8(m, 0x7E0B80u + (uint32_t)s);                    //   Does not skip self: a re-entry
    if (own & 0x80) continue;                                    //   self-shares, as in the ROM.
    if (!palShareKeyEq(m, own, objX)) continue;                  // 7329 BNE -> 7312 next slot
    w8(m, 0x7E0B00u + (uint32_t)objX, (uint8_t)own);             // 7332: my PREV := old newest
    w8(m, 0x7E0B01u + (uint32_t)objX, 0x80);                     // 7337: my NEXT := nil
    w8(m, 0x7E0B01u + (uint32_t)own,  (uint8_t)objX);            // 733D: old newest's NEXT := me
    w8(m, 0x7E0B80u + (uint32_t)s,    (uint8_t)objX);            // 7340 -> 72D5/72D7 (X = the SLOT)
    int attr = (s << 1) & 0x0E;
    w8(m, 0x7E0F81u + (uint32_t)objX, (uint8_t)attr);
    palUpload(m, objX, attr);
    return 1;
  }
  for (int s = lo; s < end; s++)                                 // pass 2 claim (72C0-72C5 / 7228)
    if (r8(m, 0x7E0B80u + (uint32_t)s) & 0x80) { palClaim(m, objX, s); return 1; }
  return 0;                                                      // 72B2 / 734A: CLC, nothing written
}

// C0/734C: the release, a doubly-linked unlink with four branches. $0F81,X is not cleared: the slot is
// recovered from it here (7361 / 7373) and it feeds the sprite's OAM attribute (src/oam.c).
void palRelease734C(Mem* m, int obj) {
  if (r8(m, 0x7E0154) & 0x80) return;                            // 734C-734E: same gate as allocate
  int objX = obj * 2;
  int nxt = r8(m, 0x7E0B01u + (uint32_t)objX);                   // 7352
  int prv = r8(m, 0x7E0B00u + (uint32_t)objX);                   // 7357 / 737E
  int slot = r8(m, 0x7E0F81u + (uint32_t)objX) >> 1;             // 735E-7362 / 7370-7374: LSR
  if (nxt & 0x80) {                                              // I am the newest (7355 BPL n/t)
    if (prv & 0x80) w8(m, 0x7E0B80u + (uint32_t)slot, 0x80);     // 7370-7377: sole owner -> free
    else { w8(m, 0x7E0B80u + (uint32_t)slot, (uint8_t)prv);      // 7365: slot := my PREV
           w8(m, 0x7E0B01u + (uint32_t)prv, 0x80); }             // 736B: PREV's NEXT := nil
  } else if (prv & 0x80) w8(m, 0x7E0B00u + (uint32_t)nxt, 0x80); // 7390-7394: I was the original
  else { w8(m, 0x7E0B00u + (uint32_t)nxt, (uint8_t)prv);         // 7385: middle unlink (the one
         w8(m, 0x7E0B01u + (uint32_t)prv, (uint8_t)nxt); }       // 738B:  branch not oracle-measured)
}

// The shared header consumption + gfx allocation (see the block comment above). `hdr` = the
// 5-byte [gfx, assembly, palette, anim, size]; `directGfx` = the monster id>=0xF8 ROM-direct
// path (C0/4845: $1280/$1200 from the gfx ptr table entry, no allocation).
static void loadGfxMirror(Mem* m, int obj, const uint8_t* hdr, int directGfx) {
  if (!gRomImg || gRomImgLen < 0x250000) return;
  if (!hdr) return;
  uint32_t X = 0x7E0000u + (uint32_t)obj * 2;
  uint32_t gfxTab = 0x240000u + romU16(0x24FFE0);      // sprite meta $E4:FFE0 [0]: 3-byte gfx ptrs (LZ)
  uint32_t asmTab = 0x240000u + romU16(0x24FFE2);      // [1]: 3-byte assembly ptrs
  uint32_t fpTab  = 0x240000u + romU16(0x24FFE4);      // [2]: u16 anim frame-table ptrs
  uint32_t dpTab  = 0x240000u + romU16(0x24FFE6);      // [3]: u16 anim duration-table ptrs
  uint32_t ap = asmTab + (uint32_t)hdr[1] * 3;         // assembly ptr -> $1380 word + $1300 bank
  w8(m, X + 0x1380, CtRomByte(gRomImg, gRomImgLen, (long)(ap))); w8(m, X + 0x1381, CtRomByte(gRomImg, gRomImgLen, (long)(ap + 1))); w8(m, X + 0x1300, CtRomByte(gRomImg, gRomImgLen, (long)(ap + 2)));
  uint32_t po = (uint32_t)hdr[2] * 24;                 // palette offset word $1400 (LE)
  w8(m, X + 0x1400, po & 0xFF); w8(m, X + 0x1401, (po >> 8) & 0xFF);
  uint32_t fy = (uint32_t)hdr[3] * 2;                  // anim set words $1480/$1500/$1580 (LE)
  uint32_t f0 = romU16(fpTab + fy), f1 = romU16(fpTab + fy + 2), d0 = romU16(dpTab + fy);
  uint32_t st = ((f1 - f0) & 0xFFFFu) >> 2;
  w8(m, X + 0x1480, st & 0xFF); w8(m, X + 0x1481, (st >> 8) & 0xFF);
  w8(m, X + 0x1500, f0 & 0xFF); w8(m, X + 0x1501, (f0 >> 8) & 0xFF);
  w8(m, X + 0x1580, d0 & 0xFF); w8(m, X + 0x1581, (d0 >> 8) & 0xFF);
  w8(m, X + 0x1201, hdr[4]);                           // size flags
  uint32_t gp = gfxTab + (uint32_t)hdr[0] * 3;
  if (directGfx) {
    w8(m, X + 0x1280, CtRomByte(gRomImg, gRomImgLen, (long)(gp))); w8(m, X + 0x1281, CtRomByte(gRomImg, gRomImgLen, (long)(gp + 1)));
    w8(m, X + 0x1200, CtRomByte(gRomImg, gRomImgLen, (long)(gp + 2)));
    return;
  }
  for (int s = 0; s < 16; s++)                         // C0/5C90 pass 1: share an existing set
    if (r8(m, 0x7E0920 + (uint32_t)s) == hdr[0]) {
      int own = r8(m, 0x7E0930 + (uint32_t)s);
      w8(m, X + 0x1280, r8(m, 0x7E1280 + (uint32_t)own));
      w8(m, X + 0x1281, r8(m, 0x7E1281 + (uint32_t)own));
      return;
    }
  int freeSlot = -1;                                   // pass 2: claim the first free slot
  for (int s = 0; s < 16 && freeSlot < 0; s++)
    if (r8(m, 0x7E0920 + (uint32_t)s) == 0xFF) freeSlot = s;
  if (freeSlot < 0) return;                            // ROM: LDX #4010 BRL C0/2E1E diagnostic halt
  w8(m, 0x7E0920 + (uint32_t)freeSlot, hdr[0]);
  w8(m, 0x7E0930 + (uint32_t)freeSlot, obj * 2);
  uint32_t cur = (uint32_t)r8(m, 0x7E0071) | ((uint32_t)r8(m, 0x7E0072) << 8);
  w8(m, X + 0x1280, cur & 0xFF); w8(m, X + 0x1281, (cur >> 8) & 0xFF);   // pre-decompress cursor
  uint32_t src = ((uint32_t)(CtRomByte(gRomImg, gRomImgLen, (long)(gp + 2)) - 0xC0) << 16) | romU16(gp);   // 3-byte SNES ptr -> file
  if (CtRomByte(gRomImg, gRomImgLen, (long)(gp + 2)) >= 0xC0 && src + 2 <= (uint32_t)gRomImgLen) {
    static uint8_t scratch[0x10000];                   // the decompressed size, as the ROM's JSL C30002
                                                       // job measures it ($0306 -> $71 += size). The ROM
                                                       // caps this heap at 32 KB (C0/46CA/4833).
    size_t sz = ct_lz_decompress(gRomImg, scratch, src);
    // ...and the sheet itself, where the JSL writes it (`$0303` = the cursor, `$0305` = 7F): the drain's blit reads the
    // object's chips from `$1200,X` : `$1280,X` (C0/E687 for bank $7F). The ROM's heap ends at $FFFF (C0/46CA: past it the
    // machine halts). object_loader.md (THE SHEET IN THE HEAP).
    { uint8_t* heap = (uint8_t*)m + 0x10000;
      for (size_t i = 0; i < sz && cur + i <= 0xFFFFu; i++) heap[cur + i] = scratch[i]; }
    // ...and its ROM cycles (C0/46BB / C0/4825, `$0305 = 7F`): a location load's black window also covers
    // every sprite sheet its object pass decompresses.
    g_ctLzSpriteCycles += ct_lz_rom_cycles(gRomImg, (size_t)gRomImgLen, (size_t)src, 1);
    cur = (cur + (uint32_t)sz) & 0xFFFFu;
    w8(m, 0x7E0071, cur & 0xFF); w8(m, 0x7E0072, (cur >> 8) & 0xFF);
  }
}

// Ops 0x81/0x82, the NPC loaders: 0x81 (C0/4476) is ROM-direct, $1280/$1200 = the gfx table entry (C0/4518-4536); 0x82
// (C0/4590) allocates (JSR C0/5C90 at C0/4626 and the $71 advance).
// Ops 0x08 / 0x09 / 0x84 / 0x87 / 0xE3 (C0/6240, 624B, 4867, 4876, 3C05) run move.c's CtVmObjByteFamily, the graded body
// (F11): the busy flag $1C01,X, the solidity byte $1B01,X, the scheduler period $1000/$1001,X (and $D9) and the control
// lock $011F, plus 0x0D / 0x0E (C0/6295 / 62A4: $1C80,X / $1C81,X). This file mirrors its C fields from the stored bytes:
// `solid` ($1B01 bit 0, what the C collision reads), `moveAnim` (the period before the bit-7 merge, $D9), `coll` /
// `collMap` ($1C80 bits 1 / 0, the gate C0/5BA0 reads) and `snap` ($1C81). The explore flag ($011F != 0) is each caller's.
void vmObjByteOp(Mem* m, CtVmActor* a, const uint8_t* B, int hdr, int addr, int obj) {
  uint8_t op = B[addr]; CtHRet h; uint32_t X = (uint32_t)obj * 2;
  CtVmObjByteFamily(m->s, gRomImg, (int)gRomImgLen, B - hdr, addr + hdr, (int)X, &h);
  if (op == 0x84) a->solid = m->s[0x1B01 + X] & 1;
  else if (op == 0x87) a->moveAnim = m->s[0x01D9];
  else if (op == 0x0D) { a->coll = (m->s[0x1C80 + X] >> 1) & 1; a->collMap = m->s[0x1C80 + X] & 1; }   // the decoded copies
  else if (op == 0x0E) a->snap = m->s[0x1C81 + X];
}
// The placement ops 0x8B (C0/4B74, a tile), 0x8C (C0/4BC3, two locals' tile), 0x8D (C0/4C27, raw 1/16 px words) and the
// OAM priority byte op 0x8E (C0/4C74) run move.c's CtVmPlaceFamily, the graded body (F11): the position words
// $1800/$1801 / $1880/$1881, the $0F80,X-gated priority pair $0C00/$0C01 from the tile planes $7E7000 / $7E7040, and $D9 /
// $DA. This file then mirrors the C copies from what the body stored (`a->px16`/`py16` and the pixel; op 0x8E's
// `sprPrio`). field_op8c_place_from_vars.md, field_obj_priority_pair.md.
void vmPlaceOp(Mem* m, CtVmActor* a, const uint8_t* B, int hdr, int addr, int obj) {
  uint8_t op = B[addr]; CtHRet h; uint32_t X = (uint32_t)obj * 2;
  CtVmPlaceFamily(m->s, gRomImg, (int)gRomImgLen, B - hdr, addr + hdr, (int)X, &h);
  if (op == 0x8E) { a->sprPrio = B[addr + 1]; return; }            // the C read of $0F80,X
  a->px16 = m->s[0x1800 + X] | (m->s[0x1801 + X] << 8); a->py16 = m->s[0x1880 + X] | (m->s[0x1881 + X] << 8);
  a->x = a->px16 >> 4; a->hasPos = 1;
  // 0x8B / 0x8C store $1880 = $FF (the foot - 1/16): the C pixel is the foot, tile*16+16; 0x8D's raw word is kept as is.
  a->y = (op == 0x8D) ? a->py16 >> 4 : (a->py16 + 1) >> 4;
}
void npcLoadMirror(Mem* m, int obj, int hdrIdx, int mode) {
  // The loader tail's four constant stores, C0/453B-454F (op 0x81's descriptor walk) = C0/4571-458A (op 0x82 C0/4559,
  // which op 0x83 enters at C0/4557): $0C00,X = #2020 (the OAM priority pair), $1680,X = 0 (no anim mode), $1681,X = 0 (no
  // phase), $1600,X = 1 (an NPC with no FACE op faces down).
  uint32_t X = 0x7E0000u + (uint32_t)obj * 2;
  w8(m, X + 0x0C00, 0x20); w8(m, X + 0x0C01, 0x20);    // 453B / 4571 (16-bit store of #2020)
  w8(m, X + 0x1680, 0x00);                             // 4543 / 4583
  w8(m, X + 0x1681, 0x00);                             // 4548 / 4588
  w8(m, X + 0x1600, 0x01);                             // 454D / 457E
  // ...and solid, which the three NPC arms store around that shared tail (op 0x81 C0/447F before the walk,
  // op 0x82 C0/45A0 and op 0x83 C0/46EF after it). $1B01,X bit 0 is the candidate test of the object-solid
  // scan (C0/5BDB).
  w8(m, X + 0x1B01, 0x01);                             // 447F / 45A0 / 46EF
  // ...and the two the arms make on the way in: `STA $1101,X` = the load op's raw operand (C0/448A for 0x81,
  // C0/4564 for 0x82, whose record index is operand + 7) and, in C0/4557 only, `LDA #7F / STA $1200,X` (C0/4579),
  // the sheet's bank, which C0/CAD9's tile copy C0/E687 reads. Op 0x81 takes its bank from the record.
  w8(m, X + 0x1101, (uint8_t)(mode == 4 ? hdrIdx - 7 : hdrIdx));
  if (mode == 4) w8(m, X + 0x1200, 0x7F);
  // ...and the sheet's id the arm hands C0/5C90 in the direct page: C0/4620 `LDA $E4F023,X / STA $E3 / JSR C0/5C90` (op
  // 0x82's arm; D = $0100, so $7E:01E3). It outlives the load: the overworld's dust wave C2/7759 takes its phase from the
  // word at $7E:01E2 (world.c owBg3WaveTick). ow_bg3_animator.md.
  if (mode == 4 && gRomImg && gRomImgLen >= 0x250000) w8(m, 0x7E01E3, CtRomByte(gRomImg, gRomImgLen, 0x24F000 + (long)hdrIdx * 5));
  if (!gRomImg || gRomImgLen < 0x250000) return;       // palette slots assign on first render,
  loadGfxMirror(m, obj, CtRomPtr(gRomImg, gRomImgLen, 0x24F000 + (long)hdrIdx * 5, 5), mode == 3);   // not at load
}

// The PC loader C0/448D (the fixed-char ops via C0/41E4-4214, op 0x80's arms C0/42B5 / 4329 / 43DC): the NPC loader's
// descriptor walk over $E4:F000 + id*5, the graphics pointer straight from the table ([$AF],Y at C0/4529, no C0/5C90)
// and the tail C0/453B-454D; it does not write $1B01 (three NOPs at 4498-449A).
// C0/42A1-42AD / 4315-4321 / 43C8-43D4, the party arms' common prologue: STZ $1C80,X, $1A81,X = 1, $1B01,X = 1.
// pc_loader_op80.md.
void pcSlotArmCommon(Mem* m, int obj, CtVmActor* a) {
  uint32_t X = 0x7E0000u + (uint32_t)obj * 2;
  w8(m, X + 0x1C80, 0x00); a->coll = 0; a->collMap = 0;   // 42A1 / 4315 / 43C8
  w8(m, X + 0x1A81, 0x01);                                // 42A6 / 431A / 43CD
  w8(m, X + 0x1B01, 0x01); a->solid = 1;                  // 42AB / 431F / 43D2
  // 42B3 `STX $97` / 4327 `STX $99` / 43DA `STX $9B`: the party-slot table, written by the load op itself and
  // 16-bit (X is wide from the runner's REP #10), so the high byte is zeroed too. Later objects' ops and the
  // follower arm (C0/435C `LDA $97`) read it during the same load.
  if (a->moveMode <= 2) { w8(m, 0x7E0197 + (uint32_t)a->moveMode * 2, (uint8_t)(obj * 2));
                          w8(m, 0x7E0198 + (uint32_t)a->moveMode * 2, 0); }
}
// The two stores every PC load makes before its party test: $018D+id = this object's X (41E4-4214 `LDA $6D / STA
// $8D+id`, 422A-4268 for op 0x80; the char -> object table op 0xD3 reads, C0/3933) and $1101,X = the char id (4295 /
// 42B0 / 4324 / 43D7; op 0xD4 compares it, C0/394E). pc_loader_op80.md.
void pcLoaderIdStores(Mem* m, int obj, int id) {
  if (id >= 0 && id <= 6) w8(m, 0x7E018D + (uint32_t)id, (uint8_t)(obj * 2));
  w8(m, 0x7E1101 + (uint32_t)obj * 2, (uint8_t)id);
}
void pcLoadMirror(Mem* m, int obj, int id) {
  if (!gRomImg || gRomImgLen < 0x250000 || id < 0 || id > 6) return;
  uint32_t X = 0x7E0000u + (uint32_t)obj * 2;
  loadGfxMirror(m, obj, CtRomPtr(gRomImg, gRomImgLen, 0x24F000 + (long)id * 5, 5), 1);   // C0/449B-4536
  w8(m, X + 0x0C00, 0x20); w8(m, X + 0x0C01, 0x20);                   // 453B LDA #2020 / STA $0C00,X
  w8(m, X + 0x1680, 0x00);                                            // 4543
  w8(m, X + 0x1681, 0x00);                                            // 4548
  w8(m, X + 0x1600, 0x01);                                            // 454D
}

// C0/42B8-430F: the lead PC's arrival arm, after the C0/448D tables: the arrival tile $0102/$0103 -> $1801,X / $1881,X,
// `STX $0B89`, $0D00,X = 8, $1700,X = 0, cadence 1, facing = $0104 bits 0-1, the Y / X half-tiles from bits 3 / 2.
// pcPlaceDefault: the default placement's five stores, which the ROM has twice (C0/42BA/42C1/42E1/42E8/42FA and the
// follower arm's no-leader branch C0/438A-43BD). changeloc_arrival_subtile.md.
static void pcPlaceDefault(Mem* m, int obj, CtVmActor* a) {
  uint32_t X = 0x7E0000u + (uint32_t)obj * 2;
  uint8_t b4 = r8(m, 0x7E0104);
  w8(m, X + 0x1801, r8(m, 0x7E0102)); w8(m, X + 0x1881, r8(m, 0x7E0103));   // 42BA-42C1 / 438A-4391
  w8(m, X + 0x1600, (uint8_t)(b4 & 3)); a->facing = b4 & 3;                   // 42E1-42E5 / 4394-4398
  w8(m, X + 0x1880, (b4 & 0x08) ? 0x7F : 0xFF);                               // 42E8-42F7 / 439B-43AA
  w8(m, X + 0x1800, (b4 & 0x04) ? 0x00 : 0x80);                               // 42FA-430A / 43AD-43BD
}
void pcArrivalArm(Mem* m, int obj, CtVmActor* a) {
  uint32_t X = 0x7E0000u + (uint32_t)obj * 2;
  w8(m, 0x7E0B89, (uint8_t)(obj * 2)); w8(m, 0x7E0B8A, 0);                    // 42C4 STX $0B89 (X = 16-bit offset)
  w16(m, X + 0x0D00, 8); w16(m, X + 0x1700, 0);                               // 42C9-42D2
  w8(m, X + 0x1000, (uint8_t)((r8(m, X + 0x1000) & 0x80) | 1));               // 42D7-42DE
  pcPlaceDefault(m, obj, a);                                                  // 42BA/42C1/42E1/42E8/42FA
}
// C0/4356-4386: the follower arm's tail of the PC loader (slot 1 C0/4310, slot 2 C0/43C3): the ring cursors $AB/$AC/$AD
// zeroed, then with a leader ($0197 bit7 clear) the leader's $1800 / $1880 / $1600 copied and $1900 zeroed (16-bit),
// else the default placement (438A). Before it, the slot's own block 432C-4355 (43DF for slot 2; move.c ctVmPcLoad's
// PS[] table). pc_loader_op80.md.
static void pcFollowerSlotArm(Mem* m, int obj, CtVmActor* a) {
  uint32_t X = 0x7E0000u + (uint32_t)obj * 2;
  int s2 = (a->moveMode == 2);
  if (r8(m, 0x7E0178)) { w8(m, 0x7E0178, 2); w8(m, X + 0x1601, 0); }        // 432E-4336 / 43E1-43E9
  w16(m, s2 ? 0x7E0B8B : 0x7E0B8A, obj * 2);                              // 4339 / 43EC
  w16(m, X + 0x0D00, s2 ? 0x0028 : 0x0020);                              // 433C-4341 / 43EF-43F4
  w16(m, X + 0x1700, s2 ? 0x0040 : 0x0020);                              // 4344-4347 / 43F7-43FA
  w8(m, X + 0x1000, (uint8_t)((r8(m, X + 0x1000) & 0x80) | 1));          // 434C-4353 / 43FF-4406
}
void pcFollowerArm(Mem* m, int obj, CtVmActor* a) {
  pcFollowerSlotArm(m, obj, a);                                        // 432C-4353 / 43DF-4406
  w8(m, 0x7E01AB, 0); w8(m, 0x7E01AC, 0); w8(m, 0x7E01AD, 0);          // 4356 / 4358 / 435A
  int lead = r8(m, 0x7E0197);                                          // 435C LDA $97 (the lead's obj*2)
  if (lead & 0x80) {                                                   // 435E BMI ->438A: no leader yet.
    // The party table is refilled as each PC's load op runs (pcSlotArmCommon) and the init runner walks the
    // objects up from 0 (C0/58EA), so a follower takes this arm only when its object comes before the lead's.
    // It is placed on the location's arrival tile and facing, the bytes the lead will use.
    pcPlaceDefault(m, obj, a);                                         // 438A-43C2
    uint32_t X2 = 0x7E0000u + (uint32_t)obj * 2;
    a->px16 = r8(m, X2 + 0x1800) | (r8(m, X2 + 0x1801) << 8);
    a->py16 = r8(m, X2 + 0x1880) | (r8(m, X2 + 0x1881) << 8);
    a->x = a->px16 >> 4; a->y = a->py16 >> 4; a->hasPos = 1;
    if (getenv("CT_FOLDBG"))
      fprintf(stderr, "[folload] obj%d no-leader arm: arrival (%.2f,%.2f) fac=%d (ring cleared)\n",
              obj, a->px16 / 16.0, a->py16 / 16.0, a->facing);
    return;
  }
  uint32_t L = 0x7E0000u + (uint32_t)lead, X = 0x7E0000u + (uint32_t)obj * 2;
  int px = r8(m, L + 0x1800) | (r8(m, L + 0x1801) << 8);               // 4366
  int py = r8(m, L + 0x1880) | (r8(m, L + 0x1881) << 8);               // 4370
  w8(m, X + 0x1800, (uint8_t)px); w8(m, X + 0x1801, (uint8_t)(px >> 8));   // 436B
  w8(m, X + 0x1880, (uint8_t)py); w8(m, X + 0x1881, (uint8_t)(py >> 8));   // 4375
  w8(m, X + 0x1900, 0); w8(m, X + 0x1901, 0);                          // 4378 STZ $1900,X (16-bit)
  uint8_t fac = r8(m, L + 0x1600);                                     // 437F
  w8(m, X + 0x1600, fac);                                              // 4384
  a->facing = fac & 3;                                                 // the C mirrors the renderer reads
  a->px16 = px; a->py16 = py; a->x = px >> 4; a->y = py >> 4; a->hasPos = 1;
  if (getenv("CT_FOLDBG"))
    fprintf(stderr, "[folload] obj%d <- lead $%04X: pos=(%.2f,%.2f) fac=%02X (ring cleared)\n",
            obj, 0x1800 + lead, px / 16.0, py / 16.0, fac);
}
// C0/3CD0, op 0xF0's timed arm (operand low nibble != 0): rate and countdown $1C = $1D = the low nibble (3CDD/3CDF),
// target brightness $1B = the high nibble (3CE1-3CE9), `3CEB LDA #02 / TSB $18` arms the ramp (the bit C0/0C76 tests and
// op 0xF2 waits on). The immediate arm (low nibble 0) is `STA $19` alone.
// Ops 0xF0 / 0xF2 / 0xF3 (C0/3CD0, 3CFD, 3D7A) run move.c's CtVmFadeFamily, the graded body (F11): op 0xF0's $D9 and
// either the instant brightness $0119 (low nibble 0) or the timed arm $011B-$011D + `TSB $18` bit 1 that C0/1F24 ticks;
// ops 0xF2 / 0xF3 park while $0118 bit 1 / bit 3 is set. Returns the body's verdict in *h.
void vmFadeOp(Mem* m, const uint8_t* B, int hdr, int addr, int obj, CtHRet* h) {
  CtVmFadeFamily(m->s, gRomImg, (int)gRomImgLen, B - hdr, addr + hdr, obj * 2, h);
}
// The lead's arm inside the init pass. C0/42B8 stores the arrival into $1800/$1880 when the load op runs; a
// later `8B`/`8D` in the same fn0 writes the words again, and the last writer is where the location starts.
// The host places the lead at the arrival itself (field.c, after CtSceneCreate), so the arm's placement is
// recorded as "not placed by the script"; a later placement op sets hasPos again and field.c keeps it.
void pcLeadInitArm(Mem* m, int obj, CtVmActor* a) {
  pcArrivalArm(m, obj, a);                                             // 42B8-430F
  a->hasPos = 0; a->px16 = a->py16 = -1; a->x = a->y = 0;              // the arrival is the host's to place
}
void loadMonMirror(Mem* m, int obj, uint8_t id, uint8_t op2) {
  uint32_t X = 0x7E0000u + (uint32_t)obj * 2;
  int slot = (op2 & 0x7F) + 1;
  w8(m, X + 0x1101, id);
  w8(m, X + 0x1100, (op2 & 0x80) ? 6 : 5);
  w8(m, X + 0x1B01, 1);
  w8(m, X + 0x1200, 0x7F);
  if (gEnemyRecTab && id * 10 + 4 < gEnemyRecLen) w8(m, X + 0x1201, gEnemyRecTab[id * 10 + 4]);
  w8(m, X + 0x0C00, 0x20); w8(m, X + 0x0C01, 0x20);   // 4571 LDA #2020 / STA $0C00,X
  w8(m, X + 0x1600, 0x01);                            // 457E (op 0x83 enters that arm at C0/4557)
  w8(m, X + 0x1680, 0x00);                            // 4583
  w8(m, X + 0x1681, 0x00);                            // 4588
  // 47AD REP #20 .. 47C6 STA $0D00,X: a WORD -- `$0D01,X` is the attribute half the template ORs into every piece (C0/CD47
  // `$0F81,Y | $0D01,Y`): the name table bit and the flips. object_loader.md (THE SLOT IS A WORD).
  w16(m, X + 0x0D00, (uint16_t)(((slot & 0xFE) << 4) | ((slot & 1) << 3)));
  // 47C2 STX $D9 (the slot) .. 47CB LDA $D9 / AND #00FF / ASL x5 / 47D7 STA $1700,X: the OBJ template base, slot * 32 -- where
  // the drain writes the object's piece records ($7F:4802 + $1700,X) and the draw pass emits them from. MEASURED on the
  // rule's cartridge, playthrough leg 57 f1500: objects 9-11 (slots 4, 6, 7) at 0080 / 00C0 / 00E0; the port left 0000,
  // the lead's own base, so an NPC's template took the lead's place in the OAM mirror (entries 36-39, f1500 on). (THE TEMPLATE BASE)
  w16(m, X + 0x1700, (uint16_t)((slot & 0xFF) << 5));
  if (gRomImg && gRomImgLen >= 0x250000) w8(m, 0x7E01E3, CtRomByte(gRomImg, gRomImgLen, 0x24F600 + (long)id * 10));   // C0/476F-4773 `LDA $E4F600,X / STA $E3` (before the F8 test)
  if (gRomImg && gRomImgLen >= 0x250000)
    loadGfxMirror(m, obj, CtRomPtr(gRomImg, gRomImgLen, 0x24F600 + (long)id * 10, 10), id >= 0xF8);   // C0/477A: F8+ ROM-direct
  // 47DC LDA $1201,X / AND #03 / CMP #03 / BCC: a 24-piece sprite is staged on the spot -- 47E5 STX $AE / JSR C0/E12A (frame
  // 0's chips, their DMA to VRAM word $0400, the live records; move.c CtObjStageBig). (THE BIG SPRITE'S STAGING)
  if (gRomImg && (r8(m, X + 0x1201) & 3) == 3) CtObjStageBig(m->s, gRomImg, (int)gRomImgLen, obj * 2);
}

