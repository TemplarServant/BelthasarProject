// move.c - how a room's objects move: the step from a heading and a speed, the walls, the snap to a target.
#include "romview.h"     // the ROM's small tables from ct_assets.dat (CT_ASSET_TABLE)
// A byte of the ROM the sprite engine reads (the sprite tables, frames, palettes, tiles): the container's named
// table when one covers it (CT_ASSET_TABLE, romview.h), else the ROM's.
#define MR(o) CtRomByte(rom, 0x400000L, (long)(o))
#include "field_vm.h"   // the field's work-RAM bytes by name (P1)
#include "battle_ram.h"
#include "field_ram.h"
#include "menu_ram.h"
#include "collision.h"   // CtCollisionActorMovable (the 5B95 actor-collision)
#include "move_priv.h"

// One velocity component through the hardware multiplier: AD08 STA $4202 = speed, $4203 = |table value|, and
// the ROM reads $4217, the product's high byte: (speed * |t|) >> 8. The sign comes from the angle index
// (AD10 CPX #80, X = the $C0:F800 index), not from the table byte; the two differ only at index $80, whose
// byte is $00, so the results agree.
static int acfdMul(const uint8_t* rom, int sp, int ang) {
  int t = MR(0xF800 + (ang & 0xFF));
  int neg = (ang & 0xFF) >= 0x80;                         // AD10 CPX #80 / AD3D CPX #80
  int mag = neg ? ((-t) & 0xFF) : t;                      // AD22 EOR #FF / AD24 INC A
  int p = ((sp * mag) >> 8) & 0xFF;                       // AD1B/AD2C LDA $4217
  return neg ? ((-p) & 0xFF) : p;                         // AD2F EOR #FF / AD31 INC A
}

// C0/AC69: the plain velocity builder, used only by op 0x7A (its one caller is C0/4D4B). It opens like C0/ACFD
// but stores straight into $1900/$1980, with no priority or bounce logic; the arithmetic (acfdMul) is shared.
// Y uses the heading, X the heading + $40, each sign-extended into its high byte. The two STZ at AC6B/AC6E are
// always overwritten.
void ctMoveVelAC69(uint8_t* r, const uint8_t* rom, int idx) {
  r[FV_OBJ_VEL_X + idx] = 0x00; r[FV_OBJ_VEL_Y + idx] = 0x00;          // AC6B / AC6E
  int sp = r[FV_OBJ_SPEED + idx];                                 // AC71 -> $4202
  int ang = r[FV_HEADING];                                      // AC77 LDX $EE
  int vy = acfdMul(rom, sp, ang);                           // AC79-ACA9
  r[TMP_VEL_Y] = (uint8_t)vy;                               // AC8C / ACA5 STA $DB
  r[FV_OBJ_VEL_Y + idx] = (uint8_t)vy;
  r[FV_OBJ_VEL_Y + 1 + idx] = (uint8_t)((vy & 0x80) ? 0xFF : 0x00);   // ACAF / ACB6
  int vx = acfdMul(rom, sp, (ang + 0x40) & 0xFF);           // ACB9-ACE9 -- the quarter turn
  r[FV_OBJ_VEL_X + idx] = (uint8_t)vx;
  r[FV_OBJ_VEL_X + 1 + idx] = (uint8_t)((vx & 0x80) ? 0xFF : 0x00);   // ACF3 / ACF9
}

