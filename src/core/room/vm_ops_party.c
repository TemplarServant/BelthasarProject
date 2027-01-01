// vm_ops_party.c - the script's ops on the party: who is in it, loaded or sent to walk.
#include "field_ops.h"
#include "bank7f_ram.h"
#include "field_vm.h"   // the field's work-RAM bytes by name (P1)
#include "battle_ram.h"
#include "field_ram.h"
#include "menu_ram.h"
#include "move_priv.h"

// C0/32C8 and its four copies (ops 0xD9 / 0xDA): release one party slot's object. `xr` = the index the reads use
// (32CA's 16-bit LDX $97, or TAX at 3350, 33D7, 34A3, 34F6); `lit` = the literal parked in $1180 ($171F / $173F /
// $175F for 0xD9, $16FF for 0xDA). field_d9_party_walk.md.
static void ctVmPartyRelease(uint8_t* r, int dp, int xr, int lit) {
  int prio = r[(FV_OBJ_LEVEL + xr) & 0xFFFF];                          // 32CC LDA $1C00,X
  int prod = (prio * 0x80) & 0xFFFF;                             // 32CF/32D2 $4202 x $4203 -> $4216
  int dpv  = r[dp] | (r[dp + 1] << 8);                           // 32DF ADC $97 -- a 16-bit read
  int off  = (prod + dpv) & 0xFFFF;                              // 32DB/32DC/32DF CLC / LDA / ADC
  PUT16(r, TMP_RELEASE_SAVE_OFFSET, off);                        // 32E1 STA $D9 (16-bit)
  int slot = r[(FV_OBJ_IP + xr) & 0xFFFF] | (r[(FV_OBJ_IP + 1 + xr) & 0xFFFF] << 8);   // 32E3 (16-bit)
  // STA $7F0580,X is a long store, so the 24-bit sum could leave WRAM; guarded, not modelled (no reachable offset
  // gets near it).
  { int ea = (0x7E0000 + FV_CALL_SAVE + off) & 0xFFFFFF;                        // 32E8
    if (ea >= 0x7E0000 && ea <= 0x7FFFFE) {
      r[ea - 0x7E0000]     = (uint8_t)slot;
      r[ea - 0x7E0000 + 1] = (uint8_t)(slot >> 8); } }
  r[(FV_OBJ_IP + dpv) & 0xFFFF] = (uint8_t)lit;                     // 32EC LDX $97 -- 16-bit, always
  r[(FV_OBJ_IP + 1 + dpv) & 0xFFFF] = (uint8_t)(lit >> 8);              // 32F1 STA $1180,X (16-bit)
  // SEP #30 at 32F4 zeroes XH, so the four stores below index by the low byte of the value just loaded.
  int x8 = dpv & 0xFF;
  r[FV_OBJ_LEVEL + x8] = 0x00;                                         // 32F8
  r[FV_OBJ_LEG_ARMED + x8] = 0x00; r[FV_OBJ_STEP_TICKET + x8] = 0x00; r[FV_OBJ_SCHED_COUNTDOWN + x8] = 0x00;   // 32FB / 32FE / 3301
}

// C0/3284 and C0/3484: the five-store clear both ops run before releasing anything. The ROM stores to $7F0C00,X and
// $7F0D00,X twice each with X unchanged (`9F 00 0C 7F` x2, `9F 00 0D 7F` x2, `9F 00 0F 7F`); kept as is.
static void ctVmPartyClear(uint8_t* r) {
  r[MR_FIELD_FOLLOW_RING_CURSOR] = r[FV_RING_HEAD]; r[MR_FIELD_FOLLOW_RING_CURSOR + 1] = r[FV_RING_HEAD];                  // 327D/327F/3281 LDA $AB / STA $AC/$AD
  int x = r[FV_RING_HEAD];                                             // 3283 TAX (zero-extended)
  r[FV_RING_VEL_X + x] = 0x00; r[FV_RING_VEL_X + x] = 0x00;                  // 3286 / 328A -- the same address
  r[FV_RING_PREADJ_X + x] = 0x00; r[FV_RING_PREADJ_X + x] = 0x00;                  // 328E / 3292 -- likewise
  r[FV_RING_SHAPE + x] = 0x00;                                         // 3296
}

