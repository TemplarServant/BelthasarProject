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
#include "menu_ram.h"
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

// Ops 0x08 / 0x09 / 0x84 / 0x87 / 0xE3 (C0/6240, 624B, 4867, 4876, 3C05) run move.c's CtVmObjByteFamily, the graded body
// (F11): the busy flag $1C01,X, the solidity byte $1B01,X, the scheduler period $1000/$1001,X (and $D9) and the control
// lock $011F, plus 0x0D / 0x0E (C0/6295 / 62A4: $1C80,X / $1C81,X). This file mirrors its C fields from the stored bytes:
// `solid` ($1B01 bit 0, what the C collision reads), `moveAnim` (the period before the bit-7 merge, $D9), `coll` /
// `collMap` ($1C80 bits 1 / 0, the gate C0/5BA0 reads) and `snap` ($1C81). The explore flag ($011F != 0) is each caller's.
void vmObjByteOp(Mem* m, CtVmActor* a, const uint8_t* B, int hdr, int addr, int obj) {
  uint8_t op = B[addr]; CtHRet h; uint32_t X = (uint32_t)obj * 2;
  CtVmObjByteFamily(m->s, gRomImg, (int)gRomImgLen, B - hdr, addr + hdr, (int)X, &h);
  if (op == 0x84) a->solid = m->s[FV_OBJ_SOLID + X] & 1;
  else if (op == 0x87) a->moveAnim = m->s[0x01D9];
  else if (op == 0x0D) { a->coll = (m->s[FV_OBJ_COLLISION_FLAGS + X] >> 1) & 1; a->collMap = m->s[FV_OBJ_COLLISION_FLAGS + X] & 1; }   // the decoded copies
  else if (op == 0x0E) a->snap = m->s[FV_OBJ_SNAP_FLAGS + X];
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
  a->px16 = m->s[MR_FIELD_OBJ_X + X] | (m->s[MR_FIELD_OBJ_X + 1 + X] << 8); a->py16 = m->s[MR_FIELD_OBJ_Y + X] | (m->s[MR_FIELD_OBJ_Y + 1 + X] << 8);
  a->x = a->px16 >> 4; a->hasPos = 1;
  // 0x8B / 0x8C store $1880 = $FF (the foot - 1/16): the C pixel is the foot, tile*16+16; 0x8D's raw word is kept as is.
  a->y = (op == 0x8D) ? a->py16 >> 4 : (a->py16 + 1) >> 4;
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
// The object loaders, ops 0x57 / 0x5C / 0x62 / 0x68 / 0x6A / 0x6C / 0x6D and 0x80 (the PCs, C0/41E4..4214, C0/421E -> C0/426A),
// 0x81 / 0x82 (the NPCs, C0/4476, C0/4590) and 0x83 (a field enemy, C0/46DF), run move.c's CtVmLoaderFamily, the graded
// body (F11): the descriptor walk, the sheet's allocation and decompression into the $7F heap, the party slot's arms and
// their placement. This mirrors the C fields from the bytes it stored: the mode ($1100,X), the solidity ($1B01 bit 0), the
// collision gates ($1C80), the facing ($1600) and, for a follower PC, the position its arm copied from the lead ($1800 /
// $1880). `sc` is NULL in the init pass; there the lead PC's placement is the host's (field.c places it at the arrival
// after CtSceneCreate), so its C position stays unset. pc_loader_op80.md, object_loader.md.
void vmLoaderOp(CtScene* sc, Mem* m, CtVmActor* a, const uint8_t* B, int hdr, int addr, int obj) {
  uint8_t op = B[addr]; uint32_t X = (uint32_t)obj * 2; CtHRet h;
  CtVmLoaderFamily(m->s, gRomImg, (int)gRomImgLen, B - hdr, addr + hdr, (int)X, &h);
  int pc = (op == 0x80) ? B[addr + 1] : CtScenePcLoaderId(op);
  a->sprite = pc >= 0 ? pc : op == 0x81 ? B[addr + 1] : op == 0x82 ? B[addr + 1] + 7 : B[addr + 1] + 256;
  a->defined = 1;
  a->moveMode = m->s[FV_OBJ_STATE + X]; if (sc) sc->mode[obj] = a->moveMode;
  a->solid = m->s[FV_OBJ_SOLID + X] & 1;
  a->coll = (m->s[FV_OBJ_COLLISION_FLAGS + X] >> 1) & 1; a->collMap = m->s[FV_OBJ_COLLISION_FLAGS + X] & 1;
  if (sc) { sc->coll[obj] = a->coll; sc->collMap[obj] = a->collMap; }
  if (pc < 0) {                                       // the NPC and enemy loaders: no $1A81 write (a hide stands)
    a->dead = 0; a->facing = m->s[FV_OBJ_FACING + X] & 3; return;
  }
  if (a->moveMode == 0x80) return;                    // C0/428C, not in the party: $1100 = 80 and $1101 only
  a->draw = 0; a->dead = 0; a->moveAnim = 1; a->facing = m->s[FV_OBJ_FACING + X] & 3;
  if (a->moveMode == 0) {                             // C0/42B8, the lead's arrival arm
    if (!sc) { a->hasPos = 0; a->px16 = a->py16 = -1; a->x = a->y = 0; }   // the arrival is the host's to place
    return;
  }
  a->px16 = m->s[MR_FIELD_OBJ_X + X] | (m->s[MR_FIELD_OBJ_X + 1 + X] << 8);   // C0/4356-4386 (or the default placement 438A)
  a->py16 = m->s[MR_FIELD_OBJ_Y + X] | (m->s[MR_FIELD_OBJ_Y + 1 + X] << 8);
  a->x = a->px16 >> 4; a->y = a->py16 >> 4; a->hasPos = 1;
  if (sc) { sc->fx[obj] = a->px16 / 16.0; sc->fy[obj] = a->py16 / 16.0; }
  if (getenv("CT_FOLDBG")) {                          // the arm's own leader byte, C0/435C LDA $97
    int lead = m->s[FV_PARTY_LEAD];
    if (lead & 0x80)
      fprintf(stderr, "[folload] obj%d no-leader arm: arrival (%.2f,%.2f) fac=%d (ring cleared)\n",
              obj, a->px16 / 16.0, a->py16 / 16.0, a->facing);
    else
      fprintf(stderr, "[folload] obj%d <- lead $%04X: pos=(%.2f,%.2f) fac=%02X (ring cleared)\n",
              obj, 0x1800 + lead, a->px16 / 16.0, a->py16 / 16.0, m->s[FV_OBJ_FACING + X]);
  }
}