// ---- C0/ACFD: field velocity + priority builder ----
// Twelve callers in bank $C0 (op 0x92 at 4EBD, op 0x96 at 4FE0). Includes the $1C80,Y bit-0 gate, the bounce retry
// (the body's near-copy AE37..AF26) and the DP staging bytes $01D9/$01DB-$01E1/$01E5. X/Y are 8-bit in the body
// (ACFD SEP #10; ADF7/AF24 REP #10 restores them). field_tick.md.
void CtBuildVelocityPriority(uint8_t* r, const uint8_t* rom, int idx) {
  r[FV_OBJ_VEL_X + idx] = 0x00;                                 // ACFF STZ $1900,X
  r[FV_OBJ_VEL_Y + idx] = 0x00;                                 // AD02 STZ $1980,X
  int sp = r[FV_OBJ_SPEED + idx];                               // AD05 LDA $1A00,X / AD08 STA $4202
  for (int pass = 0; ; pass++) {
    // The two components: $DB = Y (angle), $DD = X (angle + $40).
    int ang = r[FV_HEADING];                                  // AD0B LDX $EE   |  AE3F on the retry
    r[TMP_VEL_Y] = (uint8_t)acfdMul(rom, sp, ang);         // AD0D..AD32    |  AE41..AE6A
    r[TMP_VEL_X] = (uint8_t)acfdMul(rom, sp, (ang + 0x40) & 0xFF);   // AD34..AD5D  |  AE6B..AE96
    // Sign-extension bytes for the 16-bit adds below.
    int dd = r[TMP_VEL_X], db = r[TMP_VEL_Y];
    if (dd == 0) {                                        // AD61 BEQ ->AD6F  |  AE99 BEQ ->AEA7
      // First difference: only the first copy has AD6F STZ $DE on this path (the second goes to AEA7 LDA $DB).
      if (pass == 0) r[TMP_VEL_X + 1] = 0x00;             // AD6F only
      if (db == 0) break;                                 // AD73 BEQ ->ADEB  |  AEA9 BEQ ->AF18
    } else r[TMP_VEL_X + 1] = (uint8_t)((dd & 0x80) ? 0xFF : 0x00);   // AD65/AD67 or AD6B  |  AE9D/AE9F or AEA3
    r[TMP_VEL_Y + 1] = (uint8_t)((db & 0x80) ? 0xFF : 0x00);   // AD77..AD7F  |  AEAD..AEB5
    // The tentative position and its cell.
    int wx = r[MR_FIELD_OBJ_X + idx] | (r[MR_FIELD_OBJ_X + 1 + idx] << 8);    // AD85 LDA $1800,X (A is 16-bit here)
    int tx = (wx + (r[TMP_VEL_X] | (r[TMP_VEL_X + 1] << 8))) & 0xFFFF;   // AD89 ADC $DD, a 16-bit add
    PUT16(r, TMP_NEXT_X, tx);                                  // AD8B STA $DF, a 16-bit store
    int wy = r[MR_FIELD_OBJ_Y + idx] | (r[MR_FIELD_OBJ_Y + 1 + idx] << 8);    // AD8D
    int ty = (wy + (r[TMP_VEL_Y] | (r[TMP_VEL_Y + 1] << 8))) & 0xFFFF;   // AD91 ADC $DB (not stored)
    int cell = ((((ty >> 8) & 0xFF) << 8) | ((tx >> 8) & 0xFF)) & 0xFFFF;   // AD93/AD95/AD97, see above
    cell &= (r[FR_MAP_MASK_X] | (r[FR_MAP_MASK_Y] << 8));               // AD99 AND $1D1E (16-bit)
    // The two property planes (long,X reads, so they cross the bank boundary), read on every arm before any test.
    r[TMP_NEXT_PROP1] = r[FR_TILE_PROP1 + cell];                 // ADA8/ADAC  |  ADFA/ADFE  |  AED5/AED9
    r[TMP_NEXT_PROP2] = r[FR_TILE_PROP2 + cell];                 // ADAE/ADB2  |  AE00/AE04  |  AEDB/AEDF
    if (pass == 0) {
      // AD9F-ADA6: the $1C80,Y bit-0 gate decides only whether the bounce test at ADB4 runs; both arms compute
      // the priority the same way.
      if ((r[FV_OBJ_COLLISION_FLAGS + idx] & 1) && (r[TMP_NEXT_PROP2] & 0x80)) {   // ADB4 BMI ->AE27
        r[FR_RANDOM_CURSOR] = (uint8_t)(r[FR_RANDOM_CURSOR] + 1);             // AE29 INC $F8
        r[FV_HEADING] = CtRomByte(rom, 0x10000, 0xFE00 + r[FR_RANDOM_CURSOR]);   // AE2D LDA $FE00,X / AE30 STA $EE
        continue;                                          // AE34 BRL ->AE37 -- run the second copy
      }
    } else if (r[TMP_NEXT_PROP2] & 0x80) {
      // Second difference: the retry has no $1C80 gate, and its BMI (AEE1 -> AF27) zeroes both components and
      // stores them, so a second blocked cell ends the step instead of bouncing again.
      r[TMP_VEL_Y] = 0x00; r[TMP_VEL_X] = 0x00;           // AF29 STZ $DB / AF2B STZ $DD
      break;                                              // AF2D BRL ->AF18
    }
    // Priority.
    int p = r[FV_OBJ_PRIO_MODE + idx];                              // ADB6 LDA $0F80,Y  |  AE06  |  AEE3
    if (p & 0x80) {                                       // ADB9 BPL ->ADD7  |  AE09  |  AEE6
      // Not crossed: $0C01 takes the $7E7040 plane, $0C00 the $7E7000 one. Ops 0x8B (C0/4B74) and 0x8E
      // (C0/4C74) cross them.
      r[FV_OBJ_PRIO + 1 + idx] = (uint8_t)(((r[TMP_NEXT_PROP2] & 0x40) >> 2) | 0x20);   // ADBD..ADC7
      r[FV_OBJ_PRIO + idx] = (uint8_t)(((r[TMP_NEXT_PROP1] & 0x40) >> 2) | 0x20);   // ADCA..ADD2
    } else {
      r[TMP_PRIO_MODE] = (uint8_t)p;                      // ADD7 STA $D9
      r[FV_OBJ_PRIO + 1 + idx] = (uint8_t)(p & 0x30);              // ADDB AND #30 / ADDD
      r[FV_OBJ_PRIO + idx] = (uint8_t)((p << 4) & 0x30);       // ADE2-ADE6 four 8-bit ASLs / ADE8
    }
    break;
  }
  r[FV_OBJ_VEL_X + idx] = r[TMP_VEL_X];                         // ADEB/ADED/ADEF  |  AF18/AF1A/AF1C
  r[FV_OBJ_VEL_Y + idx] = r[TMP_VEL_Y];                         // ADF2/ADF4       |  AF1F/AF21
}