// C0/3306, 338B and 3412 -- stash one slot's two script-supplied coordinates and the quadrant their
// sign bits name. Three rows of stride $20 at $7F3728 / $7F3748 / $7F3768.
static void ctVmPartyDest(uint8_t* r, const uint8_t* S, int ip, int step, int row) {
  int a = S[(ip + step) & 0xFFFF];                               // 3309
  r[TMP_WALK_DEST_X] = (uint8_t)a;                               // 330D STA $DB
  r[B7_IMAGE(row)]     = (uint8_t)(a & 0x7F);                    // 3311 STA $7F3728
  int b = S[(ip + step + 1) & 0xFFFF];                           // 3316
  r[TMP_WALK_DEST_Y] = (uint8_t)b;                               // 331A STA $DD
  r[B7_IMAGE(row) + 1] = (uint8_t)(b & 0x7F);                    // 331E STA $7F3729
  // 3322-333C: the two BMI pairs collapse to the two sign bits, high one first.
  r[B7_IMAGE(row) + 3] = (uint8_t)(((a & 0x80) ? 2 : 0) | ((b & 0x80) ? 1 : 0));   // 333C
}

// Ops 0xD9 (C0/326C, scatter the party onto the walk programs $7F3720 / 3740 / 3760) and 0xDA (C0/345A, hand the
// followers back to the regroup program $7F3700): one body for the graded runner and the live VM (ct_vm.c step()).
// `hk` (NULL in the runner) lets a host mirror its own state: `ringReset` runs before the ring clear C0/327D / 347D,
// `claim` before each slot's release C0/32C8 reads $1C00,X / $1180,X, `release` after it (x8 = the released object * 2,
// the low byte the four stores index by).
// field_d9_party_walk.md, scene439_control_release.md, party_follower_ring.md. Returns 1 if the op was one of them.
int CtVmPartyWalkFamily(uint8_t* r, const uint8_t* S, int ip, const CtVmPartyHooks* hk, CtHRet* out) {
  CtHRet h; int op = S[ip & 0xFFFF];
#define PW_RING() do { if (hk && hk->ringReset) hk->ringReset(hk->ctx); ctVmPartyClear(r); } while (0)
#define PW_REL(dp, xr, lit) do { if (hk && hk->claim) hk->claim(hk->ctx, (xr) & 0xFFFF); \
                             ctVmPartyRelease(r, (dp), (xr), (lit)); \
                             if (hk && hk->release) hk->release(hk->ctx, r[(dp)] & 0xFF); } while (0)
  if (op == FOP_WALK_PARTY_TO_TILES) {
    // C0/326C: scatter the party. Seven bytes (three slots x two coordinates), driven by the phase counter $7F03FC:
    // phase 0 releases each occupied slot and stashes its destination, 1..3 park at ip, >= 4 is the completion check
    // (the only path that consumes the bytes). field_d9_party_walk.md.
    r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);      // 326C STY $C7 (16-bit)
    int ph = r[FV_LOCAL_VARS + 0x1FC];                                          // 326E LDA $7F03FC
    if (ph != 0) {                                                // 3272 BEQ ->32C8
      if (ph < 0x04) { h.ip = ip; h.carry = 0; h.ok = 1; goto pwdone; } // 3274/3276 -- 3278 TYX / CLC
      PW_RING();                                          // 327B..3296
      // 329A/32A4/32AE: a slot not flagged in bit 7 whose $1C00 priority is still 0 parks the whole op
      // (BEQ ->3278); it completes only once every occupied slot's priority is non-zero.
      for (int s = 0; s < 3; s++) {
        int v = r[FV_PARTY_LEAD + s * 2];
        if (!(v & 0x80) && r[FV_OBJ_LEVEL + v] == 0) { h.ip = ip; h.carry = 0; h.ok = 1; goto pwdone; }
      }
      r[FV_LOCAL_VARS + 0x1FC] = 0x00;                                          // 32B8/32BA reset the phase
      h.ip = (ip + 7) & 0xFFFF; h.carry = 0; h.ok = 1;            // 32BE x7 INY / TYX / CLC
      goto pwdone;
    }
    r[FR_PLAYER_CONTROL] = 0x00;                                             // 32C8 STZ $1F
    // Slot 0 is released without a bit-7 test, and takes its read index from a 16-bit LDX $97 rather than a
    // zero-extended TAX.
    PW_REL(FV_PARTY_LEAD, r[FV_PARTY_LEAD] | (r[FV_PARTY_LEAD + 1] << 8), 0x171F);   // 32CA..3301
    ctVmPartyDest(r, S, ip, 1, 0x3728);                              // 3306..333C
    static const struct { int dp, lit, row, step, phase; } SL[2] = {
      { FV_PARTY_MEMBER2, 0x173F, 0x3748, 3, 0x03 }, { FV_PARTY_MEMBER3, 0x175F, 0x3768, 5, 0x02 } };
    for (int s = 0; s < 2; s++) {
      if (r[SL[s].dp] & 0x80) {                                   // 3344 BPL / 33CB BPL
        r[FV_LOCAL_VARS + 0x1FC] = (uint8_t)SL[s].phase;                        // 3346 #03 / 33CD #02
        h.ip = ip; h.carry = 0; h.ok = 1; goto pwdone;             // 334C LDX $C7 / CLC
      }
      PW_REL(SL[s].dp, r[SL[s].dp], SL[s].lit);      // 3350.. / 33D7..
      ctVmPartyDest(r, S, ip, SL[s].step, SL[s].row);                // 338B.. / 3412..
    }
    r[FV_LOCAL_VARS + 0x1FC] = 0x01;                                            // 3450/3452
    h.ip = ip; h.carry = 0; h.ok = 1;                             // 3456 LDX $C7 / CLC
    goto pwdone;
  }
  if (op == FOP_REGROUP_PARTY) {
    // C0/345A -- the one-byte sibling of 0xD9, releasing slots 1 and 2 only, on its own phase
    // counter $7F03FE and behind the $0154 bit-0 latch. Both its copies park $16FF in $1180,
    // where 0xD9 uses three different literals.
    r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);      // 345A STY $C7
    if (r[FV_PARTY_MEMBER2] & 0x80) {                                       // 345F/3461 BPL ->3466
      h.ip = (ip + 1) & 0xFFFF; h.carry = 0; h.ok = 1; goto pwdone;     // 3463 INX / CLC
    }
    if (r[FR_SCRIPT_REQUEST_FLAGS] & 0x01) {                                       // 3466/3468 BIT #01
      // The latch is up: a later visit, waiting for the phase to reach 3.
      if (r[FV_LOCAL_VARS + 0x1FE] < 0x03) { h.ip = ip; h.carry = 0; h.ok = 1; goto pwdone; }   // 3470/3472 -- 3474
      r[FR_SCRIPT_REQUEST_FLAGS] = (uint8_t)(r[FR_SCRIPT_REQUEST_FLAGS] & (uint8_t)~0x01);          // 3477/3479 TRB $54
      PW_RING();                                          // 347B..3496
      h.ip = (ip + 1) & 0xFFFF; h.carry = 1; h.ok = 1; goto pwdone;     // 349A LDX $C7 / INX / SEC
    }
    // 349F STX $C3: a second 16-bit IP spill, to a different pair than $C7 (0xD9 reloads from $C7 only).
    PUT16(r, TMP_REGROUP_IP, ip);                                 // 349F
    PW_REL(FV_PARTY_MEMBER2, r[FV_PARTY_MEMBER2], 0x16FF);     // 34A1..34D9
    if (r[FV_PARTY_MEMBER3] & 0x80) {                                       // 34E2/34E4 BPL ->34F4
      r[FV_LOCAL_VARS + 0x1FE] = 0x02;                                          // 34E6/34E8
      r[FR_SCRIPT_REQUEST_FLAGS] = (uint8_t)(r[FR_SCRIPT_REQUEST_FLAGS] | 0x01);                    // 34EE/34F0 TSB $54
      h.ip = ip; h.carry = 0; h.ok = 1; goto pwdone;                    // 34EC LDX $C7 / CLC
    }
    PUT16(r, TMP_REGROUP_IP, ip);                                 // 34F4 STX $C3 (same value)
    PW_REL(FV_PARTY_MEMBER3, r[FV_PARTY_MEMBER3], 0x16FF);     // 34F6..352C
    r[FV_LOCAL_VARS + 0x1FE] = 0x01;                                            // 3533/3535
    r[FR_SCRIPT_REQUEST_FLAGS] = (uint8_t)(r[FR_SCRIPT_REQUEST_FLAGS] | 0x01);                      // 3539/353B TSB $54
    h.ip = ip; h.carry = 0; h.ok = 1; goto pwdone;                      // 3531 LDX $C3 / CLC
  }
  return 0;