// C0/AA07, one axis of the clamp path (AA29 normal / AA7E clamp): adds the signed 8-bit velocity to the position.
// On a tile crossing, normal crosses (tile +/-1); clamp stops the counter ($1A01 = 0) and stays, the one-frame
// pause before crossing. lo/hi = the position byte addresses.
static void aa07Axis(uint8_t* r, int idx, int lo, int hi, int vel8, int clamp) {
  int vel = (int8_t)vel8;
  if (vel < 0) {
    int v = r[lo] - ((-vel) & 0xFF);                       // SEC; SBC #|vel|
    if (v < 0) { if (clamp) r[FV_OBJ_STEP_TICKET + idx] = 0; else { r[lo] = (uint8_t)v; r[hi]--; } }  // borrow -> cross
    else r[lo] = (uint8_t)v;
  } else {
    int v = r[lo] + vel;                                   // CLC; ADC #vel
    if (v > 0xFF) { if (clamp) r[FV_OBJ_STEP_TICKET + idx] = 0; else { r[lo] = (uint8_t)v; r[hi]++; } }  // carry -> cross
    else r[lo] = (uint8_t)v;
  }
}

// C0/AA07: position integration for states 3..6 (the A82A branch; AAFD is the simple add for state < 3).
// $1B80,X != 0 -> AAC7, a 16-bit add with the $1B81 Y sub-pixel accumulator; == 0 -> AA11, the per-axis
// integrate with the $7F0B00,X tile clamp, which makes the one-frame pause at each tile boundary.
void CtActorIntegrate(uint8_t* r, int idx) {
  if (r[FV_OBJ_ARC_ARMED + idx] != 0) {                              // AA07 -> AAC7 simple add
    if (r[FV_OBJ_STEP_TICKET + idx] == 0) return;
    r[FV_OBJ_STEP_TICKET + idx]--;
    int x = ((r[MR_FIELD_OBJ_X + idx] | (r[MR_FIELD_OBJ_X + 1 + idx] << 8)) + (r[FV_OBJ_VEL_X + idx] | (r[FV_OBJ_VEL_X + 1 + idx] << 8))) & 0xFFFF;
    r[MR_FIELD_OBJ_X + idx] = (uint8_t)x; r[MR_FIELD_OBJ_X + 1 + idx] = (uint8_t)(x >> 8);
    int yf = r[FV_OBJ_VEL_Y + idx] + r[FV_OBJ_ARC_GRAVITY + idx];            // $1980 += $1B81 (sub-pixel), carry -> $1981
    if (yf > 0xFF) r[FV_OBJ_VEL_Y + 1 + idx] = (uint8_t)(r[FV_OBJ_VEL_Y + 1 + idx] + 1);
    r[FV_OBJ_VEL_Y + idx] = (uint8_t)yf;
    int y = ((r[MR_FIELD_OBJ_Y + idx] | (r[MR_FIELD_OBJ_Y + 1 + idx] << 8)) + (r[FV_OBJ_VEL_Y + idx] | (r[FV_OBJ_VEL_Y + 1 + idx] << 8))) & 0xFFFF;
    r[MR_FIELD_OBJ_Y + idx] = (uint8_t)y; r[MR_FIELD_OBJ_Y + 1 + idx] = (uint8_t)(y >> 8);
    return;
  }
  if (r[FV_OBJ_STEP_TICKET + idx] == 0) return;                        // AA11
  r[FV_OBJ_STEP_TICKET + idx] = (uint8_t)(r[FV_OBJ_STEP_TICKET + idx] - 1);        // AA17 DEC counter
  int b00 = r[FV_OBJ_STEP_FREE + idx];                              // $7F0B00,X (move-duration mirror)
  int clamp;
  if (b00 == 0) clamp = 1;                                 // AA1F: ==0 -> clamp path
  else { if (!(b00 & 0x80)) r[FV_OBJ_STEP_FREE + idx] = 0; clamp = 0; }  // AA23: >0 -> zero it; <0 -> leave; both normal
  aa07Axis(r, idx, 0x1800 + idx, 0x1801 + idx, r[FV_OBJ_VEL_X + idx], clamp);   // X
  aa07Axis(r, idx, 0x1880 + idx, 0x1881 + idx, r[FV_OBJ_VEL_Y + idx], clamp);   // Y
}