pwdone:
#undef PW_RING
#undef PW_REL
  *out = h;
  return 1;
}

// C0/4B9F-4BBD and C0/4C4F-4C6E: one tile-attribute block with two entries. Op 0x8B reaches it with a tile built
// from its operands, op 0x8D with the object's current tile; the two copies are the same instructions.
// The reads are LDA long,X, so $7E7000 + t can cross into $7F (a plain add in the flat image). Rows are 64 tiles on
// a 256-byte pitch, so the planes at +$00 and +$40 do not overlap (the same layout as the plane at $7E7080).
void ctVmTileAttr(uint8_t* r, int idx, int t) {
  int a1 = ((r[FR_TILE_PROP1 + t] & 0x40) >> 2) | 0x20;     // AND #40 / LSR / LSR / ORA #20
  r[TMP_PLACE_PRIO_HIGH] = (uint8_t)a1;              // 4BA9 / 4C59 -- $D9 is reused, no longer the tile
  int a2 = ((r[FR_TILE_PROP2 + t] & 0x40) >> 2) | 0x20;     // the second plane
  r[FV_OBJ_PRIO + idx] = (uint8_t)a2;                     // 4BB7 / 4C67 -- from $7E7040
  r[FV_OBJ_PRIO + 1 + idx] = (uint8_t)a1;                     // 4BBA / 4C6A -- from $7E7000, via $D9
}