// C0/305D: the arrival snap, from C0/515F when the move reached its target tile and $1C81,X bit 0 is set: zero the
// velocities, one pixel a frame toward the tile's X centre / Y bottom ($1800,X & $F0: $80 / $F0), $1A01 = 1.
// Returns 1 = SEC (still snapping, the caller yields), 0 = CLC (in place). field_moveto_reaim_and_snap.md.
int ctArriveSnap305D(uint8_t* r, int idx) {
  r[FV_OBJ_VEL_X + idx] = 0;                                    // 305F STZ $1900,X
  r[FV_OBJ_VEL_Y + idx] = 0;                                    // 3062 STZ $1980,X
  int xs = r[MR_FIELD_OBJ_X + idx] & 0xF0;                        // 3065 LDA $1800,X / AND #F0
  int ys = r[MR_FIELD_OBJ_Y + idx] & 0xF0;                        // 306E / 3089 LDA $1880,X / AND #F0
  if (xs == 0x80 && ys == 0xF0) return 0;                 // 3077 CLC -- centred and on the bottom
  if (xs != 0x80) r[FV_OBJ_VEL_X + idx] = (uint8_t)((xs < 0x80) ? 0x10 : 0xF0);   // 307B / 3082
  if (ys != 0xF0) r[FV_OBJ_VEL_Y + idx] = (uint8_t)((ys < 0xF0) ? 0x10 : 0xF0);   // 309B / 30A7
  r[FV_OBJ_STEP_TICKET + idx] = 0x01;                                 // 3092 / 30A0 / 30AE: one frame
  return 1;                                               // SEC
}