// C0/426A: the join op 0x80 and its seven immediate siblings share. Op 0x80 fetched an operand with 421E INY (Y =
// ip+1 here); ops 0x57/0x5C/0x62/0x68/0x6A/0x6C/0x6D hardwire the id and leave Y = ip. C0/448D's own INY then gives
// 0x80 a two-byte encoding and the siblings a one-byte one. `yIn` is Y at 426A.
void ctVmPcLoad(uint8_t* r, const uint8_t* rom, int romLen, int idx, int id, int yIn,
                       CtHRet* hp) {
  // 426C / 4276 / 4281: the three active party slots, $7E2980-2982.
  int slot = (id == r[BR_PARTY_CHAR_ID]) ? 0 : (id == r[BR_PARTY_CHAR_ID + 1]) ? 1 : (id == r[BR_PARTY_CHAR_ID + 2]) ? 2 : -1;
  if (slot < 0) {
    // 428C: not in the party. The only arm that does not call C0/448D, so Y is still ip+1 and it supplies the
    // INX at 4299 the other arms do not need. All four arms return ip+2.
    r[FV_OBJ_STATE + idx] = 0x80;                            // 4290 -- inactive
    r[FV_OBJ_LOAD_ID + idx] = (uint8_t)id;                     // 4295
    hp->ip = (yIn + 1) & 0xFFFF; hp->carry = 1; hp->ok = 1; return;
  }
  // 429C / 4310 / 43C3 -- one skeleton, three per-slot constants.
  static const struct { int spill, slotTbl, oamBase, tplBase; } PS[3] = {
    { FV_PARTY_LEAD,    FV_OBJ_SLOT_OWNER + 1, 0x0008, 0x0000 },   // 42B3 / 42C4 / 42CC / 42D2
    { FV_PARTY_MEMBER2, FV_OBJ_SLOT_OWNER + 2, 0x0020, 0x0020 },   // 4327 / 4339 / 4341 / 4347
    { FV_PARTY_MEMBER3, FV_OBJ_SLOT_OWNER + 3, 0x0028, 0x0040 },   // 43DA / 43EC / 43F4 / 43FA
  };
  r[FV_OBJ_STATE + idx] = (uint8_t)slot;                     // 429E -- A still holds the slot number
  r[FV_OBJ_COLLISION_FLAGS + idx] = 0x00;                              // 42A1 STZ $1C80,X
  r[FV_OBJ_VISIBLE + idx] = 0x01;                              // 42A6
  r[FV_OBJ_SOLID + idx] = 0x01;                              // 42AB -- C0/448D does not write this
  r[FV_OBJ_LOAD_ID + idx] = (uint8_t)id;                       // 42B0 LDA $D9 / STA $1101,X
  // 42B3 STX $97 is 16-bit (X is wide from the runner's REP #10 at 5A9E), so it writes $0197 and $0198; STX $0B89
  // below likewise touches $0B8A, slot 1's entry, which slot 1 overwrites in its turn.
  r[PS[slot].spill]     = (uint8_t)idx;
  r[PS[slot].spill + 1] = (uint8_t)(idx >> 8);
  ctPcLoad(r, rom, romLen, idx, id, yIn);                    // 42B5 / 4329 / 43DC JSR C0/448D
  if (slot != 0) {                                     // 432E / 43E1 -- the leader has no such
    if (r[FV_JOINER_ANIMATES_FIRST]) { r[FV_JOINER_ANIMATES_FIRST] = 0x02;   //   block; slots 1 and 2 both do
         r[FV_OBJ_ANIM_TIMER + idx] = 0x00; } }       //   `LDA $78 / BEQ / LDA #02 / STZ $1601,X`
  r[PS[slot].slotTbl]     = (uint8_t)idx;              // 42C4 STX $0B89 -- 16-bit, see above
  r[PS[slot].slotTbl + 1] = (uint8_t)(idx >> 8);
  r[FV_OBJ_TILE_BASE + idx] = (uint8_t)PS[slot].oamBase;         // 42CC STA $0D00,X (16-bit)
  r[FV_OBJ_TILE_BASE + 1 + idx] = (uint8_t)(PS[slot].oamBase >> 8);
  r[FV_OBJ_TEMPLATE_OFFSET + idx] = (uint8_t)PS[slot].tplBase;         // 42D2 STA $1700,X (16-bit)
  r[FV_OBJ_TEMPLATE_OFFSET + 1 + idx] = (uint8_t)(PS[slot].tplBase >> 8);
  r[FV_OBJ_SCHED_PERIOD + idx] = (uint8_t)((r[FV_OBJ_SCHED_PERIOD + idx] & 0x80) | 0x01);   // 42D7-42DE: keep bit 7 only
  if (slot == 0) {
    // The leader always takes the default placement. In the ROM its five stores straddle the block above
    // (42BA/42BF before, 42E1/42E8/42FA after); the addresses are distinct, so grouping them changes nothing. They
    // must come after C0/448D, which sets $1600,X = 1 at 454D (overwritten at 42E5).
    ctPcPlaceDefault(r, idx);
  } else {
    r[FV_RING_HEAD] = 0x00; r[MR_FIELD_FOLLOW_RING_CURSOR] = 0x00; r[MR_FIELD_FOLLOW_RING_CURSOR + 1] = 0x00;   // 4356 / 4409 STZ $AB/$AC/$AD --
                                                // the party path-history cursor
    int lead = r[FV_PARTY_LEAD];                              // 435C / 440F LDA $97 (8-bit)
    if (lead & 0x80) ctPcPlaceDefault(r, idx);         // 435E BMI -- bit 7 = no leader
    else {
      // 4360-4386: follow the leader. 4362 AND #00FF / 4365 TAX zero-extends the byte for the $1800 read, but 436E
      // and 437D are 16-bit LDX $97 and also read $0198. $0198 is 0 in every reachable state (42B3's 16-bit STX
      // writes it), so the two agree; both widths are kept as the ROM has them.
      int leadW = (r[FV_PARTY_LEAD] | (r[FV_PARTY_LEAD + 1] << 8)) & 0x1FFFF;
      r[MR_FIELD_OBJ_X + idx] = r[MR_FIELD_OBJ_X + lead];              // 4366 / 436B, via the zero-extended X
      r[MR_FIELD_OBJ_X + 1 + idx] = r[MR_FIELD_OBJ_X + 1 + lead];
      r[MR_FIELD_OBJ_Y + idx] = r[MR_FIELD_OBJ_Y + leadW];             // 4370 / 4375, via the wide X
      r[MR_FIELD_OBJ_Y + 1 + idx] = r[MR_FIELD_OBJ_Y + 1 + leadW];
      r[FV_OBJ_VEL_X + idx] = 0x00; r[FV_OBJ_VEL_X + 1 + idx] = 0x00;  // 4378 STZ $1900,X -- 16-bit, so
      r[FV_OBJ_FACING + idx] = r[FV_OBJ_FACING + leadW];             // 437F / 4384, also via the wide X    it clears both
    }
  }
  hp->ip = (yIn + 1) & 0xFFFF; hp->carry = 1; hp->ok = 1;
}

// ---- The $C2 party / roster / inventory-count family: C0/388D (0xCF), 38BE (0xD0), 38D3 (0xD1), 38E8 (0xD2),
// 37F9 (0xD7), 3919 (0xD3), 394E (0xD4), 3A68 (0xD5), 3E5C/3E6E/3E75 (0xF8/0xF9/0xFA) ----
// All reach JSL $C2:8004 with a leaf index; shared with the live VM (ct_vm.c). The carry varies by op, so it comes
// back in `out`. Returns 1 if `script[ip]` is in it. field_party_gate_family.md, vm_two_implementations.md.
int CtVmPartyGateFamily(uint8_t* r, const uint8_t* rom, int romLen,
                        const uint8_t* script, int ip, CtHRet* out) {
  int op = script[ip];
  switch (op) {
      case FOP_IF_PC_IN_ROSTER: case FOP_ADD_PC_TO_RESERVE: case FOP_REMOVE_PC_FROM_ROSTER: case FOP_IF_PC_IN_PARTY:
      case FOP_COUNT_ITEM: {
        // The simple half: C0/388D (0xCF), 38BE (0xD0), 38D3 (0xD1), 38E8 (0xD2), 37F9 (0xD7). The operand is at ip+1 and
        // $01C7 (16-bit) gets ip+2; 0xCF-0xD2 TAY the operand, 0xD7 TAX it (the item id leaf 12 reads from $04C9).
        // field_party_gate_family.md.
        int arg = script[(ip + 1) & 0xFFFF];                   // 38EC / 37FD
        int spill = (ip + 2) & 0xFFFF;
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)spill; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(spill >> 8);   // 38F1 STX $C7, 16-bit
        int leaf = (op == FOP_IF_PC_IN_PARTY) ? 0 : (op == FOP_IF_PC_IN_ROSTER) ? 3 : (op == FOP_ADD_PC_TO_RESERVE) ? 4 : (op == FOP_REMOVE_PC_FROM_ROSTER) ? 5 : 12;
        int a = ctVmC2Gate(r, rom, romLen, leaf, op == FOP_COUNT_ITEM ? ip : arg, op == FOP_COUNT_ITEM ? arg : spill, 0);
        if (op == FOP_ADD_PC_TO_RESERVE || op == FOP_REMOVE_PC_FROM_ROSTER) {
          // 38D0 LDX $C7 / RTS, no SEC or CLC: the gate's PHP/PLP returns the entry carry 0, so the visit ends.
          out->ip = spill; out->carry = 0; out->ok = 1; return 1;
        }
        if (op == FOP_COUNT_ITEM) {
          // 380B STA $D9 (8-bit) then the count is mirrored into the scene array at operand2*2.
          r[TMP_VAR_VALUE] = (uint8_t)a;                              // 380B
          int slot = script[spill];                              // 380F LDA $7F2001,X
          r[FV_LOCAL_VARS + ((slot * 2) & 0xFFFF)] = (uint8_t)a;            // 381E STA $7F0200,X
          out->ip = (spill + 1) & 0xFFFF; out->carry = 1; out->ok = 1; return 1;  // 3822 LDX $C7 / INX / SEC
        }
        // 0xCF and 0xD2: CMP #00 / BNE: the jump is taken when the leaf returned non-zero (PC absent). The
        // displacement is read at the spill and added to it.
        if (a == 0) { out->ip = (spill + 1) & 0xFFFF; out->carry = 1; out->ok = 1; return 1; }   // 38FE/3900/SEC
        int disp = script[spill];                                // 3905 / 38AA
        PUT16(r, TMP_JUMP_DISTANCE, disp);                            // 390E STA $D9, 16-bit after
        out->ip = (spill + disp) & 0xFFFF; out->carry = 1; out->ok = 1; return 1; //   AND #00FF; 3912 ADC $D9
      }
      case FOP_EQUIP_ITEM: {
        // C0/3A68: equip, `D5 pc item`. TYX / INX / TDC / XBA / LDA $7F2001,X / INX / TAY (Y = the PC) / LDA $7F2001,X
        // / INX / STX $C7 / TAX (X = the item) / LDA #0A / JSL C2/8004 (leaf 10) / LDX $C7 / RTS: no SEC or CLC, so the
        // gate's PHP/PLP hands back the entry carry 0 and the visit ends, as 0xD0/0xD1's.
        int spill = (ip + 3) & 0xFFFF;
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)spill; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(spill >> 8);   // 3A77 STX $C7, 16-bit
        ctVmC2Gate(r, rom, romLen, 10, script[(ip + 1) & 0xFFFF], script[(ip + 2) & 0xFFFF], 0);
        out->ip = spill; out->carry = 0; out->ok = 1; return 1;
      }
      case FOP_ADD_PC_TO_PARTY: {
        // C0/3919: join. Leaf 1 puts the char id in the active party; then $018D + charid (that PC's object index)
        // goes into the first empty one of $0199 / $019B. Length 2; the visit ends (entry carry).
        int arg = script[(ip + 1) & 0xFFFF];
        int spill = (ip + 2) & 0xFFFF;
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)spill; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(spill >> 8);   // 3922
        PUT16(r, TMP_CHAR_ID, arg);                                   // 3925 STA $D9 / 3927 STZ $DA
        ctVmC2Gate(r, rom, romLen, 1, arg, spill, 0);                 // 3929 LDA #01 / 392B JSL
        r[FV_JOINER_ANIMATES_FIRST] = 0x01;                           // 392F LDA #01 / 3931 STA $78
        int t = r[(FV_PC_OBJECT + arg) & 0x1FFFF];                    // 3933 LDX $D9 (16-bit) / 3937
        if (!(t & 0x80)) {                                            // 3939 BMI ->394B
          r[TMP_JOINER_OBJ] = (uint8_t)t;                             // 393B STA $DB
          if (r[FV_PARTY_MEMBER2] & 0x80) r[FV_PARTY_MEMBER2] = (uint8_t)t;               // 393D LDA $99 / 393F BPL
          else r[FV_PARTY_MEMBER3] = (uint8_t)t;                                // 3947 LDA $DB / 3949 STA $9B
        }
        out->ip = spill; out->carry = 0; out->ok = 1; return 1;                   // 394B LDX $C7 / RTS
      }
      case FOP_MOVE_PC_TO_RESERVE: {
        // C0/394E: leave. It scans the party object slots $0197/$0199/$019B for the operand's $1101,X before the gate;
        // the scan stops at the first empty slot (3998 BMI ->39B1, into the compaction). The carry is the last CMP $D9
        // that ran. field_party_gate_family.md.
        int arg = script[(ip + 1) & 0xFFFF];
        int spill = (ip + 2) & 0xFFFF;
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)spill; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(spill >> 8);   // 3955 STX $C7, 16-bit
        r[TMP_CHAR_ID] = (uint8_t)arg;                                // 3957 STA $D9 -- 8-bit,
        int carry = 0, gx = spill, done = 0;                          //   $01DA is not touched
        int s0 = r[FV_PARTY_LEAD];                                           // 395B LDA $97
        if (!(s0 & 0x80)) {                                           // 395D BMI ->3994
          gx = s0;                                                    // 395F TAX
          carry = (r[FV_OBJ_LOAD_ID + s0] >= arg);                            // 3960 / 3963 CMP $D9
          if (r[FV_OBJ_LOAD_ID + s0] == arg) {                                // 3965 BNE ->3994
            r[FV_OBJ_STATE + s0] = 0x03;                                    // 3967 / 3969
            int s1 = r[FV_PARTY_MEMBER2];                                       // 396C LDA $99
            if (!(s1 & 0x80)) {                                       // 396E BMI ->3980
              gx = s1; r[FV_OBJ_STATE + s1] = 0x00;                         // 3970 TAX / 3971 / 3973
              int s2 = r[FV_PARTY_MEMBER3];                                     // 3976 LDA $9B
              if (!(s2 & 0x80)) { gx = s2; r[FV_OBJ_STATE + s2] = 0x01; }   // 3978 BMI / 397A TAX / 397D
            }
            r[FV_PARTY_LEAD] = r[FV_PARTY_MEMBER2];                                    // 3980 / 3982
            r[FV_PARTY_MEMBER2] = r[FV_PARTY_MEMBER3];                                    // 3984 / 3986
            r[FV_PARTY_MEMBER3] = 0x80;                                         // 3988 / 398A
            ctVm39E1(r); ctVm39F4(r); gx = 0x2200;                    // 398C / 398F -- MVN ends here
            done = 1;                                                 // 3992 BRA ->39D3
          }
        }
        if (!done) {
          int s1 = r[FV_PARTY_MEMBER2];                                         // 3996 LDA $99
          if (s1 & 0x80) {                                            // 3998 BMI ->39B1
            r[FV_PARTY_MEMBER2] = r[FV_PARTY_MEMBER3]; r[FV_PARTY_MEMBER3] = 0x80;                  // 39B1-39B7
            ctVm39F4(r); gx = 0x2200; done = 1;                       // 39B9 JSR C0/39F4
          } else {
            gx = s1;                                                  // 399A TAX
            carry = (r[FV_OBJ_LOAD_ID + s1] >= arg);                          // 399B / 399E CMP $D9
            if (r[FV_OBJ_LOAD_ID + s1] == arg) {                              // 39A0 BNE ->39BE
              r[FV_OBJ_STATE + s1] = 0x03;                                  // 39A2 / 39A4
              int s2 = r[FV_PARTY_MEMBER3];                                     // 39A7 LDA $9B
              if (!(s2 & 0x80)) { gx = s2; r[FV_OBJ_STATE + s2] = 0x01; }   // 39A9 BMI / 39AB TAX / 39AE
              r[FV_PARTY_MEMBER2] = r[FV_PARTY_MEMBER3]; r[FV_PARTY_MEMBER3] = 0x80;                // 39B1-39B7
              ctVm39F4(r); gx = 0x2200; done = 1;                     // 39B9 JSR C0/39F4
            }
          }
        }
        if (!done) {
          int s2 = r[FV_PARTY_MEMBER3];                                         // 39BE LDA $9B
          if (!(s2 & 0x80)) {                                         // 39C0 BMI ->39D3
            gx = s2;                                                  // 39C2 TAX
            carry = (r[FV_OBJ_LOAD_ID + s2] >= arg);                          // 39C3 / 39C6 CMP $D9
            if (r[FV_OBJ_LOAD_ID + s2] == arg) {                              // 39C8 BNE ->39D3
              r[FV_OBJ_STATE + s2] = 0x03;                                  // 39CA / 39CC
              r[FV_PARTY_MEMBER3] = (uint8_t)(r[FV_PARTY_MEMBER3] | 0x80);                // 39CF LDA #80 / 39D1 TSB $9B
            }
          }
        }
        ctVmC2Gate(r, rom, romLen, 2, arg, gx, 0);                    // 39D7 TAY / 39D8 LDA #02
        out->ip = spill; out->carry = carry; out->ok = 1; return 1;               // 39DE LDX $C7 / RTS
      }
      case FOP_DROP_PC_FROM_PARTY: {
        // C0/3A07: a PC leaves the active party in place (no gate, no compaction -- the hole op 0xD4 never leaves):
        // the first of $0197 / $0199 / $019B whose object ($1101,X) is the operand's char gets move mode 3, the slot
        // byte 80 and its roster byte $2980 / $2981 / $2982 80. Length 2. The carry is the last `CMP $D9` (or the entry
        // 0 with every slot empty): a match continues the visit. (Robo before the R-series, leg 54.)
        int arg = script[(ip + 1) & 0xFFFF];
        int spill = (ip + 2) & 0xFFFF;
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)spill; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(spill >> 8);   // 3A0E STX $C7, 16-bit
        r[TMP_CHAR_ID] = (uint8_t)arg;                                // 3A10 STA $D9
        int carry = 0;
        static const int slotAt[3] = { FV_PARTY_LEAD, FV_PARTY_MEMBER2, FV_PARTY_MEMBER3 };
        for (int k = 0; k < 3; k++) {                                 // 3A14 / 3A31 / 3A4C
          int sl = r[slotAt[k]];
          if (sl & 0x80) continue;                                    // BMI -> the next slot
          carry = (r[FV_OBJ_LOAD_ID + sl] >= arg);                            // CMP $D9
          if (r[FV_OBJ_LOAD_ID + sl] != arg) continue;                        // BNE -> the next slot
          r[FV_OBJ_STATE + sl] = 0x03;                                      // LDA #03 / STA $1100,X
          r[slotAt[k]] = 0x80; r[BR_PARTY_CHAR_ID + k] = 0x80;                  // LDA #80 / STA $97 / STA $7E2980 (+k)
          break;                                                      // BRA ->3A65
        }
        out->ip = spill; out->carry = carry; out->ok = 1; return 1;   // 3A65 LDX $C7 / RTS
      }
      case FOP_HEAL_ALL_PCS: case FOP_HEAL_ALL_PCS_HP: case FOP_HEAL_ALL_PCS_MP: {
        // C0/3E5C / 3E6E / 3E75: heal the party. One byte each (INY / STY $C7, nothing read from the script). 0xF9
        // runs leaf 6 (max HP), 0xFA leaf 7 (refill MP), 0xF8 both, so its epilogue runs twice. X at the JSL is
        // the dispatch's opcode*2 (these ops never load X).
        int spill = (ip + 1) & 0xFFFF, ey = spill;
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)spill; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(spill >> 8);   // 3E5D STY $C7, 16-bit
        if (op != FOP_HEAL_ALL_PCS_MP) ctVmC2Gate(r, rom, romLen, 6, spill, op * 2, &ey);  // 3E5F LDA #06 / 3E61
        // The second call sees neither of the first call's arguments: X is $30 (see the gate) and Y is what
        // C2/82E1's 8306 TAY left, so $04C9 goes $F0 -> $30 and $04C0 goes ip+1 -> a relic id.
        if (op != FOP_HEAL_ALL_PCS_HP) ctVmC2Gate(r, rom, romLen, 7, op == FOP_HEAL_ALL_PCS ? ey : spill,
                                   op == FOP_HEAL_ALL_PCS ? 0x30 : op * 2, 0);
        out->ip = spill; out->carry = 0; out->ok = 1; return 1;                   // 3E6B LDX $C7 / RTS -- yields
      }
    default: return 0;
  }
}