// ---- C0/ABA2, the field heading builder (oam.md "C0/ABA2") ----
// It reads the four bytes its callers stage ($01F0/$01F1 current X/Y, $01F2/$01F3 target X/Y) and writes $01EE.
// Note: the quadrant is chosen by an unsigned borrow (`LDA $F3 / SEC / SBC $F1 / BCC`), not a signed compare; at the map
// wrap the two differ by 180 degrees. Two of the four arms swap $01F6/$01F7 through the B half (XBA), which folds the
// circle down to one octant of the table. `ct.exe --sweepaba2` checks it.
int CtMoveDirAngle(uint8_t* r, const uint8_t* rom) {
  // ABA2 STZ $EF: callers re-read $EE as a 16-bit word, so the heading's high byte must be this zero.
  r[FV_HEADING + 1] = 0x00;
  int dy = r[FV_HEADING_TARGET_Y] - r[FV_HEADING_FROM_Y];                          // ABA4/ABA6/ABA7 LDA $F3 / SEC / SBC $F1
  if (dy >= 0) {                                           // ABA9 BCC ->ABCB  (carry set = no borrow)
    r[FV_HEADING_DIST_HIGH] = (uint8_t)dy;                 // ABAB STA $F7
    int dx = r[FV_HEADING_TARGET_X] - r[FV_HEADING_FROM_X];                        // ABAD/ABAF/ABB0
    if (dx >= 0) {                                         // ABB2 BCC ->ABBA
      r[FV_HEADING_DIST_LOW] = (uint8_t)dx;                // ABB4 STA $F6
      r[FV_HEADING] = 0x00;                                    // ABB6 STZ $EE
    } else {
      // ABBA-ABC7. `EOR #FF / INC A` negates, `EB XBA` parks it in the B half, $F6 takes the
      // Y delta and then XBA brings |dX| back for $F7 -- the axes are swapped, not just negated.
      r[FV_HEADING_DIST_LOW] = (uint8_t)dy;                // ABBE LDA $F7 / ABC0 STA $F6
      r[FV_HEADING_DIST_HIGH] = (uint8_t)((-dx) & 0xFF);   // ABBA/ABBC then ABC2 XBA / ABC3 STA $F7
      r[FV_HEADING] = 0x40;                                    // ABC5/ABC7
    }
  } else {
    int ady = (-dy) & 0xFF;                                // ABCB EOR #FF / ABCD INC A
    r[FV_HEADING_DIST_HIGH] = (uint8_t)ady;                // ABCE STA $F7
    // ABD0/ABD2/ABD3: dX's first evaluation on this path (ABA9's BCC jumped over ABAD..ABB2).
    int dx = r[FV_HEADING_TARGET_X] - r[FV_HEADING_FROM_X];
    if (dx < 0) {                                          // ABD5 BCS ->ABE2
      r[FV_HEADING_DIST_LOW] = (uint8_t)((-dx) & 0xFF);    // ABD7/ABD9/ABDA
      r[FV_HEADING] = 0x80;                                    // ABDC/ABDE
    } else {
      // ABE2-ABEC, the other swap. Note: $01F7 is written twice on this path, at ABCE with |dY| and
      // here with dX.
      r[FV_HEADING_DIST_LOW] = (uint8_t)ady;               // ABE3 LDA $F7 / ABE5 STA $F6
      r[FV_HEADING_DIST_HIGH] = (uint8_t)dx;               // ABE2 XBA / ABE7 XBA / ABE8 STA $F7
      r[FV_HEADING] = 0xC0;                                    // ABEA/ABEC
    }
  }
  // ABEE-AC04: the scale selector. `89 40 BIT #$40` is an immediate BIT, which sets only Z (not N
  // or V), so each `BNE` is a plain "this bit is set" test.
  int f6 = r[FV_HEADING_DIST_LOW], f7 = r[FV_HEADING_DIST_HIGH], ix;
  if ((f6 & 0x40) || (f7 & 0x40)) {                        // ABEE/ABF0/ABF2 and ABF4/ABF6/ABF8
    r[FV_HEADING_INDEX_LOW] = (uint8_t)((f6 & 0x7F) >> 2); r[FV_HEADING_INDEX_LOW + 1] = 0x00;   // AC30 STA $F4 -- a 16-bit store
    ix = (((f7 & 0x7C) << 3) | ((f6 & 0x7F) >> 2)) & 0xFFFF;     // AC34/AC37 ASL x3 / AC3A ORA $F4
  } else if ((f6 & 0x20) || (f7 & 0x20)) {                 // ABFA..AC04
    r[FV_HEADING_INDEX_LOW] = (uint8_t)((f6 & 0x3F) >> 1); r[FV_HEADING_INDEX_LOW + 1] = 0x00;   // AC50
    ix = (((f7 & 0x3E) << 4) | ((f6 & 0x3F) >> 1)) & 0xFFFF;     // AC54/AC57 ASL x4 / AC5B
  } else {
    r[FV_HEADING_INDEX_LOW] = (uint8_t)(f6 & 0x1F); r[FV_HEADING_INDEX_LOW + 1] = 0x00;   // AC0D
    ix = (((f7 & 0x1F) << 5) | (f6 & 0x1F)) & 0xFFFF;      // AC11/AC14 ASL x5 / AC19
  }
  // `AA TAX` follows the index width, and the callers leave X 16-bit, so the full index moves. All
  // three arms cap the index at $3E0 | $1F = $3FF, so the 1 KB table at $C0:F300 is never overrun.
  r[FV_HEADING] = (uint8_t)((r[FV_HEADING] + MR(0xF300 + ix)) & 0xFF);  // AC1E/AC21/AC22/AC24 (and AC3F.., AC60..)
  return r[FV_HEADING];
}

int ctSweepSnapCall(uint8_t* r, int idx) { return ctArriveSnap305D(r, idx); }

// Op 0xA0, C0/5129: returns 1 = arrived (5164 TYX / INX x3 / SEC), 0 = the visit ends on the op.
int ctMoveStepA0(uint8_t* r, const uint8_t* rom, const uint8_t* script, int idx, int ip) {
  if (r[FV_OBJ_STEP_TICKET + idx] != 0) return 0;                     // 512B / 512E: counter still running -> yield
  // 5135-514C stage the bytes C0/ABA2 reads ($F0/$F1 = the current tile, $F2/$F3 = the target), before the arrival test;
  // ABA2 does its own unsigned subtraction on them.
  int tgtX = script[(ip + 1) & 0xFFFF], tgtY = script[(ip + 2) & 0xFFFF];   // the target tile, the operands
  int curX = r[MR_FIELD_OBJ_X + 1 + idx], curY = r[MR_FIELD_OBJ_Y + 1 + idx];     // current tile (world hi-byte)
  r[FV_HEADING_TARGET_X] = (uint8_t)tgtX; r[FV_HEADING_TARGET_Y] = (uint8_t)tgtY;   // 5139 / 5140
  r[FV_HEADING_FROM_X] = (uint8_t)curX; r[FV_HEADING_FROM_Y] = (uint8_t)curY;   // 5147 / 514C
  if (curX == tgtX && curY == tgtY) {                     // 514E-5156: tile-index equality
    // 5158 LDA $1C81,X / BIT #01: with bit 0 set (op 0x0E sets it) the arrival runs the snap and yields
    // (515F JSR C0/305D / 5162 BCS) until the object is in place.
    if ((r[FV_OBJ_SNAP_FLAGS + idx] & 1) && ctArriveSnap305D(r, idx)) return 0;        // 515F/5162 -> yield
    return 1;                                             // 5164 TYX/INX x3/SEC: complete, IP += 3
  }
  int ee = CtMoveDirAngle(r, rom);                        // 516D JSR C0/ABA2 -- writes $01EE itself
  // ABA2 wrote $01EE (DP = $0100); only the collision nudge re-writes it.
  if (CtCollisionActorMovable(r, idx)) { ee = (ee + 0x30) & 0xFF; r[FV_HEADING] = (uint8_t)ee; }  // C0/5170: actor-collision heading nudge
  r[FV_OBJ_STEP_TICKET + idx] = r[FV_OBJ_SCHED_PERIOD + idx];                      // reload the move counter from the move-duration
  r[FV_OBJ_STEP_FREE + idx] = r[FV_OBJ_SCHED_PERIOD + idx];                     // mirror to $7F0B00
  r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8); // 5188 STY $C7 (16-bit; ACFD clobbers Y, 518D LDX $C7)
  CtBuildVelocityPriority(r, rom, idx);
  return 0;                                               // yield (the step now runs)
}
int CtActorMoveStep(uint8_t* r, const uint8_t* rom, int idx) {   // the harness's form: the op at $7F:2001 + $1180,X
  return ctMoveStepA0(r, rom, r + FV_SCRIPT_IMAGE + 1, idx, r[FV_OBJ_IP + idx] | (r[FV_OBJ_IP + 1 + idx] << 8));
}

// C0/5614: the scripted mover's anim-mode selector, run at step issue (op 0x96 at 4FA5 and 4FE3), keyed on $1780,X
// and the speed |$1900,X| + |$1980,X|; every arm ends in C0/9E84's CMP-guarded tail. anim_rate_c98a_5614.md.
void ctMoveStepAnim5614(uint8_t* r, int idx) {
  int cfg = r[FV_OBJ_ANIM_PLAY + idx];                              // 5616
  if (cfg != 0) {                                         // 5619 BEQ ->5630
    if (cfg != 3) return;                                 // 561B CMP #03 / 561D BEQ / 561F RTS
    if (r[FV_OBJ_ANIM_MODE + idx] != 0xFF) {                        // 5620 / 5623 CMP #FF / 5625 BEQ ->562D
      r[FV_OBJ_ANIM_PLAY + idx] = 0x01;                             // 5627 LDA #01 / 5629 STA $1780,X
      return;                                             // 562C
    }
    r[FV_OBJ_ANIM_PLAY + idx] = 0x00;                               // 562D STZ $1780,X, then falls through
  }
  int vx = r[FV_OBJ_VEL_X + idx]; if (vx & 0x80) vx = ((vx ^ 0xFF) + 1) & 0xFF;   // 5630-5637
  r[TMP_SPEED_X] = (uint8_t)vx;                           // 5638 STA $D9 (DP = $0100)
  int vy = r[FV_OBJ_VEL_Y + idx]; if (vy & 0x80) vy = ((vy ^ 0xFF) + 1) & 0xFF;   // 563A-5641
  int sp = (vy + vx) & 0xFF;                              // 5642 CLC / 5643 ADC $D9 -- 8-bit
  int k;
  if (sp == 0)          k = 0x00;                         // 5645 BEQ ->565E
  else if (sp < 0x20)   k = 0x01;                         // 5647 CMP #20 / 5649 BCS ->5671
  else                  k = (r[FV_OBJ_STATE + idx] >= 4) ? 0x01 : 0x06;   // 5671/5674/5676 BCS ->564B
  if (r[FV_OBJ_ANIM_MODE + idx] == (uint8_t)k) return;              // 564B/565E/5678: the CMP guard
  r[FV_OBJ_ANIM_MODE + idx] = (uint8_t)k;                           // 5652/5665/567F
  r[FV_OBJ_ANIM_PHASE + idx] = 0x00;
  r[FV_OBJ_ANIM_TIMER + idx] = 0x00;
}

// C0/30B3: the $1C81 bit-1 alignment snap (sibling of C0/305D), shared with the live VM's move family (ct_vm.c
// moveOp); the target index is in $01E9/$01EA. Returns 1 = SEC (still aligning, the caller yields), 0 = CLC.
// tools/romdis.py desyncs inside this routine at 313C. field_moveto_reaim_and_snap.md.
int CtVmMoveSnap30B3(uint8_t* r, int idx) {
  r[FV_OBJ_VEL_X + idx] = 0x00;                                // 30B5 STZ -- 8-bit, REP #20 is at 30BB
  r[FV_OBJ_VEL_Y + idx] = 0x00;                                // 30B8
  int tgt = r[FV_MOVE_TARGET_OBJ] | (r[FV_MOVE_TARGET_OBJ + 1] << 8);   // 30C5 LDX $E9 (16-bit)
  int sx = (r[MR_FIELD_OBJ_X + idx] | (r[MR_FIELD_OBJ_X + 1 + idx] << 8)) & 0xFFF0;   // 30BD / 30C0
  PUT16(r, TMP_SNAP_OWN_POS, sx);                                 // 30C3 STA $D9 (16-bit)
  int tx = (r[MR_FIELD_OBJ_X + tgt] | (r[MR_FIELD_OBJ_X + 1 + tgt] << 8)) & 0xFFF0;   // 30C7 / 30CA
  int xEqual = (tx == sx);                               // 30CD CMP $D9 / 30CF BNE ->30EB
  if (!xEqual) {
    // 30EB BCC ->30F8: carry clear means tx < sx unsigned.
    r[FV_OBJ_VEL_X + idx] = (uint8_t)(tx < sx ? 0xF0 : 0x10);  // 30FA / 30EF
  }
  // Both paths now recompute the Y pair -- the aligned one at 30D1, the adjusted one at 3105.
  int sy = (r[MR_FIELD_OBJ_Y + idx] | (r[MR_FIELD_OBJ_Y + 1 + idx] << 8)) & 0xFFF0;   // 30D3 / 3107
  PUT16(r, TMP_SNAP_OWN_POS, sy);                                 // 30D9 / 310D -- overwrites sx
  int ty = (r[MR_FIELD_OBJ_Y + tgt] | (r[MR_FIELD_OBJ_Y + 1 + tgt] << 8)) & 0xFFF0;   // 30DD / 3111
  if (ty == sy) {
    if (xEqual) return 0;                                // 30E7 SEP #20 / 30E9 CLC -- fully aligned
    r[FV_OBJ_STEP_TICKET + idx] = 0x01;                              // 311F / 3121 -- X moved, Y already right
    r[FV_OBJ_STEP_FREE + idx] = 0x01;                             // 3124
    return 1;                                            // 3128 SEC
  }
  // 312A, reached from both 30E5 and 3119. `BCC ->3140`: carry clear means ty < sy.
  r[FV_OBJ_VEL_Y + idx] = (uint8_t)(ty < sy ? 0xF0 : 0x10);    // 3142 / 312E
  r[FV_OBJ_STEP_TICKET + idx] = 0x01;                                // 314B / 3137
  r[FV_OBJ_STEP_FREE + idx] = 0x01;                               // 314E / 313A
  return 1;                                              // 3152 / 313E SEC
}

// ---- C0/A88D: the object activation gate ----
// A predicate recomputed on each call (both arms of C0/A810's dispatch: A82D, A873); the latch $0F00,X is a pure
// function of it. The rising-edge one-shot A8EA-A904 and the falling-edge tails A924-A93C are separate mechanisms.
// `ct.exe --sweepa88d` checks it. frame_wiring.md.
int CtObjActiveGate(uint8_t* r, int idx) {
  int act = 1;
  if (r[FV_OBJ_STATE + idx] & 0x80) act = 0;                   // A88F LDA $1100,X / A892 BMI ->A910
  else {
    int vis = r[FV_OBJ_VISIBLE + idx];                           // A894 -- the byte op 0x90/0x91 writes
    if (vis == 0 || (vis & 0x80)) act = 0;               // A897 BEQ ->A910 / A899 BMI ->A910
    else {
      // A89B-A8C9, the camera window. Each edge saturates: the ROM reloads a literal 0 or $FF instead of wrapping.
      int c3 = r[FR_CAM_LEFT] - 4; if (c3 < 0)    c3 = 0x00;  // A89F SBC #04 / A8A1 BCS / A8A3 LDA #00
      int c4 = r[FR_CAM_RIGHT] + 4; if (c4 > 0xFF) c4 = 0xFF;  // A8AB ADC #04 / A8AD BCC / A8AF LDA #FF
      int c5 = r[FR_CAM_TOP] - 2; if (c5 < 0)    c5 = 0x00;  // A8B7 SBC #02 / A8B9 BCS / A8BB LDA #00
      int c6 = r[FR_CAM_BOTTOM] + 5; if (c6 > 0xFF) c6 = 0xFF;  // A8C3 ADC #05 / A8C5 BCC / A8C7 LDA #FF
      r[TMP_ACTIVE_LEFT] = (uint8_t)c3; r[TMP_ACTIVE_RIGHT] = (uint8_t)c4;   // A8A5 / A8B1
      r[TMP_ACTIVE_TOP] = (uint8_t)c5; r[TMP_ACTIVE_BOTTOM] = (uint8_t)c6;   // A8BD / A8C9
      // The compares use the tile coordinate doubled by an 8-bit ASL: bit 7 of $1801/$1881 is lost.
      int tx = (r[MR_FIELD_OBJ_X + 1 + idx] << 1) & 0xFF;            // A8CD LDA $1801,X / A8D0 ASL A
      int ty = (r[MR_FIELD_OBJ_Y + 1 + idx] << 1) & 0xFF;            // A8D9 LDA $1881,X / A8DC ASL A
      if (tx < c3 || tx >= c4) act = 0;                  // A8D1 CMP $C3 BCC / A8D5 CMP $C4 BCS
      else if (ty < c5 || ty >= c6) act = 0;             // A8DD CMP $C5 BCC / A8E1 CMP $C6 BCS
    }
  }
  r[FV_OBJ_ACTIVE + idx] = (uint8_t)(act ? 0x80 : 0x00);        // A8F2 STA / A915 STZ -- see the note above
  return act;                                            // A90E SEC (active) / A940 CLC (inactive)
}
