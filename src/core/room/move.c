// move.c -- field objects: movement, the event-script runner and its opcode handlers, and the sprite
// animation pipeline (enqueue, drain, release, draw). See move.h and disasm/notes/field_tick.md.
#include <stdio.h>
#include "rom_tables.h"
#include "field_ops.h"
#include "romview.h"     // the ROM's small tables from ct_assets.dat (CT_ASSET_TABLE)
// A byte of the ROM the sprite engine reads (the sprite tables, frames, palettes, tiles): the container's named
// table when one covers it (CT_ASSET_TABLE, romview.h), else the ROM's.
#define MR(o) CtRomByte(rom, 0x400000L, (long)(o))
#include <stdlib.h>
#include <string.h>      // memcpy (CtVmMoveStatics)
#include "move.h"
#include "draw_list.h"   // whose each OAM entry is, recorded at the copy
#include "bank7f_ram.h"
#include "field_vm.h"   // the field's work-RAM bytes by name (P1)
#include "battle_ram.h"
#include "field_ram.h"
#include "menu_ram.h"
#include "world_ram.h"
#include "collision.h"   // CtCollisionActorMovable (the 5B95 actor-collision)
#include "lz.h"          // ct_lz_decompress = the ported JSL C3/0002 the object loader calls
#include "ct_vbeam.h"    // the anim drain's virtual beam (CtAnimDrainPass, scanline < 0)

enum {
  BANK_BYTES     = 0x10000,   // a bank of the ROM or of the work RAM: the most a DMA or an unpacked sheet can fill
  CGRAM_LIVE_AFTER_BASE = BR_CGRAM_LIVE - BR_CGRAM_BASE,   // the live CGRAM page behind the base one: the loads write a palette to both
  POSE_BYTES_MAX = 0x600,     // the tiles of the largest pose, 48 of 32 bytes (a 24-piece sprite's two chips a piece)
};

// A 16-bit store of the ROM's (`STA $D9` after REP #20, `STX $C3` after REP #10): the low byte, then the high one.
#define PUT16(r, at, v) do { (r)[at] = (uint8_t)(v); (r)[(at) + 1] = (uint8_t)((v) >> 8); } while (0)

// The scratch of the movers.
enum {
  TMP_VEL_Y        = 0x01DB,   // word: the step's speed down, from the heading and the table $C0:F800 (C0/AD1E, AD32; its sign byte C0/AD7B), added to the object's Y (C0/AD91); C0/AC69 keeps its low byte (C0/AC8C)
  TMP_VEL_X        = 0x01DD,   // word: the same to the right (C0/AD50, AD5D; the sign C0/AD67), added to the object's X (C0/AD89)
  TMP_NEXT_X       = 0x01DF,   // word: the X the step leads to (C0/AD8B); its high byte is the tile's column (C0/AD95)
  TMP_NEXT_PROP1   = 0x01E1,   // the second property byte of the tile the step leads to (C0/ADAC, ADFE)
  TMP_NEXT_PROP2   = 0x01E5,   // ...and the third: bit 7 a wall, bit 6 the priority (C0/ADB2, AE04)
  TMP_PRIO_MODE    = 0x01D9,   // the object's FV_OBJ_PRIO_MODE while its two halves are taken apart (C0/ADD7, ADE0; op 0x8E: C0/4CB7, 4CBE)
  TMP_SPEED_X      = 0x01D9,   // the speed to the side without its sign, added to the other for the choice of walk or run (C0/5638, 5643)
  TMP_SNAP_OWN_POS = 0x01D9,   // word: the object's own X, then Y, to the whole pixel, compared with the target's (C0/30C3, 30CD, 30D9)
  TMP_FACE_TARGET  = 0x01D9,   // word: the object to turn to (C0/55B8, 55DA)
  TMP_ARC_GRAVITY  = 0x01C1,   // op 0x7A's third operand: the object's $1B81, and half of it times the leg's ticks comes off the speed down (C0/4D38, 4DD5-4DEA); the ticks themselves when the leg has none (C0/4DF4)
  TMP_WRAPPER_IP   = 0x01E3,   // word: ops 0xB5 and 0xB6 keep the script's place here over the op they wrap (C0/3546, 354F `STY $E3`, then `LDX $E3`)
  TMP_VIEW_LEFT    = 0x01DB,   // the camera's left column in 16-pixel tiles, taken from the object's X (C0/5480, 548B; op 0x28: C0/6662, 666E)
  TMP_VIEW_TOP     = 0x01DD,   // ...and its top row (C0/5486, 549A; op 0x28: C0/6668, 667E)
};

// The scratch of the sprites: what shows, the animations' clock, and the pieces' way to the OAM.
enum {
  TMP_ACTIVE_LEFT         = 0x01C3,   // the window an object is active in, in tiles: four columns past the camera's left (C0/A8A5, A8D1)
  TMP_ACTIVE_RIGHT        = 0x01C4,   // ...four past its right (C0/A8B1, A8D5)
  TMP_ACTIVE_TOP          = 0x01C5,   // ...two rows above its top (C0/A8BD, A8DD)
  TMP_ACTIVE_BOTTOM       = 0x01C6,   // ...and five below its bottom (C0/A8C9, A8E1)
  TMP_SCROLL_PIXEL_X      = 0x01D9,   // word: the scroll's place inside its 8-pixel column (C0/AB4F)
  TMP_SCROLL_PIXEL_Y      = 0x01DB,   // word: ...and inside its row (C0/AB57)
  TMP_CAMERA_X            = 0x01DD,   // word: the camera in pixels, taken from the object's X (C0/AB65, AB7D)
  TMP_CAMERA_Y            = 0x01DF,   // word: ...and from its Y (C0/AB73, AB92)
  TMP_ANIM_DURATIONS      = 0x01C1,   // word: where the animation's four durations are, 4 * the mode past the object's table (C0/CA26, CA2E)
  TMP_ANIM_NEW_FRAME      = 0x01EE,   // the frame to change to, until FV_OBJ_FRAME takes it (C0/CC0B, CC12; CF2B, CF32; D297, D553, D615)
  TMP_PIECE_SCREEN_X      = 0x01C3,   // word: the object's place on the screen, added to each piece's (C0/B79C, B7AF; C750, C6EB)
  TMP_PIECE_SCREEN_Y      = 0x01C5,   // word: ...its bit 8 and bit 7 choose the clamp (C0/B796, B7E1; C74A, C7E6)
  TMP_PIECE_GROUP         = 0x01D9,   // word: the first record of the pieces in hand, where the backward loop ends (C0/B7A4, B7C1; class 3: C75A, C761)
  TMP_PIECE_GROUP_END     = 0x01E7,   // word: the same for the second and the third group of four (C0/BAC0)
  TMP_PIECE_HIGH_BITS     = 0x01E5,   // the OAM high-table byte as it fills, two bits a piece (C0/B79E, B7BB, B7C5)
  TMP_PIECE_X_BIT8        = 0x01E6,   // this piece's bit 8 of X, ORed into it (C0/B7B9, B7BF)
  TMP_PIECE_GROUP_BIT8    = 0x01E5,   // [0-2] class 3 keeps bit 8 of X of a group's first three pieces here (C0/C6F5, C707, C719), joined at C72D-C735
  TMP_PIECE_RECORDS_LEFT  = 0x01C9,   // class 3's countdown of 24 records (C0/C7E0, C7F5; C7FD, C81A)
  TMP_OAM_CURSOR_MAIN     = 0x01DB,   // word: the main sprite group's next entry in the OAM mirror (C0/B297, B2C4)
  TMP_OAM_CURSOR_GROUP_B  = 0x01DD,   // word: ...group B's (C0/B2A3, B2DC)
  TMP_OAM_CURSOR_GROUP_C  = 0x01DF,   // word: ...and group C's (C0/B292, B2F2)
};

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
static void ctMoveVelAC69(uint8_t* r, const uint8_t* rom, int idx) {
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
static int ctArriveSnap305D(uint8_t* r, int idx) {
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
static int ctMoveStepA0(uint8_t* r, const uint8_t* rom, const uint8_t* script, int idx, int ip) {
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
static void ctMoveStepAnim5614(uint8_t* r, int idx) {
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

// The scratch of the map copies, C0/AF4E.
enum {
  TMP_COPY_COLS      = 0x01DB,   // word: the rectangle's width less one (C0/AFB6, B02E, B09F)
  TMP_COPY_ROWS_LEFT = 0x01DD,   // word: the rows still to copy after this one, the height less one at first (C0/AFBD, B0A6), counted down (C0/AFFE, B0CB)
  TMP_COPY_COLS_LEFT = 0x01E3,   // the columns still to merge in this row (C0/AFDC, AFF4)
  TMP_COPY_SRC_COL   = 0x01DF,   // word: the column each row of the source begins at (C0/AFC7, B00A); C0/B0B3 stores it with the plane's own column added, and nothing reads that
  TMP_COPY_DST_COL   = 0x01E1,   // word: ...and of the destination (C0/AFCF, B015; C0/B0BE)
  TMP_COPY_BIT       = 0x01D9,   // the bit taken from the source's cell, ORed into the destination's (C0/AFE3, AFEA)
  TMP_COPY_PLANE     = 0x01F0,   // word: the map plane to copy in, added to both corners (C0/AF5A `STX $F0`, C0/B0AD, B0B8 `ADC $F0`)
};

// C0/B096: the 2D block move behind op 0xE4. Copies a tile rectangle within bank $7E one row at a time with
// MVN $7E,$7E. The rect is staged in DP: $013E/$013F = (x1,y1), $0140/$0141 = (x2,y2) inclusive, $0142/$0143 =
// (xd,yd). `base` is the plane the caller selected. A row is base + y*$100 + x, so the 16-bit LDA $3E is already
// the offset; the row advance backs up by width+1 and adds $100.
static void ctB096(uint8_t* r, int base) {
  r[TMP_COPY_COLS + 1] = 0x00;                        // B096 STZ $DC -- 8-bit, A is narrow here
  r[TMP_COPY_ROWS_LEFT + 1] = 0x00;                   // B098 STZ $DE
  r[TMP_COPY_COLS] = (uint8_t)((r[FV_TILE_COPY_SRC_END] - r[FV_TILE_COPY_SRC]) & 0xFF);   // B09A/B09D SEC/SBC -- 8-bit, width
  r[TMP_COPY_ROWS_LEFT] = (uint8_t)((r[FV_TILE_COPY_SRC_END + 1] - r[FV_TILE_COPY_SRC + 1]) & 0xFF);   // B0A1/B0A4 -- 8-bit, height
  // B0A8 REP #20: 16-bit from here to B0E3.
  int src = ((r[FV_TILE_COPY_SRC] | (r[FV_TILE_COPY_SRC + 1] << 8)) + base) & 0xFFFF;   // B0AA/B0AD/B0AF TAX
  { int v = src & 0x00FF;                             // B0B0 AND #00FF / B0B3 STA $DF -- 16-bit; not read
    PUT16(r, TMP_COPY_SRC_COL, v); }                           // here, but still a write
  int dst = ((r[FV_TILE_COPY_DST] | (r[FV_TILE_COPY_DST + 1] << 8)) + base) & 0xFFFF;   // B0B5/B0B8/B0BA TAY
  { int v = dst & 0x00FF;                             // B0BB / B0BE STA $E1 -- 16-bit, also dead
    PUT16(r, TMP_COPY_DST_COL, v); }
  for (;;) {
    int n = r[TMP_COPY_COLS] | (r[TMP_COPY_COLS + 1] << 8);   // B0C0 LDA $DB -- 16-bit
    for (int k = 0; k <= n; k++)                      // B0C3 MVN moves A+1 bytes
      r[(dst + k) & 0xFFFF] = r[(src + k) & 0xFFFF];  //   both banks are $7E, so offset 0 in the image
    src = (src + n + 1) & 0xFFFF;                     // MVN leaves X and Y at end+1
    dst = (dst + n + 1) & 0xFFFF;
    int hh = r[TMP_COPY_ROWS_LEFT] | (r[TMP_COPY_ROWS_LEFT + 1] << 8);   // B0C7 LDA $DD -- 16-bit
    if (hh == 0) break;                               // B0C9 BEQ ->B0E3
    // Note: B0CB DEC $DD is 16-bit here and writes $01DE too; the same `C6 DD` in the bit-6/7 merges runs with
    // A 8-bit.
    hh = (hh - 1) & 0xFFFF;
    PUT16(r, TMP_COPY_ROWS_LEFT, hh);
    int wd = r[TMP_COPY_COLS] | (r[TMP_COPY_COLS + 1] << 8);
    src = (src - wd - 1 + 0x100) & 0xFFFF;            // B0CD-B0D6 TXA/SBC/DEC/ADC #0100/TAX
    dst = (dst - wd - 1 + 0x100) & 0xFFFF;            // B0D7-B0E0, the same for the destination
  }
}                                                     // B0E3 SEP #20 / B0E5 RTS

// C0/AFAB and C0/B023: the inline blocks bits 6 and 7 of the mask run instead of C0/B096. Identical bodies except
// for two immediates; they merge one bit per tile into the $7E:30C0 plane, keeping the other seven, and add no
// base ($01F0 is ignored; the plane is fixed in the opcodes).
static void ctAF4EMergeBit(uint8_t* r, int andSrc, int andDst) {
  r[TMP_COPY_COLS + 1] = 0x00; r[TMP_COPY_ROWS_LEFT + 1] = 0x00;   // AFAB / AFAD
  // ($E4 keeps its number: nothing the ROM does with it here proves one meaning.)
  r[0x01E4] = 0x00;                                   // AFAF -- dead, but still a write
  r[TMP_COPY_COLS] = (uint8_t)((r[FV_TILE_COPY_SRC_END] - r[FV_TILE_COPY_SRC]) & 0xFF);   // AFB1-AFB6 width
  r[TMP_COPY_ROWS_LEFT] = (uint8_t)((r[FV_TILE_COPY_SRC_END + 1] - r[FV_TILE_COPY_SRC + 1]) & 0xFF);   // AFB8-AFBD height
  int x = r[FV_TILE_COPY_SRC] | (r[FV_TILE_COPY_SRC + 1] << 8);               // AFC1 TAX -- the raw corner, no `ADC $F0`
  { int v = x & 0x00FF;                               // AFC4 / AFC7 STA $DF -- 16-bit, read back:
    PUT16(r, TMP_COPY_SRC_COL, v); }                           //   the row advance ORs it back in
  int y = r[FV_TILE_COPY_DST] | (r[FV_TILE_COPY_DST + 1] << 8);               // AFC9 TAY
  { int v = y & 0x00FF;                               // AFCC / AFCF STA $E1 -- 16-bit, also live
    PUT16(r, TMP_COPY_DST_COL, v); }
  for (;;) {
    r[TMP_COPY_COLS_LEFT] = r[TMP_COPY_COLS];         // AFDA/AFDC -- column counter, reset per row
    for (;;) {
      int s = r[(FR_TILE_PROP0 + x) & 0xFFFF] & andSrc;   // AFDE / AFE1 AND #01 (or #02 for bit 7)
      r[TMP_COPY_BIT] = (uint8_t)s;                   // AFE3
      int d = r[(FR_TILE_PROP0 + y) & 0xFFFF];        // AFE5
      r[(FR_TILE_PROP0 + y) & 0xFFFF] = (uint8_t)((d & andDst) | s);   // AFE8 AND #FE / AFEA ORA / AFEC
      // The merge runs width+1 times but INX/INY only width times: the counter is tested before the decrement.
      if (r[TMP_COPY_COLS_LEFT] == 0) break;          // AFEF / AFF1 BEQ ->AFFA
      r[TMP_COPY_COLS_LEFT] = (uint8_t)(r[TMP_COPY_COLS_LEFT] - 1);   // AFF3 DEC A / AFF4
      x = (x + 1) & 0xFFFF; y = (y + 1) & 0xFFFF;     // AFF6 INX / AFF7 INY
    }
    if (r[TMP_COPY_ROWS_LEFT] == 0) break;            // AFFA / AFFC BEQ ->B01A
    r[TMP_COPY_ROWS_LEFT] = (uint8_t)(r[TMP_COPY_ROWS_LEFT] - 1);   // AFFE `C6 DD` -- 8-bit here, unlike B0CB
    // B000 REP #20, then the row advance masks rather than subtracts: keep the new row, restore the saved
    // starting column from $01DF / $01E1.
    x = (((x + 0x100) & 0xFF00) | (r[TMP_COPY_SRC_COL] | (r[TMP_COPY_SRC_COL + 1] << 8))) & 0xFFFF;   // B002-B00C
    y = (((y + 0x100) & 0xFF00) | (r[TMP_COPY_DST_COL] | (r[TMP_COPY_DST_COL + 1] << 8))) & 0xFFFF;   // B00D-B017
  }
}

// C0/AF4E: eight bit tests on $0144, applied in ascending order and cumulative (one op can move six planes and
// merge two bits). Bits 0-5 pick a base and call C0/B096; bits 6 and 7 run the inline merges above.
static void ctVmAF4E(uint8_t* r) {
  if (r[FV_TILE_COPY_PLANE_MASK] == 0) return;                         // AF4E / AF50 BNE / AF52 RTS -- no writes
  static const int BASE[6] = { FR_MAP_BG1_CELLS, FR_MAP_BG2_CELLS, FR_MAP_BG3_CELLS, FR_TILE_PROP0, FR_TILE_PROP1, FR_TILE_PROP2 };
  for (int b = 0; b < 6; b++) {                       // AF53/AF61/AF6F/AF7D/AF8B/AF99
    if (!(r[FV_TILE_COPY_PLANE_MASK] & (1 << b))) continue;            // `89 xx BIT #imm` sets only Z -> BEQ = clear
    r[TMP_COPY_PLANE] = (uint8_t)BASE[b];             // AF5A STX $F0 -- 16-bit, both bytes
    r[TMP_COPY_PLANE + 1] = (uint8_t)(BASE[b] >> 8);
    ctB096(r, BASE[b]);                               // AF5C / AF6A / AF78 / AF86 / AF94 / AFA2
  }
  if (r[FV_TILE_COPY_PLANE_MASK] & 0x40) ctAF4EMergeBit(r, 0x01, 0xFE);   // AFA7 -> AFAB, plane bit 0
  if (r[FV_TILE_COPY_PLANE_MASK] & 0x80) ctAF4EMergeBit(r, 0x02, 0xFD);   // B01D -> B023, plane bit 1
}

// C0/3D97: op 0xE4, the immediate scripted tile copy: eight bytes, CLC; op 0xE5's operands, but it runs JSR C0/AF4E
// itself and does not write $0145. `script` is the image the IP indexes ($7F:2001). field_tile_copy_e4.md.
void CtVmTileCopyE4(uint8_t* r, const uint8_t* script, int ip) {
  int a = script[(ip + 1) & 0xFFFF] | (script[(ip + 2) & 0xFFFF] << 8);
  r[FV_TILE_COPY_SRC] = (uint8_t)a; r[FV_TILE_COPY_SRC + 1] = (uint8_t)(a >> 8);        // 3D9B / 3D9F (16-bit)
  int b2 = script[(ip + 3) & 0xFFFF] | (script[(ip + 4) & 0xFFFF] << 8);
  r[FV_TILE_COPY_SRC_END] = (uint8_t)b2; r[FV_TILE_COPY_SRC_END + 1] = (uint8_t)(b2 >> 8);      // 3DA3 / 3DA7
  int c = script[(ip + 5) & 0xFFFF] | (script[(ip + 6) & 0xFFFF] << 8);
  r[FV_TILE_COPY_DST] = (uint8_t)c; r[FV_TILE_COPY_DST + 1] = (uint8_t)(c >> 8);        // 3DAB / 3DAF
  r[FV_TILE_COPY_PLANE_MASK] = script[(ip + 7) & 0xFFFF];                        // 3DB5 / 3DB9 (8-bit, unmasked)
  r[FV_SCRIPT_IP_SPILL] = (uint8_t)(ip + 7);                                // 3DBB STX $C7 -- 16-bit, and
  r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)((ip + 7) >> 8);                         //   needed because AF4E eats X
  ctVmAF4E(r);                                                  // 3DBD JSR C0/AF4E
}

// C0/3DC5: op 0xE5, stage a tile copy. Eight bytes: three 16-bit operands into $013E/$0140/$0142 and one byte
// into $0144, whose low three bits go to $0145 (its only writer; C0/179A reads it as the style of the BG
// re-upload). No copy here: 3DEF TSB $17 sets $0117 bit 5 and the main loop's C0/1770 copies (C0/1790 JSR
// C0/AF4E) at the start of the next frame. Exits CLC.
void CtVmTileStageE5(uint8_t* r, const uint8_t* script, int ip) {
  int a = script[(ip + 1) & 0xFFFF] | (script[(ip + 2) & 0xFFFF] << 8);
  int b2 = script[(ip + 3) & 0xFFFF] | (script[(ip + 4) & 0xFFFF] << 8);
  int c  = script[(ip + 5) & 0xFFFF] | (script[(ip + 6) & 0xFFFF] << 8);
  int m  = script[(ip + 7) & 0xFFFF];
  r[FV_TILE_COPY_SRC] = (uint8_t)a;  r[FV_TILE_COPY_SRC + 1] = (uint8_t)(a >> 8);         // 3DCD STA $3E (16-bit)
  r[FV_TILE_COPY_SRC_END] = (uint8_t)b2; r[FV_TILE_COPY_SRC_END + 1] = (uint8_t)(b2 >> 8);        // 3DD5 STA $40
  r[FV_TILE_COPY_DST] = (uint8_t)c;  r[FV_TILE_COPY_DST + 1] = (uint8_t)(c >> 8);         // 3DDD STA $42
  r[FV_TILE_COPY_PLANE_MASK] = (uint8_t)m;                                         // 3DE7 STA $44 (8-bit)
  r[FV_TILE_COPY_STYLE] = (uint8_t)(m & 0x07);                                // 3DE9 AND #07 / 3DEB STA $45
  r[FR_TRANSFER_REQ] = (uint8_t)(r[FR_TRANSFER_REQ] | 0x20);                        // 3DED LDA #20 / 3DEF TSB $17
}

void CtVmTileCopyAF4E(uint8_t* r) { ctVmAF4E(r); }

// $C7:0004 sound-mailbox post, closed-gate case only: with $1E05 bit 7 clear (70157 LDA $05 / BPL) only the epilogue's
// 70194 STZ $00 runs, so $1E00 is cleared and $1E01-$1E03 stay. The open gate ($C7:061C) is not ported: it returns 0
// and the caller traps (the driver itself is src/audio/audio.c). audio_commands.md.
static int ctVmSoundPost(uint8_t* r) {
  if (r[FR_SOUND_DRIVER_READY] & 0x80) return 0;                 // 70157 LDA $05 / 70159 BPL -- gate open
  r[BR_SOUND_CMD] = 0x00;                               // 70194 STZ $00, 8-bit: the command byte only
  return 1;
}

// ---- The $C1 call gate, C1/CFC2 ($C1:8003 = JMP C1/CFC2) ----
// A prologue (DB = $7E, DP = $0000, A = 0, Y the argument), an indexed JSR through the six-entry table at $C1:D126 and
// an epilogue; PHP/PLP bracket the call, so only A reaches the caller. field_item_gold_family.md.
int ctVmC1Gate(uint8_t* r, int leaf, int y) {          // declared in move.h; ct_vm.c calls this body too
  int i;
  r[FV_C1_GATE_ARG] = (uint8_t)y; r[FV_C1_GATE_ARG + 1] = (uint8_t)(y >> 8);   // STY $AEF7 (16-bit), each leaf's first
  if (y == 0) {                                            // instruction, so y == 0 commits it too
    // Each leaf's CPY #0000 / BEQ arm returns at once: leaves 0-2 (items) with A = 0 (D002/D053/D083),
    // leaves 3-5 (gold) with A = $FF (D09F/D0E5/D123). Leaf 5's result is not observable: its only
    // caller, op 0xCE, discards A (C0/387E).
    return (leaf >= 3) ? 0xFF : 0x00;                      // even the rejected calls commit $AEF7
  }
  switch (leaf) {
    case 0:   // C1/CFE9 HasItem -- returns the matched id (never 0 here), or 0 if absent
      for (i = 0; i < 0x100; i++)
        if (r[BR_INVENTORY_ID + i] == r[FV_C1_GATE_ARG]) return r[BR_INVENTORY_ID + i];   // CFF7 CMP $AEF7 is 8-bit, so
      return 0x00;                                              // only Y's low byte is compared
    case 1: {  // C1/D005 AddItem
      int free = 0, got = 0;                                // D010 STX $AEF9 = 0 / D013 STZ $AEFB
      r[FV_ADD_ITEM_FREE_SLOT] = 0x00; r[FV_ADD_ITEM_FREE_SLOT + 1] = 0x00; r[FV_ADD_ITEM_FREE_FOUND] = 0x00;
      for (i = 0; i < 0x100; i++) {
        if (r[BR_INVENTORY_ID + i] == 0 && !got) {                   // D016/D019/D01B/D01E: capture the
          free = i; got = 1;                                //   first free slot, once
          r[FV_ADD_ITEM_FREE_SLOT] = (uint8_t)i; r[FV_ADD_ITEM_FREE_SLOT + 1] = (uint8_t)(i >> 8);   // D020 STX $AEF9 (16-bit)
          r[FV_ADD_ITEM_FREE_FOUND] = 0x01;                                 // D023 INC $AEFB
        }
        if (r[BR_INVENTORY_ID + i] == r[FV_C1_GATE_ARG]) {                   // D029 -- already held
          if (r[BR_INVENTORY_COUNT + i] >= 0x63) return 0x00;           // D049 CMP #63 / BCS -- 99 is the cap
          r[BR_INVENTORY_COUNT + i] = (uint8_t)(r[BR_INVENTORY_COUNT + i] + 1);     // D04D INC A / D04E
          return r[BR_INVENTORY_COUNT + i];
        }
      }
      // ROM quirk, kept: $AEF9 is 0 from D010 and is re-stored only when a free slot is found, so on a full
      // inventory D034 LDX $AEF9 reloads 0 and the new item overwrites slot 0.
      (void)got;
      r[BR_INVENTORY_ID + free] = r[FV_C1_GATE_ARG];                         // D037/D03A
      r[BR_INVENTORY_COUNT + free] = (uint8_t)(r[BR_INVENTORY_COUNT + free] + 1);   // D03D-D041
      return r[BR_INVENTORY_COUNT + free];
    }
    case 2:   // C1/D056 RemoveItem
      for (i = 0; i < 0x100; i++) {
        if (r[BR_INVENTORY_ID + i] != r[FV_C1_GATE_ARG]) continue;
        if (r[BR_INVENTORY_COUNT + i] == 0) return 0x00;                // D074 BEQ -- nothing to take
        r[BR_INVENTORY_COUNT + i] = (uint8_t)(r[BR_INVENTORY_COUNT + i] - 1);       // D076/D077
        if (r[BR_INVENTORY_COUNT + i] != 0) return r[BR_INVENTORY_COUNT + i];       // D07A BNE
        r[BR_INVENTORY_ID + i] = 0x00;                               // D07C STA $2400,X with A == 0: the
        return 0xFF;                                        //   slot is freed, not just emptied
      }
      return 0x00;                                          // D06F BRA -- absent
    case 3: {  // C1/D086 HasGold -- read-only apart from the $AEF7 spill above
      int g = r[BR_GOLD] | (r[BR_GOLD + 1] << 8);                 // D08E LDX $2C53 (16-bit)
      if (g >= y) return 0xFF;                              // D091 CPX $AEF7 / BCS
      if (r[BR_GOLD + 2] != 0) return 0xFF;                      // D096/D099 -- the high byte covers it
      return 0x00;                                          // D09B -- cannot afford
    }
    case 4: {  // C1/D0A2 AddGold
      int g = (r[BR_GOLD] | (r[BR_GOLD + 1] << 8)) + y;           // D0AC-D0B0 (16-bit ADC)
      r[BR_GOLD] = (uint8_t)g; r[BR_GOLD + 1] = (uint8_t)(g >> 8);
      if (g > 0xFFFF) r[BR_GOLD + 2] = (uint8_t)(r[BR_GOLD + 2] + 1); // D0B6 BCC / D0BD INC $2C55
      if (r[BR_GOLD + 2] < 0x98) return 0xFF;                    // D0C5 CMP #98 / BCC
      // The clamp is two-stage, not min(gold, 9999999): $2C55 is forced to $98 even when it was larger, then
      // $2C53 is tested, so $99:0000 clamps to $98:0000 = 9,961,472.
      r[BR_GOLD + 2] = 0x98;                                     // D0C9/D0CB -- unconditional
      if ((r[BR_GOLD] | (r[BR_GOLD + 1] << 8)) < 0x9680) return 0xFF;   // D0D3 CMP #9680 / BCC
      r[BR_GOLD] = 0x7F; r[BR_GOLD + 1] = 0x96;                   // D0D8/D0DB LDA #967F
      return 0x00;                                          // D0DE LDA #0000 / D0E3 BRA -> RTS
    }
    default: { // C1/D0ED SubGold
      int g = ((r[BR_GOLD] | (r[BR_GOLD + 1] << 8)) - y) & 0xFFFF;      // D0F7-D0FB (16-bit SBC)
      r[FV_SUB_GOLD_LOW_LEFT] = (uint8_t)g; r[FV_SUB_GOLD_LOW_LEFT + 1] = (uint8_t)(g >> 8);   // D0FE STA $AEF9 -- always
      if ((r[BR_GOLD] | (r[BR_GOLD + 1] << 8)) < y) {                   // D101 BCS -- a borrow happened
        if (r[BR_GOLD + 2] == 0) return 0x00;                          // D10B BEQ -- broke, no change
        r[BR_GOLD + 2] = (uint8_t)(r[BR_GOLD + 2] - 1);                     // D10D DEC $2C55
      }
      r[BR_GOLD] = (uint8_t)g; r[BR_GOLD + 1] = (uint8_t)(g >> 8);      // D118/D11B
      return 0xFF;
    }
  }
}

// The scratch of the branch ops. The bytes serve other values in other routines, under other names.
enum {
  TMP_JUMP_DISTANCE = 0x01D9,   // word: how far a taken branch jumps, `STA $D9` before `TXA / CLC / ADC $D9 / TAX` (C0/62C0, C0/6356, C0/664A, C0/66DA, C0/6584, C0/37A6; ops 0xCF and 0xD2: C0/390E, 3912)
};

// ---- The $C1 item and gold ops: C0/3780 (0xC9), 37B1 (0xCA), 37C7 (0xC7), 37E3 (0xCB), 3827 (0xCC),
// 385B (0xCD), 3874 (0xCE) ----
// Each stages an argument in Y and a leaf index in A and calls JSL $C1:8003; carry is set on every exit. `script` is
// the $7F:2001 image. Returns 1 if `op` is in the family (new IP in *outIp), else 0. field_item_gold_family.md.
int CtVmItemFamily(uint8_t* r, const uint8_t* script, int ip, int* outIp) {
  int op = script[ip];
  if (op != FOP_ADD_ITEM_LOCAL && op != FOP_IF_HAS_ITEM && op != FOP_ADD_ITEM && op != FOP_REMOVE_ITEM &&
      op != FOP_IF_HAS_GOLD && op != FOP_ADD_GOLD && op != FOP_REMOVE_GOLD) return 0;
  int c1ip1 = (ip + 1) & 0xFFFF;
  int wide = (op == FOP_IF_HAS_GOLD || op == FOP_ADD_GOLD || op == FOP_REMOVE_GOLD);
  int spill = wide ? (ip + 3) & 0xFFFF : (ip + 2) & 0xFFFF;      // 3831/3865/387E vs 37BA
  r[FV_SCRIPT_IP_SPILL] = (uint8_t)spill; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(spill >> 8); // STX $C7, 16-bit
  int arg;
  if (wide) arg = script[c1ip1] | (script[(ip + 2) & 0xFFFF] << 8);   // 382B, 16-bit
  else if (op == FOP_ADD_ITEM_LOCAL) {
    int n = script[c1ip1];                                       // 37CB
    arg = r[FV_LOCAL_VARS + ((n * 2) & 0xFFFF)];                       // 37DD LDA $7F0200,X, 8-bit
  } else arg = script[c1ip1];                                    // 3784 etc, zero-extended
  int leaf = (op == FOP_IF_HAS_ITEM) ? 0 : (op == FOP_ADD_ITEM || op == FOP_ADD_ITEM_LOCAL) ? 1 : (op == FOP_REMOVE_ITEM) ? 2 :
             (op == FOP_IF_HAS_GOLD) ? 3 : (op == FOP_ADD_GOLD) ? 4 : 5;  // LDA #imm before the JSL
  int a = ctVmC1Gate(r, leaf, arg);
  if (op == FOP_IF_HAS_ITEM || op == FOP_IF_HAS_GOLD) {
    // 3792/383C CMP #00 / BEQ: branch when the leaf returned 0 (0xC9: item absent; 0xCC: gold not affordable).
    // The target is spill + disp, with the displacement read at the spill.
    if (a == 0) {
      int disp = script[spill];                                  // 379D / 3847
      PUT16(r, TMP_JUMP_DISTANCE, disp);   // 37A6 STA $D9 (16-bit)
      *outIp = (spill + disp) & 0xFFFF; return 1;                // 37AA ADC $D9
    }
    *outIp = (spill + 1) & 0xFFFF; return 1;                     // 3796 LDX $C7 / INX / SEC
  }
  *outIp = spill; return 1;                                      // 37C3 LDX $C7 / SEC -- no INX
}

// ---- The $C2 party gate, C2/8C36 ($C2:8004 = BRA -> JSR C2/8C36) ----
// DB = $7E, DP = $0400 ($C0 = $7E:04C0), A/X/Y 8-bit (STY $C0 / STX $C9 truncate). PHP (8C38) / PLP (8C57) bracket the
// call, so no leaf's carry reaches the caller; X is not preserved. field_party_gate_family.md.

// C2/8CBE -- the reserve insert loop, shared by leaves 1 and 2. Pushes `a` into slot 3 and walks the
// displaced value down slots 4..8, stopping as soon as the value it displaced was itself empty.
// Returns the A the ROM leaves behind, which the gate stores to $04C1.
static int ctVmC2Insert(uint8_t* r, int a) {
  for (int y = 3; y < 9; y++) {                          // 8CBE LDY #03 / 8CCA CPY #09 / BCC
    int x = r[BR_PARTY_CHAR_ID + y];                               // 8CC0 LDX $2980,Y
    r[BR_PARTY_CHAR_ID + y] = (uint8_t)a;                          // 8CC3 STA $2980,Y
    a = x;                                               // 8CC6 TXA
    if (a & 0x80) break;                                 // 8CC7 BMI -> RTS
  }
  return a & 0xFF;
}

// C2/8CCF (limit 9, the roster) and C2/8C75 (limit 3, the active party) are one routine: 8C75 is LDA #03 /
// BRA ->8CD1. Returns 0 when the id in $04C0 is found, $FF when not, with the index in Y.
// Note: 8CD1 STA $C2 writes the limit to $7E:04C2 on every call, and slot 0 is always read (do-while).
static int ctVmC2Find(uint8_t* r, int limit, int* yOut) {
  r[FV_C2_FIND_LIMIT] = (uint8_t)limit;                  // 8CD1 STA $C2
  int y = 0;                                             // 8CD3 LDY #00 / 8CD5 TYX (X = 0)
  for (;;) {
    if (r[BR_PARTY_CHAR_ID + y] == r[FV_C2_GATE_ARG_Y]) { *yOut = y; return 0x00; }   // 8CD9 CMP $C0 / 8CDB BEQ -> TXA
    y++;                                                 // 8CDD INY
    if (y >= limit) break;                               // 8CDE CPY $C2 / 8CE0 BCC
  }
  *yOut = y;
  return 0xFF;                                           // 8CE2 DEX / 8CE3 TXA
}

// C2/8C93: the shared place tail: OR the PC's bit into $7E:29AF and store the id in slot Y. $FF:F9BB is the bit
// table 80 40 20 10 08 04 02 01; LDX $C0 is 8-bit, so an id above 7 reads past it, as in the ROM.
static int ctVmC2Place(uint8_t* r, const uint8_t* rom, int y) {
  r[BR_RECRUITED_CHARS_MASK] = (uint8_t)(r[BR_RECRUITED_CHARS_MASK] | (rom ? MR(ROM_BIT_MASKS_MSB + r[FV_C2_GATE_ARG_Y]) : 0));   // 8C95 LDA $FFF9BB,X / 8C99 TSB (no-ROM run: none)
  r[BR_PARTY_CHAR_ID + y] = r[FV_C2_GATE_ARG_Y];                             // 8C9C LDA $C0 / 8C9E STA $2980,Y
  return r[FV_C2_GATE_ARG_Y];
}

// C2/8CF7 (leaf 5): mark the PC's roster slot empty (bit 7), if it is in the roster.
static int ctVmC2Leaf5(uint8_t* r) {
  int y, f = ctVmC2Find(r, 9, &y);
  if (f != 0) return f;                                  // 8CFA BNE -> RTS with A = $FF
  int a = r[BR_PARTY_CHAR_ID + y] | 0x80;                          // 8CFC/8CFF ORA #80
  r[BR_PARTY_CHAR_ID + y] = (uint8_t)a;                            // 8D01
  return a;
}

// C2/8C79 (leaf 1): add to the active party. Drops the PC from the roster first, then takes the first empty
// active slot; if all three are full it evicts slot 2 and pushes the evicted id into the reserve.
static int ctVmC2Leaf1(uint8_t* r, const uint8_t* rom) {
  ctVmC2Leaf5(r);                                        // 8C79 JSR C2/8CF7
  for (int y = 0; y < 3; y++)                            // 8C7C LDY #00 / 8C84 CPY #03
    if (r[BR_PARTY_CHAR_ID + y] & 0x80) return ctVmC2Place(r, rom, y);       // 8C81 BMI ->8C93
  int old = r[BR_PARTY_CHAR_ID + 2];                                   // 8C88 LDX $2982
  r[BR_PARTY_CHAR_ID + 2] = r[FV_C2_GATE_ARG_Y];                                 // 8C8B/8C8D
  return ctVmC2Insert(r, old);                           // 8C90 TXA / 8C91 BRA ->8CBE
}

// C2/8CA2 (leaf 2): remove from the active party: shift the later members up, mark slot 2 empty, then push the
// removed id back into the reserve.
static int ctVmC2Leaf2(uint8_t* r) {
  int y, f = ctVmC2Find(r, 3, &y);
  if (f != 0) return f;                                  // 8CA5 BNE ->8CCE with A = $FF
  while (y != 2) { r[BR_PARTY_CHAR_ID + y] = r[BR_PARTY_CHAR_ID + 1 + y]; y++; } // 8CA7 CPY #02 / 8CAB-8CB2
  r[BR_PARTY_CHAR_ID + 2] = (uint8_t)(r[BR_PARTY_CHAR_ID + 2] | 0x80);               // 8CB4-8CB9
  return ctVmC2Insert(r, r[FV_C2_GATE_ARG_Y]);                     // 8CBC LDA $C0 -> the insert loop
}

// C2/8CE5 (leaf 4): add to the reserve, only if the PC is not in the roster already.
static int ctVmC2Leaf4(uint8_t* r, const uint8_t* rom) {
  int y, a = 0;
  if (ctVmC2Find(r, 9, &y) == 0) return 0x00;            // 8CE8 BEQ ->8CF6
  for (y = 3; y < 9; y++) {                              // 8CEA LDY #03 / 8CF2 CPY #09
    a = r[BR_PARTY_CHAR_ID + y];                                   // 8CEC LDA $2980,Y
    if (a & 0x80) return ctVmC2Place(r, rom, y);         // 8CEF BMI ->8C93
  }
  return a;                                              // no empty slot: A = the last one read
}

// C2/8D1C: one PC record. +$05 = base max HP (16-bit), +$2A = the accessory, +$03 = effective max HP. Accessory
// $A1 adds 50%, $A0 adds 25%, anything else nothing (the ROM zeroes A and still runs both LSRs). The 999 clamp's
// >= and > give the same result (at equality A already holds $03E7).
static void ctVmC28D1C(uint8_t* r, int y) {
  int acc = r[y + 0x2A];                                 // 8D1C LDA $002A,Y / 8D1F AND #00FF
  int base = r[y + 5] | (r[y + 6] << 8);                 // 8D23 LDA $0005,Y, 16-bit
  int bonus = (acc == 0xA1) ? (base >> 1)                // 8D26 CPX #00A1 / BEQ ->8D34 (one LSR)
            : (acc == 0xA0) ? (base >> 2)                // 8D2B CPX #00A0 / BEQ ->8D33 (two LSRs)
            : 0;                                         // 8D30 LDA #0000, then both LSRs
  int v = (bonus + base) & 0xFFFF;                       // 8D35 CLC / 8D36 ADC $0005,Y
  if (v >= 0x03E7) v = 0x03E7;                           // 8D39 CMP #03E7 / 8D3C BCC
  r[y + 3] = (uint8_t)v; r[y + 4] = (uint8_t)(v >> 8);   // 8D41 STA $0003,Y, 16-bit
}

// C2/8D05 (leaf 6): recompute max HP on all seven PC records at $7E:2600, stride $50, and
// C2/8D45 (leaf 7) -- restore current MP (+$07) from max MP (+$09) on the same seven.
static void ctVmC2Leaf6(uint8_t* r) {
  for (int rec = 0x2600; rec < 0x2830; rec += 0x50) ctVmC28D1C(r, rec);   // 8D13 CPY #2830 / BCC
}
static void ctVmC2Leaf7(uint8_t* r) {
  for (int rec = 0x2600; rec < 0x2830; rec += 0x50) r[rec + 7] = r[rec + 9];   // 8D4C/8D4F, 8-bit
}

// C2/8E1E (leaf 12): the count held of item $04C9. C2/87FA walks the $7E:2400 ids / $7E:2500 counts and returns
// carry clear with the slot in $04C7. A slot whose id matches but whose count is 0 is skipped (8804 BNE).
static int ctVmC2Leaf12(uint8_t* r) {
  int id = r[FV_C2_ITEM_ID], x = 0;                             // 8E1E LDA $C9 / 87FA LDX #00
  do {
    if (r[BR_INVENTORY_ID + x] == id && r[BR_INVENTORY_COUNT + x] != 0) {     // 87FC CMP / 8801 LDA $2500,X / 8804 BNE
      r[MR_ITEM_FOUND_SLOT] = (uint8_t)x; r[MR_ITEM_FOUND_SLOT + 1] = 0x00;          // 880E STX $04C7 / 8811 STZ $04C8
      return r[BR_INVENTORY_COUNT + x];                              // 8E27 LDX $C7 / 8E29 LDA $2500,X
    }
    x = (x + 1) & 0xFF;                                  // 8809 INX / 880A BNE -- X is 8-bit
  } while (x != 0);
  return 0x00;                                           // 880C SEC -> 8E23 LDA #00 / 8E25 BCS
}

// C2/87FA: the bag slot of item `id` -- the first $2400 id that matches with a non-zero $2500 count (carry clear,
// `STX $04C7 / STZ $04C8`); none -> -1 (8809 INX wraps X to 0, 880C SEC).
static int ctVmC2_87FA(uint8_t* r, int id) {
  int x = 0;                                             // 87FA LDX #00
  do {
    if (r[BR_INVENTORY_ID + x] == id && r[BR_INVENTORY_COUNT + x] != 0) {     // 87FC CMP $2400,X / 8801 LDA $2500,X / 8804 BNE
      r[MR_ITEM_FOUND_SLOT] = (uint8_t)x; r[MR_ITEM_FOUND_SLOT + 1] = 0x00;          // 880E STX $04C7 / 8811 STZ $04C8
      return x;
    }
    x = (x + 1) & 0xFF;                                  // 8809 INX / 880A BNE
  } while (x != 0);
  return -1;
}

// C2/8791: put $04CB of item $04C9 into the bag -- not the four empty-slot ids 00/5A/7B/94; a new id takes the
// first $2400 slot holding 00 (none: A = FF, nothing stored); the count stops at 99 (87C7 CMP #63 / BCC).
static void ctVmC2_8791(uint8_t* r) {
  int id = r[FV_C2_ITEM_ID];                                    // 8795 LDA $04C9
  if (id == 0x00 || id == 0x5A || id == 0x7B || id == 0x94) return;   // 8798-87A4 BEQ ->87D2
  int x = ctVmC2_87FA(r, id);                            // 87A6 JSR C2/87FA / 87A9 BCC ->87C0
  if (x < 0) {
    for (x = 0; r[BR_INVENTORY_ID + x] != 0; ) {                  // 87AB LDA $2400,X / 87AE BEQ ->87B7
      x = (x + 1) & 0xFF;                                // 87B0 INX / 87B1 BNE
      if (x == 0) return;                                // 87B3 LDA #FF
    }
    r[BR_INVENTORY_ID + x] = (uint8_t)id;                         // 87B7 LDA $04C9 / 87BA STA $2400,X
    r[BR_INVENTORY_COUNT + x] = 0x00;                                // 87BD STZ $2500,X
  }
  int n = (r[BR_INVENTORY_COUNT + x] + r[FV_C2_ITEM_QTY]) & 0xFF;            // 87C0 LDA $2500,X / 87C3 CLC / 87C4 ADC $04CB
  r[BR_INVENTORY_COUNT + x] = (uint8_t)(n < 0x63 ? n : 0x63);        // 87C7 CMP #63 / 87C9 BCC / 87CB LDA #63 / 87CD STA
}

// C2/87D5: take $04CB of item $04C9 out of the bag; the slot's id goes to 00 when the count reaches 0. Not held, or
// fewer than $04CB held (87EC BCC -> A = FE): nothing changes.
static void ctVmC2_87D5(uint8_t* r) {
  int id = r[FV_C2_ITEM_ID];                                    // 87D9 LDA $04C9 / 87DC BEQ ->87F7
  if (id == 0) return;
  int x = ctVmC2_87FA(r, id);                            // 87DE JSR C2/87FA / 87E3 BCS ->87F7
  if (x < 0) return;
  int n = r[BR_INVENTORY_COUNT + x] - r[FV_C2_ITEM_QTY];                     // 87E5 LDA $2500,X / 87E8 SEC / 87E9 SBC $04CB
  if (n < 0) return;                                     // 87EC BCC ->87F5
  if (n == 0) r[BR_INVENTORY_ID + x] = 0x00;                      // 87EE BNE ->87CD / 87F0 STZ $2400,X
  r[BR_INVENTORY_COUNT + x] = (uint8_t)n;                            // 87CD STA $2500,X
}

// C2:894F, the sheet offset of each class (weapon, armor, helmet, accessory), and C2:8DDF, the empty id of each. In the
// source, as the shop's 894F is: ct_assets.dat holds neither, and with no dump beside it they read 0.
static const uint8_t kC2EquipSheetOff[4] = { 0x29, 0x28, 0x27, 0x2A };
static const uint8_t kC2EquipEmptyId[4]  = { 0x00, 0x5A, 0x7B, 0x94 };

// C2/8D8F (leaf 10, op 0xD5 `D5 pc item`): equip. Item 0 empties the PC's four slots (C2:8DDF; Ayla keeps her weapon,
// 8DB3); any other item goes to the slot C2/8881 finds, the old one into the bag (C2/8791), the new one out (C2/87D5).
// Both arms end in C2/8D1C with REP #30 left on, so the gate's STA $C1 is 16-bit: `wide`. field_party_gate_family.md.
static int ctVmC2Leaf10(uint8_t* r, const uint8_t* rom, int romLen) {
  int pc = r[FV_C2_GATE_ARG_Y], item = r[FV_C2_ITEM_ID];
  int rec = (0x2600 + pc * 0x50) & 0xFFFF;               // 8D91 $4202 = $C0 / 8D97 $4203 = 50 -> 8DA9 $4216 + 2600
  r[FV_C2_ITEM_QTY] = 0x01;                                      // 8D9B LDA #01 / 8D9D STA $CB
  r[FV_C2_EQUIP_NEW_ITEM] = (uint8_t)item;                             // 8D9F LDA $C9 / 8DA1 STA $C5
  int ok = (size_t)romLen > ROM_EMPTY_GEAR_IDS + 3;
  if (item == 0) {                                       // 8DA5 BNE ->8DE3
    int k = (rec == 0x2790) ? 1 : 0;                     // 8DA7 STZ $CC / 8DB3 CMP #2790 / 8DB8 INC $CC
    r[FV_C2_EQUIP_SHEET_PTR] = (uint8_t)rec; r[FV_C2_EQUIP_SHEET_PTR + 1] = (uint8_t)(rec >> 8);       // 8DB1 STA $C3
    for (; k < 4; k++)                                   // 8DBA-8DD8
      r[(rec + kC2EquipSheetOff[k]) & 0xFFFF] = kC2EquipEmptyId[k];   // 8DBC / 8DC9 / 8DCD STA $0000,Y
    r[FV_C2_ITEM_CLASS] = 0x04; r[FV_C2_ITEM_CLASS + 1] = 0x00;
    ctVmC28D1C(r, rec);                                  // 8DDA LDY $C3 / 8DDC JMP C2/8D1C
    return r[rec + 3] | (r[rec + 4] << 8);
  }
  int x = 0;                                             // 8DE3 JSR C2/8881
  while (x < 4 && item >= (ok ? MR(ROM_ITEM_CLASS_STARTS + 1 + x) : 0xFF)) x++;     // 8887 CMP $C288A8,X / BCC / INX / CPX #04
  r[FV_C2_ITEM_CLASS_INDEX] = (uint8_t)(item - (ok ? MR(0x288A7 + x) : 0)); r[FV_C2_ITEM_CLASS_INDEX + 1] = 0x00;   // 8892 SEC / SBC $C288A7,X
  r[FV_C2_ITEM_CLASS] = (uint8_t)x; r[FV_C2_ITEM_CLASS + 1] = 0x00;              // 889D TXA / STA $04CC / STZ $04CD
  if (x >= 4) return 0x0004;                             // 8DE6 LDX $CC / CPX #0004 / BCS ->8E1D (A = 8881's TXA)
  r[FV_C2_EQUIP_SHEET_PTR] = (uint8_t)rec; r[FV_C2_EQUIP_SHEET_PTR + 1] = (uint8_t)(rec >> 8);         // 8DF5 STA $C3
  int slot = (rec + kC2EquipSheetOff[x]) & 0xFFFF;       // 8DF7 LDA $C2894F,X / ADC $C3 / TAX
  r[FV_C2_ITEM_ID] = r[slot];                                   // 8E04 LDA $0000,X / 8E07 STA $C9
  ctVmC2_8791(r);                                        // 8E09 JSR C2/8791
  r[FV_C2_ITEM_ID] = r[FV_C2_EQUIP_NEW_ITEM];                                 // 8E0C LDA $C5 / 8E0E STA $C9
  r[slot] = r[FV_C2_EQUIP_NEW_ITEM];                                   // 8E10 STA $0000,X
  ctVmC2_87D5(r);                                        // 8E13 JSR C2/87D5
  ctVmC28D1C(r, rec);                                    // 8E18 LDY $C3 / 8E1A JSR C2/8D1C
  return r[rec + 3] | (r[rec + 4] << 8);
}

// C2/F5ED -- map a PC id to its equipped weapon's three-colour palette block in bank $D1. The
// hardware multiplier does pc*$50; $7E:2629 + that is the weapon slot of the record.
static int ctVmC2F5ED(uint8_t* r, const uint8_t* rom, int romLen, int pc) {
  int w = r[(BR_CHAR_SHEET + 0x29 + pc * 0x50) & 0xFFFF];              // F601 $4216 / F606 LDA $2629,X / AND #00FF
  r[FV_C2_WEAPON_ID_SPILL] = (uint8_t)w; r[FV_C2_WEAPON_ID_SPILL + 1] = 0x00;              // F60C STA $041B -- 16-bit
  int v = ((size_t)(ROM_WEAPON_COLOUR_INDEX + w) < (size_t)romLen) ? MR(ROM_WEAPON_COLOUR_INDEX + w) : 0;   // F610 LDA $CD6CEC,X
  return ROM_WEAPON_COLOURS + v * 6;                               // F617-F61F: v*2 + v*4 + $4B00, bank $D1
}

// $FF:F958: the five triple-tech availability flags; no hardware, three ROM tables, owns $7E:04A0-$04A8
// ($04A1/$04A2 included: they are written whenever a combination's member mask is satisfied).
static void ctVmC2F958(uint8_t* r, const uint8_t* rom) {
  int have = 0xFE;                                       // F960 LDA #FE / F962 STA $A3
  for (int y = 8; y >= 0; y--) {                         // F964 LDY #08 / F971 DEY / F972 BPL
    int pc = r[BR_PARTY_CHAR_ID + y];                              // F966 LDX $2980,Y
    if (pc & 0x80) continue;                             // F969 BMI
    have &= ~MR(ROM_BIT_MASKS_MSB + pc);                         // F96B LDA $FFF9BB,X / F96F TRB $A3
  }
  r[FV_ROCK_ABSENT_MASK] = (uint8_t)have;
  r[FV_ROCK_SCAN_COMBO] = 0x00;                                      // F974 STZ $A0
  do {
    int i = r[FV_ROCK_SCAN_COMBO];                                   // F976 LDX $A0
    r[FV_ROCK_TRIPLE_READY + i] = 0x00;                                // F978 STZ $A4,X -- before any test
    if (!(MR((int)ROM_TRIPLE_TECH_MEMBERS + i) & have)) {                    // F97A LDA $CC2983,X / AND $A3 / F980 BNE
      int x = i * 3, ok = 0;                             // F982 ASL A / ADC $A0 -> i*3
      r[FV_ROCK_SCAN_PREREQ_LEFT] = 0x03;                                  // F988 LDA #03 / F98A STA $A1
      for (;;) {
        int t = (MR(ROM_TRIPLE_TECH_PREREQS + x) - 1) & 0xFF;           // F98C LDA $CC2953,X / F990 DEC A
        r[FV_ROCK_SCAN_TECH_BIT] = (uint8_t)t;                          // F991 STA $A2
        if (!(MR(ROM_BIT_MASKS_MSB + (t & 7)) & r[BR_TECH_LEARNED_BITS + (t >> 3)])) break;   // F99D / F9A2 / F9A5 BEQ
        x++;                                             // F9A7 INX
        r[FV_ROCK_SCAN_PREREQ_LEFT] = (uint8_t)(r[FV_ROCK_SCAN_PREREQ_LEFT] - 1);            // F9A8 DEC $A1
        if (r[FV_ROCK_SCAN_PREREQ_LEFT] == 0) { ok = 1; break; }           // F9AA BNE ->F98C
      }
      if (ok) r[FV_ROCK_TRIPLE_READY + i] = (uint8_t)(r[FV_ROCK_TRIPLE_READY + i] + 1);           // F9AC LDX $A0 / F9AE INC
    }
    r[FV_ROCK_SCAN_COMBO] = (uint8_t)(r[FV_ROCK_SCAN_COMBO] + 1);                // F9B0 INC $A0
  } while (r[FV_ROCK_SCAN_COMBO] < 5);                               // F9B4 CMP #05 / F9B6 BCC
}

// C2/82E1 -- clear $7E:2857-$285B, then flag every PC whose accessory (+$2A) falls in $AE..$B2 and
// whose $7E:03F6 entry is nonzero. Its terminal X = $2830 is what op 0xF8's second $04C9 records.
// Returns its terminal Y, which the gate does not restore (see ctVmC2Gate).
static int ctVmC2_82E1(uint8_t* r) {
  r[BR_TECH_LEARNED_BITS + 32] = 0x00; r[BR_TECH_LEARNED_BITS + 33] = 0x00;                    // 82E4 STZ $2857 -- 16-bit
  for (int k = 0; k < 3; k++) r[BR_TECH_LEARNED_BITS + 34 + k] = r[BR_TECH_LEARNED_BITS + 32 + k];   // 82F0 MVN $7E,$7E with C = 2
  int y = 0x285C;                                        // where the MVN leaves Y
  for (int rec = 0x2600; rec < 0x2830; rec += 0x50) {
    int a = r[rec + 0x2A];                               // 82FB LDA $002A,X
    if (a < 0xAE || a >= 0xB3) continue;                 // 82FE CMP #AE / BCC ; 8302 CMP #B3 / BCS
    y = a;                                               // 8306 TAY -- and it outlives the routine
    if (r[FV_ROCK_READY_BY_ACCESSORY + a] == 0) continue;                    // 8307 LDA $03F6,Y / 830A BEQ
    r[BR_TECH_LEARNED_BITS + 32 - 0xAE + a] = 0x80;      // 830C LDA #80 / 830E STA $27A9,Y
  }
  return y;
}

// C2/834D: the epilogue, run after every leaf (op 0xD2's pure queries too). It repaints three OBJ palette rows
// from bank $D1, rebuilds the five triple-tech flags and rescans the seven PC records. An empty party slot is
// skipped without advancing the destination, so a one-member party paints only row $21BA.
static int ctVmC2Epilogue(uint8_t* r, const uint8_t* rom, int romLen) {
  int y = 0x21BA;                                        // 8358 LDY #21BA
  for (int x = 0; x < 3; x++) {                          // 835B LDX #0000 / 8376 CPX #0003
    if (r[BR_PARTY_CHAR_ID + x] & 0x80) continue;                  // 8363 BMI ->8375
    int src = ctVmC2F5ED(r, rom, romLen, r[BR_PARTY_CHAR_ID + x]); // 8366 JSR C2/F5ED -> X, and A = 5
    for (int k = 0; k < 6; k++)                          // 8369 MVN $7E,$D1 with C = 5 -> six bytes
      r[(y + k) & 0xFFFF] = ((size_t)(src + k) < (size_t)romLen) ? MR(src + k) : 0;
    y = (y + 6 + 0x1A) & 0xFFFF;                         // MVN leaves Y past the block; 8371 ADC #1A
  }
  if ((size_t)romLen > 0x3FF9C3) ctVmC2F958(r, rom);  // 837B JSL $FF:F958 (its $FF:F9BB / $CC:29xx reads; a no-ROM run has none)
  return ctVmC2_82E1(r);                                 // 837F JSR C2/82E1
}
// The live VM's entry to the epilogue: its op 0xD2/0xD3/0xD4 arms edit the party in place and never reach
// C2/8C36, so it calls this to paint the three weapon rows ($7E:21BA/$21DA/$21FA, colours 13-15 of OBJ slots 5-7).
void CtVmC2Epilogue(uint8_t* r, const uint8_t* rom, int romLen) { (void)ctVmC2Epilogue(r, rom, romLen); }
static int ctVmC2Gate(uint8_t* r, const uint8_t* rom, int romLen, int leaf, int y, int x, int* exitY);
// The location load's tail, C0/56CB-56D3: TDC / XBA / LDA #0B / JSL C2/8004 after the slot-1 runner C0/56C8.
// Leaf 11 (C2/8C5A) is a bare RTS, so this runs the gate for its epilogue: every load repaints the weapon rows.
// `x` = C0/595C's exit X (the slot-1 pointer word $7F:2003 when the runner dispatched nothing) -> $04C9; `y` =
// the init runner's last TXY (C0/5906) -> $04C0. The next gate call overwrites both before anything reads them.
void CtVmC2LoadTail(uint8_t* r, const uint8_t* rom, int romLen, int x, int y) {
  (void)ctVmC2Gate(r, rom, romLen, 11, y, x, NULL);     // 56CD LDA #0B -> 8004 -> 8C36
}

// C2/8C36. `x` is X at the JSL, which each op leaves differently (0xD7: the item id; 0xF8: opcode*2; 0xD4: its
// last TAX); it lands in $04C9, which leaf 12 reads. 8C36 PHB / PHD / PHP saves only bank, DP and flags, so X
// and Y are not preserved. `exitY` gets the Y left by C2/82E1's 8306 TAY: $285C when no PC wears a triple-tech
// relic, else that relic's id. Only op 0xF8 (two gate calls) sees it.
static int ctVmC2Gate(uint8_t* r, const uint8_t* rom, int romLen, int leaf, int y, int x,
                      int* exitY) {
  r[FV_C2_GATE_ARG_Y] = (uint8_t)y;                                // 8C44 STY $C0 -- SEP #30, 8-bit
  r[FV_C2_ITEM_ID] = (uint8_t)x;                                // 8C46 STX $C9 -- 8-bit
  int a = 0, yy = 0, wide = 0;
  switch (leaf) {                                        // 8C48 ASL A / TAX / 8C4A JSR ($8C5B,X)
    case 0:  a = ctVmC2Find(r, 3, &yy); break;           // 8C75
    case 1:  a = ctVmC2Leaf1(r, rom); break;             // 8C79
    case 2:  a = ctVmC2Leaf2(r); break;                  // 8CA2
    case 3:  a = ctVmC2Find(r, 9, &yy); break;           // 8CCF
    case 4:  a = ctVmC2Leaf4(r, rom); break;             // 8CE5
    case 5:  a = ctVmC2Leaf5(r); break;                  // 8CF7
    case 6:  ctVmC2Leaf6(r); a = 0; wide = 1; break;     // 8D05
    case 7:  ctVmC2Leaf7(r); a = 0; wide = 1; break;     // 8D45
    case 8:  a = 0xFF; break;                            // 8D63 LDA #FF -- 8D65's STA $30:7FE2 is the caller's
                                                       //   (op FF 9F's hook: SRAM is not in this RAM)
    case 10: a = ctVmC2Leaf10(r, rom, romLen); wide = 1; break;   // 8D8F
    case 11: a = (leaf << 1) & 0xFF; break;             // 8C5A: a bare RTS -- A is still the 8-bit `ASL A` of the
                                                       //   leaf (8C48), so $04C1 = $16; only the epilogue runs
    default: a = ctVmC2Leaf12(r); break;                 // 8E1E (leaf 12). Not ported: leaf 9 (8D6A)
  }
  r[FV_C2_GATE_RESULT] = (uint8_t)a;                                // 8C4D STA $C1
  // Leaves 6, 7 and 10 open with REP #30 and return without restoring it, so the gate's STA $C1 runs 16-bit and also
  // zeroes $04C2 (the scan limit of leaves 0 and 3).
  if (wide) r[FV_C2_GATE_RESULT + 1] = (uint8_t)(a >> 8);
  int ey = ctVmC2Epilogue(r, rom, romLen);               // 8C4F JSR C2/834D
  if (exitY) *exitY = ey;
  return a & 0xFF;                                       // 8C52 LDA #00 / XBA / 8C55 LDA $C1
}

// The bit masks ops 63-66 index: C0:FF20 sets a bit, C0:FF28 clears it. Both are in the source: ct_assets.dat holds the first
// alone, and a clear mask read as 0 wipes the whole byte. An index past them (the ROM does not stop it) reads on in the ROM.
static int ctVmBitMask(const uint8_t* rom, int romLen, int off) {
  static const uint8_t kMask[16] = { 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80,
                                     0xFE, 0xFD, 0xFB, 0xF7, 0xEF, 0xDF, 0xBF, 0x7F };
  if (off >= 0xFF20 && off < 0xFF30) return kMask[off - 0xFF20];
  return off < romLen ? MR(off) : 0;
}

int CtVmC2Command(uint8_t* r, const uint8_t* rom, int romLen, int leaf, int y, int x) {
  int ey = 0;
  (void)ctVmC2Gate(r, rom, romLen, leaf, y, x, &ey);
  return ey;
}

// C0/39E1 and C0/39F4 -- the two OBJ palette-row shifts op 0xD4 runs when it compacts the party.
// $20 bytes each: row $21C0 -> $21A0, then row $21E0 -> $21C0.
static void ctVm39E1(uint8_t* r) { for (int k = 0; k < 0x20; k++) r[BR_CGRAM_BASE + 0x1A0 + k] = r[BR_CGRAM_BASE + 0x1C0 + k]; }
static void ctVm39F4(uint8_t* r) { for (int k = 0; k < 0x20; k++) r[BR_CGRAM_BASE + 0x1C0 + k] = r[BR_CGRAM_BASE + 0x1E0 + k]; }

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

// C0/568B: on arrival, reset the walk anim (only when $1780,X == 0 and $1680,X != 0): 569C STA $1680,X = 0 /
// 569F STZ $1681,X / 56A2 STZ $1601,X.
static void moveArriveAnim(uint8_t* r, int idx) {
  if (r[FV_OBJ_ANIM_PLAY + idx] != 0) return;                      // 5690
  if (r[FV_OBJ_ANIM_MODE + idx] == 0) return;                      // 5698
  r[FV_OBJ_ANIM_MODE + idx] = 0;                                   // 569C
  r[FV_OBJ_ANIM_PHASE + idx] = 0;                                   // 569F
  r[FV_OBJ_ANIM_TIMER + idx] = 0;                                   // 56A2
}

// C0/C98A: the enqueue (C98A-CA06) and the reload (CA09-CA75). $76/$77 = the head and tail of the FIFO C0/CA76 drains,
// the next pointer $1081,X (>= $80 = null); $1100,X picks the end. `ct.exe --sweepc98a` covers it.
// anim_rate_c98a_5614.md.
void CtAnimTimerTick(uint8_t* r, const uint8_t* rom, int romLen, int idx) {
  int t = r[FV_OBJ_ANIM_TIMER + idx];
  if (t != 0) { t = (t - 1) & 0xFF; r[FV_OBJ_ANIM_TIMER + idx] = (uint8_t)t; if (t != 0) return; }  // DEC; still counting -> done
  int st = r[FV_OBJ_STATE + idx];                                 // C997 dispatch
  int front;                                                // which end of the FIFO this object joins
  if (st == 0) front = 1;                                   // C99A BEQ -> C9D0
  else if (st & 0x80) return;                               // C99C BMI -> RTS (never enqueues)
  else if (st == 1 || st == 2) {                            // C99E/C9A2 BEQ -> C9E2
    if (r[FV_JOINER_ANIMATES_FIRST] == 2) { r[FV_JOINER_ANIMATES_FIRST] = 0; front = 1; }   // C9E4-C9EA: the one-shot jumps the queue
    else front = 0;                                         // C9EC.. == C9A6.. byte for byte
  } else front = 0;                                         // C9A6: the tail
  if (front) {                                              // C9D0-C9E0
    int h = r[FV_ANIM_QUEUE_HEAD];                                      // DP = $0100, so $76 is at $7E0176
    if (idx == h) return;                                   // C9D0 CPX $76 / BEQ: already the head
    if (h & 0x80) { r[FV_ANIM_QUEUE_TAIL] = (uint8_t)idx; r[FV_ANIM_QUEUE_HEAD] = (uint8_t)idx; }  // C9D6 BMI -> C9C5/C9C6: empty
    else { r[FV_OBJ_ANIM_QUEUE_NEXT + idx] = (uint8_t)h; r[FV_ANIM_QUEUE_HEAD] = (uint8_t)idx; }       // C9D8/C9DB: our next = old head
  } else {                                                  // C9A6-CA06
    int tl = r[FV_ANIM_QUEUE_TAIL];
    if (idx == tl) return;                                  // C9A6 CPX $77 / BEQ: already the tail
    if (!(tl & 0x80) && !(r[FV_OBJ_ANIM_QUEUE_NEXT + idx] & 0x80)) return;  // C9AE LDA $1081,X / BPL: already linked in
    if (tl & 0x80) { r[FV_ANIM_QUEUE_TAIL] = (uint8_t)idx; r[FV_ANIM_QUEUE_HEAD] = (uint8_t)idx; } // C9B6 CPX #80 / BPL -> C9C6
    else { r[FV_OBJ_ANIM_QUEUE_NEXT + tl] = (uint8_t)idx; r[FV_ANIM_QUEUE_TAIL] = (uint8_t)idx; }      // C9BA/C9BD: old tail's next = us
  }
  r[FV_OBJ_ANIM_PHASE + idx] = (uint8_t)((r[FV_OBJ_ANIM_PHASE + idx] + 1) & 0xFF); // INC phase (C9C0/C9CB/C9DD/CA06)
  int mode = r[FV_OBJ_ANIM_PLAY + idx];                               // reload (CA09): pick the modifier table
  int mod = (mode <= 1) ? r[FV_OBJ_ANIM_MODE + idx] : r[FV_OBJ_ANIM_ONCE_ID + idx];
  // CA22 CLC / ADC $1580,X / STA $C1, then CA2E ADC $C1 with no CLC, so the first add's 16-bit carry-out lands
  // in the index (mod*4 + $1580 can pass $FFFF).
  int sum = ((mod & 0xFF) << 2) + (r[FV_OBJ_ANIM_DUR_BASE + idx] | (r[FV_OBJ_ANIM_DUR_BASE + 1 + idx] << 8));
  int c1 = sum & 0xFFFF;
  // CA26 STA $C1 is a 16-bit store to $01C1/$01C2 (DP = $0100); op 0x88's blob arm (C0/4A23) writes the same
  // scratch.
  PUT16(r, TMP_ANIM_DURATIONS, c1);
  int ix = ((r[FV_OBJ_ANIM_PHASE + idx] & 0xFF) + c1 + (sum > 0xFFFF)) & 0xFFFF;  // phase-indexed offset into $E4
  int a = (ROM_BANK_E4 + ix < romLen) ? MR(ROM_BANK_E4 + ix) : 0;
  if (a != 0) { r[FV_OBJ_ANIM_TIMER + idx] = (uint8_t)a; return; }     // CA72: store, phase persists
  a = (0x240000 + c1 < romLen) ? MR(0x240000 + c1) : 0;    // CA45: re-look-up at the phaseless base
  r[FV_OBJ_ANIM_TIMER + idx] = (uint8_t)a;
  if (mode != 2) { r[FV_OBJ_ANIM_PHASE + idx] = 0; return; }           // CA48-CA4D / CA6A: phase := 0
  // CA4F-CA69, the mode-2 ping-pong on $7F0B01,X (two chained DECs): the sequence plays forward to its $FF sentinel,
  // then reverses instead of restarting. anim_rate_c98a_5614.md.
  { int v = r[FV_OBJ_ANIM_OP_STATE + idx];                               // $7F0B01,X ($7F is at +0x10000)
    if (((v - 1) & 0xFF) == 0)      r[FV_OBJ_ANIM_PHASE + idx] = (uint8_t)(r[FV_OBJ_ANIM_PHASE + idx] - 1);
    else if (((v - 2) & 0xFF) == 0) { r[FV_OBJ_ANIM_OP_STATE + idx] = 1;
                                      r[FV_OBJ_ANIM_PHASE + idx] = (uint8_t)(r[FV_OBJ_ANIM_PHASE + idx] - 1); }
    else { r[FV_OBJ_ANIM_OP_STATE + idx] = (uint8_t)((v - 2) & 0xFF); r[FV_OBJ_ANIM_PHASE + idx] = 0; } }
}

int CtFieldFrameLookup(uint8_t* r, const uint8_t* rom, int romLen, int idx) {
  int cfg = r[FV_OBJ_ANIM_PLAY + idx];
  if (cfg == 3) return r[FV_OBJ_STATIC_FRAME + idx];                     // CBF9: static-frame short-circuit
  int facing = r[FV_OBJ_FACING + idx];
  int b1480 = r[FV_OBJ_ANIM_FACING_STRIDE + idx] | (r[FV_OBJ_ANIM_FACING_STRIDE + 1 + idx] << 8);     // 16-bit walk-offset
  int b1500 = r[FV_OBJ_ANIM_SEQ_BASE + idx] | (r[FV_OBJ_ANIM_SEQ_BASE + 1 + idx] << 8);     // 16-bit sequence base
  int d6;
  // C0/CB3D-CB43: BEQ (facing 0) / CMP #02 / BEQ (facing 2) / BPL. The BPL tests the sign of A - 2, so facing 1
  // (1 - 2 = $FF) falls through to CB45, the x1 row; only facing 3 and above reach CB5B, the x3 row.
  if (facing == 0)                  d6 = b1500;             // CB52  -> base only
  else if (facing == 2)             d6 = b1480 * 2 + b1500; // CB6E  -> x2
  else if ((facing - 2) & 0x80)     d6 = b1480 + b1500;     // CB45  -> x1  (facing 1)
  else                              d6 = b1480 * 3 + b1500; // CB5B  -> x3  (facing 3 and above)
  int ph = r[FV_OBJ_ANIM_PHASE + idx] & 0xFF;                          // phase
  int mod = (cfg == 2) ? r[FV_OBJ_ANIM_ONCE_ID + idx] : r[FV_OBJ_ANIM_MODE + idx]; // CB8D ($1781) vs CBB1 ($1680)
  d6 = (d6 + ((mod & 0xFF) << 2) + ph) & 0xFFFF;
  int fb = (ROM_BANK_E4 + d6 < romLen) ? MR(ROM_BANK_E4 + d6) : 0xFF;  // CB9E/CBC2: [$D6] in bank $E4
  if (fb == 0xFF && cfg == 2) {
    // C0/CBA4-CBB0, the mode-2 arm of the sentinel: decrement the repeat state (unless v == 1, CBA9 BEQ) and
    // return CLC, "do not commit this frame". The wrap below is the cfg != 2 path only (CB8B BNE ->CBB1).
    int v = r[FV_OBJ_ANIM_OP_STATE + idx];
    if (((v - 1) & 0xFF) != 0) r[FV_OBJ_ANIM_OP_STATE + idx] = (uint8_t)((v - 1) & 0xFF);
    return -1;                                              // CBAF: CLC = do not commit
  }
  if (fb == 0xFF) {
    // The wrap, C0/CBC8-CBDA: the ROM rewinds $D6 by $D9 (the phase, C0/CB7A-CB80), marks the phase $FF and
    // re-fetches, returning that byte with carry set like the normal path (the shared SEC / RTS at CBDA).
    d6 = (d6 - ph) & 0xFFFF;                                // CBCA-CBCF
    r[FV_OBJ_ANIM_PHASE + idx] = 0xFF;                                 // CBD3-CBD5
    fb = (0x240000 + d6 < romLen) ? MR(0x240000 + d6) : 0xFF;   // CBD8: the re-fetch
  }
  return fb;
}

// ---- C0/9E84: the PC's facing selector (disasm/notes/player_anim_9e84.md) ----
// Called from the head of C0/9E29 before it copies the velocity. Indexes a 64-entry word table at $C0:9FF7 from
// the two velocity deltas and dispatches to 16 handlers plus an idle default. It owns $1600 (the facing), not
// $0F01. `ct.exe --sweepanim` checks it against the ROM.

// The shared 15-byte tail every arm ends in (A171/A1A4/A1BB/A1D2/A211/A23D/A254 differ only in k). The CMP guard
// matters: an unchanged mode resets neither phase nor timer, so the walk phase does not stutter while a direction
// is held.
static void ctAnimMode(uint8_t* r, int y, int k) {
  if (r[FV_OBJ_ANIM_MODE + y] == (uint8_t)k) return;               // A175 LDA $1680,Y / CMP #k / BEQ rts
  r[FV_OBJ_ANIM_MODE + y] = (uint8_t)k;
  r[FV_OBJ_ANIM_PHASE + y] = 0;                                     // phase
  r[FV_OBJ_ANIM_TIMER + y] = 0;                                     // timer
}

// C0/A18C, the run tail. A live velocity, a non-lead object, or $E5 set all mean run; all of them clear means
// the player asked to run and did not move: the run-into-wall head-shake.
static void ctAnimRunTail(uint8_t* r, int y) {
  r[BR_FIELD_IDLE_COUNTER] = 0; r[BR_FIELD_IDLE_COUNTER + 1] = 0;                          // A18C STZ $58 / A18E STZ $59
  if (r[FV_LEAD_VEL_X] || r[FV_LEAD_VEL_X + 1] || y != r[FV_PARTY_LEAD] || r[FV_ANIM_RUN])
    ctAnimMode(r, y, 0x06);                              // A1A4, k = $06 run
  else
    ctAnimMode(r, y, 0x17);                              // A1BB, k = $17 head-shake
}

// C0/A171, the walk tail. It opens with the same STZ $58 / STZ $59 as the run tail.
static void ctAnimWalkTail(uint8_t* r, int y) {
  r[BR_FIELD_IDLE_COUNTER] = 0; r[BR_FIELD_IDLE_COUNTER + 1] = 0;                          // A171 STZ $58 / A173 STZ $59
  ctAnimMode(r, y, 0x01);                                // A175, k = $01 walk
}

// C0/A1E9, the idle chain, reached through the table's $9FF2 default (`LDX $6D / BRL ->A1E9`).
// Standing still puts both deltas at 0, so the index is 0 and every zero slot lands here.
static void ctAnimIdleChain(uint8_t* r, const uint8_t* rom, int romLen, int y) {
  // A1E9 LDA $62 / BEQ ->A1F7 / CMP #02 / BNE ->A1F7 / CPY $97 / BNE ->A1F7 / A1F5 BRA ->A1D2
  if (r[FR_DECISION_STATE] == 0x02 && y == r[FV_PARTY_LEAD]) { ctAnimMode(r, y, 0x19); return; }
  if (r[FR_PLAYER_CONTROL] == 0) { ctAnimMode(r, y, 0x00); return; }         // A1F7/A1F9 -> A211
  // A1FB REP #20: $58 is read as a word from here to A20E, and the compare is 16-bit.
  int c = r[BR_FIELD_IDLE_COUNTER] | (r[BR_FIELD_IDLE_COUNTER + 1] << 8);                           // A1FD LDA $58
  if (c != 0x02FF) {                                              // A1FF CMP #02FF / A202 BEQ ->A22A
    if (c < 0x02FF) { ctAnimMode(r, y, 0x00); return; }           // A204 BCC ->A211
    if ((c & 0x007F) != 0x007F) return;                           // A206-A20C; A20E SEP #20 / A210 RTS
  }                                                               //   -- that arm writes nothing
  // A22A LDA #8000 / A22D TSB $58, 16-bit (`A9 00 80`; a linear disassembler that has seen A20E's SEP misreads it
  // as LDA #00 / BRA). It ORs into the original counter: A206's AND #007F changed A, not memory.
  int v = (c | 0x8000) & 0xFFFF;
  r[BR_FIELD_IDLE_COUNTER] = (uint8_t)v; r[BR_FIELD_IDLE_COUNTER + 1] = (uint8_t)(v >> 8);
  int t = (r[FR_RANDOM_CURSOR] + 1) & 0xFF;                                 // A22F SEP #20 / A231 INC $F8
  r[FR_RANDOM_CURSOR] = (uint8_t)t;
  int a = CtRomByte(rom, romLen, 0xFE00 + t);                     // A233 LDA $F8 / TAX / A236 LDA $FE00,X
                                                                  //   DB = $00 and bank $00:$FE00 mirrors
                                                                  //   $C0:$FE00 = file offset $FE00.
  if (a >= 0x08) { ctAnimMode(r, y, 0x00); return; }              // A239 CMP #08 / A23B BCS ->A211
  ctAnimMode(r, y, 0x21);                                         // A23D, k = $21 idle blink
}

void CtPlayerAnimSelect(uint8_t* r, const uint8_t* rom, int romLen, int idx) {
  r[FV_ANIM_RUN] = 0;                                    // 9E84 STZ $E5
  int y = idx;                                           // 9E86 LDY $6D
  if (r[FV_LEAD_SHAPE] != 0) {                                  // 9E88 LDA $1D34 / 9E8B BEQ ->9EAF
    if (r[FV_LEAD_SHAPE] & 0x04) {                              // 9E8D BIT #04 / 9E8F BNE ->9E95
      // 9E95 LDA $1D2D / 9E98 BEQ ->9EA4
      if (r[FV_LEAD_PREADJ_X + 1] == 0) { r[FV_OBJ_ANIM_PHASE + y] = 0; r[FV_OBJ_ANIM_TIMER + y] = 0; return; }      // 9EA4-9EAE
      // 9E9A BPL / EOR #FF / INC A / 9E9F CMP #18 / 9EA1 BRL ->A254. BRL is unconditional, so the CMP and the
      // fold above it are dead.
      ctAnimMode(r, y, 0x1B);                            // A254, k = $1B
      return;
    }
    r[FV_ANIM_RUN] = 1;                                  // 9E91 INC $E5 (from the STZ above) / BRA ->9EAF
  }
  // The index. The negative fold is EOR #FF / CLC / ADC #21 = (0x20 - a) & 0xFF, not a negate, and only the X
  // axis is shifted, so the axes occupy different bits. AND #7E keeps bits 1..6: an even index into 64 words.
  int bx = r[FV_LEAD_PREADJ_X];                                    // 9EAF
  if (bx & 0x80) bx = ((bx ^ 0xFF) + 0x21) & 0xFF;       // 9EB2 BPL ->9EB9 / 9EB4-9EB8
  int sh = (bx >> 3) & 0xFF;                             // 9EB9 LSR A x3
  r[FV_ANIM_SHIFT] = (uint8_t)sh;                        // 9EBC STA $DB
  int by = r[FV_LEAD_PREADJ_X + 1];                                    // 9EBE
  if (by & 0x80) by = ((by ^ 0xFF) + 0x21) & 0xFF;       // 9EC1 BPL ->9EC8 / 9EC3-9EC7
  // 9ECA AND #7E. CtAnimDispatch9FF7 masks again for the follower entries (C0/9F1C, 9F6B, 9FCF) that compute
  // their own index.
  int ix = (by | sh) & 0x7E;                             // 9EC8 ORA $DB / 9ECA AND #7E / TAX
  CtAnimDispatch9FF7(r, rom, romLen, y, ix);             // 9ECD JSR ($9FF7,X)
}

// JSR ($9FF7,X): the facing/anim handler table (C0/A079-A0C8 the cardinal arms, C0/A0C9-A170 the diagonal ones), shared by the lead's selector (C0/9ECD) and the follower entries
// C0/9F1C, C0/9F6B (after a ring advance) and C0/9FCF (the hold arm). Every handler begins LDX $6D, so it runs on
// the current object whichever entry reached it.
// x = $6D (every facing handler's own `LDX $6D`), y = the caller's Y, which the tails (C0/A171, A18C, A1E9's chain: `,Y`)
// store through. The lead and a follower's advance have Y = $6D; a follower's hold keeps its slot ($99 / $9B) in Y.
static void ctAnimDispatchXY(uint8_t* r, const uint8_t* rom, int romLen, int x, int y, int ix) {
  ix &= 0x7E;
  int t = MR(0x9FF7 + ix) | (MR(0x9FF8 + ix) << 8);    // 9ECD JSR ($9FF7,X)
  // The handlers' operands are read from the ROM, not copied into a table. Each handler reloads X = idx (LDX $6D)
  // over the TAX above, so it stores through the object index.
  if (t == 0x9FF2) { ctAnimIdleChain(r, rom, romLen, y); return; }               // the default arm
  int tail, d;
  if (t >= 0xA079 && t < 0xA0C9) {                       // cardinal, stride $0A: unconditional facing
    r[FV_OBJ_FACING + x] = MR(t + 3);                          // +2 LDA #f  -> the operand at +3
    d = MR(t + 8) | (MR(t + 9) << 8);                  // +7 BRL, operand at +8, next instr at +10
    tail = (t + 10 + ((d >= 0x8000) ? d - 0x10000 : d)) & 0xFFFF;
  } else if (t >= 0xA0C9 && t < 0xA171) {                // diagonal, stride $15: keep-else-force
    int cur = r[FV_OBJ_FACING + x];                             // +2 LDA $1600,X
    if (cur != MR(t + 6) && cur != MR(t + 10))         // +5 CMP #a / +9 CMP #b
      r[FV_OBJ_FACING + x] = MR(t + 14);                       // +13 LDA #a / +15 STA $1600,X
    d = MR(t + 19) | (MR(t + 20) << 8);                // +18 BRL, operand at +19, next instr at +21
    tail = (t + 21 + ((d >= 0x8000) ? d - 0x10000 : d)) & 0xFFFF;
  } else return;                                         // not a shape this port knows
  if (tail == 0xA171)      ctAnimWalkTail(r, y);
  else if (tail == 0xA18C) ctAnimRunTail(r, y);
}
void CtAnimDispatch9FF7(uint8_t* r, const uint8_t* rom, int romLen, int y, int ix) { ctAnimDispatchXY(r, rom, romLen, y, y, ix); }
// C0/A254 and its siblings, reached by name from the follower entries (9EEE / 9F3D BRL ->A254 = mode $1B, the
// stair walk), through the same CMP-guarded store.
void CtAnimModeSet(uint8_t* r, int y, int k) { ctAnimMode(r, y, k); }

// C0/9E29: the PC controller's apply, reached from C0/3040: the velocity $1D32/$1D33 (from C0/881E) into $1900,Y /
// $1980,Y, and on the non-zero arm the party path-history ring (seven arrays $7F0C00-$7F0F00, cursor $AB).
// C0/9E84 (CtPlayerAnimSelect) is not called here. party_follower_ring.md.
static void ct9E29Apply(uint8_t* r, int idx) {
  int vx = r[FV_LEAD_VEL_X], vy = r[FV_LEAD_VEL_X + 1];
  if (vx == 0 && vy == 0) {                                // 9E2C/9E31 both zero -> 9E36
    r[FV_OBJ_VEL_X + idx] = 0; r[FV_OBJ_VEL_Y + idx] = 0;              // 9E38 / 9E3B STZ
    return;
  }
  int ab = (r[FV_RING_HEAD] + 1) & 0x7F;                         // 9E42 LDA $AB / INC A / AND #7F / STA $AB
  r[FV_RING_HEAD] = (uint8_t)ab;                                 //   ($AB is DP-relative, DP = $0100)
  r[FV_OBJ_VEL_X + idx] = (uint8_t)vx; r[FV_RING_VEL_X + ab] = (uint8_t)vx;   // 9E4F / 9E53
  r[FV_OBJ_VEL_Y + idx] = (uint8_t)vy; r[FV_RING_VEL_Y + ab] = (uint8_t)vy;   // 9E59 / 9E5D
  r[FV_RING_PREADJ_X + ab] = r[FV_LEAD_PREADJ_X];                             // 9E63
  r[FV_RING_PREADJ_Y + ab] = r[FV_LEAD_PREADJ_X + 1];                             // 9E6A
  r[FV_RING_PRIO + ab] = r[FV_OBJ_PRIO + idx];                       // 9E6E LDA $0C00,Y (Y = $6D)
  r[FV_RING_PRIO2 + ab] = r[FV_OBJ_PRIO + 1 + idx];                       // 9E75
  r[FV_RING_SHAPE + ab] = r[FV_LEAD_SHAPE];                             // 9E7C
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

// ---- C0/3154: the player's touch redirect ----
// Op 0xB0's state-0 arm (304A-3054): C0/5B8D sets carry iff $01EB bit 7 is clear (the touch latch holds an object);
// C0/3154 is op 0x02's call arm on that object with priority and function slot fixed at 2. The tail C0/31B1 ($0154
// bit 1) is not ported. field_touch_preempt.md.
void CtVmTouchRedirect(uint8_t* r) {
  int t = r[FV_TOUCH_LATCH];                                   // 3154 LDX $EB -- the touched object
  // 3156 / 315B / 3160 -- the same three rejects op 0x02 uses, all `-> 31B0 RTS` doing nothing.
  if (r[FV_OBJ_CALL_BUSY + t] != 0) return;
  if (r[FV_OBJ_STATE + t] & 0x80) return;
  if (r[FV_OBJ_SCHED_PERIOD + t] & 0x80) return;
  int cur = r[FV_OBJ_LEVEL + t];                             // 3165
  if (cur < 3) return;                                 // 3168 CMP #03 / 316A BCC ->31AD: too urgent
                                                       //   already to be preempted to level 2
  // 316C-317E: the hardware multiply is a x128, so $7F0580 is indexed by (priority * 128 + object) --
  // the same per-level save array op 0x02 writes.
  int sav = FV_CALL_SAVE + ((cur * 128 + t) & 0xFFFF);
  r[sav]     = r[FV_OBJ_IP + t];                          // 3180 LDA $1180,X / 3185 STA $7F0580,X
  r[sav + 1] = r[FV_OBJ_IP + 1 + t];
  int ent = FV_SCRIPT_IMAGE + 1 + ((t * 16 + 4) & 0xFFFF);         // 3189 ASL A x4 / 3190 ADC #0004 = slot 2
  int fn  = r[ent] | (r[ent + 1] << 8);                // 3194 LDA $7F2001,X
  r[FV_OBJ_IP + t] = (uint8_t)fn;                         // 319A STA $1180,X -- the redirect
  r[FV_OBJ_IP + 1 + t] = (uint8_t)(fn >> 8);
  r[FV_OBJ_LEVEL + t] = 0x02;                                // 319F LDA #02 / 31A1 STA $1C00,X
  r[FV_OBJ_LEG_ARMED + t] = 0;                                   // 31A4
  r[FV_OBJ_STEP_TICKET + t] = 0;                                   // 31A7
  r[FV_OBJ_SCHED_COUNTDOWN + t] = 0;                                   // 31AA STZ $1001,X -- the scheduler delay, so
                                                       //   the preempted object runs on the very next
                                                       //   pass instead of waiting out its cadence
}

// The scratch of the calls to another object, ops 0x02-0x07.
enum {
  TMP_CALL_TARGET       = 0x01DB,   // word: the called object's index, the high byte cleared (C0/5FBE, 6086, 6122, 61AF `STA $DB`, then `STZ $DC`)
  TMP_CALL_TARGET_LEVEL = 0x01D9,   // the level the target runs at now (C0/5FD5, 609D, 6139, 61C1)
  TMP_CALL_OPERAND      = 0x01DD,   // the op's second operand: the level asked for in the high nibble, the function's number in the low one (C0/5FDD, 60A6, 6142, 61CA)
  TMP_CALL_LEVEL        = 0x01DF,   // the level asked for, compared with the target's (C0/5FE3, 60AC, 6148, 61D0)
  TMP_CALL_SAVE_OFFSET  = 0x01E1,   // word: level * 128 + target, the place in FV_CALL_SAVE (C0/5FFF, 6050, 60C8, 6164)
  TMP_CALL_FUNCS_OFFSET = 0x01E3,   // word: target * 16, the target's row in the script's function table (C0/6015, 6062, 60DE, 617A)
};

// C0/5FB6 op 0x02, the priority call, and C0/5FBE its body (the target index in A; op 0x05 joins there). Three bytes:
// the target, then priority (high nibble) | function slot (low nibble); every arm exits ip+3, SEC. $7F0580 holds a
// 128-byte row per priority level. `ct.exe --sweepop02` checks it. call_wait_latch_preempt.md.
static int ctVmCall02(uint8_t* r, const uint8_t* script, int ip, int tgt, int* carry) {
  *carry = 1;                                          // 603C SEC on every path
  // The DP staging ($01D9-$01E4) is shared scratch, written as the ROM writes it.
  r[TMP_CALL_TARGET] = (uint8_t)tgt; r[TMP_CALL_TARGET + 1] = 0x00;   // 5FBE STA $DB / 5FC1 STZ $DC
  // 5FC3 / 5FC8 / 5FCD -- three reject gates, each `-> 6039`, before any further staging.
  if (r[FV_OBJ_CALL_BUSY + tgt] != 0 || (r[FV_OBJ_STATE + tgt] & 0x80) || (r[FV_OBJ_SCHED_PERIOD + tgt] & 0x80))
    return (ip + 3) & 0xFFFF;
  int cur  = r[FV_OBJ_LEVEL + tgt];                          // 5FD2 the target's current priority
  r[TMP_CALL_TARGET_LEVEL] = (uint8_t)cur;             // 5FD5 STA $D9
  int op2  = script[(ip + 2) & 0xFFFF];         // 5FD9 operand 2
  r[TMP_CALL_OPERAND] = (uint8_t)op2;                  // 5FDD STA $DD
  int newp = (op2 >> 4) & 0x0F;                        // 5FDF-5FE2 LSR A x4: operand 2 is newPrio:slot,
                                                       //   high nibble and low nibble
  r[TMP_CALL_LEVEL] = (uint8_t)newp;                   // 5FE3 STA $DF
  int slot = op2 & 0x0F;                               // 6019 / 6064 AND #000F
  // The object's script-function pointer table, $7F2001 + idx*16 + slot*2, read 16-bit. The call arm
  // (6014-6021) and the defer arm (605E-606E) compute it identically.
  int ent = (tgt * 16 + slot * 2) & 0xFFFF;
  int fn  = script[ent] | (script[(ent + 1) & 0xFFFF] << 8);
  if (newp < cur) {                                    // 5FE9 BCS not taken -> the CALL
    int e1 = (cur * 128 + tgt) & 0xFFFF;
    PUT16(r, TMP_CALL_SAVE_OFFSET, e1);                             // 5FFF STA $E1 (16-bit)
    int e3 = (tgt * 16) & 0xFFFF;
    PUT16(r, TMP_CALL_FUNCS_OFFSET, e3);                            // 6015 STA $E3 (16-bit)
    int sav = FV_CALL_SAVE + e1;
    r[sav]     = r[FV_OBJ_IP + tgt];                      // 6003/6008: save the target's live IP at its
    r[sav + 1] = r[FV_OBJ_IP + 1 + tgt];                      //   current level, for op 0x00 to resume
    r[FV_OBJ_IP + tgt] = (uint8_t)fn;                     // 6027
    r[FV_OBJ_IP + 1 + tgt] = (uint8_t)(fn >> 8);
    r[FV_OBJ_LEVEL + tgt] = (uint8_t)newp;                   // 602E
    r[FV_OBJ_LEG_ARMED + tgt] = 0; r[FV_OBJ_STEP_TICKET + tgt] = 0;          // 6031/6034: drop any in-flight move
  } else if (newp > cur) {                             // 603E -- the defer arm
    // A call to a less urgent level interrupts nothing: it parks the function entry (not a saved IP) at that
    // level for op 0x00 to pick up on its way back down, only when the slot is empty (6053 LDA $7F0580,X / 6057
    // BNE ->6078 drops it otherwise). $1180, $1C00 and the mover are untouched.
    int e1 = (newp * 128 + tgt) & 0xFFFF;
    PUT16(r, TMP_CALL_SAVE_OFFSET, e1);                             // 6050 STA $E1 (16-bit)
    int park = FV_CALL_SAVE + e1;
    if ((r[park] | (r[park + 1] << 8)) == 0) {
      // $E3 is staged only here, past 6057 BNE ->6078; the call arm always stages it.
      int e3 = (tgt * 16) & 0xFFFF;
      PUT16(r, TMP_CALL_FUNCS_OFFSET, e3);                          // 6062 STA $E3 (16-bit)
      r[park] = (uint8_t)fn; r[park + 1] = (uint8_t)(fn >> 8);      // 6074
    }
  }
  // newp == cur (5FE7 BEQ ->603A) lands here having done nothing: same level, no call.
  return (ip + 3) & 0xFFFF;
}

int CtVmOp02(uint8_t* r, int ip, int* carry) {         // 5FB6 INY / 5FBA LDA $7F2001,X
  return ctVmCall02(r, r + FV_SCRIPT_IMAGE + 1, ip, r[FV_SCRIPT_IMAGE + 1 + ((ip + 1) & 0xFFFF)], carry);
}

// C0/6109: op 0x04, the blocking priority call: it issues the call, then parks on its own opcode byte until the
// target finishes; the caller's $7F0980 latch splits the fresh (611A) and poll (61A7) visits. C0/6122 and C0/61AF are
// the joins op 0x07 enters with the target resolved (Y = ip). call_wait_latch_preempt.md.
static int ctVmCall04(uint8_t* r, const uint8_t* script, int idx, int ip, int tgt, int* carry) {
  // 6109 LDX $6D reads $016D/$016E (X is 16-bit after the runner's REP #10 at 5A9E); the runner's 5A9C STX $6D
  // is an 8-bit store and $016E measures 0, so X is the object index.
  if (r[FV_CALL_LATCH + idx] == 0) {
    // Fresh request, C0/611A.
    // 611B INX (X = ip+1) with no INY: the operand is read without moving the IP.
    // 611C TDC / 611D XBA zeroes the accumulator's high half so the 8-bit LDA + 16-bit TAX at 6126
    // yields a clean index; $01DC is then STZ'd so the $DB pair reads as a 16-bit value at 6162.
    r[TMP_CALL_TARGET] = (uint8_t)tgt; r[TMP_CALL_TARGET + 1] = 0x00;   // 6122 STA $DB (8-bit) / 6124 STZ $DC
    if (r[FV_OBJ_CALL_BUSY + tgt] != 0) {                        // 6127 -> 61A4: park, not skip
      *carry = 0; return ip; }
    if ((r[FV_OBJ_STATE + tgt] & 0x80) || (r[FV_OBJ_SCHED_PERIOD + tgt] & 0x80)) {   // 612C / 6131 -> 6114
      *carry = 1; return (ip + 3) & 0xFFFF; }
    int cur = r[FV_OBJ_LEVEL + tgt];                         // 6136 the target's current priority
    r[TMP_CALL_TARGET_LEVEL] = (uint8_t)cur;           // 6139
    int op2 = script[(ip + 2) & 0xFFFF];        // 613E (X = ip+2, again without INY)
    r[TMP_CALL_OPERAND] = (uint8_t)op2;                // 6142
    int newp = (op2 >> 4) & 0x0F;                      // 6144-6147 LSR A x4
    r[TMP_CALL_LEVEL] = (uint8_t)newp;                 // 6148
    // 614A CMP $D9: requested vs current priority. 614C BEQ and 614E BCS park, so the call is issued only when
    // requested < current (a lower number is more urgent).
    if (newp >= cur) { *carry = 0; return ip; }        // -> 61A4
    int e1 = (cur * 0x80 + tgt) & 0xFFFF;              // 6152-6162: $4202*$4203 then + $DB
    PUT16(r, TMP_CALL_SAVE_OFFSET, e1);                        // 6164 STA $E1 -- 16-bit
    int sav = FV_CALL_SAVE + e1;                       // 616D STA $7F0580,X -- also 16-bit
    r[sav]     = r[FV_OBJ_IP + tgt];                      // 6168: save the target's live IP at its
    r[sav + 1] = r[FV_OBJ_IP + 1 + tgt];                      //   current level, for op 0x00 to resume
    int e3 = (tgt * 16) & 0xFFFF;                      // 6171-6179 AND #00FF / ASL A x4
    PUT16(r, TMP_CALL_FUNCS_OFFSET, e3);                       // 617A STA $E3 -- 16-bit
    int ent = (e3 + (op2 & 0x0F) * 2) & 0xFFFF;               // 617C-6185: + slot*2
    int fn  = script[ent] | (script[(ent + 1) & 0xFFFF] << 8);              // 6186 -- a 16-bit read
    r[FV_OBJ_IP + tgt] = (uint8_t)fn;                     // 618C STA $1180,X -- 16-bit
    r[FV_OBJ_IP + 1 + tgt] = (uint8_t)(fn >> 8);
    r[FV_OBJ_LEVEL + tgt] = (uint8_t)newp;                   // 6193
    r[FV_OBJ_LEG_ARMED + tgt] = 0x00;                            // 6196 STZ $1A80,X -- drop any in-flight move
    r[FV_OBJ_STEP_TICKET + tgt] = 0x00;                            // 6199 STZ $1A01,X
    r[FV_CALL_LATCH + idx] = 0x01;                           // 61A0 -- arm the caller's wait latch
    *carry = 0; return ip;                             // 61A4 TYX / CLC / RTS -- park on our own byte
  }
  // Poll, C0/61A7.
  r[TMP_CALL_TARGET] = (uint8_t)tgt; r[TMP_CALL_TARGET + 1] = 0x00;   // 61AF / 61B1
  // 61B4 / 61B9: the target went away. This exit (61D8) clears the latch without writing $01D9/$01DD/$01DF,
  // which the completion arm does write.
  if ((r[FV_OBJ_STATE + tgt] & 0x80) || (r[FV_OBJ_SCHED_PERIOD + tgt] & 0x80)) {
    r[FV_CALL_LATCH + idx] = 0x00;                           // 61D8-61DC
    *carry = 1; return (ip + 3) & 0xFFFF;              // 61E0 -> ip+3, continue
  }
  int cur = r[FV_OBJ_LEVEL + tgt];                           // 61BE
  r[TMP_CALL_TARGET_LEVEL] = (uint8_t)cur;             // 61C1
  int op2 = script[(ip + 2) & 0xFFFF];          // 61C6
  r[TMP_CALL_OPERAND] = (uint8_t)op2;                  // 61CA
  int newp = (op2 >> 4) & 0x0F;                        // 61CC-61CF
  r[TMP_CALL_LEVEL] = (uint8_t)newp;                   // 61D0
  // 61D2 CMP $D9 again: while the target is at or above the requested urgency it is still running our call, so
  // 61D4/61D6 park. Once op 0x00 has lowered its urgency (a higher number), the call is complete.
  if (newp >= cur) { *carry = 0; return ip; }          // -> 61E6 TYX / CLC / RTS
  r[FV_CALL_LATCH + idx] = 0x00;                             // 61D8: release the latch
  *carry = 1; return (ip + 3) & 0xFFFF;                // 61E0
}

// C0/6086: op 0x03's body: it parks while the target is unavailable (60B0/60B2 -> 6106) and continues once it has
// issued; no defer arm, no $7F0980 latch. Y is ip at the join; exits 6100 -> ip+3 SEC, 6106 -> ip CLC.
// call_wait_latch_preempt.md.
static void ctVmCall03(uint8_t* r, const uint8_t* script, int ip, int tgt, CtHRet* hp) {
  hp->ok = 1;
  r[TMP_CALL_TARGET] = (uint8_t)tgt; r[TMP_CALL_TARGET + 1] = 0x00;   // 6086 STA $DB / 6089 STZ $DC
  if (r[FV_OBJ_CALL_BUSY + tgt] != 0) {                          // 608B -> 6106 park
    hp->ip = ip; hp->carry = 0; return; }
  if ((r[FV_OBJ_STATE + tgt] & 0x80) || (r[FV_OBJ_SCHED_PERIOD + tgt] & 0x80)) {   // 6090 / 6095 -> 6100 skip
    hp->ip = (ip + 3) & 0xFFFF; hp->carry = 1; return; }
  int cur = r[FV_OBJ_LEVEL + tgt];  r[TMP_CALL_TARGET_LEVEL] = (uint8_t)cur;   // 609A / 609D
  int op2 = script[(ip + 2) & 0xFFFF];                   // 60A2 (609F TYX/INX/INX)
  r[TMP_CALL_OPERAND] = (uint8_t)op2;                           // 60A6
  int newp = (op2 >> 4) & 0x0F;  r[TMP_CALL_LEVEL] = (uint8_t)newp;   // 60A8-60AC
  if (newp >= cur) { hp->ip = ip; hp->carry = 0; return; }      // 60B0 BEQ / 60B2 BCS -> 6106
  int e1 = (cur * 0x80 + tgt) & 0xFFFF;                         // 60B4-60C6
  PUT16(r, TMP_CALL_SAVE_OFFSET, e1);                           // 60C8 STA $E1 (16-bit)
  int sav = FV_CALL_SAVE + e1;
  r[sav] = r[FV_OBJ_IP + tgt]; r[sav + 1] = r[FV_OBJ_IP + 1 + tgt];       // 60CC / 60D1
  int e3 = (tgt * 16) & 0xFFFF;                                 // 60D5-60DD
  PUT16(r, TMP_CALL_FUNCS_OFFSET, e3);                          // 60DE STA $E3 (16-bit)
  int ent = (e3 + (op2 & 0x0F) * 2) & 0xFFFF;                    // 60E0-60E9
  int fn = script[ent] | (script[(ent + 1) & 0xFFFF] << 8);                          // 60EA (16-bit)
  r[FV_OBJ_IP + tgt] = (uint8_t)fn; r[FV_OBJ_IP + 1 + tgt] = (uint8_t)(fn >> 8);   // 60F0
  r[FV_OBJ_LEVEL + tgt] = (uint8_t)newp;                              // 60F7
  r[FV_OBJ_LEG_ARMED + tgt] = 0x00; r[FV_OBJ_STEP_TICKET + tgt] = 0x00;               // 60FA / 60FD
  hp->ip = (ip + 3) & 0xFFFF; hp->carry = 1;                    // falls into 6100
}

// C0/61F2 / 6207 / 6225 / 623B: `LDA $97,X` with X = the script's operand. $0197/$0199/$019B hold the three
// party slots' object indices (spilled by op 0x80's arms), so these ops name their target by party slot. Bit 7
// set = the slot is empty, and each op then skips its call with a three-byte advance.
int ctVmPartySlotTarget(const uint8_t* r, int slot) { return r[(FV_PARTY_LEAD + slot) & 0x1FFFF]; }   // declared in move.h

// C0/5228, C0/52D3 and C0/536B: one move-toward-an-actor body in three variants. `anim` = writes the facing $1600 and
// calls C0/5614 / C0/568B (ops 0x94/0x95, 0x98/0x99; not 0x9E/0x9F); `legged` = keeps the $1A80 leg counter, ticket
// from the script byte at ip+2 (ops 0x98/0x99). field_moveto_reaim_and_snap.md.
static void ctVmMoveActorOp(uint8_t* r, const uint8_t* rom, const uint8_t* script, int idx, int ip,
                            int viaSlot, int anim, int legged, int adv, CtHRet* h) {
  if (legged) {                                       // 534C -- op 0x92's $1A80 head
    if (r[FV_OBJ_LEG_ARMED + idx] != 0) {
      if (r[FV_OBJ_STEP_TICKET + idx] != 0) { h->ip = ip; h->carry = 0; h->ok = 1; return; }   // 5354 / 5356
      r[FV_OBJ_LEG_ARMED + idx] = 0x00;                         // 5359 STZ $1A80,X
      h->ip = (ip + adv) & 0xFFFF; h->carry = 1; h->ok = 1; return;   // 535C -- no 568B on this arm
    }
  } else if (r[FV_OBJ_STEP_TICKET + idx] != 0) {                  // 5217 / 52C2
    h->ip = ip; h->carry = 0; h->ok = 1; return;      // 521C / 52C7 TYX / CLC
  }
  int tgt = script[(ip + 1) & 0xFFFF];         // 5223 / 52CE / 5366
  if (viaSlot) tgt = ctVmPartySlotTarget(r, tgt);     // 5423 / 5508 / 552F LDA $97,X
  // The target-inactive branch lands on a different instruction in each variant: 0x9E/0x9F's 52D6 -> 531E is a
  // bare TYX; 0x94/0x95's 522B -> 5273 is JSR C0/568B; 0x98/0x99's 536E -> 53B6 is LDX $6D first, which also
  // clears self's $1A80.
  if (r[FV_OBJ_STATE + tgt] & 0x80) {                       // 5228/522B, 52D3/52D6, 536B/536E
    if (legged) r[FV_OBJ_LEG_ARMED + idx] = 0x00;               // 53B8
    if (anim) moveArriveAnim(r, idx);                 // 5273 / 53BB
    h->ip = (ip + adv) & 0xFFFF; h->carry = 1; h->ok = 1; return;   // 5276 / 531E / 53BE
  }
  r[FV_HEADING_TARGET_X] = r[MR_FIELD_OBJ_X + 1 + tgt];                        // 522D / 52D8 / 5370
  r[FV_HEADING_TARGET_Y] = r[MR_FIELD_OBJ_Y + 1 + tgt];                        // 5232 / 52DD / 5375
  r[FV_MOVE_TARGET_OBJ] = (uint8_t)tgt; r[FV_MOVE_TARGET_OBJ + 1] = (uint8_t)(tgt >> 8);   // 5237 STX $E9 -- 16-bit
  r[FV_HEADING_FROM_X] = r[MR_FIELD_OBJ_X + 1 + idx];                        // 523B / 52E6 / 537E
  r[FV_HEADING_FROM_Y] = r[MR_FIELD_OBJ_Y + 1 + idx];                        // 5240 / 52EB / 5383
  // Adjacency is wrap-exact on each axis (CMP / INC A / CMP / DEC A DEC A / CMP, 8-bit), not a signed |d| <= 1.
  int sy = r[MR_FIELD_OBJ_Y + 1 + idx], sx = r[MR_FIELD_OBJ_X + 1 + idx];
  int yAdj = (sy == r[FV_HEADING_TARGET_Y]) || (((sy + 1) & 0xFF) == r[FV_HEADING_TARGET_Y]) ||
             (((sy - 1) & 0xFF) == r[FV_HEADING_TARGET_Y]);        // 5245-5252 / 52F0-52FD / 5388-5395
  int xAdj = (sx == r[FV_HEADING_TARGET_X]) || (((sx + 1) & 0xFF) == r[FV_HEADING_TARGET_X]) ||
             (((sx - 1) & 0xFF) == r[FV_HEADING_TARGET_X]);        // 5254-5263 / 5301-530E / 5399-53A6
  if (yAdj && xAdj) {
    // BIT #02: bit 1 of $1C81 selects C0/30B3 (ops 0x97/0xA1 test bit 0 and select C0/305D).
    if ((r[FV_OBJ_SNAP_FLAGS + idx] & 2) && CtVmMoveSnap30B3(r, idx)) {   // 526A/526E, 5316/5319, 53AE/53B1
      if (anim) ctMoveStepAnim5614(r, idx);           // 527B / 53C4 -- $1A80 is not cleared
      h->ip = ip; h->carry = 0; h->ok = 1; return;    // 527E / 5323 / 53C7
    }
    if (legged) r[FV_OBJ_LEG_ARMED + idx] = 0x00;               // 53B8
    if (anim) moveArriveAnim(r, idx);                 // 5273 / 53BB
    h->ip = (ip + adv) & 0xFFFF; h->carry = 1; h->ok = 1; return;   // 5276 / 531E / 53BE
  }
  int ee = CtMoveDirAngle(r, rom);                    // 5281 / 5326 / 53CA JSR C0/ABA2
  r[FV_HEADING] = (uint8_t)ee;
  if (anim) r[FV_OBJ_FACING + idx] = MR(0xF700 + (ee & 0xFF));          // 528B/5290 / 53D4/53D9
  if (CtCollisionActorMovable(r, idx)) {              // 5293 / 5329 / 53DC JSR C0/5B95
    ee = (ee + 0x30) & 0xFF; r[FV_HEADING] = (uint8_t)ee;             // 5298-529D / 532E / 53E1
    if (anim) r[FV_OBJ_FACING + idx] = MR(0xF700 + (ee & 0xFF));        // 52A0/52A5 -- the second write
  }
  // The ticket: the legged pair takes the script byte at ip+2, the others $1000; $7F0B00 always gets the same
  // byte as $1A01.
  int tk = legged ? script[(ip + 2) & 0xFFFF] : r[FV_OBJ_SCHED_PERIOD + idx];   // 52AA / 5337 / 53F4
  r[FV_OBJ_STEP_TICKET + idx] = (uint8_t)tk;                      // 52AD / 533A / 53FA
  r[FV_OBJ_STEP_FREE + idx] = (uint8_t)tk;                     // 52B0 / 533D / 53FD
  if (legged) r[FV_OBJ_LEG_ARMED + idx] = (uint8_t)(r[FV_OBJ_LEG_ARMED + idx] + 1);   // 5401 INC $1A80,X
  r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);        // 52B4 / 5341 / 5404 STY $C7
  CtBuildVelocityPriority(r, rom, idx);               // 52B6 / 5343 / 5406 JSR C0/ACFD
  if (anim) ctMoveStepAnim5614(r, idx);               // 52B9 / 5409 JSR C0/5614
  h->ip = ip; h->carry = 0; h->ok = 1;                // 52BC / 5346 / 540C LDX $C7 / CLC
}

// The mover family, C0/4E73-5534 and the chase wrappers C0/3546 / 354F: 0x92 / 0x9C / 0x9D along a heading, 0x94 / 0x95 /
// 0x98 / 0x99 / 0x9E / 0x9F / 0x8F / 0xB5 / 0xB6 toward an object, 0x96 / 0x97 / 0x9A / 0xA0 / 0xA1 toward a tile. One body
// for the graded runner and the live VM (F11; ct_vm_mover.c moveOp). They park on their own byte: the position is C0/A810's,
// later in the frame. Returns 0 if the op is not one of them. field_moveto_reaim_and_snap.md, live_vm_op_gaps.md.
int CtVmMoverFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 0; h.ok = 1;
  (void)romLen;
  switch (op) {
      case FOP_WALK_HEADING: {
        // C0/4E73: move along a fixed heading for a duration. Three bytes (heading, duration). It aims once (op 0x96
        // re-aims each visit) and runs the clock down, with $1A80,X as its progress flag. It parks on the op; only
        // the arrival visit consumes the bytes.
        if (r[FV_OBJ_LEG_ARMED + idx] != 0) {                       // 4E75 LDA $1A80,X / 4E78 BEQ ->4E8E
          if (r[FV_OBJ_STEP_TICKET + idx] != 0) {                     // 4E7A LDA $1A01,X / 4E7D BEQ ->4E82
            h.ip = ip; h.carry = 0; h.ok = 1; break;      // 4E7F TYX / 4E80 CLC -- ticket still running
          }
          r[FV_OBJ_LEG_ARMED + idx] = 0x00;                         // 4E82 STZ $1A80,X -- the leg is over
          moveArriveAnim(r, idx);                         // 4E85 JSR C0/568B
          h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;   // 4E88 TYX/INX x3 / 4E8C SEC
        }
        // 4E8E: start. The heading comes from the operand as is (no C0/ABA2).
        int ee = script[(ip + 1) & 0xFFFF];        // 4E8E TYX/INX / 4E90 LDA $7F2001,X
        // 4E94 REP #20 makes 4E99 STA $EE 16-bit ($01EE and $01EF), the high byte cleared by 4E96 AND #00FF.
        r[FV_HEADING] = (uint8_t)ee; r[FV_HEADING + 1] = 0x00;  // 4E99 STA $EE -- DP = $0100, so $01EE
        r[FV_OBJ_FACING + idx] = MR(0xF700 + (ee & 0xFF));      // 4E9E LDA $F700,X / 4EA3 STA $1600,X
        r[FV_OBJ_STEP_FREE + idx] = 0x80;                          // 4EA6 LDA #80 / 4EA8 STA $7F0B00,X --
                                                          //   a literal here; op 0x96 mirrors $1000
        r[FV_OBJ_STEP_TICKET + idx] = script[(ip + 2) & 0xFFFF];   // 4EAF operand 2 = duration -> ticket
        r[FV_OBJ_LEG_ARMED + idx] = (uint8_t)(r[FV_OBJ_LEG_ARMED + idx] + 1);     // 4EB8 INC $1A80,X -- an increment,
                                                          //   8-bit (M still set from 4E9C SEP #20)
        // 4EBB STY $C7 spills the IP (C0/ACFD clobbers Y) and 4EC3 LDX $C7 reloads it; 16-bit: $01C7 and $01C8.
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);
        CtBuildVelocityPriority(r, rom, idx);               // 4EBD JSR C0/ACFD (reads $01EE itself)
        ctMoveStepAnim5614(r, idx);                       // 4EC0 JSR C0/5614
        h.ip = ip; h.carry = 0; h.ok = 1; break;          // 4EC3 LDX $C7 / 4EC5 CLC -- park and yield
      }
      case FOP_MOVE_HEADING: {
        // C0/4EC7: move along a heading without turning. Three bytes; op 0x92's twin ($1A80 progress flag, $1A01
        // ticket, park on the op, three arms) minus three things: no LDA $F700,X / STA $1600,X (the facing is kept),
        // no JSR C0/5614 after the velocity build (the animation is kept), and no JSR C0/568B on arrival (4ED6 only
        // clears the flag). A pure translation; the script owns the animation.
        if (r[FV_OBJ_LEG_ARMED + idx] != 0) {                        // 4EC9 / 4ECC BEQ ->4EDF
          if (r[FV_OBJ_STEP_TICKET + idx] != 0) {                      // 4ECE / 4ED1 BEQ ->4ED6
            h.ip = ip; h.carry = 0; h.ok = 1; break;       // 4ED3 TYX / CLC -- ticket still running
          }
          r[FV_OBJ_LEG_ARMED + idx] = 0x00;                          // 4ED6 STZ $1A80,X -- and nothing else
          h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;   // 4ED9 TYX/INX x3 / SEC
        }
        int ee = script[(ip + 1) & 0xFFFF];         // 4EE1
        r[FV_HEADING] = (uint8_t)ee; r[FV_HEADING + 1] = 0x00;  // 4EEA STA $EE -- 16-bit, so $01EF zeroed
        r[FV_OBJ_STEP_TICKET + idx] = script[(ip + 2) & 0xFFFF];// 4EEF / 4EF5 the ticket
        r[FV_OBJ_STEP_FREE + idx] = 0x80;                           // 4EFA STA $7F0B00,X -- a literal, as 0x92
        r[FV_OBJ_LEG_ARMED + idx] = (uint8_t)(r[FV_OBJ_LEG_ARMED + idx] + 1);  // 4EFE INC $1A80,X -- increment, not set
        // 4F01 STY $C7 with Y = the op's own IP (the handler walks operands with TYX/INX), so 4F06 LDX $C7 parks here.
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);
        CtBuildVelocityPriority(r, rom, idx);              // 4F03 JSR C0/ACFD (reads $01EE itself)
        h.ip = ip; h.carry = 0; h.ok = 1; break;           // 4F08 CLC -- the arm visit parks too
      }
      case FOP_MOVE_HEADING_LOCAL: {
        // C0/4F0A -- op 0x92 with both operands read through the scene-var array and the anim layer
        // removed: no `JSR C0/568B` on the drain arm (4F19 is `9E 80 1A BB ...` where 0x92 has
        // `9E 80 1A 20 8B 56`), no $1600 write, and no `JSR C0/5614`.
        if (r[FV_OBJ_LEG_ARMED + idx] != 0) {                       // 4F0C / 4F0F BEQ ->4F22
          if (r[FV_OBJ_STEP_TICKET + idx] != 0) { h.ip = ip; h.carry = 0; h.ok = 1; break; }   // 4F14 / 4F16
          r[FV_OBJ_LEG_ARMED + idx] = 0x00;                         // 4F19 STZ $1A80,X -- and no 568B
          h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;   // 4F1C TYX / INX x3
        }
        // The heading load is 16-bit (4F2F) and the duration load 8-bit (4F46; SEP #20 at 4F44 between them). The
        // heading's AND #00FF drops the high half, so STA $EE zeroes $01EF.
        int ee = r[FV_LOCAL_VARS + ((script[(ip + 1) & 0xFFFF] * 2) & 0xFFFF)];   // 4F2D / 4F2F
        r[FV_HEADING] = (uint8_t)ee; r[FV_HEADING + 1] = 0x00;  // 4F36 STA $EE (16-bit)
        r[FV_OBJ_STEP_TICKET + idx] = r[FV_LOCAL_VARS + ((script[(ip + 2) & 0xFFFF] * 2) & 0xFFFF)];  // 4F46/4F4C
        r[FV_OBJ_STEP_FREE + idx] = 0x80;                          // 4F4F/4F51 -- a literal, like 0x92's
        r[FV_OBJ_LEG_ARMED + idx] = (uint8_t)(r[FV_OBJ_LEG_ARMED + idx] + 1); // 4F55 INC $1A80,X (8-bit)
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);   // 4F58 STY $C7
        CtBuildVelocityPriority(r, rom, idx);             // 4F5A JSR C0/ACFD -- reads $01EE itself
        h.ip = ip; h.carry = 0; h.ok = 1; break;          // 4F5D LDX $C7 -- no 5614, no $1600
      }
      case FOP_WALK_TO_OBJ: case FOP_WALK_TO_PARTY: case FOP_MOVE_TO_OBJ: case FOP_MOVE_TO_PARTY: case FOP_WALK_TO_OBJ_TIMED:
      case FOP_WALK_TO_PARTY_TIMED: {
        // C0/5215 / 5410 (0x94/0x95), C0/52C0 / 54F5 (0x9E/0x9F) and C0/534A / 550E (0x98/0x99).
        // The odd member of each pair resolves its operand through the party-slot table -- three
        // inserted bytes, `B5 97 AA` (LDA $97,X / TAX) -- and everything downstream is shared.
        int legged = (op == FOP_WALK_TO_OBJ_TIMED || op == FOP_WALK_TO_PARTY_TIMED);
        int anim   = (op == FOP_WALK_TO_OBJ || op == FOP_WALK_TO_PARTY || op == FOP_WALK_TO_OBJ_TIMED ||
            op == FOP_WALK_TO_PARTY_TIMED);
        int viaSlot = (op == FOP_WALK_TO_PARTY || op == FOP_MOVE_TO_PARTY || op == FOP_WALK_TO_PARTY_TIMED);
        ctVmMoveActorOp(r, rom, script, idx, ip, viaSlot, anim, legged, legged ? 3 : 2, &h);
        break;
      }
      case FOP_WALK_TO_PARTY_OR_VIEW: {
        // C0/5429: move toward a party member until adjacent or well inside the camera window. Two bytes. No $1C81
        // test and no snap call (neither 89 01 / C0/305D nor 89 02 / C0/30B3 occurs in 5429-54F4); instead it runs
        // op 0x28's box test on the same halved camera bytes.
        if (r[FV_OBJ_STEP_TICKET + idx] != 0) { h.ip = ip; h.carry = 0; h.ok = 1; break; }   // 542B / 5430
        int tgt = ctVmPartySlotTarget(r, script[(ip + 1) & 0xFFFF]);      // 543C LDA $97,X
        if (r[FV_OBJ_STATE + tgt] & 0x80) {                     // 543F / 5442 BMI ->54A8
          // 5442 BMI ->54A8 skips 54A6 LDX $6D, leaving X = the target, but C0/568B starts with LDX $6D and acts on
          // self anyway.
          moveArriveAnim(r, idx);                         // 54A8 JSR C0/568B -- self, via its own LDX
          h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;   // 54AB TYX / INX INX
        }
        r[FV_HEADING_TARGET_X] = r[MR_FIELD_OBJ_X + 1 + tgt];                      // 5444 / 5447
        r[FV_HEADING_TARGET_Y] = r[MR_FIELD_OBJ_Y + 1 + tgt];                      // 5449 / 544C
        // 544E STX $E9 is written although this op never calls C0/30B3.
        r[FV_MOVE_TARGET_OBJ] = (uint8_t)tgt; r[FV_MOVE_TARGET_OBJ + 1] = (uint8_t)(tgt >> 8);
        r[FV_HEADING_FROM_X] = r[MR_FIELD_OBJ_X + 1 + idx];                      // 5452 / 5455
        r[FV_HEADING_FROM_Y] = r[MR_FIELD_OBJ_Y + 1 + idx];                      // 5457 / 545A
        int sy = r[MR_FIELD_OBJ_Y + 1 + idx], sx2 = r[MR_FIELD_OBJ_X + 1 + idx];
        int yAdj = (sy == r[FV_HEADING_TARGET_Y]) || (((sy + 1) & 0xFF) == r[FV_HEADING_TARGET_Y]) ||
                   (((sy - 1) & 0xFF) == r[FV_HEADING_TARGET_Y]);      // 545C-546F
        int xAdj = (sx2 == r[FV_HEADING_TARGET_X]) || (((sx2 + 1) & 0xFF) == r[FV_HEADING_TARGET_X]) ||
                   (((sx2 - 1) & 0xFF) == r[FV_HEADING_TARGET_X]);     // 5471-547A
        if (yAdj && xAdj) {
          moveArriveAnim(r, idx);                         // 54A6 LDX $6D / 54A8 -- self
          h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
        }
        // Not adjacent: the camera-window test. These two writes happen on both remaining arms; on the step arm
        // C0/ACFD overwrites them.
        r[TMP_VIEW_LEFT] = (uint8_t)(r[FR_CAM_LEFT] >> 1);     // 547C LDA $1D0A (8-bit) / 547F LSR / 5480
        r[TMP_VIEW_TOP] = (uint8_t)(r[FR_CAM_TOP] >> 1);      // 5482 / 5485 / 5486
        int dx = (r[FV_HEADING_FROM_X] - r[TMP_VIEW_LEFT]) & 0xFF;
        int dy = (r[FV_HEADING_FROM_Y] - r[TMP_VIEW_TOP]) & 0xFF;
        if (dx >= 0x02 && dx <= 0x0D && dy >= 0x02 && dy <= 0x0C) {   // the same asymmetric box op
          moveArriveAnim(r, idx);                         // 0x28 uses -- 548D..54A4 all -> 54B6
          h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
        }
        int ee = CtMoveDirAngle(r, rom);                  // 54B6 JSR C0/ABA2
        r[FV_HEADING] = (uint8_t)ee;
        r[FV_OBJ_FACING + idx] = MR(0xF700 + (ee & 0xFF));      // 54C0 / 54C5
        if (CtCollisionActorMovable(r, idx)) {            // 54C8 JSR C0/5B95
          ee = (ee + 0x30) & 0xFF; r[FV_HEADING] = (uint8_t)ee;          // 54CD-54D2
          r[FV_OBJ_FACING + idx] = MR(0xF700 + (ee & 0xFF));               // 54D5 / 54DA
        }
        r[FV_OBJ_STEP_TICKET + idx] = r[FV_OBJ_SCHED_PERIOD + idx];                // 54DF / 54E2
        r[FV_OBJ_STEP_FREE + idx] = r[FV_OBJ_SCHED_PERIOD + idx];               // 54E5
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);     // 54E9 STY $C7
        CtBuildVelocityPriority(r, rom, idx);             // 54EB JSR C0/ACFD
        ctMoveStepAnim5614(r, idx);                       // 54EE JSR C0/5614
        h.ip = ip; h.carry = 0; h.ok = 1; break;          // 54F1 LDX $C7
      }
      case FOP_WALK_TO_TILE: case FOP_WALK_TO_TILE_LOCAL: {
        // C0/4F61: move to an absolute tile. Park-on-op: it consumes its three bytes only on the visit that declares
        // arrival. C0/5084 (op 0x97) is the same routine with each operand read from the scene-var array $7F0200 (stride
        // 2); from 50B9 on its bytes equal op 0x96's from 4F7A. field_moveto_reaim_and_snap.md.
        if (r[FV_OBJ_STEP_TICKET + idx] != 0) {                       // 4F63 LDA $1A01,X / 4F66 BEQ ->4F6B
          h.ip = ip; h.carry = 0; h.ok = 1; break;        // 4F68 TYX / CLC: mid-step, yield
        }
        int t1 = script[(ip + 1) & 0xFFFF];        // 4F6D operand 1 = target tile X
        int t2 = script[(ip + 2) & 0xFFFF];        // 4F74 operand 2 = target tile Y
        if (op == FOP_WALK_TO_TILE_LOCAL) {               // 5099/509D and 50AF/50B3
          t1 = r[FV_LOCAL_VARS + ((t1 * 2) & 0xFFFF)];
          t2 = r[FV_LOCAL_VARS + ((t2 * 2) & 0xFFFF)];
        }
        // 4F71/4F78/4F7F/4F84 stage the four bytes C0/ABA2 reads ($01F0-$01F3).
        r[FV_HEADING_TARGET_X] = (uint8_t)t1; r[FV_HEADING_TARGET_Y] = (uint8_t)t2;
        r[FV_HEADING_FROM_X] = r[MR_FIELD_OBJ_X + 1 + idx]; r[FV_HEADING_FROM_Y] = r[MR_FIELD_OBJ_Y + 1 + idx];
        if (r[MR_FIELD_OBJ_Y + 1 + idx] == t2 && r[MR_FIELD_OBJ_X + 1 + idx] == t1) {          // 4F86/4F88 then 4F8A/4F8C
          // Arrived. $1C81,X bit 0 is the snap-to-centre opt-in (set by op 0x0E, default 0); C0/305D returns SEC only
          // when it had to move.
          if ((r[FV_OBJ_SNAP_FLAGS + idx] & 1) && ctArriveSnap305D(r, idx)) {     // 4F90/4F93 BIT #01 / 4F97 JSR
            ctMoveStepAnim5614(r, idx);                   // 4FA5 -- the snap is a step, so re-select
            h.ip = ip; h.carry = 0; h.ok = 1; break;      // 4FA8 TYX / CLC: still parked
          }
          moveArriveAnim(r, idx);                         // 4F9C JSR C0/568B
          h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;      // 4F9F TYX/INX x3 / 4FA3 SEC
        }
        // 4FAB: not arrived: issue a fresh step (C0/ABA2 subtracts the staged bytes itself, unsigned).
        int ee = CtMoveDirAngle(r, rom);                  // 4FAB JSR C0/ABA2 -- writes $01EE
        r[FV_HEADING] = (uint8_t)ee;                          // ABB6/ABC7/... -- $EE is DP, so $01EE
        r[FV_OBJ_FACING + idx] = MR(0xF700 + (ee & 0xFF));      // 4FB5 LDA $F700,X / 4FBA STA $1600,X
        if (CtCollisionActorMovable(r, idx)) {            // 4FBD JSR C0/5B95 / 4FC0 BCC ->4FD2
          ee = (ee + 0x30) & 0xFF;                        // 4FC2-4FC5: the +$30 sidestep
          r[FV_HEADING] = (uint8_t)ee;                        // 4FC7
          r[FV_OBJ_FACING + idx] = MR(0xF700 + (ee & 0xFF));    // 4FCA/4FCF -- the facing is rewritten too
        }
        r[FV_OBJ_STEP_TICKET + idx] = r[FV_OBJ_SCHED_PERIOD + idx];                // 4FD4/4FD7 arm the ticket
        r[FV_OBJ_STEP_FREE + idx] = r[FV_OBJ_SCHED_PERIOD + idx];               // 4FDA mirror to $7F0B00
        // 4FDE STY $C7 spills the IP (C0/ACFD clobbers Y) for 4FE6 LDX $C7; 16-bit: $01C7 and $01C8.
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);
        CtBuildVelocityPriority(r, rom, idx);               // 4FE0 JSR C0/ACFD (reads $01EE itself)
        ctMoveStepAnim5614(r, idx);                       // 4FE3 JSR C0/5614
        h.ip = ip; h.carry = 0; h.ok = 1; break;          // 4FE6 LDX $C7 / 4FE8 CLC
      }
      case FOP_WALK_TO_TILE_TIMED: {
        // C0/4FEA: one aimed step toward an absolute tile, of the script's own length: op 0x96's body under op 0x92's
        // $1A80 head. Four bytes (tile X, tile Y, duration); no re-aim, the arrival is the leg's end or the tile itself.
        int there = 0;
        if (r[FV_OBJ_LEG_ARMED + idx] != 0) {             // 4FEC LDA $1A80,X / 4FEF BEQ ->4FF9
          if (r[FV_OBJ_STEP_TICKET + idx] != 0) { h.ip = ip; h.carry = 0; h.ok = 1; break; }   // 4FF1 / 4FF4 BEQ ->502A
          there = 1;
        } else {
          r[FV_HEADING_TARGET_X] = script[(ip + 1) & 0xFFFF];   // 4FFB / 4FFF
          r[FV_HEADING_TARGET_Y] = script[(ip + 2) & 0xFFFF];   // 5002 / 5006
          r[FV_HEADING_FROM_X] = r[MR_FIELD_OBJ_X + 1 + idx]; r[FV_HEADING_FROM_Y] = r[MR_FIELD_OBJ_Y + 1 + idx];   // 500A-5012
          there = r[FV_HEADING_FROM_Y] == r[FV_HEADING_TARGET_Y] && r[FV_HEADING_FROM_X] == r[FV_HEADING_TARGET_X];   // 5014 / 501A
          if (there && (r[FV_OBJ_SNAP_FLAGS + idx] & 1) && ctArriveSnap305D(r, idx)) {   // 501E BIT #01 / 5025
            ctMoveStepAnim5614(r, idx);                   // 5028 BCS ->5037: $1A80 stays 0, so the next visit tests again
            h.ip = ip; h.carry = 0; h.ok = 1; break;      // 503A TYX / CLC
          }
        }
        if (there) {
          r[FV_OBJ_LEG_ARMED + idx] = 0x00;               // 502A STZ $1A80,X
          moveArriveAnim(r, idx);                         // 502D JSR C0/568B
          h.ip = (ip + 4) & 0xFFFF; h.carry = 1; h.ok = 1; break;   // 5030 TYX / INX x4 / SEC
        }
        int ee = CtMoveDirAngle(r, rom);                  // 503D JSR C0/ABA2
        r[FV_HEADING] = (uint8_t)ee;
        r[FV_OBJ_FACING + idx] = MR(0xF700 + (ee & 0xFF));      // 5047 / 504C
        if (CtCollisionActorMovable(r, idx)) {            // 504F JSR C0/5B95
          ee = (ee + 0x30) & 0xFF; r[FV_HEADING] = (uint8_t)ee;     // 5054-5059
          r[FV_OBJ_FACING + idx] = MR(0xF700 + (ee & 0xFF));    // 505C / 5061
        }
        r[FV_OBJ_STEP_TICKET + idx] = script[(ip + 3) & 0xFFFF];   // 5068 / 506E the duration
        r[FV_OBJ_STEP_FREE + idx] = script[(ip + 3) & 0xFFFF];     // 5071
        r[FV_OBJ_LEG_ARMED + idx] = (uint8_t)(r[FV_OBJ_LEG_ARMED + idx] + 1);   // 5075 INC $1A80,X
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);   // 5078 STY $C7
        CtBuildVelocityPriority(r, rom, idx);             // 507A JSR C0/ACFD
        ctMoveStepAnim5614(r, idx);                       // 507D JSR C0/5614
        h.ip = ip; h.carry = 0; h.ok = 1; break;          // 5080 LDX $C7 / CLC
      }
      case FOP_MOVE_TO_TILE:                              // MOVE_TO_TILE (C0/5129) -- ctMoveStepA0
        h.ip = ctMoveStepA0(r, rom, script, idx, ip) ? ((ip + 3) & 0xFFFF) : ip;   // arrived -> IP+3 + continue
        h.carry = (h.ip != ip); h.ok = 1; break;          // arrived -> carry set; yield/issue -> clear
      case FOP_MOVE_TO_TILE_LOCAL: {
        // C0/5191: op 0x97 without the anim/facing layer. 51F1 JSR C0/ABA2 is followed directly by 51F4 JSR C0/5B95
        // (no F700 lookup, no STA $1600,X), so the collision test uses the old facing, the +$30 nudge writes only
        // $01EE, the arrival has no JSR C0/568B, and nothing calls C0/5614. Otherwise op 0x97's three-byte
        // park-on-op shape.
        if (r[FV_OBJ_STEP_TICKET + idx] != 0) { h.ip = ip; h.carry = 0; h.ok = 1; break; }   // 5193/5196/5198
        int t1 = r[FV_LOCAL_VARS + ((script[(ip + 1) & 0xFFFF] * 2) & 0xFFFF)]; // 51AA / 51AE
        int t2 = r[FV_LOCAL_VARS + ((script[(ip + 2) & 0xFFFF] * 2) & 0xFFFF)]; // 51C0 / 51C4
        r[FV_HEADING_TARGET_X] = (uint8_t)t1; r[FV_HEADING_TARGET_Y] = (uint8_t)t2;
        r[FV_HEADING_FROM_X] = r[MR_FIELD_OBJ_X + 1 + idx]; r[FV_HEADING_FROM_Y] = r[MR_FIELD_OBJ_Y + 1 + idx];                // 51C8 / 51CD
        if (r[MR_FIELD_OBJ_Y + 1 + idx] == t2 && r[MR_FIELD_OBJ_X + 1 + idx] == t1) {                    // 51D4 / 51DA
          if ((r[FV_OBJ_SNAP_FLAGS + idx] & 1) && ctArriveSnap305D(r, idx)) {               // 51DF BIT #01 / 51E3
            h.ip = ip; h.carry = 0; h.ok = 1; break;                             // 51EE -- no 5614
          }
          h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;                // 51E8 -- no 568B
        }
        int ee = CtMoveDirAngle(r, rom);                  // 51F1 JSR C0/ABA2
        r[FV_HEADING] = (uint8_t)ee;
        if (CtCollisionActorMovable(r, idx)) {            // 51F4 -- against the old facing
          ee = (ee + 0x30) & 0xFF; r[FV_HEADING] = (uint8_t)ee;   // 51F9-51FE -- and no F700 write
        }
        r[FV_OBJ_STEP_TICKET + idx] = r[FV_OBJ_SCHED_PERIOD + idx];                // 5202 / 5205
        r[FV_OBJ_STEP_FREE + idx] = r[FV_OBJ_SCHED_PERIOD + idx];               // 5208
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);   // 520C STY $C7 (16-bit)
        CtBuildVelocityPriority(r, rom, idx);             // 520E JSR C0/ACFD
        h.ip = ip; h.carry = 0; h.ok = 1; break;          // 5211 LDX $C7 -- no 5614
      }
      case FOP_FOLLOW_OBJ: case FOP_FOLLOW_PARTY: {
        // C0/3546 (0xB5) and C0/354F (0xB6): perpetual wrappers around op 0x94 / op 0x95 (JSR C0/5215 / C0/5410): STY
        // $E3 (16-bit) / LDX $E3 discards the inner handler's IP, but its writes stand. 0xB5 always yields (CLC); 0xB6
        // passes the inner carry through. field_moveto_reaim_and_snap.md.
        PUT16(r, TMP_WRAPPER_IP, ip);                                 // 3546 / 354F STY $E3
        ctVmMoveActorOp(r, rom, script, idx, ip, op == FOP_FOLLOW_PARTY, 1, 0, 2, &h);  // 3548 / 3551 JSR
        h.ip = ip;                                                    // 354B / 3554 LDX $E3
        if (op == FOP_FOLLOW_OBJ) h.carry = 0;                        // 354D CLC -- 0xB6 has none
        h.ok = 1; break;
      }
      default: return 0;
  }
  *out = h;
  return 1;
}

// The scratch of the party ops and of the loaders of objects and characters.
enum {
  TMP_RELEASE_SAVE_OFFSET = 0x01D9,   // word: level * 128 + object, the place in FV_CALL_SAVE, as TMP_CALL_SAVE_OFFSET is for the calls (C0/32E1, 32E6; C0/34B9, 34BE; C0/350C, 3511)
  TMP_WALK_DEST_X         = 0x01DB,   // op 0xD9: the tile column a member walks to (`96 x y` in its walk program); bit 7 goes into the facing (C0/330D, 3322)
  TMP_WALK_DEST_Y         = 0x01DD,   // ...and the row, likewise (C0/331A, 3326, 3332)
  TMP_REGROUP_IP          = 0x01C3,   // word: op 0xDA's place in the script while it lets a member go (C0/349F, 34DE; C0/34F4, 3531)
  TMP_CHAR_ID             = 0x01D9,   // the playable character asked for: op 0xD3 (a word there: C0/3925, 3933), 0xD4 (C0/3957, 3963), 0xD6 (C0/3A10, 3A1C), the loads (C0/421A, 4224, 426A)
  TMP_JOINER_OBJ          = 0x01DB,   // op 0xD3: the object that holds the character (C0/393B, 3941, 3947)
  TMP_TABLE_ENTRY         = 0x01D9,   // word: an entry's number, added to itself twice for a table of 3-byte pointers (C0/45B1, 45B4; C0/4672, 4675; C0/4521, 4524; C0/4805, 4808; C0/484C, 484F)
  TMP_SPRITE_ID           = 0x01E3,   // the graphics' number, the first byte of the object's record (C0/4624, 466B; C0/4773, 47FE, 4845)
  TMP_OBJ_SLOT_OPERAND    = 0x01E1,   // op 0x83's second operand: the OBJ slot in the low bits, bit 7 for FV_OBJ_STATE 6 (C0/479F, 47EC)
  TMP_TILE_BASE_ROW       = 0x01D9,   // word: the slot's row of tiles, while its column is made (C0/47B6, 47C0)
  TMP_OBJ_SLOT            = 0x01D9,   // the slot, for the template's offset (C0/47C2, 47CB)
};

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

// ---- The player's script opcodes ----
// The runner's contract (C0/5A93): a handler is entered with Y = the IP of its own opcode byte and $6D = the
// object index (*2); it returns the new IP in X and the continue/yield decision in the carry (5AB4 BCC yields the
// visit; SEC spends one unit of the $0167 budget and dispatches the next opcode at once).

// The 24-bit store target of op 0x4A in the flat 128 KB image: $7E at 0, $7F at 0x10000, and banks $00-$3F /
// $80-$BF below $2000 as the low-RAM mirror of $7E. Anything else (ROM, MMIO) is not modelled: returns -1.
static int ctFlatAddr24(int bank, int addr) {
  if (bank == 0x7E) return addr & 0xFFFF;
  if (bank == 0x7F) return B7_IMAGE(addr & 0xFFFF);
  if ((bank <= 0x3F || (bank >= 0x80 && bank <= 0xBF)) && (addr & 0xFFFF) < 0x2000) return addr & 0xFFFF;
  return -1;
}

// The hardware divider: 16-bit dividend in $4204/$4205, 8-bit divisor in $4206, quotient at $4214 (the ROM covers
// the latency with seven NOPs). Division by zero is not covered by the ROM (op 0xFE has no zero guard); $FFFF is
// the documented hardware result, and --sweepops seeds a zero divisor to check it.
static int ctSnesDiv16(int dividend, int divisor) {
  if ((divisor & 0xFF) == 0) return 0xFFFF;
  return ((dividend & 0xFFFF) / (divisor & 0xFF)) & 0xFFFF;
}

// C0/67E3 -- the poke family's prologue. Three script bytes become the 24-bit pointer at
// $01D0/$01D1/$01D2 and X is left at ip+4. Ops 0x4A, 0x4B, 0x4C and 0x4D all `JSR` it and differ
// only in what they then move through it, and how wide.
static int ctVmPtr67E3(uint8_t* r, const uint8_t* script, int ip) {
  int lo  = script[(ip + 1) & 0xFFFF];                    // 67E5
  int mid = script[(ip + 2) & 0xFFFF];                    // 67EC
  int bk  = script[(ip + 3) & 0xFFFF];                    // 67F3
  r[FV_POKE_PTR] = (uint8_t)lo; r[FV_POKE_PTR + 1] = (uint8_t)mid; r[FV_POKE_PTR + 2] = (uint8_t)bk;   // 67E9/67F0/67F7
  return (bk << 16) | (mid << 8) | lo;
}

// `87 STA [$D0]`: a store through that pointer, 8 or 16 bits wide. The destination is script-supplied and not
// clamped; ctFlatAddr24 returns -1 outside the modelled WRAM. A 16-bit store carries into the bank byte, so the
// second byte is resolved separately.
static void ctVmPokeLong(uint8_t* r, int full24, int val, int wide) {
  int fa = ctFlatAddr24((full24 >> 16) & 0xFF, full24 & 0xFFFF);
  if (fa >= 0) r[fa] = (uint8_t)val;
  if (!wide) return;
  int nx = (full24 + 1) & 0xFFFFFF;
  int fb = ctFlatAddr24((nx >> 16) & 0xFF, nx & 0xFFFF);
  if (fb >= 0) r[fb] = (uint8_t)(val >> 8);
}

// The scratch of the ops on the script's variables.
enum {
  TMP_VAR_VALUE    = 0x01D9,   // a byte or a word: the value on its way to a variable (ops 0x50-0x59: C0/68CE, 68DB; 0x4F: C0/68AB; 0x21-0x24: C0/65B6, 6604; 0x7F: C0/6D14; 0xD7: C0/380B, 381C), or what the arithmetic ops take the variable with (C0/6A25, 6A3A; 0x65, 0x66: C0/6B86, 6B9A)
  TMP_VAR_VALUE_Y  = 0x01DB,   // the second value of ops 0x21 and 0x22, the object's tile row (C0/65BB, 65E1)
  TMP_BIT_OPERAND  = 0x01DB,   // ops 0x65 and 0x66: the bit's number, with the page in bit 7 (C0/6B7E, 6B88; C0/6BAC)
  TMP_VAR_OP_IP    = 0x01D9,   // word: the script's place while X indexes the variables (C0/6813, 6824; C0/6830; C0/67BD, 67D2)
};

// The variable-assignment grid: ops 0x50-0x56, 0x58, 0x59, ROM C0/68C6..6A11. Locals ($7F0200 + 2n) and globals
// ($7F0000 + word) copied into one another or loaded from the script. Shared with the live VM (ct_vm.c step() and
// runFunc). A local word is little-endian in WRAM, like C0/42C9's LDA #0008 / STA $0D00,X on the same array.
// Returns 1 if `script[ip]` is in the grid.
int CtVmVarFamily(uint8_t* r, const uint8_t* script, int ip, int* outIp) {
  int op = script[ip];
  if (op < FOP_LOCAL_SET_WORD || op > FOP_GLOBAL_FROM_LOCAL_WORD || op == FOP_LOAD_CRONO) return 0;
  // Ops 0x50-0x56, 0x58, 0x59: nine straight-line SEC handlers copying between an immediate, a local (byte index,
  // doubled) and a global (word index, raw), 8 or 16 bits wide. The table per op: events.md.
  struct { int len, sw; } K;
  int val, dst;
  switch (op) {
    case FOP_LOCAL_SET_WORD: { val = script[(ip + 1) & 0xFFFF] | (script[(ip + 2) & 0xFFFF] << 8);
                 PUT16(r, TMP_VAR_VALUE, val);                                // 68CE, 16-bit
                 dst = FV_LOCAL_VARS + ((script[(ip + 3) & 0xFFFF] * 2) & 0xFFFF);
                 K.len = 4; K.sw = 16; } break;
    case FOP_LOCAL_COPY_BYTE: case FOP_LOCAL_COPY_WORD: {
                 int s = FV_LOCAL_VARS + ((script[(ip + 1) & 0xFFFF] * 2) & 0xFFFF);
                 val = r[s] | (r[s + 1] << 8);                                // 68F6 / 6920
                 PUT16(r, TMP_VAR_VALUE, val);                                // 68FA / 6924
                 dst = FV_LOCAL_VARS + ((script[(ip + 2) & 0xFFFF] * 2) & 0xFFFF);
                 K.len = 3; K.sw = (op == FOP_LOCAL_COPY_WORD) ? 16 : 8; } break;
    case FOP_LOCAL_FROM_GLOBAL_BYTE: case FOP_LOCAL_FROM_GLOBAL_WORD: {
                 int g = script[(ip + 1) & 0xFFFF] | (script[(ip + 2) & 0xFFFF] << 8);
                 val = r[B7_IMAGE(g & 0xFFFF)] | (r[B7_IMAGE((g + 1) & 0xFFFF)] << 8);
                 PUT16(r, TMP_VAR_VALUE, val);                                // 694A / 6971
                 dst = FV_LOCAL_VARS + ((script[(ip + 3) & 0xFFFF] * 2) & 0xFFFF);
                 K.len = 4; K.sw = (op == FOP_LOCAL_FROM_GLOBAL_WORD) ? 16 : 8; } break;
    case FOP_LOCAL_FROM_STORY: { val = r[B7_IMAGE(B7_STORYLINE)];             // 699A, 8-bit
                 dst = FV_LOCAL_VARS + ((script[(ip + 1) & 0xFFFF] * 2) & 0xFFFF);
                 K.len = 2; K.sw = 8; } break;
    case FOP_GLOBAL_SET_BYTE: { val = script[(ip + 1) & 0xFFFF];
                 r[TMP_VAR_VALUE] = (uint8_t)val;   // 69AC STA $D9 -- 8-bit, the REP is at 69AF
                 dst = B7_IMAGE((script[(ip + 2) & 0xFFFF] |
                                 (script[(ip + 3) & 0xFFFF] << 8)) & 0xFFFF);
                 K.len = 4; K.sw = 8; } break;
    default:   { int s = FV_LOCAL_VARS + ((script[(ip + 1) & 0xFFFF] * 2) & 0xFFFF);
                 val = r[s] | (r[s + 1] << 8);                                // 69D1 / 69F8
                 PUT16(r, TMP_VAR_VALUE, val);                                // 69D5 / 69FC
                 dst = B7_IMAGE((script[(ip + 2) & 0xFFFF] |
                                 (script[(ip + 3) & 0xFFFF] << 8)) & 0xFFFF);
                 K.len = 4; K.sw = (op == FOP_GLOBAL_FROM_LOCAL_WORD) ? 16 : 8; } break;  // 0x58 / 0x59
  }
  r[dst] = (uint8_t)val;
  if (K.sw == 16) r[dst + 1] = (uint8_t)(val >> 8);
  *outIp = (ip + K.len) & 0xFFFF; return 1;
}

// The poke family: ops 0x4A/0x4B/0x4C/0x4D, ROM C0/67D7 / 67FB / 680C / 6829: a byte or a word, literal or from a
// local, through the 24-bit pointer C0/67E3 stages at $01D0-$01D2. Shared with the live VM (ct_vm.c step()); for
// example `4C/4D 00 02 7E nn` puts a local into the text number slot $0200 read by the {num} codes. `script` +
// `ip` as in CtVmItemFamily. Carry is set on every exit. Returns 1 if `script[ip]` is in the family.
int CtVmPokeFamily(uint8_t* r, const uint8_t* script, int ip, int* outIp) {
  int op = script[ip];
  switch (op) {
    case FOP_POKE_BYTE: {
      // C0/67D7: write a byte through the script's 24-bit pointer (lo/mid/bank at $01D0-$01D2); operand 4 is the
      // value (67DE STA [$D0]). Branchless, ip+5, SEC.
      int p = ctVmPtr67E3(r, script, ip);                       // 67D7 JSR C0/67E3
      ctVmPokeLong(r, p, script[(ip + 4) & 0xFFFF], 0);       // 67DA / 67DE STA [$D0]
      *outIp = (ip + 5) & 0xFFFF; return 1;        // 67E0 INX / SEC
    }
    case FOP_POKE_WORD: {
      // C0/67FB: op 0x4A's 16-bit twin (REP #20 before the load): six bytes, pokes a word.
      int p = ctVmPtr67E3(r, script, ip);
      int v = script[(ip + 4) & 0xFFFF] | (script[(ip + 5) & 0xFFFF] << 8);  // 6800
      ctVmPokeLong(r, p, v, 1);                                      // 6804 STA [$D0] (16-bit)
      *outIp = (ip + 6) & 0xFFFF; return 1;        // 6808 INX / INX / SEC
    }
    case FOP_POKE_LOCAL_BYTE:
    case FOP_POKE_LOCAL_WORD: {
      // C0/680C and C0/6829: poke a local: the fourth operand indexes the $7F0200 word array. The two differ only in
      // where SEP #20 sits: before the load in 0x4C (8-bit fetch and store), after the store in 0x4D (16-bit).
      int p = ctVmPtr67E3(r, script, ip);
      int sel = script[(ip + 4) & 0xFFFF];                    // 680F / 682C (8-bit)
      int xs = (ip + 4) & 0xFFFF;
      PUT16(r, TMP_VAR_OP_IP, xs);                                   // 6813 STX $D9 (16-bit)
      int off = (sel * 2) & 0xFFFF;                                  // 681A / 6837 ASL A
      int lo = r[B7_IMAGE((FV_LOCAL_VARS + off) & 0xFFFF)];          // 681E / 6839 LDA $7F0200,X
      if (op == FOP_POKE_LOCAL_BYTE) {
        ctVmPokeLong(r, p, lo, 0);                                   // 6822 (8-bit)
      } else {
        int hi2 = r[B7_IMAGE((FV_LOCAL_VARS + 1 + off) & 0xFFFF)];
        ctVmPokeLong(r, p, lo | (hi2 << 8), 1);                      // 683D (16-bit)
      }
      *outIp = (ip + 5) & 0xFFFF; return 1;        // 6824/6841 LDX $D9 / INX
    }
    default: return 0;
  }
}

// C0/5F74: op 0x00, the return that partners op 0x02's call. prio == 7 parks on the op (5FB3 TYX / CLC, no writes);
// prio < 7 clears our own $7F0580 slot and walks down in urgency (INC $1C00,X per step) to the first non-zero slot,
// whose word is the new IP. vm_return_visit.md.
static int ctVmOp00(uint8_t* r, int idx, int ip, int* carry) {
  int cur = r[FV_OBJ_LEVEL + idx];                             // 5F76
  if (cur == 7) { *carry = 0; return ip; }               // 5F79 CMP #07 / 5F7B BEQ ->5FB3
  int sl = FV_CALL_SAVE + (((cur * 0x80) + idx) & 0xFFFF);    // 5F7D-5F8F: the x128 hardware multiply
  r[sl] = 0; r[sl + 1] = 0;                              // 5F90 LDA #0000 / 5F93 STA $7F0580,X (16-bit)
  int p = cur;
  for (int guard = 0; guard < 8; guard++) {              // port-side guard: the ROM has no bound here and
                                                         // trusts a non-zero slot to exist.
    sl += 0x80;                                          // 5F97 TXA / CLC / ADC #0080
    p++;
    r[FV_OBJ_LEVEL + idx] = (uint8_t)p;                        // 5FA0 INC $1C00,X -- once per step
    int v = r[sl] | (r[sl + 1] << 8);                    // 5FA6 LDA $7F0580,X
    if (v) { *carry = 1; return v; }                     // 5FAA BNE -> 5FAC/5FAE TAX = the new IP
  }
  *carry = 1; return ip;                                 // unreachable in a well-formed scene
}

// Ops 0x00 and 0x02-0x07, the scheduler's own: the return C0/5F74 and the call family C0/5FB6 (02), 607E (03), 6109
// (04) and their party-slot forms C0/61E9 / 61FE / 6214 (05 / 06 / 07: the target from $0197 + slot, an empty slot
// skips with ip + 3, SEC). They live in WRAM: the IP $1180,X, the level $1C00,X, the saved IPs $7F0580 (a 128-byte row
// per level), the busy byte $1C01,X and the caller's wait latch $7F0980,X. One body for the graded runner and ct_vm.c's
// step(), which publishes its scheduler there around it. call_wait_latch_preempt.md, vm_return_visit.md.
int CtVmSchedFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  (void)rom; (void)romLen;
  int op = script[ip & 0xFFFF];
  if (op != FOP_RETURN && (op < FOP_CALL || op > FOP_CALL_PARTY_WAIT_END)) return 0;
  out->ok = 1;
  if (op == FOP_RETURN) { out->ip = ctVmOp00(r, idx, ip, &out->carry); return 1; }
  int arg = script[(ip + 1) & 0xFFFF];                  // 5FBA / 6082 / 611E LDA $7F2001,X
  int tgt = arg;
  if (op >= FOP_CALL_PARTY) {
    tgt = ctVmPartySlotTarget(r, arg);                  // 61F2 / 6207 / 6225 LDA $97,X
    if (tgt & 0x80) {                                   // 61F4 / 6209 / 6227 BMI -- the slot is empty
      out->ip = (ip + 3) & 0xFFFF; out->carry = 1; return 1;   // 61F9 / 620E / 622C INY.. / TYX / SEC: ip + 3
    }
  }
  if (op == FOP_CALL || op == FOP_CALL_PARTY) out->ip = ctVmCall02(r, script, ip, tgt, &out->carry);
  else if (op == FOP_CALL_WAIT_START || op == FOP_CALL_PARTY_WAIT_START) ctVmCall03(r, script, ip, tgt, out);
  else out->ip = ctVmCall04(r, script, idx, ip, tgt, &out->carry);
  return 1;
}

// The scratch of the compare-and-branch ops, 0x12-0x16 (op 0x28 takes the movers' TMP_VIEW_LEFT and TMP_VIEW_TOP).
enum {
  TMP_CMP_LEFT         = 0x01D9,   // a byte, or a word in modes 8-15: the variable's value (C0/62F1, 6324, 6374, 63B5, 642B), which C0/6467's handlers compare
  TMP_CMP_RIGHT        = 0x01DB,   // the same size: what it is compared with, a script operand or a second variable (C0/62F9, 632C, 6389, 63C6, 63F3)
  TMP_CMP_MODE         = 0x01DD,   // op 0x16's mode without its page bit (C0/6401, 641B)
  TMP_JUMP_IP          = 0x01C3,   // word: where the jump's distance is in the script, kept while X indexes the handlers (C0/6301, 6337, 6392, 63D1, 63FD `STX $C3`)
  TMP_STORY_BYTE_INDEX = 0x01D9,   // op 0x16's operand, the story byte's number, until the byte itself takes its place (C0/63EC, C0/642B)
};

// C0/6467: the comparison predicate table (6307 / 6433 JSR ($6467,X), X = mode*2). A handler exits CLC when the
// predicate holds, so the branch ops jump on SEC. Modes 0-7 compare the 8-bit $01D9 with $01DB, 8-15 the 16-bit pairs.
// Note: src/core/room/ct_vm.c's cmp_ masks the mode with & 7. events.md.
static int ctVmCompare(const uint8_t* r, int mode) {
  int wide = (mode & 8) != 0;
  int l  = wide ? (r[TMP_CMP_LEFT] | (r[TMP_CMP_LEFT + 1] << 8)) : r[TMP_CMP_LEFT];
  int rr = wide ? (r[TMP_CMP_RIGHT] | (r[TMP_CMP_RIGHT + 1] << 8)) : r[TMP_CMP_RIGHT];
  switch (mode & 7) {
    case 0:  return l == rr;               // 6487 / 64CF  CMP / BEQ -> CLC
    case 1:  return l != rr;               // 648F / 64DB  CMP / BNE -> CLC
    case 2:  return l >  rr;               // 6497 / 64E7  BEQ -> SEC, then BCS -> CLC
    case 3:  return l <  rr;               // 64A1 / 64F5  BCC -> CLC
    case 4:  return l >= rr;               // 64A9 / 6503  BEQ or BCS -> CLC
    case 5:  return l <= rr;               // 64B5 / 6511  BEQ or BCC -> CLC
    case 6:  return (l & rr) != 0;         // 64BF / 6523  AND / BNE -> CLC
    default: return (l | rr) != 0;         // 64C7 / 652F  ORA / BNE -> CLC
  }
}

// C0/6349: the taken-branch tail of ops 0x12 (630A) and 0x16 (6436 / 6438): the target = the base spilled to $01C3
// (the displacement's own address: ip+4, or ip+5 for op 0x13) + the displacement at $7F2001,X; 6351-6356 STA $D9 is
// 16-bit. events.md.
static void ctVmBranchTakenAt(uint8_t* r, int base, CtHRet* h) {
  base &= 0xFFFF;
  int disp = r[FV_SCRIPT_IMAGE + 1 + base];
  PUT16(r, TMP_JUMP_DISTANCE, disp);
  h->ip = (base + disp) & 0xFFFF; h->carry = 1; h->ok = 1;
}

// The scratch of the ops on the text box, the captions, the change of place, the screen's fade and drift, and an object's
// placement.
enum {
  TMP_DECISION_LINES   = 0x01D9,   // ops 0xC0, 0xC3 and 0xC4's second operand: the choice's last line in bits 0-1, its first in bits 2-3 (C0/3687, 368D)
  TMP_DEST_OPERAND     = 0x01D9,   // word: the first operand of ops 0xDD, 0xDE and 0xE0: the location in bits 0-8, the facing above it (C0/3AC3, 3AD4, 3ADB; C0/3B23, 3B34, 3B3B)
  TMP_FADE_OPERAND     = 0x01D9,   // op 0xF0's operand: the rate in the low nibble, the brightness in the high one (C0/3CD7, 3CE1, 3CF1)
  TMP_DRIFT_SPEED      = 0x01DB,   // word: op 0xE6's drift, for each FV_SCROLL_DRIFT its mask names (C0/3DFC, 3E16, 3E1F, 3E28)
  TMP_DRIFT_MASK       = 0x01D9,   // ...and that mask (C0/3E06, 3E10)
  TMP_CAPTION_RECORD   = 0x01D9,   // op 0x29: the caption asked for (C0/3EA2, 3EAD, 3EBB)
  TMP_CAPTION_COUNT    = 0x01DD,   // ...and how many the walk has passed (C0/3EB9, 3EBD, 3ECB)
  TMP_CAPTION_COL      = 0x01D9,   // word: the caption line's column, for its VRAM address and its length (C0/27F7, 2805, 2812, 2815)
  TMP_PLACE_TILE       = 0x01D9,   // the tile an object is put on, its column, then its row: together, the index in the property planes (C0/4B7F, 4B91, 4B9D; C0/4BDB, 4BF5, 4C01)
  TMP_PLACE_PRIO_HIGH  = 0x01D9,   // the priority from the tile's first plane, until FV_OBJ_PRIO + 1 takes it (C0/4BA9, 4BBA; C0/4C59, 4C6A; C0/4C95, 4CA6)
  TMP_SCHED_PERIOD     = 0x01D9,   // op 0x87: the new period, before the halted flag joins it (C0/487F, 4886)
};

// Ops 0xBB / 0xC1 / 0xC2 and 0xC0 / 0xC3 / 0xC4 -- the text box and the decision box: request, park, complete. One body
// for the graded runner and ct_vm.c's step() (F11); the live VM mirrors its host fields (the box's string, the decision's
// option lines) from what the body did. `idx` is X (the object's index, $016D). textbox.md,
// field_doors_occluders_decisionbox.md.
int CtVmTextFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  (void)rom; (void)romLen;
  CtHRet h;
  if (op == FOP_TEXTBOX_AUTO || op == FOP_TEXTBOX_TOP || op == FOP_TEXTBOX_BOTTOM) {
    // C0/3570 (op 0xBB) and its two siblings C0/35B5 (0xC1) / C0/35FC (0xC2) are one routine with a single hardwired
    // difference: STZ $30 (359E, two bytes) becomes LDA #01 / STA $30 (35E3) or LDA #02 / STA $30 (362A), and every branch
    // displacement around it shifts by 2. All three BRLs reach the same panic handler C0/2E1E. So $0130 is a
    // three-valued selector, 0/1/2.
    int pos = op == FOP_TEXTBOX_AUTO ? 0 : op == FOP_TEXTBOX_TOP ? 1 : 2;
    // C0/3570: four arms, only one consumes the op's two bytes. Arm 1: $012D == 0 falls into 3574 LDX #$7FE0 / 3577 BRL
    // C0/2E1E, a fatal-error hang; the port traps (ok = 0).
    if (r[FV_STRING_TABLE_PTR + 2] == 0) { h.ip = ip; h.carry = 0; h.ok = 0; *out = h; return 1; }
    // 357C: a request is already in flight -- park on the opcode and yield, changing nothing.
    if (r[MR_FIELD_TEXTBOX_STATE] != 0) { h.ip = ip; h.carry = 0; h.ok = 1; *out = h; return 1; }   // 35B2 TYX / 35B3 CLC
    // 3584: our request has completed (the per-object flag is set): clear it and advance. The only arm that advances.
    if (r[FV_OBJ_TEXTBOX_LATCH + idx] != 0) {
      r[FV_OBJ_TEXTBOX_LATCH + idx] = 0x00;                          // 35A7 LDA #00 / 35A9 STA $7F0A00,X
      h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; *out = h; return 1;   // 35AD TYX/INX/INX + 35B0 SEC
    }
    // 3586: issue the request, then park and yield until it completes.
    r[FV_OBJ_TEXTBOX_LATCH + idx] = 0x01;                            // 3586/3588
    r[FR_TEXTBOX_STRING_ID] = script[(ip + 1) & 0xFFFF];              // 358C-358E operand / 3592 STA $2A
    r[FR_TEXTBOX_SPEAKER_OBJ] = (uint8_t)idx;                           // 3594/3596 LDA $6D -- 8-bit, so the low byte only
    // ($32 keeps its number: the ROM proves no single meaning for it.)
    r[0x0132] = 0x00;                                   // 3598 STZ $32
    r[MR_FIELD_TEXTBOX_STATE] = 0x01;                                   // 359A/359C STA $29 -- the in-flight latch
    r[FR_TEXTBOX_POS_REQ] = (uint8_t)pos;                           // 359E STZ $30 (0xBB) | 35E3/362A LDA #imm / STA $30
    // 35A0 LDA #20 / 35A2 TRB $54 clears bit 5 of $0154 and leaves the other bits.
    r[FR_SCRIPT_REQUEST_FLAGS] = (uint8_t)(r[FR_SCRIPT_REQUEST_FLAGS] & (uint8_t)~0x20);
    h.ip = ip; h.carry = 0; h.ok = 1; *out = h; return 1;   // 35A4 TYX / 35A5 CLC -- park on the op
  }
  if (op != FOP_CHOICE_AUTO && op != FOP_CHOICE_TOP && op != FOP_CHOICE_BOTTOM) return 0;
  // C0/3643 / 36AA / 36DD: the decision-box request and wait: four arms over one issue tail at C0/3674; the three differ
  // only in the value put in $0130 (0, 1 or 2). Three bytes.
  if (r[FV_STRING_TABLE_PTR + 2] == 0) {                                  // 3643 / 3645 BNE -- non-zero continues
    // 3647 LDX #$7FE0 / 364A BRL C0/2E1E: the fatal hang (as above). The port traps.
    h.ip = ip; h.carry = 0; h.ok = 0; *out = h; return 1;
  }
  if (r[MR_FIELD_TEXTBOX_STATE] != 0) {                                  // 364D / 364F -- a request in flight
    h.ip = ip; h.carry = 0; h.ok = 1; *out = h; return 1;   // 3671 TYX / CLC -- no writes
  }
  // 3651 LDX $6D is 16-bit, so this index takes $016E as its high byte (5A9C's STX $6D wrote the low byte only; 3699's
  // LDA $6D takes the low byte only).
  int x6 = (idx & 0xFF) | (r[FR_CURRENT_OBJECT + 1] << 8);
  int a0 = B7_IMAGE((FV_OBJ_TEXTBOX_LATCH - BANK_BYTES + x6) & 0xFFFF);
  if (r[a0] != 0) {                                      // 3653 / 3657 BNE -- ours completed
    r[a0] = 0x00;                                        // 365D / 365F
    r[B7_IMAGE((FV_OBJ_RESULT - BANK_BYTES + x6) & 0xFFFF)] = r[FV_DECISION_RESULT_LINE];   // 3663 LDA $66 / 3665 -- 8-bit both
    r[FR_DECISION_STATE] = 0x00;                                    // 3669 STZ $62
    h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; *out = h; return 1;   // 366B TYX / three INX / SEC
  }
  // Arm D: arm the request, then park. Both operands are read without moving the IP (36A7 TYX restores ip); only the
  // completion arm consumes the bytes.
  r[FR_TEXTBOX_POS_REQ] = (uint8_t)(op == FOP_CHOICE_AUTO ? 0x00 : op == FOP_CHOICE_TOP ? 0x01 : 0x02);  // 3659/36C0/36F3
  r[a0] = 0x01;                                          // 3674 / 3676
  r[FR_TEXTBOX_STRING_ID] = script[(ip + 1) & 0xFFFF];                 // 367C / 3680
  int o2 = script[(ip + 2) & 0xFFFF];                    // 3683
  r[TMP_DECISION_LINES] = (uint8_t)o2;                   // 3687 STA $D9 -- the whole byte
  r[FV_DECISION_LAST_LINE] = (uint8_t)(o2 & 0x03);                      // 3689 AND #03 / 368B
  r[FR_DECISION_FIRST_LINE] = (uint8_t)((o2 >> 2) & 0x03);               // 368D LDA $D9 / LSR / LSR / 3691 / 3693
  r[FR_DECISION_STATE] = 0x01;                                      // 3695 / 3697 -- the pair of 3669's 0
  r[FR_TEXTBOX_SPEAKER_OBJ] = (uint8_t)idx;                              // 3699 LDA $6D -- 8-bit, low byte only
  // ($32 keeps its number: the ROM proves no single meaning for it.)
  r[0x0132] = 0x00;                                      // 369D STZ $32
  r[MR_FIELD_TEXTBOX_STATE] = 0x01;                                      // 369F / 36A1 -- arms arm B next frame
  // 36A5 TRB $54 clears bit 5 (ops 0x2A/0x2B/0x32 set bits of the same byte with TSB).
  r[FR_SCRIPT_REQUEST_FLAGS] = (uint8_t)(r[FR_SCRIPT_REQUEST_FLAGS] & (uint8_t)~0x20);
  h.ip = ip; h.carry = 0; h.ok = 1; *out = h; return 1;   // 36A7 TYX / CLC -- IP unchanged
}

// C0/4B2C -- op 0x88's colour-effect slot allocator. Walks $0520 in steps of 12 up to $60, so eight
// twelve-byte slots; a slot is free when its first byte is zero. Returns the byte offset (the ROM leaves it
// in Y, carry clear) or -1 when the table is full (carry set).
static int ctVmOp88Alloc(const uint8_t* r) {
  for (int y = 0; y < 0x60; y += 12)                     // 4B38 ADC #000C / 4B3E CPY #0060
    if (r[BR_OBJSLOT_REC + y] == 0) return y;                    // 4B2F LDA $0520,Y / 4B32 BEQ ->4B45
  return -1;                                             // 4B47 SEC
}

// Op 0xE0 = C0/3AB7, the fade variant of ChangeLocation: one body for the graded runner and ct_vm.c's step() (F11).
void CtVmChangeLocFade(uint8_t* r, const uint8_t* script, int ip, CtHRet* out) {
  CtHRet h;
  // C0/3AB7: stage a location change, fade variant. Both exits are TYX / CLC with Y untouched, so the object
  // parks on the op; the commit happens elsewhere and replaces the script, and a re-entry meanwhile hits the
  // bit-7 guard.
  if (r[FR_TRANSFER_REQ] & 0x80) {                                       // 3AB9 BMI ->3AEE
    h.ip = ip; h.carry = 0; h.ok = 1; *out = h; return;         // 3AEE TYX / CLC
  }
  int w1 = script[((ip + 1) & 0xFFFF)] | (script[((ip + 2) & 0xFFFF)] << 8);  // 3ABF
  PUT16(r, TMP_DEST_OPERAND, w1);                               // 3AC3 STA $D9 (16-bit)
  int loc = w1 & 0x01FF;                                        // 3AC5 AND #01FF -- nine bits
  r[FR_DEST_LOCATION] = (uint8_t)loc; r[FR_DEST_LOCATION + 1] = (uint8_t)(loc >> 8);    // 3AC8 STA $12 (16-bit)
  int w2 = script[((ip + 3) & 0xFFFF)] | (script[((ip + 4) & 0xFFFF)] << 8);  // 3ACC
  r[FR_DEST_TILE_X] = (uint8_t)w2; r[FR_DEST_TILE_Y] = (uint8_t)(w2 >> 8);      // 3AD0 STA $14 (16-bit)
  // $0116 is built from the first operand's high byte: the shifted middle nibble is stored, then bit 7 is ORed
  // in with TSB.
  int hb = r[TMP_DEST_OPERAND + 1];                             // 3AD4 LDA $DA
  r[FR_DEST_FACING] = (uint8_t)((hb >> 1) & 0x0F);                      // 3AD6/3AD7/3AD9
  r[FR_DEST_FACING] = (uint8_t)(r[FR_DEST_FACING] | (hb & 0x80));               // 3ADF TSB $16
  r[FR_TRANSFER_REQ] = (uint8_t)(r[FR_TRANSFER_REQ] | 0x80);                      // 3AE5 -- the one-shot latch
  r[FR_INIDISP_SHADOW] = 0x0F;                                             // 3AE9 STA $19
  h.ip = ip; h.carry = 0; h.ok = 1; *out = h;                   // 3AEB TYX / CLC -- no advance
}

// Op 0xE2, ROM C0/3B9E: stage a location change from four locals (op 0xE0's fade variant, C0/3AB7: the $0117 latch,
// the $0119 counter, the park). The location is the local's whole word, the facing byte as it is. Shared with the
// live VM (ct_vm.c step()); `script` = the $7F:2001 base. field_op_e0_fadechange.md.
void CtVmChangeLocVars(uint8_t* r, const uint8_t* script, int ip, CtHRet* out) {
  out->ip = ip; out->carry = 0; out->ok = 1;                         // both exits: X = the entry IP, CLC
  if (r[FR_TRANSFER_REQ] & 0x80) return;                                      // 3BA0 BMI ->3C02
  r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);           // 3BA2 STY $C7 (16-bit)
  int x1 = script[(ip + 1) & 0xFFFF] * 2, x2 = script[(ip + 2) & 0xFFFF] * 2;
  int x3 = script[(ip + 3) & 0xFFFF] * 2, x4 = script[(ip + 4) & 0xFFFF] * 2;
  r[FR_DEST_LOCATION] = r[FV_LOCAL_VARS + x1]; r[FR_DEST_LOCATION + 1] = r[FV_LOCAL_VARS + x1 + 1];      // 3BB1 LDA $7F0200,X / STA $12 (16-bit)
  r[FR_DEST_TILE_X] = r[FV_LOCAL_VARS + x2];                                       // 3BC4 / 3BC8
  r[FR_DEST_TILE_Y] = r[FV_LOCAL_VARS + x3];                                       // 3BD9 / 3BDD
  r[FR_DEST_FACING] = r[FV_LOCAL_VARS + x4];                                       // 3BEE / 3BF2
  r[FR_TRANSFER_REQ] = (uint8_t)(r[FR_TRANSFER_REQ] | 0x80);                           // 3BF4-3BF8
  r[FR_INIDISP_SHADOW] = 0x0F;                                                  // 3BFA-3BFC
}

// The scratch of the colour ops: 0x2E and 0x88 (an effect on some colours, or a run of colours in the script), 0xF1 (the
// fixed colour) and 0xFE (the four-cornered window).
enum {
  TMP_COLOR_EFFECT      = 0x01D9,   // the first operand: the effect in the high nibble, its own number in the low one (C0/4A56, 4A81; C0/489C, 4931)
  TMP_COLOR_RANGE       = 0x01D9,   // op 0x88's second operand: the record's byte 2 in the low nibble, the first colour in the high one (C0/494B, 4962; C0/49A1, 49C4)
  TMP_COLOR_NIBBLES     = 0x01DD,   // two nibbles, each doubled into a byte of the record (C0/4AA7, 4ABC; C0/49A8, 49D0)
  TMP_COLOR_NIBBLE      = 0x01D9,   // the nibble's other half while it is doubled (C0/4AC4, 4AD7; C0/49D8, 49EB)
  TMP_COLOR_PALETTE     = 0x01DB,   // op 0x88: the first colour of the object's palette (C0/4941, 4997, 4A03)
  TMP_COLOR_DEST        = 0x01DD,   // word: 2 * the colour the run goes to (C0/4AF2, 4B13; C0/4A11, 4A35)
  TMP_COLOR_SOURCE      = 0x01DB,   // word: the run's address in bank $7F, read again for the second copy (C0/4B0A, 4B1A; C0/4A2C, 4A3C)
  TMP_RUN_LAST_BYTE     = 0x01C1,   // word: a run in the script to copy, its length less one as MVN takes it (C0/4B01, 4B0D; C0/4A23, 4A2F; op 0x4E: C0/6865, 686F)
  TMP_COLDATA_PLANES    = 0x01D9,   // op 0xF1: the colour planes the fixed colour is for, its bits 5-7 (C0/3D14, 3D1A; 3D33)
  TMP_QUAD_FRAMES       = 0x01F4,   // op 0xFE: how many frames the window moves for, the divisor (C0/3F2C, 3F64)
  TMP_QUAD_START        = 0x01F0,   // word: the channel's start << 8 (C0/3F35, 3F45, 3F55)
  TMP_QUAD_CHAN_OFFSET  = 0x01F6,   // word: 2 * the channel (C0/3F37, 3F91, 3F9F)
  TMP_QUAD_CHANS_LEFT   = 0x01EE,   // the channels still to fill, from 8 (C0/3F3D, 3FA3)
};

// Op 0x2E, ROM C0/4A4E: one op, three jobs selected by the high nibble of operand 1: $40/$50 claim a colour-effect
// record (a $0520 slot through C0/4B2C, for the fades FD/E82C / FD/E5A4), $80 copies an inline palette blob twice,
// anything else is a two-byte no-op; the three arms have different lengths. Shared with the live VM (ct_vm.c
// step() and init pass). `script` is the $7F:2001 base; the carry comes back in `out` (CLC = the table was full).
void CtVmColorSlotOp(uint8_t* r, const uint8_t* script, int ip, CtHRet* out) {
  r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);      // 4A4E STY $C7 (16-bit)
  int o1 = script[(ip + 1) & 0xFFFF];                    // 4A52
  r[TMP_COLOR_EFFECT] = (uint8_t)o1;                            // 4A56 STA $D9
  int hi = o1 & 0xF0;                                           // 4A58
  if (hi == 0x40 || hi == 0x50) {                               // 4A5A / 4A61 -- both to 4A72
    int y = ctVmOp88Alloc(r);                                   // 4A72 JSR C0/4B2C
    // A full table still consumes the six bytes; only the carry differs, so the visit yields.
    if (y < 0) { out->ip = (ip + 6) & 0xFFFF; out->carry = 0; out->ok = 1; return; }   // 4A77 x6 / CLC
    r[BR_OBJSLOT_REC + y] = (uint8_t)(o1 & 0xF0);                       // 4A85
    r[BR_OBJSLOT_REC + 6 + y] = (uint8_t)(o1 & 0x0F);                       // 4A8C
    r[BR_OBJSLOT_REC + 1 + y] = script[(ip + 2) & 0xFFFF];           // 4A97
    r[BR_OBJSLOT_REC + 2 + y] = script[(ip + 3) & 0xFFFF];           // 4A9F
    int dd = script[(ip + 4) & 0xFFFF];                  // 4AA3
    r[TMP_COLOR_NIBBLES] = (uint8_t)dd;                         // 4AA7 STA $DD -- 8-bit here
    r[BR_OBJSLOT_REC + 5 + y] = script[(ip + 5) & 0xFFFF];           // 4AAE
    r[BR_OBJSLOT_REC + 4 + y] = 0x00;                                       // 4AB3
    r[BR_OBJSLOT_REC + 3 + y] = 0x08;                                       // 4AB8
    // The last two fields each replicate one nibble into both halves of the byte.
    r[TMP_COLOR_NIBBLE] = (uint8_t)((dd & 0xF0) >> 4);          // 4AC0 x4 LSR / 4AC4 STA $D9
    r[BR_OBJSLOT_REC + 7 + y] = (uint8_t)((dd & 0xF0) | ((dd & 0xF0) >> 4));    // 4ACC
    r[TMP_COLOR_NIBBLE] = (uint8_t)((dd & 0x0F) << 4);          // 4AD3 x4 ASL / 4AD7 STA $D9
    r[BR_OBJSLOT_REC + 8 + y] = (uint8_t)((dd & 0x0F) | ((dd & 0x0F) << 4));    // 4ADF
    out->ip = (ip + 6) & 0xFFFF; out->carry = 1; out->ok = 1; return;     // 4AE2 SEC
  }
  if (hi != 0x80) {                                             // 4A68
    out->ip = (ip + 2) & 0xFFFF; out->carry = 1; out->ok = 1; return;     // 4A6F INX / SEC
  }
  // 4AE4: copy an inline blob twice. The operands are a table index and a 16-bit length, then the payload, so the
  // IP advance depends on the script.
  int o2 = script[(ip + 2) & 0xFFFF];                    // 4AE8
  int ddw = (o2 * 2) & 0xFFFF;                                  // 4AF1 ASL A (16-bit)
  PUT16(r, TMP_COLOR_DEST, ddw);                                // 4AF2 STA $DD -- 16-bit,
                                                                // unlike the same store above
  // REP #20 from 4AEC is still in force, so 4AFA reads two bytes.
  int word = script[(ip + 3) & 0xFFFF] | (script[(ip + 4) & 0xFFFF] << 8);
  int cnt = (word - 3) & 0xFFFF;                                // 4AFE x3 DEC A
  PUT16(r, TMP_RUN_LAST_BYTE, cnt);                           // 4B01 STA $C1 (16-bit)
  int src = (ip + 5 + 0x2001) & 0xFFFF;                         // 4B05/4B06 TXA / ADC #2001
  PUT16(r, TMP_COLOR_SOURCE, src);                              // 4B0A STA $DB (16-bit)
  // `54 7E 7F` MVN: destination bank first, so it reads bank $7F (the script) and writes $7E. It moves A+1 bytes,
  // A being the length less three. The second move re-reads the same source from $DB and lands $200 lower.
  for (int pass = 0; pass < 2; pass++) {
    int dstv = ((pass ? 0x2000 : 0x2200) + ddw) & 0xFFFF;       // 4AF5 / 4B16
    for (int k = 0; k <= cnt; k++)
      r[(dstv + k) & 0xFFFF] = script[(ip + 5 + k) & 0xFFFF];   // = $7F:(src + k), src = ip + 5 + $2001
  }
  // 4B22 TXA / SBC #2001 -- X ends past the payload, so this lands on ip + word + 3.
  out->ip = (ip + word + 3) & 0xFFFF; out->carry = 1; out->ok = 1; return;
}

// C0/4892: op 0x88, the per-object colour/palette effect, shared with the live VM (ct_vm.c). `idx` = obj*2; always
// handles the op. Arms by operand: 48C0 restore, 4919 (4 bytes), 4970 (5 bytes), 49F8 (palette upload), else 48BD
// (ip+2, SEC). 4892 STY $C7 spills the op's own IP; the slots are C0/4B2C's. field_op88_objslot.md.
void CtVmColorFx(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);      // 4892 STY $C7 (16-bit)
  int sel = script[(ip + 1) & 0xFFFF];                   // 4896
  if (sel != 0) r[TMP_COLOR_EFFECT] = (uint8_t)sel;             // 489C -- not on the zero arm
  int pal = r[FV_OBJ_PALETTE + idx];
  if (sel == 0) {
    // 48C0 restore.
    int slot = r[FV_OBJ_PAL_ROTATE_REF + idx] | (r[FV_OBJ_PAL_ROTATE_REF + 1 + idx] << 8);      // 48C4, 16-bit
    if (slot & 0x8000) {                                        // 48C8 BMI -- nothing active
      out->ip = (ip + 2) & 0xFFFF; out->carry = 1; out->ok = 1; return;   // 4911
    }
    r[FV_OBJ_PAL_ROTATE_REF + idx] = 0xFF; r[FV_OBJ_PAL_ROTATE_REF + 1 + idx] = 0xFF;           // 48CB/48CE
    r[BR_OBJSLOT_REC + slot] = 0x00;                                    // 48D6 -- release the slot
    // 48DE-48ED: dest = $7E:($2102 + pal*16). 48F0 `LDA $1400,X` is the 16-bit ROM offset the
    // object loader stashed there; the source bank is $E4 (MVN is `54 dd ss`, dest first).
    int dst = (BR_CGRAM_BASE + 0x102 + pal * 16) & 0xFFFF;
    int src = r[FV_OBJ_PAL_OFFSET + idx] | (r[FV_OBJ_PAL_OFFSET + 1 + idx] << 8);
    for (int k = 0; k < 0x18; k++) {                            // 48F5 LDA #0017 -> 24 bytes
      int s = ROM_BANK_E4 + ((src + k) & 0xFFFF);
      r[(dst + k) & 0xFFFF] = (s < romLen) ? MR(s) : 0;        // 48F8 MVN $7E,$E4
    }
    for (int k = 0; k < 0x18; k++) {                            // 4902/4905 -- the same source
      int s = 0x240000 + ((src + k) & 0xFFFF);                  //   again, dest + $200
      r[(dst + CGRAM_LIVE_AFTER_BASE + k) & 0xFFFF] = (s < romLen) ? MR(s) : 0;
    }
    out->ip = (ip + 2) & 0xFFFF; out->carry = 1; out->ok = 1; return;     // 490B
  }
  if (sel == 0x20 || sel == 0x30) {
    // 4919: a four-byte effect. The selectors are compared whole (489E, 48A2) before 48A6 AND #F0, so $21 is not
    // $20 here.
    int y = ctVmOp88Alloc(r);                                   // 4919 JSR C0/4B2C
    if (y < 0) { out->ip = (ip + 4) & 0xFFFF; out->carry = 0; out->ok = 1; return; }   // 491E, CLC
    r[FV_OBJ_PAL_ROTATE_REF + idx] = (uint8_t)y; r[FV_OBJ_PAL_ROTATE_REF + 1 + idx] = (uint8_t)(y >> 8);     // 492B, 16-bit
    r[BR_OBJSLOT_REC + y] = (uint8_t)sel;                               // 4933
    int db = ((pal << 3) + 0x80) & 0xFF;                        // 493B-4941 STA $DB
    r[TMP_COLOR_PALETTE] = (uint8_t)db;
    int o2 = script[(ip + 2) & 0xFFFF];  r[TMP_COLOR_RANGE] = (uint8_t)o2;   // 4947/494B
    r[BR_OBJSLOT_REC + 5 + y] = script[(ip + 3) & 0xFFFF];           // 4952
    r[BR_OBJSLOT_REC + 4 + y] = 0x00;                                       // 4957
    r[BR_OBJSLOT_REC + 2 + y] = (uint8_t)(o2 & 0x0F);                       // 495F
    r[BR_OBJSLOT_REC + 1 + y] = (uint8_t)(((o2 >> 4) + db) & 0xFF);         // 496B
    out->ip = (ip + 4) & 0xFFFF; out->carry = 1; out->ok = 1; return;     // 496E
  }
  if ((sel & 0xF0) == 0x40 || (sel & 0xF0) == 0x50) {
    // 4970: a five-byte effect, selected on the masked nibble.
    int y = ctVmOp88Alloc(r);                                   // 4970 JSR C0/4B2C
    if (y < 0) { out->ip = (ip + 5) & 0xFFFF; out->carry = 0; out->ok = 1; return; }   // 4975, CLC
    r[BR_OBJSLOT_REC + y] = (uint8_t)(sel & 0xF0);                      // 4982
    r[BR_OBJSLOT_REC + 6 + y] = (uint8_t)(sel & 0x0F);                      // 4989
    int db = ((pal << 3) + 0x80) & 0xFF;                        // 4991-4997
    r[TMP_COLOR_PALETTE] = (uint8_t)db;
    int o2 = script[(ip + 2) & 0xFFFF];  r[TMP_COLOR_RANGE] = (uint8_t)o2;   // 499D/49A1
    int o3 = script[(ip + 3) & 0xFFFF];  r[TMP_COLOR_NIBBLES] = (uint8_t)o3;   // 49A4/49A8
    r[BR_OBJSLOT_REC + 5 + y] = script[(ip + 4) & 0xFFFF];           // 49AF
    r[BR_OBJSLOT_REC + 4 + y] = 0x00;                                       // 49B4
    r[BR_OBJSLOT_REC + 3 + y] = 0x08;                                       // 49B9
    r[BR_OBJSLOT_REC + 2 + y] = (uint8_t)(o2 & 0x0F);                       // 49C1
    r[BR_OBJSLOT_REC + 1 + y] = (uint8_t)(((o2 >> 4) + db) & 0xFF);         // 49CD
    // 49D0-49F3: each nibble of operand 3 is replicated into both halves of its own byte.
    r[TMP_COLOR_NIBBLE] = (uint8_t)((o3 & 0xF0) >> 4);          // 49D8
    r[BR_OBJSLOT_REC + 7 + y] = (uint8_t)((o3 & 0xF0) | ((o3 & 0xF0) >> 4));// 49E0
    r[TMP_COLOR_NIBBLE] = (uint8_t)((o3 & 0x0F) << 4);          // 49EB
    r[BR_OBJSLOT_REC + 8 + y] = (uint8_t)((o3 & 0x0F) | ((o3 & 0x0F) << 4));// 49F3
    out->ip = (ip + 5) & 0xFFFF; out->carry = 1; out->ok = 1; return;     // 49F6
  }
  if ((sel & 0xF0) == 0x80) {
    // 49F8: a direct palette upload, the only variable-length op in this file. 4A1C LDA $7F2001,X is 16-bit
    // (REP #20 from 4A0B), so the count is a word at ip+2, and three DEC A make MVN move count-2 bytes. The exit
    // rebuilds the IP from X (4A46 SBC #2001): ip + count + 2.
    int db = ((pal << 3) + 0x80) & 0xFF;                        // 49FD-4A03
    r[TMP_COLOR_PALETTE] = (uint8_t)db;
    int dd = (((sel & 0x0F) | db) * 2) & 0xFFFF;                // 4A05-4A11 STA $DD (16-bit)
    PUT16(r, TMP_COLOR_DEST, dd);
    int cnt = script[(ip + 2) & 0xFFFF] |
              (script[(ip + 3) & 0xFFFF] << 8);          // 4A1C, 16-bit
    int n = (cnt - 3) & 0xFFFF;                                 // 4A20-4A22 DEC A x3
    PUT16(r, TMP_RUN_LAST_BYTE, n);                           // 4A23 STA $C1 (16-bit)
    int sadr = (ip + 4 + 0x2001) & 0xFFFF;                      // 4A27-4A2C STA $DB (16-bit)
    PUT16(r, TMP_COLOR_SOURCE, sadr);
    for (int k = 0; k <= n; k++)                                // 4A32 MVN $7E,$7F
      r[(BR_CGRAM_LIVE + dd + k) & 0xFFFF] = script[(ip + 4 + k) & 0xFFFF];   // = $7F:(sadr + k)
    for (int k = 0; k <= n; k++)                                // 4A40, dest $2000, same source
      r[(BR_CGRAM_BASE + dd + k) & 0xFFFF] = script[(ip + 4 + k) & 0xFFFF];
    out->ip = (ip + cnt + 2) & 0xFFFF; out->carry = 1; out->ok = 1; return;
  }
  out->ip = (ip + 2) & 0xFFFF; out->carry = 1; out->ok = 1; return;       // 48BD -- the default arm
}

// Op 0x80's two workers are defined next to CtObjLoad (they share its descriptor walk).
static int  ctPcLoad(uint8_t* r, const uint8_t* rom, int romLen, int idx, int id, int yIn);
static void ctPcPlaceDefault(uint8_t* r, int idx);

// C0/4B9F-4BBD and C0/4C4F-4C6E: one tile-attribute block with two entries. Op 0x8B reaches it with a tile built
// from its operands, op 0x8D with the object's current tile; the two copies are the same instructions.
// The reads are LDA long,X, so $7E7000 + t can cross into $7F (a plain add in the flat image). Rows are 64 tiles on
// a 256-byte pitch, so the planes at +$00 and +$40 do not overlap (the same layout as the plane at $7E7080).
static void ctVmTileAttr(uint8_t* r, int idx, int t) {
  int a1 = ((r[FR_TILE_PROP1 + t] & 0x40) >> 2) | 0x20;     // AND #40 / LSR / LSR / ORA #20
  r[TMP_PLACE_PRIO_HIGH] = (uint8_t)a1;              // 4BA9 / 4C59 -- $D9 is reused, no longer the tile
  int a2 = ((r[FR_TILE_PROP2 + t] & 0x40) >> 2) | 0x20;     // the second plane
  r[FV_OBJ_PRIO + idx] = (uint8_t)a2;                     // 4BB7 / 4C67 -- from $7E7040
  r[FV_OBJ_PRIO + 1 + idx] = (uint8_t)a1;                     // 4BBA / 4C6A -- from $7E7000, via $D9
}

// C0/426A: the join op 0x80 and its seven immediate siblings share. Op 0x80 fetched an operand with 421E INY (Y =
// ip+1 here); ops 0x57/0x5C/0x62/0x68/0x6A/0x6C/0x6D hardwire the id and leave Y = ip. C0/448D's own INY then gives
// 0x80 a two-byte encoding and the siblings a one-byte one. `yIn` is Y at 426A.
static void ctVmPcLoad(uint8_t* r, const uint8_t* rom, int romLen, int idx, int id, int yIn,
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

// C0/3FAF: op 0xFF, the screen mode. 3FB1 reads the sub, 3FB5 `STA $DF` stores it before anything else, 3FB7 `CMP #90 /
// BCS ->4000` splits it. The < $90 half (3FBB-3FFC) ramps $19 to black, quiesces (C0/0B4E), resets the stack and JMLs
// out of the field engine (C3:0000 below $80, else FD:FFF1/FFEB/FFE8/FFE5): `hk->leave` is the host's, and the visit
// parks on the op. The >= $90 half is the 20-entry table C0/400E (`4009 JSR ($400E,X) / 400C CLC`): 96 (C0/4181, the
// vblank spin and JML FD/C000) is `hk->reboot`'s, parked; 9F (C0/3E7C) is the C2 gate's leaf 8; A0-A3 are the stub
// $5F6E and past A3 the index runs into code -- not ported. With no hook (the graded runner, the sweep) those trap
// (ok = 0, the IP on the op). Shared by CtFieldRunnerOne and ct_vm.c step(). live_vm_op_gaps.md "The screen mode".
int CtVmScreenModeFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx,
                         const CtVmScreenModeHooks* hk, CtHRet* out) {
  (void)idx;
  if (script[ip & 0xFFFF] != FOP_SCREEN_MODE) return 0;
  int sc = script[(ip + 1) & 0xFFFF];                   // 3FAF TYX / INX / 3FB1 LDA $7F2001,X
  r[FV_SCREEN_MODE_SUB] = (uint8_t)sc;                  // 3FB5 STA $DF -- before the CMP
  out->ip = ip; out->carry = 0; out->ok = 0;
  if (sc < FOP_SCREEN_MODE_IRIS_OPEN) {                 // 3FB9 BCS not taken: the field engine is left
    if (hk && hk->leave) { hk->leave(hk->ctx, sc); out->ok = 1; }
    return 1;
  }
  if (sc == FOP_SCREEN_MODE_REBOOT) {                   // C0/4181
    if (hk && hk->reboot) { hk->reboot(hk->ctx); out->ok = 1; }
    return 1;
  }
  if (sc > FOP_SCREEN_MODE_TITLE_FLAG) return 1;        // table entries 16-19 ($5F6E) and beyond: not ported
  if (sc == FOP_SCREEN_MODE_TITLE_FLAG) {
    // C0/3E7C `INY / INY / STY $C7 / LDA #08 / BRA ->3E67`, 3E67 `JSL C2:8004 / LDX $C7 / RTS`. X at the JSL is
    // 4008's `TAX` of (9F - 90) * 2 = $1E (3E7C loads none); Y = ip + 2. Leaf 8 (C2/8D63) is `LDA #FF / STA $30:7FE2 /
    // RTS`: the title screen's fourth-option flag (menu2_save_rest.md) goes to FF, in the cart's SRAM, which this body
    // does not hold -- `hk->sram`. The gate's epilogue runs as for every leaf.
    int spill = (ip + 2) & 0xFFFF;
    r[FV_SCRIPT_IP_SPILL] = (uint8_t)spill; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(spill >> 8);   // 3E7E STY $C7
    (void)ctVmC2Gate(r, rom, romLen, 8, spill, (sc - 0x90) * 2, NULL);
    if (hk && hk->sram) hk->sram(hk->ctx, 0x1FE2, 0xFF);                   // C2/8D65 STA $307FE2
    out->ip = spill; out->carry = 0; out->ok = 1;       // 3E6B LDX $C7 / RTS, 400C CLC
    return 1;
  }
    switch (sc) {
      case FOP_SCREEN_MODE_IRIS_OPEN: case FOP_SCREEN_MODE_CIRCLE_OPEN: {
        // C0/4036 and C0/4191: identical but for the mode they arm. Five bytes: three operands from ip+2..ip+4;
        // $013C is zeroed.
        r[FR_IRIS_CENTER_X] = r[FV_SCRIPT_IMAGE + 1 + ((ip + 2) & 0xFFFF)];         // 4039 / 4194
        r[FR_IRIS_CENTER_Y] = r[FV_SCRIPT_IMAGE + 1 + ((ip + 3) & 0xFFFF)];         // 4040 / 419B
        r[FR_IRIS_TARGET_RADIUS] = r[FV_SCRIPT_IMAGE + 1 + ((ip + 4) & 0xFFFF)];         // 4047 / 41A2
        r[FR_IRIS_RADIUS] = 0x00;                             // 404D / 41A8 STZ $3C
        r[FR_WINDOW_FX_STATE] = (uint8_t)(sc == FOP_SCREEN_MODE_IRIS_OPEN ? 0x01 : 0x04);  // 404F / 41AA -- the only difference
        out->ip = (ip + 5) & 0xFFFF; out->carry = 0; out->ok = 1; break;
      }
      case FOP_SCREEN_MODE_IRIS_CLOSE:                        // C0/4055
        r[FR_WINDOW_FX_STATE] = 0x02;                                     // 4058 / 405A
        out->ip = (ip + 2) & 0xFFFF; out->carry = 0; out->ok = 1; break;
      case FOP_SCREEN_MODE_CIRCLE_CLOSE: case FOP_SCREEN_MODE_CIRCLE_FIXED_1: case FOP_SCREEN_MODE_CIRCLE_FIXED_2:
      case FOP_SCREEN_MODE_VORTEX: case FOP_SCREEN_MODE_WINDOW_OFF:
        // C0/41B0/41B4/41B8/41C0/41C4 -- five two-byte entries into one tail at C0/41BA
        // (`STA $39 / TYX / INX / INX`). $41B8 is the fall-through case and the other four BRA in.
        r[FR_WINDOW_FX_STATE] = (uint8_t)(sc == FOP_SCREEN_MODE_CIRCLE_CLOSE ? 0x05 : sc == FOP_SCREEN_MODE_CIRCLE_FIXED_1 ? 0x07 :
                              sc == FOP_SCREEN_MODE_CIRCLE_FIXED_2 ? 0x09 : sc == FOP_SCREEN_MODE_VORTEX ? 0x0B : 0x0E);
        out->ip = (ip + 2) & 0xFFFF; out->carry = 0; out->ok = 1; break;
      case FOP_SCREEN_MODE_PUSH_DONE:                         // C0/41DC
        // LDA #02 / TRB $54 clears bit 1 of $0154.
        r[FR_SCRIPT_REQUEST_FLAGS] = (uint8_t)(r[FR_SCRIPT_REQUEST_FLAGS] & (uint8_t)~0x02);    // 41DE
        out->ip = (ip + 2) & 0xFFFF; out->carry = 0; out->ok = 1; break;
      case FOP_SCREEN_MODE_WARP_CIRCLE:                       // C0/41C8
        if (r[FR_WINDOW_FX_STATE] == 0x00) {                              // 41CA BEQ ->41D6
          r[FR_WINDOW_FX_STATE] = 0x0C;                                   // 41D6 / 41D8
          out->ip = ip; out->carry = 0; out->ok = 1; break;            // 41DA TYX -- parks
        }
        if (r[FR_WINDOW_FX_STATE] == 0x0D) {                              // 41CC CMP #0D / 41CE BEQ ->41D2
          out->ip = (ip + 2) & 0xFFFF; out->carry = 0; out->ok = 1; break;   // and $0139 is left at $0D
        }
        out->ip = ip; out->carry = 0; out->ok = 1; break;              // 41D0 -- still running, park
      default: {
        // C0/405D / 40EF / 40B3 / 4145 -- ops 0x92/0x93/0x94/0x95, one shape with two finish
        // bodies. Each is a three-state handshake against $0139 and $0350.
        int p = (sc == FOP_SCREEN_MODE_WIPE_OPEN_1 || sc == FOP_SCREEN_MODE_WIPE_CLOSE_1) ? 0x01 : 0x02;  // 4098 / 412A / 40D4 / 4166
        int c = (sc == FOP_SCREEN_MODE_WIPE_OPEN_1) ? 0x00 : (sc == FOP_SCREEN_MODE_WIPE_OPEN_2) ? 0x01 : (sc == FOP_SCREEN_MODE_WIPE_CLOSE_2) ? 0x02 : 0x03;
        int shortFinish = (sc == FOP_SCREEN_MODE_WIPE_CLOSE_1 || sc == FOP_SCREEN_MODE_WIPE_CLOSE_2);  // 40C2 / 4154 vs 406C / 40FE
        if (r[FR_WINDOW_FX_STATE] == 0x00) {                              // 405F BEQ ->408E
          if (r[FV_WIPE_MODE] != 0) { out->ip = ip; out->carry = 0; out->ok = 1; break; }   // 4091 -- busy, park
          r[FV_WIPE_STEP] = 0x00;                                   // 4095 STZ $0351
          r[FV_WIPE_MODE] = (uint8_t)p;                             // 409A
          r[FV_WIPE_TABLE_PTR] = 0xC8; r[FV_WIPE_TABLE_PTR + 1] = 0x17;                 // 40A0 STX $0352 -- 16-bit
          r[FV_WIPE_TABLE_PTR + 2] = 0x7F;                                   // 40A5 -- so $0352-4 = $7F:17C8
          r[FR_WINDOW_FX_STATE] = 0x03;                                   // 40AA
          r[FV_WIPE_EDGE] = (uint8_t)c;                       // 40AE
          out->ip = ip; out->carry = 0; out->ok = 1; break;            // 40B1 TYX -- parks until done
        }
        // 4061 CMP #03 / 4063 BNE: any mode other than 3 is somebody else's, so park.
        if (r[FR_WINDOW_FX_STATE] != 0x03 || r[FV_WIPE_MODE] != 0) {            // 4063 / 4068
          out->ip = ip; out->carry = 0; out->ok = 1; break;            // 406A TYX
        }
        if (shortFinish) {
          r[FR_INIDISP_SHADOW] = 0x00;                                   // 40C2 / 4154 STZ $19 -- brightness
          r[FR_WINDOW_FX_STATE] = 0x00;                                   // 40C4 / 4156 STZ $39
        } else {
          r[FR_WINDOW_FX_STATE] = 0x00;                                   // 406C / 40FE
          r[FV_TMW_SHADOW] = 0x00; r[FV_TSW_SHADOW] = 0x00;               // 4070 / 4074 (long, 8-bit each)
          r[FR_W12SEL_SHADOW] = 0x00; r[FR_W34SEL_SHADOW] = 0x00;                 // 407A / 407D
          r[FR_WOBJSEL_SHADOW] = 0x00; r[FR_WH3_SHADOW] = 0x00;                 // 4080 / 4083 -- $0BDC is skipped
          r[FR_HDMAEN_SHADOW] = (uint8_t)(r[FR_HDMAEN_SHADOW] & (uint8_t)~0x80);  // 4088 TRB $28 -- reset, not store
        }
        out->ip = (ip + 2) & 0xFFFF; out->carry = 0; out->ok = 1; break;
      }
    }
  return 1;
}

// The pointer read: ops 0x48/0x49, ROM C0/6792 / C0/67C7: a byte or a word through a script-supplied 24-bit pointer
// into a local. Shared with the live VM (ct_vm.c step() and init pass); for example `49 05 01 7E nn` in a
// location's obj0 init reads where the party came from ($0105). Carry set. Returns 1 if in the family.
int CtVmReadPtrFamily(uint8_t* r, const uint8_t* script, int ip, int* outIp) {
  int op = script[ip];
  if (op != FOP_LOCAL_PEEK_BYTE && op != FOP_LOCAL_PEEK_WORD) return 0;
  // C0/6792 / C0/67C7: read a byte (0x48) or word (0x49) through the pointer the prologue C0/67A2 stages at
  // $01CD-$01CF (op 0x4A writes through $01D0-$01D2). Five bytes, SEC; 67BD STX $D9 spills ip+4 (16-bit). events.md.
  int lo = script[(ip + 1) & 0xFFFF];         // 67A4 / 67A8
  int mid = script[(ip + 2) & 0xFFFF];        // 67AB / 67AF
  int bk = script[(ip + 3) & 0xFFFF];         // 67B2 / 67B6
  int vi = script[(ip + 4) & 0xFFFF];         // 67B9 -- the destination local index
  r[FV_PEEK_PTR] = (uint8_t)lo; r[FV_PEEK_PTR + 1] = (uint8_t)mid; r[FV_PEEK_PTR + 2] = (uint8_t)bk;
  PUT16(r, TMP_VAR_OP_IP, ip + 4);                                       // 67BD, 16-bit
  int a = FV_LOCAL_VARS + ((vi * 2) & 0xFFFF);       // 67C4 ASL A -- the stride-two array
  int fa = ctFlatAddr24(bk, (mid << 8) | lo);        // 6797 / 67CA LDA [$CD]
  unsigned io = (unsigned)((mid << 8) | lo);
  if ((bk <= 0x3F || (bk >= 0x80 && bk <= 0xBF)) && io >= 0x2140 && io <= 0x2143) {   // the SPC's output ports (B bus)
    r[a] = g_ctApuOut[io & 3];
    if (op == FOP_LOCAL_PEEK_WORD) r[a + 1] = g_ctApuOut[(io + 1) & 3];
  } else if (fa >= 0) {
    r[a] = r[fa];
    if (op == FOP_LOCAL_PEEK_WORD) {                 // the 16-bit twin: the second byte comes
      int fb = ctFlatAddr24(bk, (((mid << 8) | lo) + 1) & 0xFFFF);   // from the same bank,
      r[a + 1] = (fb >= 0) ? r[fb] : 0;              //   the offset wrapping within it
    }
  }
  *outIp = ip + 5;
  return 1;
}

// The local inc / dec / set: ops 0x71/0x72/0x73/0x75/0x76/0x77, ROM C0/6C69 / 6C85 / 6CA1 / 6CBD / 6CD6 / 6CF0, on
// $7F0200 + var*2. Two bytes, SEC. 0x72 (6C9B) and 0x76 (6CEA) are 16-bit and also touch the byte above the variable.
// Shared with the live VM. tent_hostage_local_inc.md.
int CtVmLocalIncFamily(uint8_t* r, const uint8_t* script, int ip, int* outIp) {
  int op = script[ip];
  if (op != FOP_LOCAL_INC_BYTE && op != FOP_LOCAL_INC_WORD && op != FOP_LOCAL_DEC_BYTE && op != FOP_LOCAL_SET_ONE_BYTE &&
      op != FOP_LOCAL_SET_ONE_WORD && op != FOP_LOCAL_SET_ZERO_BYTE) return 0;
  int v = script[ip + 1];
  int a = FV_LOCAL_VARS + ((v * 2) & 0xFFFF);
  switch (op) {
    case FOP_LOCAL_INC_BYTE: r[a] = (uint8_t)(r[a] + 1); break;       // 6C78-6C7D, 8-bit INC
    case FOP_LOCAL_DEC_BYTE: r[a] = (uint8_t)(r[a] - 1); break;       // 6CB0-6CB5, 8-bit DEC
    case FOP_LOCAL_SET_ONE_BYTE: r[a] = 0x01; break;                  // 6CCC-6CCE, 8-bit
    case FOP_LOCAL_SET_ZERO_BYTE: r[a] = 0x00; break;                 // 6CFF-6D01, 8-bit
    case FOP_LOCAL_INC_WORD: { int w = ((r[a] | (r[a + 1] << 8)) + 1) & 0xFFFF;  // 6C92-6C97, 16-bit
                 r[a] = (uint8_t)w; r[a + 1] = (uint8_t)(w >> 8); } break;
    case FOP_LOCAL_SET_ONE_WORD: r[a] = 0x01; r[a + 1] = 0x00; break;  // 6CE3-6CE6, 16-bit
  }
  *outIp = ip + 2;
  return 1;
}

// The local arithmetic: ops 0x5B/0x5E/0x5F/0x60/0x61/0x63/0x64/0x67/0x69/0x6B/0x6F, ROM C0/6A1F..6C68. Shared with
// the live VM. `rom` is for the two mask tables. Carry set. Returns 1 if `script[ip]` is in the family.
int CtVmLocalArithFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int* outIp) {
  int op = script[ip];
  switch (op) {
    case FOP_LOCAL_ADD_BYTE: case FOP_LOCAL_ADD_LOCAL_WORD: case FOP_LOCAL_SUB_BYTE: case FOP_LOCAL_SUB_WORD:
    case FOP_LOCAL_SUB_LOCAL_BYTE:
    case FOP_LOCAL_SET_BIT: case FOP_LOCAL_CLEAR_BIT: case FOP_LOCAL_AND_BYTE: case FOP_LOCAL_OR_BYTE: case FOP_LOCAL_XOR_BYTE:
    case FOP_LOCAL_SHIFT_RIGHT: break;
    default: return 0;
  }
  // Ops 0x5B-0x6F: eleven read-modify-write handlers on $7F0200 + index*2, all SEC, three bytes (0x60 four). 0x63 /
  // 0x64 index C0:$FF20 / $FF28 with the full operand byte (no AND #0F); 0x6F's count is a do-while (6C5B-6C5E: 0
  // shifts 256 times). The table per op: events.md.
  int o1 = script[(ip + 1) & 0xFFFF];
  int len = (op == FOP_LOCAL_SUB_WORD) ? 4 : 3, wide = (op == FOP_LOCAL_ADD_LOCAL_WORD || op == FOP_LOCAL_SUB_WORD);
  int src;
  if (op == FOP_LOCAL_SUB_WORD) { src = o1 | (script[(ip + 2) & 0xFFFF] << 8);
                    PUT16(r, TMP_VAR_VALUE, src); }                               // 6AD1, 16-bit
  else if (op == FOP_LOCAL_ADD_LOCAL_WORD || op == FOP_LOCAL_SUB_LOCAL_BYTE) {
    int s = FV_LOCAL_VARS + ((o1 * 2) & 0xFFFF);
    src = r[s] | (r[s + 1] << 8);                                   // 6A81 / 6AFE, 16-bit
    PUT16(r, TMP_VAR_VALUE, src);                                   // 6A85 / 6B02
  } else if (op == FOP_LOCAL_SET_BIT || op == FOP_LOCAL_CLEAR_BIT) {
    int mt = (op == FOP_LOCAL_SET_BIT) ? 0xFF20 : 0xFF28;           // 6B29 / 6B54 -- no mask
    src = ctVmBitMask(rom, romLen, mt + o1);
    r[TMP_VAR_VALUE] = (uint8_t)src;                                // 6B2C / 6B57, 8-bit
  } else { src = o1; r[TMP_VAR_VALUE] = (uint8_t)src; }             // 6A25 / 6AA9 / ..., 8-bit
  int di = (op == FOP_LOCAL_SUB_WORD) ? script[(ip + 3) & 0xFFFF]
                        : script[(ip + 2) & 0xFFFF];
  int a = FV_LOCAL_VARS + ((di * 2) & 0xFFFF);
  int cur = wide ? (r[a] | (r[a + 1] << 8)) : r[a], res;
  switch (op) {
    case FOP_LOCAL_ADD_BYTE: case FOP_LOCAL_ADD_LOCAL_WORD: res = cur + src; break;  // 6A39 / 6A96 CLC / ADC
    case FOP_LOCAL_SUB_BYTE: case FOP_LOCAL_SUB_WORD: case FOP_LOCAL_SUB_LOCAL_BYTE: res = cur - src; break;  // SEC / SBC
    case FOP_LOCAL_SET_BIT: case FOP_LOCAL_OR_BYTE: res = cur | src; break;  // 6B41 / 6C11 ORA
    case FOP_LOCAL_CLEAR_BIT: case FOP_LOCAL_AND_BYTE: res = cur & src; break;  // 6B6C / 6BEC AND
    case FOP_LOCAL_XOR_BYTE: res = cur ^ src; break;                // 6C36 EOR
    // 6C5B LSR A / 6C5C DEC $D9 / 6C5E BNE ->6C5B: a do-while (see above); the counter is $01D9 in memory, left at
    // 0 on every path.
    default: { res = cur;
               do { res = (res & 0xFF) >> 1;
                    r[TMP_VAR_VALUE] = (uint8_t)(r[TMP_VAR_VALUE] - 1); } while (r[TMP_VAR_VALUE] != 0); } break;
  }
  r[a] = (uint8_t)res;
  if (wide) r[a + 1] = (uint8_t)(res >> 8);
  *outIp = ip + len;
  return 1;
}

// The facing family: ten ops sharing the tail C0/554B-5556 (LDX $6D / STA $1600,X / STZ $1601,X / TYX / INX / CLC):
// 0x0F/0x17/0x1B/0x1D (C0/5535-5541), 0xA6 (5545), 0xA7 (5557), 0x1E/0x1F/0x25/0x26 (556C-5593, another object).
// The tail zeroes the walk-anim timer $1601,X. `*outTgt` = the X index written; returns 1 if `script[ip]` is in it.
// Shared with the live VM. field_tick.md.
int CtVmFacingFamily(uint8_t* r, const uint8_t* script, int ip, int idx, int* outIp, int* outTgt) {
  int op = script[ip & 0xFFFF], tgt = idx, f, len;
  switch (op) {
    case FOP_FACE_UP: case FOP_FACE_DOWN: case FOP_FACE_LEFT: case FOP_FACE_RIGHT:  // 5535 A9 00 80 14 | 5539 A9 01 80 10 | ...
      f = (op == FOP_FACE_UP) ? 0 : (op == FOP_FACE_DOWN) ? 1 : (op == FOP_FACE_LEFT) ? 2 : 3; len = 1; break;  // Y never moves: one byte
    case FOP_SET_FACING:                                           // 5545 INY / TYX / 5547 LDA $7F2001,X
      f = script[(ip + 1) & 0xFFFF]; len = 2; break;
    case FOP_SET_FACING_LOCAL: {                                   // 5557 INY / TYX / LDA $7F2001,X
      int v = script[(ip + 1) & 0xFFFF];                           // 555D REP #20 / AND #00FF / ASL A / TAX
      f = r[FV_LOCAL_VARS + ((v * 2) & 0xFFFF)]; len = 2; break; }       // 5566 LDA $7F0200,X (8-bit again at 554B)
    case FOP_OBJECT_FACE_UP: case FOP_OBJECT_FACE_DOWN: case FOP_OBJECT_FACE_LEFT: case FOP_OBJECT_FACE_RIGHT:  // 5570 LDA $7F2001,X / TAX -- then 554D, not 554B:
      tgt = script[(ip + 1) & 0xFFFF];                             //   `LDX $6D` is skipped, X stays the operand
      f = (op == FOP_OBJECT_FACE_UP) ? 0 : (op == FOP_OBJECT_FACE_DOWN) ? 1 : (op == FOP_OBJECT_FACE_LEFT) ? 2 : 3; len = 2; break;
    default: return 0;
  }
  r[FV_OBJ_FACING + tgt] = (uint8_t)f;                                    // 554D STA $1600,X
  r[FV_OBJ_ANIM_TIMER + tgt] = 0x00;                                          // 5550 STZ $1601,X
  *outIp = (ip + len) & 0xFFFF; *outTgt = tgt;                     // 5553 TYX / INX / CLC / RTS
  return 1;
}

static int ctLoaderWalk(uint8_t* r, const uint8_t* rom, int romLen, int idx, int id, int recBase, int stride);
static int ctLoaderTbl(const uint8_t* r, const uint8_t* rom, int romLen, int dp, int y, int wide);
// The screen-effect ops: 0xF1 (C0/3D07, the colour-math transition) and 0xFE (C0/3F26, the eight interpolation
// channels C0/21E1's entry 6 runs). Shared with the live VM (ct_vm.c step()). `script` + `ip` as CtVmPokeFamily.
// Returns 1 if `script[ip]` is one of them (the IP and the carry in *out).
int CtVmScreenFxOp(uint8_t* r, const uint8_t* script, int ip, CtHRet* out) {
  CtHRet h = { ip, 1, 0 };
  switch (script[ip]) {
    case FOP_FADE_COLOR_MATH: {
      // C0/3D07: stage a colour-math transition. $0BDF shadows $2131 (CGADSUB): the operand's top three bits (#E0) and
      // low five (#1F). It only stages: $0118 |= 0x18, the main loop runs it (op 0xF3 waits on bit 3). A zero first
      // operand takes two bytes (3D0F's INX skipped), the other arms three. events.md.
      int o1 = script[((ip + 1) & 0xFFFF)];                    // 3D09
      if (o1 == 0) {                                                // 3D0D BEQ ->3D6B
        r[FV_COLDATA_TARGET] = 0xE0;                                           // 3D6D STA $22
        r[FR_COLDATA_SHADOW] = 0xE0;                                           // 3D6F STA $21
        r[FR_CGADSUB_SHADOW] = r[FR_MAP_CGADSUB];                                      // 3D71/3D74 restore the shadow
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;     // 3D77 INX / SEC -- two bytes
      }
      r[FV_COLDATA_TARGET] = (uint8_t)o1;                                      // 3D10 STA $22
      r[TMP_COLDATA_PLANES] = (uint8_t)(o1 & 0xE0);                 // 3D14 STA $D9
      r[FR_COLDATA_SHADOW] = (uint8_t)((r[FR_COLDATA_SHADOW] & 0x1F) | (o1 & 0xE0));      // 3D1C -- mode from the operand
      int o2 = script[((ip + 2) & 0xFFFF)];                    // 3D1E
      if (o2 == 0) {                                                // 3D22 BEQ ->3D44
        r[FR_COLDATA_SHADOW] = r[FV_COLDATA_TARGET];                                      // 3D46 -- full byte, not masked
        r[FR_CGADSUB_SHADOW] = 0x17;                                           // 3D4A
        h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;     // 3D4D INX / SEC
      }
      if (o2 & 0x80) {                                              // 3D24 BMI ->3D50
        int n = o2 & 0x7F;                                          // 3D50 AND #7F
        if (n == 0) {                                               // 3D52 BEQ ->3D5F
          r[FR_COLDATA_SHADOW] = r[FV_COLDATA_TARGET];                                    // 3D61
          r[FR_CGADSUB_SHADOW] = 0x97;                                         // 3D65
          h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;   // 3D68 INX / SEC
        }
        r[FV_COLDATA_FADE_RATE] = (uint8_t)n; r[FV_COLDATA_FADE_COUNTDOWN] = (uint8_t)n;             // 3D54 / 3D56
        r[FR_CGADSUB_SHADOW] = 0x97;                                           // 3D5A -- subtract
      } else {
        r[FV_COLDATA_FADE_RATE] = (uint8_t)o2; r[FV_COLDATA_FADE_COUNTDOWN] = (uint8_t)o2;           // 3D26 / 3D28
        r[FR_CGADSUB_SHADOW] = 0x17;                                           // 3D2C -- add
      }
      // 3D2F (fallthrough, and the BRA at 3D5D) recomputes $01D9/$0121 from $0122 = o1, so both stores rewrite the
      // values already there; kept because the ROM issues them.
      r[TMP_COLDATA_PLANES] = (uint8_t)(r[FV_COLDATA_TARGET] & 0xE0);          // 3D33 STA $D9
      r[FR_COLDATA_SHADOW] = (uint8_t)((r[FR_COLDATA_SHADOW] & 0x1F) | (r[FV_COLDATA_TARGET] & 0xE0));   // 3D3B STA $21
      r[FR_ACK_FADE_FLAGS] = (uint8_t)(r[FR_ACK_FADE_FLAGS] | 0x18);                      // 3D3F TSB $18 -- request it
      h.ip = (ip + 3) & 0xFFFF; h.carry = 0; h.ok = 1; break;       // 3D41 INX / CLC -- yields
    }
    case FOP_QUAD_WINDOW: {
      // C0/3F26: build eight interpolation channels. Eighteen bytes: a duration, then eight (start, target) pairs.
      // Each pair gets a per-frame delta in 8.8 fixed point through the hardware divider and a seeded running value;
      // $0139 = 6 then arms the effect dispatcher C0/21E1. Single exit, ip+18, CLC.
      int D = script[((ip + 1) & 0xFFFF)];           // 3F28
      r[TMP_QUAD_FRAMES] = (uint8_t)D;                    // 3F2C STA $F4 -- 8-bit, $01F5 untouched
      r[FV_QUAD_COUNTDOWN] = (uint8_t)D;                            // 3F2E STA $7F1CE8, the live countdown
      int c7 = (ip + 2) & 0xFFFF;
      r[FV_SCRIPT_IP_SPILL] = (uint8_t)c7; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(c7 >> 8);     // 3F33 STX $C7 (16-bit)
      r[TMP_QUAD_START] = 0x00;                           // 3F35 -- once, outside the loop, so the
                                                          // 16-bit word at $01F0 always reads a<<8
      r[TMP_QUAD_CHAN_OFFSET] = 0x00; r[TMP_QUAD_CHAN_OFFSET + 1] = 0x00;   // 3F37 / 3F39
      r[TMP_QUAD_CHANS_LEFT] = 0x08;                      // 3F3B -- the channel count is hardcoded
      for (int i = 0; i < 8; i++) {
        int a = script[(c7 & 0xFFFF)];               // 3F41
        r[TMP_QUAD_START + 1] = (uint8_t)a;               // 3F45 STA $F1
        int b = script[((c7 + 1) & 0xFFFF)];         // 3F48
        c7 = (c7 + 2) & 0xFFFF;
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)c7; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(c7 >> 8);   // 3F4D STX $C7
        int f0 = r[TMP_QUAD_START] | (r[TMP_QUAD_START + 1] << 8);   // 3F55 SBC $F0 reads the word = a<<8
        int diff = (((b << 8) & 0xFFFF) - f0) & 0xFFFF;   // 3F4F XBA / 3F50 LDA #00 / 3F54 SEC/SBC
        int q;
        if (diff == 0) {                                  // 3F57 BEQ ->3F91
          q = 0;                                          // the divider is not touched on this arm
        } else if (b > a) {                               // 3F59 BCS ->3F7B (carry = no borrow)
          q = ctSnesDiv16(diff, D);                       // 3F7B $4204 / 3F82 $4206 / 3F8E $4214
        } else {
          int mag = ((diff ^ 0xFFFF) + 1) & 0xFFFF;       // 3F5B EOR #FFFF / 3F5E INC A
          q = ((ctSnesDiv16(mag, D) ^ 0xFFFF) + 1) & 0xFFFF;       // 3F75 EOR #FFFF / 3F78 INC A
        }
        int xi = r[TMP_QUAD_CHAN_OFFSET] | (r[TMP_QUAD_CHAN_OFFSET + 1] << 8);   // 3F91 LDX $F6 (16-bit)
        r[FV_QUAD_CHAN_DELTA + xi]     = (uint8_t)q;                 // 3F93 STA $7F1CF9,X -- 16-bit on all
        r[FV_QUAD_CHAN_DELTA + xi + 1] = (uint8_t)(q >> 8);          //      three arms
        int cur = r[TMP_QUAD_START] | (r[TMP_QUAD_START + 1] << 8);   // 3F97 LDA $F0 (16-bit) = a<<8
        r[FV_QUAD_CHAN_VALUE + xi]     = (uint8_t)cur;               // 3F99 STA $7F1CE9,X (16-bit)
        r[FV_QUAD_CHAN_VALUE + xi + 1] = (uint8_t)(cur >> 8);
        xi = (xi + 2) & 0xFFFF;
        PUT16(r, TMP_QUAD_CHAN_OFFSET, xi);                        // 3F9F STX $F6 -- also $01F7
        r[TMP_QUAD_CHANS_LEFT] = (uint8_t)(r[TMP_QUAD_CHANS_LEFT] - 1);   // 3FA3 DEC $EE
      }
      r[FR_WINDOW_FX_STATE] = 0x06;                                   // 3FA7/3FA9 -- arms C0/21E1's dispatcher
      h.ip = (ip + 18) & 0xFFFF; h.carry = 0; h.ok = 1; break;     // 3FAB LDX $C7 / CLC
    }
    default: return 0;
  }
  *out = h;
  return 1;
}

// Op 0x7A, C0/4D06: the jump toward a tile (the arc in $1B80/$1B81, integrated by C0/AAC7). Shared with the live VM
// (ct_vm.c step()). `script` + `ip` as CtVmPokeFamily; `idx` = the object's X. Returns 1 (the IP and carry in *out).
int CtVmOp7A(uint8_t* r, const uint8_t* rom, const uint8_t* script, int ip, int idx, CtHRet* out) {
  CtHRet h = { ip, 1, 0 };
  switch (script[ip]) {
    case FOP_LEAP_TO_TILE: {
      // Four bytes: target tile X, tile Y, and a fallback ticket / scale. Three arms on $1A80,X: armed with the ticket
      // running (ip, CLC), armed and drained (clear $1A80 / $1B80, ip+4, SEC), not armed (arm: C0/ABA2, C0/AC69, the
      // leg's ticks by $4204/$4206; park). All arms adjust $1980 (4D97, 4DEA, 4E11). field_tick.md.
      if (r[FV_OBJ_LEG_ARMED + idx] != 0) {                        // 4D08
        if (r[FV_OBJ_STEP_TICKET + idx] != 0) { h.ip = ip; h.carry = 0; h.ok = 1; break; }   // 4D10 -> 4D12
        r[FV_OBJ_LEG_ARMED + idx] = 0x00;                          // 4D15 STZ $1A80,X
        r[FV_OBJ_ARC_ARMED + idx] = 0x00;                          // 4D18 STZ $1B80,X
        h.ip = (ip + 4) & 0xFFFF; h.carry = 1; h.ok = 1; break;   // 4D1B TYX/INX x4/SEC
      }
      r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);    // 4D22 STY $C7 (Y = the opcode IP)
      r[FV_HEADING_TARGET_X] = script[((ip + 1) & 0xFFFF)];      // 4D26 / 4D2A -- target tile X
      r[FV_HEADING_TARGET_Y] = script[((ip + 2) & 0xFFFF)];      // 4D2D / 4D31 -- target tile Y
      int o3 = script[((ip + 3) & 0xFFFF)];
      r[TMP_ARC_GRAVITY] = (uint8_t)o3;                  // 4D34 / 4D38 STA $C1
      r[FV_HEADING_FROM_X] = r[MR_FIELD_OBJ_X + 1 + idx];                       // 4D3C / 4D3F -- this object's tile X
      r[FV_HEADING_FROM_Y] = r[MR_FIELD_OBJ_Y + 1 + idx];                       // 4D41 / 4D44 -- ...and tile Y
      CtMoveDirAngle(r, rom);                            // 4D46 JSR C0/ABA2 -- writes $01EE itself
      ctMoveVelAC69(r, rom, idx);                        // 4D4B JSR C0/AC69
      int tick;
      int dx = (r[FV_HEADING_TARGET_X] - r[FV_HEADING_FROM_X]) & 0xFF, vx = r[FV_OBJ_VEL_X + idx];   // 4D4E-4D51 / 4D64
      int dy = (r[FV_HEADING_TARGET_Y] - r[FV_HEADING_FROM_Y]) & 0xFF, vy = r[FV_OBJ_VEL_Y + idx];   // 4DA1-4DA4 / 4DB7
      if (dx != 0 && vx != 0) {
        int a = (r[FV_HEADING_TARGET_X] < r[FV_HEADING_FROM_X]) ? ((-dx) & 0xFF) : dx;   // 4D55 BCS -- the borrow, not bit 7
        int b = (vx & 0x80) ? ((-vx) & 0xFF) : vx;       // 4D69-4D6D
        tick = ((a << 8) / b) & 0xFF;                    // 4D5F $4204 / 4D6E $4206 / 4D79 $4214
      } else if (dy != 0 && vy != 0) {
        int a = (r[FV_HEADING_TARGET_Y] < r[FV_HEADING_FROM_Y]) ? ((-dy) & 0xFF) : dy;   // 4DA8 BCS
        int b = (vy & 0x80) ? ((-vy) & 0xFF) : vy;       // 4DBC-4DC0
        tick = ((a << 8) / b) & 0xFF;                    // 4DB2 / 4DC1 / 4DCC
      } else {
        tick = o3;                                       // 4DF4 LDA $C1 -- the literal fallback
      }
      r[FV_OBJ_STEP_TICKET + idx] = (uint8_t)tick;                   // 4D7C / 4DCF / 4DF6
      r[FV_OBJ_ARC_GRAVITY + idx] = (uint8_t)o3;                     // 4D87 / 4DDA / 4E01
      // The multiplier and the divider share $4216: after STA $4202 / STA $4203 it holds the 16-bit product. LSR A /
      // EOR #FFFF / INC A negates the halved product, and the 16-bit ADC folds it into $1980/$1981.
      int prod = (tick * o3) & 0xFFFF;                   // 4D7F/4D84 -> $4216
      int adj = (-(prod >> 1)) & 0xFFFF;                 // 4D91-4D95
      int v16 = ((r[FV_OBJ_VEL_Y + idx] | (r[FV_OBJ_VEL_Y + 1 + idx] << 8)) + adj) & 0xFFFF;   // 4D97 ADC $1980,X
      r[FV_OBJ_VEL_Y + idx] = (uint8_t)v16; r[FV_OBJ_VEL_Y + 1 + idx] = (uint8_t)(v16 >> 8);
      r[FV_OBJ_LEG_ARMED + idx] = 0x01;                            // 4E1B
      r[FV_OBJ_ARC_ARMED + idx] = 0x01;                            // 4E1E
      h.ip = ip; h.carry = 0; h.ok = 1; break;           // 4E21 LDX $C7 / CLC -- park on the arm
    }
    default: return 0;
  }
  *out = h;
  return 1;
}

// ---- Families shared with the live VM (ct_vm.c step() and its init pass runFunc; live_vm_op_gaps.md) ----
// Both runners call the body --sweepops checks. One signature: `script` = the $7F:2001 image the IP indexes, `idx` =
// the object's X; returns 1 if `script[ip]` is in the family (IP + carry in *out).
//
// 0x0A/0x0B/0x0C (C0/6254 / 6269 / 6282) -- an object's kill and its cadence pause.
int CtVmObjEnableFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen; (void)idx;
  switch (op) {
      case FOP_REMOVE_OBJECT: {
        // C0/6254: despawn another object: $1100,X = $80 (625D-625F; C0/A88D then deactivates it on bit 7) and
        // $1A81,X = 0 (6262-6264), X = operand 1 (6258). Two bytes, ip+2, carry set (6267 BRA ->6247). events.md.
        if (getenv("PORTRUN_CLAIMS")) printf("  OP0A  self=%02X tgt=%02X\n", idx, script[ip + 1]);
        int tgt = script[ip + 1];       // 6258
        r[FV_OBJ_STATE + tgt] = 0x80;                           // 625F
        r[FV_OBJ_VISIBLE + tgt] = 0x00;                           // 6264
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_PAUSE_OBJECT: {
        // C0/6269: disable an object: set bit 7 of $1000,X for the target the operand names (6272-6277). Disabling
        // another object continues (627C BNE ->6247: ip+2, SEC); disabling self yields the visit (627E: ip+2, CLC).
        // events.md.
        int tgt = script[ip + 1];        // 626D
        r[FV_OBJ_SCHED_PERIOD + tgt] = (uint8_t)(r[FV_OBJ_SCHED_PERIOD + tgt] | 0x80);            // 6272-6277
        h.ip = (ip + 2) & 0xFFFF; h.carry = (tgt != idx);  // 627A CPX $6D
        h.ok = 1; break;
      }
      case FOP_RESUME_OBJECT: {
        // C0/6282: the inverse of 0x0B (clears bit 7), with no CPX $6D: it goes straight to 62B1 TYX / INX / SEC /
        // RTS, carry set.
        int tgt = script[ip + 1];        // 6286
        r[FV_OBJ_SCHED_PERIOD + tgt] = (uint8_t)(r[FV_OBJ_SCHED_PERIOD + tgt] & 0x7F);            // 628B-6290
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      default: return 0;
  }
  *out = h;
  return 1;
}

// 0x89/0x8A (C0/4B49 / 4B58) -- the move speed $1A00,X, literal and from a local.
int CtVmSpeedFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen; (void)idx;
  switch (op) {
      case FOP_SET_SPEED:                                 // C0/4B49 -- set move speed
        // `4B51 STA $1A00,X`. It does not touch $1A01, the mover ticket sharing the slot.
        r[FV_OBJ_SPEED + idx] = script[ip + 1];
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      case FOP_SET_SPEED_LOCAL: {
        // C0/4B58: op 0x89's indirect twin: the speed comes from the scene-local array at $7F0200 (stride 2).
        int v = script[ip + 1];           // 4B5A
        r[FV_OBJ_SPEED + idx] = r[FV_LOCAL_VARS + ((v * 2) & 0xFFFF)];  // 4B63 ASL A / 4B67 / 4B6D
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;      // 4B70 TYX / INX / SEC
      }
      default: return 0;
  }
  *out = h;
  return 1;
}

// 0x90 / 0x91 / 0x7E / 0x7C / 0x7D (C0/4CD5, 4CE0, 4CE6, 4CEC, 4CF9) -- show / hide / remove, on the object itself or
// (7C / 7D) on the operand's: one tail, C0/4CD9 STA $1A81,X. One body for the graded runner and the live VM (F11); the
// live VM mirrors the result into its `draw` (vmShowOp).
int CtVmShowFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen;
  switch (op) {
      case FOP_SHOW:
        // C0/4CD5: show. The head of the family sharing the tail 4CD9 STA $1A81,X / TYX / INX / CLC / RTS: 0x90
        // enters with #$01, 0x91 (C0/4CE0) with #$00, 0x7E (C0/4CE6) with #$80. One byte, ip+1, carry clear. $1A81 is
        // the visibility latch C0/A88D rejects on (0 or bit 7 set).
        r[FV_OBJ_VISIBLE + idx] = 0x01;                               // 4CD7 LDA #01 / 4CD9 STA $1A81,X
        h.ip = (ip + 1) & 0xFFFF; h.carry = 0; h.ok = 1; break;
      case FOP_SHOW_OBJECT: case FOP_HIDE_OBJECT:
        // C0/4CEC (#01) and C0/4CF9 (#00): the other-object entries into the 4CD9 tail: they TAX an operand (4CF4), so
        // the store lands on that object's $1A81. Two bytes each; the tail's CLC yields the visit. events.md.
        r[FV_OBJ_VISIBLE + script[(ip + 1) & 0xFFFF]] = (uint8_t)(op == FOP_SHOW_OBJECT ? 0x01 : 0x00);
        h.ip = (ip + 2) & 0xFFFF; h.carry = 0; h.ok = 1; break;
      case FOP_HIDE_SELF_FOR_BATTLE:
        // C0/4CE6: the third entry, with #$80. A88D also rejects on $1A81 bit 7 (A899 BMI ->A910).
        r[FV_OBJ_VISIBLE + idx] = 0x80;                               // 4CE8 LDA #80 / 4CEA BRA ->4CD9
        h.ip = (ip + 1) & 0xFFFF; h.carry = 0; h.ok = 1; break;
      case FOP_HIDE:
        // C0/4CE0: LDX $6D / LDA #00 / BRA ->4CD9, op 0x90's tail with 0 (hide). One byte, ip+1, carry clear (yield).
        r[FV_OBJ_VISIBLE + idx] = 0;                              // 4CD9 with A = #00
        h.ip = (ip + 1) & 0xFFFF; h.carry = 0; h.ok = 1; break;
      default: return 0;
  }
  *out = h;
  return 1;
}

static int ctVmSoundPostHook(uint8_t* r, void* ctx) { (void)ctx; return ctVmSoundPost(r); }

// 0xE8 / 0xEA / 0xEB / 0xEC (C0/3C11, 3C2F, 3C4C, 3C98) -- the sound-mailbox family. Each stages bytes into the $1E00
// mailbox and calls JSL $C7:0004 (`post`: the graded runner's closed-gate model ctVmSoundPost, the live VM's priced
// driver post); all exit CLC (yield). $1E03 is sticky: only 0xEB writes it. A `post` that returns 0 (a gate this model
// cannot run) parks with h.ok = 0. One body for both runners (F11). audio_commands.md.
int CtVmSoundFamily(uint8_t* r, const uint8_t* script, int ip, int (*post)(uint8_t* r, void* ctx), void* ctx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 0; h.ok = 1;
  if (op != FOP_PLAY_SOUND && op != FOP_PLAY_SONG && op != FOP_FADE_MUSIC && op != FOP_SOUND_COMMAND) return 0;
  int a1 = script[((ip + 1) & 0xFFFF)];
  int a2 = script[((ip + 2) & 0xFFFF)];
  int a3 = script[((ip + 3) & 0xFFFF)];
  int spill, len;
  if (op == FOP_PLAY_SOUND) {                   // C0/3C11 -- play SFX
    spill = ip + 1; len = 2;                    // 3C13 STY $C7 -- Y, not X
    r[FV_SCRIPT_IP_SPILL] = (uint8_t)spill; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(spill >> 8);
    r[BR_SOUND_CMD + 1] = (uint8_t)a1;                    // 3C19
    r[BR_SOUND_CMD + 2] = 0x80;                           // 3C1E
    r[BR_SOUND_CMD] = 0x18;                           // 3C23
    if (!post(r, ctx)) { h.ip = ip; h.carry = 0; h.ok = 0; *out = h; return 1; }
  } else if (op == FOP_PLAY_SONG) {             // C0/3C2F -- play song
    spill = ip + 1; len = 2;                    // 3C41 STX $C7
    r[MR_FIELD_SONG_ID] = (uint8_t)a1;                    // 3C35 STA $7E29AE -- the shadow copy, and
    r[BR_SOUND_CMD + 1] = (uint8_t)a1;                    //   it is written even when the driver goes
    r[BR_SOUND_CMD] = 0x10;                           //   on to reject the id ($C7:0AE9 = $53)
    r[FV_SCRIPT_IP_SPILL] = (uint8_t)spill; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(spill >> 8);
    if (!post(r, ctx)) { h.ip = ip; h.carry = 0; h.ok = 0; *out = h; return 1; }
  } else if (op == FOP_FADE_MUSIC) {            // C0/3C4C -- three round-trips back to back
    spill = ip + 2; len = 3;                    // 3C78 STX $C7, spilled once before the 1st
    r[BR_SOUND_CMD + 1] = (uint8_t)a1; r[BR_SOUND_CMD + 2] = (uint8_t)a2;
    r[BR_SOUND_CMD + 3] = 0xFF; r[BR_SOUND_CMD] = 0x81;         // the only writer of $1E03 in the family
    r[FV_SCRIPT_IP_SPILL] = (uint8_t)spill; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(spill >> 8);
    if (!post(r, ctx)) { h.ip = ip; h.carry = 0; h.ok = 0; *out = h; return 1; }
    r[BR_SOUND_CMD + 1] = 0x00; r[BR_SOUND_CMD + 2] = 0xFF; r[BR_SOUND_CMD] = 0x82;
    if (!post(r, ctx)) { h.ip = ip; h.carry = 0; h.ok = 0; *out = h; return 1; }
    r[BR_SOUND_CMD + 1] = 0x00; r[BR_SOUND_CMD + 2] = 0xFF; r[BR_SOUND_CMD] = 0x83;
    if (!post(r, ctx)) { h.ip = ip; h.carry = 0; h.ok = 0; *out = h; return 1; }
  } else {                                      // 0xEC, C0/3C98 -- the raw escape
    // Four bytes and no trailing INX: three INX run before 3CB2 STX $C7, so the spill already holds ip+4
    // and 3CB6 reloads it unchanged.
    spill = ip + 4; len = 4;
    r[BR_SOUND_CMD] = (uint8_t)a1;                    // the command itself is script data
    r[BR_SOUND_CMD + 1] = (uint8_t)a2; r[BR_SOUND_CMD + 2] = (uint8_t)a3;   // $1E03 untouched
    r[FV_SCRIPT_IP_SPILL] = (uint8_t)spill; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(spill >> 8);
    if (!post(r, ctx)) { h.ip = ip; h.carry = 0; h.ok = 0; *out = h; return 1; }
  }
  h.ip = (ip + len) & 0xFFFF; h.carry = 0; h.ok = 1; *out = h; return 1;
}

// 0xF0 / 0xF2 / 0xF3 (C0/3CD0, 3CFD, 3D7A) -- the screen fade request (instant brightness or the timed arm C0/1F24 runs)
// and the two waits on $0118 (bit 1, the fade; bit 3, op 0xF1's colour-math fade). One body for the graded runner and
// the live VM (F11); ct_vm.c mirrors the brightness it keeps in C (vmFadeOp).
int CtVmFadeFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen; (void)idx;
  switch (op) {
      case FOP_FADE_BRIGHTNESS: {
        // C0/3CD0: screen fade / brightness. Two bytes, CLC, ip+2 on both arms: low nibble != 0 -> $011C = $011D = low,
        // $011B = high, and LDA #02 / TSB $18 (the wait op 0xF2 spins on); low == 0 -> $0119 = high (the brightness
        // byte). events.md.
        int v = script[((ip + 1) & 0xFFFF)];          // 3CD2
        r[TMP_FADE_OPERAND] = (uint8_t)v;                  // 3CD7 STA $D9
        int lo = v & 0x0F, hi = (v >> 4) & 0x0F;
        if (lo != 0) {
          r[FV_BRIGHT_FADE_RATE] = (uint8_t)lo;                         // 3CDD
          r[FV_BRIGHT_FADE_COUNTDOWN] = (uint8_t)lo;                         // 3CDF
          r[FV_BRIGHT_FADE_TARGET] = (uint8_t)hi;                         // 3CE9
          r[FR_ACK_FADE_FLAGS] = (uint8_t)(r[FR_ACK_FADE_FLAGS] | 0x02);         // 3CED TSB $18
        } else {
          r[FR_INIDISP_SHADOW] = (uint8_t)hi;                         // 3CF9
        }
        h.ip = (ip + 2) & 0xFFFF; h.carry = 0; h.ok = 1; break;
      }
      case FOP_WAIT_BRIGHTNESS_FADE:
        // C0/3CFD -- wait on $0118 bit 1, the bit op 0xF0's non-zero arm sets with `TSB $18`. One
        // byte, always CLC, park while set. Same shape as 0xF3, one bit over.
        h.ip = (r[FR_ACK_FADE_FLAGS] & 0x02) ? ip : ((ip + 1) & 0xFFFF);
        h.carry = 0; h.ok = 1; break;
      case FOP_WAIT_COLOR_MATH_FADE:
        // C0/3D7A: wait on $0118 bit 3. TYX / LDA $18 / BIT #08 / BNE ->3D82 / INX / CLC / RTS. One byte, CLC either
        // way: bit set parks on this byte, bit clear advances to ip+1.
        h.ip = (r[FR_ACK_FADE_FLAGS] & 0x08) ? ip : ((ip + 1) & 0xFFFF);
        h.carry = 0; h.ok = 1; break;
      default: return 0;
  }
  *out = h;
  return 1;
}

// 0xC8 (C0/3757) -- the menu request, a rendezvous on $0117 / $0118 bit 6 (the shape of op 0x04's call-and-wait):
// outstanding -> park (375B -> 377D TYX / CLC); answered -> clear the ack and step over the operand (3774 TRB $18, SEC);
// neither -> publish the operand in $0125, TSB $17 / TRB $18 with A = $40, park (CLC). The main loop's dispatch C0/0CC7
// turns $0125 into a menu mode (C0/0CF2) and the menu's return sets the ack (C0/0D33-0D39, C0/19EB-19F7). One body for
// the graded runner and the live VM (F11). menu_shell_timing.md, menu2_form_screen.md.
int CtVmMenuReqFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  (void)rom; (void)romLen; (void)idx;
  if (script[ip] != FOP_OPEN_MENU) return 0;
  out->ok = 1;
  if (r[FR_TRANSFER_REQ] & 0x40) { out->ip = ip; out->carry = 0; return 1; }  // 375B / 377D TYX / CLC
  if (r[FR_ACK_FADE_FLAGS] & 0x40) {
    r[FR_ACK_FADE_FLAGS] = (uint8_t)(r[FR_ACK_FADE_FLAGS] & ~0x40);                         // 3774 LDA #40 / 3776 TRB $18
    out->ip = (ip + 2) & 0xFFFF; out->carry = 1; return 1;            // 3778 TYX / INX / INX / SEC
  }
  r[FV_MENU_OP_OPERAND] = script[(ip + 1) & 0xFFFF];                              // 3765 / 3769 STA $25
  r[FR_TRANSFER_REQ] = (uint8_t)(r[FR_TRANSFER_REQ] | 0x40);                            // 376D TSB $17
  r[FR_ACK_FADE_FLAGS] = (uint8_t)(r[FR_ACK_FADE_FLAGS] & ~0x40);                           // 376F TRB $18 -- A is still $40
  out->ip = ip; out->carry = 0; return 1;                             // 3771 TYX / CLC
}

// 0xDD / 0xDE (C0/3B1B; C0/3B45 = `LDA #01 / STA $1E / BRA ->3B1B`) -- the unconditional location change: stage the
// masked location word at $0100, the tile pair at $0102 and the arrival flags at $0104 (the reboot, C0/0066 `LDX $0100`,
// reads them). Five bytes, no latch, no fade, SEC. 0xDF and 0xE1 (the LDA $4210 / BPL spin, then 3B91 LDX #06FF / TXS /
// BRL ->0000) are not here. One body for the graded runner and the live VM (F11). field_op_e0_fadechange.md.
int CtVmChangeLocNow(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  (void)rom; (void)romLen; (void)idx;
  if (op != FOP_SET_LOCATION && op != FOP_SET_LOCATION_NO_RAMP) return 0;
  if (op == FOP_SET_LOCATION_NO_RAMP) r[MR_FIELD_LOAD_RAMP_SKIP] = 0x01;               // 3B45 LDA #01 / 3B47 STA $1E
  int w1 = script[(ip + 1) & 0xFFFF] | (script[(ip + 2) & 0xFFFF] << 8);   // 3B1F
  PUT16(r, TMP_DEST_OPERAND, w1);                                     // 3B23 STA $D9 (16-bit)
  int loc = w1 & 0x01FF;                                              // 3B25 AND #01FF -- nine bits
  r[MR_FIELD_LOCATION] = (uint8_t)loc; r[MR_FIELD_LOCATION + 1] = (uint8_t)(loc >> 8);          // 3B28 STA $00 (16-bit)
  int w2 = script[(ip + 3) & 0xFFFF] | (script[(ip + 4) & 0xFFFF] << 8);   // 3B2C
  r[MR_FIELD_LEAD_TILE_X] = (uint8_t)w2; r[MR_FIELD_LEAD_TILE_Y] = (uint8_t)(w2 >> 8);            // 3B30 STA $02 (16-bit)
  int hb = r[TMP_DEST_OPERAND + 1];                                   // 3B34 LDA $DA
  r[MR_FIELD_LEAD_FACING] = (uint8_t)((hb >> 1) & 0x0F);                            // 3B36 LSR / 3B37 AND #0F
  r[MR_FIELD_LEAD_FACING] = (uint8_t)(r[MR_FIELD_LEAD_FACING] | (hb & 0x80));                     // 3B3F TSB $04
  out->ip = (ip + 5) & 0xFFFF; out->carry = 1; out->ok = 1;           // 3B41 INX / INX / 3B43 SEC
  return 1;
}

// 0xD8 (C0/3A83) -- the battle request, a rendezvous on $0117 / $0118 bit 0. Three bytes, always CLC: a request in
// flight parks (3A87 -> 3AAA); the ack (raised at C0/18BF / 18D4) is consumed (3AAF TRB $18) and the IP steps over the
// op (3AB1-3AB5); otherwise 3A8F issues -- the two operands into $2989 / $2A1F, ORA #21 into $0117 (bit 0 battle, bit 5
// intro), STZ $011F -- and parks. One body for the graded runner and the live VM (F11). events.md.
int CtVmBattleReqFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  (void)rom; (void)romLen; (void)idx;
  if (script[ip] != FOP_START_BATTLE) return 0;
  out->ip = ip; out->carry = 0; out->ok = 1;                          // every exit is TYX(-ish) / CLC
  if (r[FR_TRANSFER_REQ] & 0x01) return 1;                                     // 3A87 -> 3AAA: pending, park
  if (r[FR_ACK_FADE_FLAGS] & 0x01) {                                             // 3A8D -> 3AAD: the ack
    r[FR_ACK_FADE_FLAGS] = (uint8_t)(r[FR_ACK_FADE_FLAGS] & (uint8_t)~0x01);                // 3AAF TRB $18
    out->ip = (ip + 3) & 0xFFFF; return 1;                            // 3AB1-3AB5 INX x3
  }
  r[BR_BATTLE_FLAGS] = script[(ip + 1) & 0xFFFF];                              // 3A91 / 3A95
  r[BR_BATTLE_FLAGS_2] = script[(ip + 2) & 0xFFFF];                              // 3A9A / 3A9E
  r[FR_TRANSFER_REQ] = (uint8_t)(r[FR_TRANSFER_REQ] | 0x21);                            // 3AA4 ORA #21
  r[FR_PLAYER_CONTROL] = 0x00;                                                   // 3AA8 STZ $1F
  return 1;                                                           // falls into 3AAA: park
}

// 0xED / 0xEE (C0/3CBC `TYX / LDA $2141 / BNE / INX / CLC`, C0/3CC5 `TYX / LDA $2143 / AND #0F / BNE / INX / CLC`) --
// the two APU mailbox polls, the only field ops that read outside WRAM: a zero port consumes the byte, else the op
// parks; CLC either way. `port(ctx, k)` reads the SPC's output port k (the graded runner: g_ctApuPort1/3; the live VM:
// its sound sink). One body for both runners (F11). audio_commands.md.
uint8_t ctVmApuPortHost(void* ctx, int k) { (void)ctx; return k == 1 ? g_ctApuPort1 : k == 3 ? g_ctApuPort3 : 0; }
int CtVmApuPollFamily(const uint8_t* script, int ip, uint8_t (*port)(void*, int), void* ctx, CtHRet* out) {
  int op = script[ip], busy;
  if (op == FOP_WAIT_MUSIC_FADE) busy = port(ctx, 1) != 0;            // 3CBD LDA $2141 / BNE
  else if (op == FOP_WAIT_SONG_END) busy = (port(ctx, 3) & 0x0F) != 0;  // 3CC6 LDA $2143 / AND #0F / BNE
  else return 0;
  out->ip = busy ? ip : ((ip + 1) & 0xFFFF);                          // INX only when the port reads zero
  out->carry = 0; out->ok = 1;                                        // CLC
  return 1;
}

// 0xB1 / 0xB2 (C0/353F `TYX / INX / CLC / RTS`, C0/3543 `TYX / CLC / RTS`) -- the two plain yields: 0xB1 steps over
// itself and ends the visit, 0xB2 parks on itself for good. One body for the graded runner and the live VM (F11).
int CtVmYieldFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  (void)r; (void)rom; (void)romLen; (void)idx;
  if (op == FOP_YIELD) out->ip = (ip + 1) & 0xFFFF;                    // 3540 INX
  else if (op == FOP_HALT) out->ip = ip;                              // 3543 TYX
  else return 0;
  out->carry = 0; out->ok = 1;                                        // CLC: the visit ends
  return 1;
}

// 0x5A / 0xB8 (C0/6A12, C0/3557) -- the two stage-a-byte ops: 0x5A stores its operand at $7F0000 (the storyline,
// `STA $7F0000`, unmasked); 0xB8 stores three at $012B/$012C/$012D (the text machine's string table; op 0xBB reads
// them). Both end SEC. One body for the graded runner and the live VM (F11).
int CtVmStageFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  (void)rom; (void)romLen; (void)idx;
  if (op == FOP_SET_STORY) {                                          // 6A12 INY / TYX / LDA $7F2001,X / STA $7F0000
    r[B7_IMAGE(B7_STORYLINE)] = script[(ip + 1) & 0xFFFF];
    out->ip = (ip + 2) & 0xFFFF;                                      // 6A1C INX
  } else if (op == FOP_SET_STRING_TABLE) {
    r[FV_STRING_TABLE_PTR] = script[(ip + 1) & 0xFFFF];                            // 3559 / 355D
    r[FV_STRING_TABLE_PTR + 1] = script[(ip + 2) & 0xFFFF];                            // 3560 / 3564
    r[FV_STRING_TABLE_PTR + 2] = script[(ip + 3) & 0xFFFF];                            // 3567 / 356B
    out->ip = (ip + 4) & 0xFFFF;                                      // 356D INX
  } else return 0;
  out->carry = 1; out->ok = 1;                                        // 6A1D / 356E SEC
  return 1;
}

// 0xAD / 0xB9 / 0xBA / 0xBC / 0xBD (C0/2F96, 2FC6-2FD2 -> the tail 2FD4) -- the visit-count waits on the object's own
// counter $7F0A01,X (only these handlers write it). One body for the graded runner and the live VM (F11).
// field_wait_ops.md.
int CtVmWaitFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen;
  switch (op) {
      case FOP_WAIT: {
        // C0/2F96: wait N visits, counting in $7F0A01,X (used only by this handler and ops 0xB9/0xBA/0xBC/0xBD).
        int n = script[((ip + 1) & 0xFFFF)];
        int c = r[FV_OBJ_WAIT_COUNT + idx];                         // 2F9E
        if (n > c) { r[FV_OBJ_WAIT_COUNT + idx] = (uint8_t)(c + 1); // 2FBF -- cannot wrap: c+1 <= n <= 0xFF
                     h.ip = ip; h.carry = 0; }            // 2FC3 TYX / 2FC4 CLC: park and yield
        else if (n == c) { r[FV_OBJ_WAIT_COUNT + idx] = 0x00;       // 2FB1
                     h.ip = (ip + 2) & 0xFFFF; h.carry = 1; }   // 2FB5 TYX/INX/INX + 2FB8 SEC
        else { r[FV_OBJ_WAIT_COUNT + idx] = 0x00;                   // 2FA8 -- a stale counter above N resets
                     h.ip = ip; h.carry = 1; }            // 2FAC TYX / 2FAD SEC: the same op re-runs
                                                          //   this visit, now against counter 0
        h.ok = 1; break;
      }
      case FOP_WAIT_4: case FOP_WAIT_8: case FOP_WAIT_16: case FOP_WAIT_32: {
        // C0/2FC6 (0xB9, #04), 2FCA (0xBA, #08), 2FD2 (0xBC, #10), 2FCE (0xBD, #20): wait a fixed number of visits, the
        // limit against op 0xAD's counter $7F0A01,X in the tail C0/2FD4: equal -> 2FE7 (clear, ip+1, SEC), greater ->
        // 2FF1 (INC, ip, CLC), less -> 2FDE (clear, ip, SEC). field_wait_ops.md.
        int lim = (op == FOP_WAIT_4) ? 0x04 : (op == FOP_WAIT_8) ? 0x08 : (op == FOP_WAIT_16) ? 0x10 : 0x20;
        int cnt = r[FV_OBJ_WAIT_COUNT + idx];                       // 2FD6 CMP $7F0A01,X
        if (lim == cnt) {                                 // 2FDA BEQ ->2FE7
          r[FV_OBJ_WAIT_COUNT + idx] = 0x00;                        // 2FE9
          h.ip = (ip + 1) & 0xFFFF; h.carry = 1; h.ok = 1; break;    // 2FED TYX / INX / SEC
        }
        if (lim > cnt) {                                  // 2FDC BCS ->2FF1
          r[FV_OBJ_WAIT_COUNT + idx] = (uint8_t)(cnt + 1);          // 2FF5 INC A / 2FF6
          h.ip = ip; h.carry = 0; h.ok = 1; break;        // 2FFA TYX / CLC
        }
        r[FV_OBJ_WAIT_COUNT + idx] = 0x00;                          // 2FE0
        h.ip = ip; h.carry = 1; h.ok = 1; break;          // 2FE4 TYX / SEC -- no INX
      }
      default: return 0;
  }
  *out = h;
  return 1;
}

// 0xA8 / 0xA9 (C0/55A0 / C0/5605) -- turn to face another object (by offset / by party slot). One body for the graded
// runner and the live VM (F11); ct_vm.c mirrors the C facing from $1600,X (vmFaceToOp). field_party_slot_table.md.
int CtVmFaceToFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)romLen;
  switch (op) {
      case FOP_FACE_OBJ: case FOP_FACE_PARTY: {
        // C0/55A0 (0xA8, an object index) and C0/5605 (0xA9, a party slot by 560E LDA $97,X, then BRL ->55A9): turn to
        // face another object. Two bytes each. 0xA9 does not test the slot for empty ($80 is used as an index). An
        // inactive target exits SEC at 5603, the turn CLC at 55FE. field_party_slot_table.md.
        int tgt;
        if (op == FOP_FACE_OBJ) tgt = script[((ip + 1) & 0xFFFF)];  // 55A4 / 55A8 TAX
        else            tgt = r[(FV_PARTY_LEAD + script[((ip + 1) & 0xFFFF)]) & 0x1FFFF];   // 560E
        if (r[FV_OBJ_STATE + tgt] & 0x80) {                                  // 55A9 / 55AC BMI ->5600
          h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;      // 5600 TYX / INX / INX / SEC
        }
        r[FV_HEADING_TARGET_X] = r[MR_FIELD_OBJ_X + 1 + tgt];                                   // 55AE the target's tile X
        r[FV_HEADING_TARGET_Y] = r[MR_FIELD_OBJ_Y + 1 + tgt];                                   // 55B3 ...and tile Y
        PUT16(r, TMP_FACE_TARGET, tgt);                                // 55B8 STX $D9 -- X is 16-bit
        r[FV_HEADING_FROM_X] = r[MR_FIELD_OBJ_X + 1 + idx];                                   // 55BC this object's tile X
        r[FV_HEADING_FROM_Y] = r[MR_FIELD_OBJ_Y + 1 + idx];                                   // 55C1 ...and tile Y
        // 55C6-55CE: when both tiles match, the routine re-stages the sub-tile positions and aims with those (self
        // into $F0/$F1 from $1800/$1880, target into $F2/$F3).
        if (r[FV_HEADING_FROM_Y] == r[FV_HEADING_TARGET_Y] && r[FV_HEADING_FROM_X] == r[FV_HEADING_TARGET_X]) {
          r[FV_HEADING_FROM_X] = r[MR_FIELD_OBJ_X + idx]; r[FV_HEADING_FROM_Y] = r[MR_FIELD_OBJ_Y + idx];    // 55D0 / 55D5
          r[FV_HEADING_TARGET_X] = r[MR_FIELD_OBJ_X + tgt]; r[FV_HEADING_TARGET_Y] = r[MR_FIELD_OBJ_Y + tgt];    // 55DC / 55E1
        }
        int ee = CtMoveDirAngle(r, rom);                               // 55E6 JSR C0/ABA2
        r[FV_OBJ_FACING + idx] = MR(0xF700 + (ee & 0xFF));                   // 55F0 / 55F5
        r[FV_OBJ_ANIM_TIMER + idx] = 0x00;                                        // 55F8 STZ $1601,X
        h.ip = (ip + 2) & 0xFFFF; h.carry = 0; h.ok = 1; break;        // 55FB TYX / INX / INX / CLC
      }
      default: return 0;
  }
  *out = h;
  return 1;
}

// 0x08 / 0x09 / 0x84 / 0x87 / 0xE3 / 0x0D / 0x0E (C0/6240, 624B, 4867, 4876, 3C05, 6295, 62A4) -- one-byte state stores: the
// busy flag $1C01,X, the solidity byte $1B01,X, the collision gate $1C80,X and the snap byte $1C81,X, the scheduler period $1000/$1001,X and the control lock $011F. One body for the graded runner
// and the live VM (F11); ct_vm.c mirrors its C fields from the stored bytes (vmObjByteOp).
int CtVmObjByteFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen;
  switch (op) {
      case FOP_REFUSE_CALLS:
        // C0/6240: arm this object's busy flag: LDX $6D / LDA #01 / STA $1C01,X / TYX / INX / SEC / RTS. One byte.
        // $1C01,X is what op 0x02 rejects on (5FC3) and op 0x04 parks on (6127).
        r[FV_OBJ_CALL_BUSY + idx] = 0x01;                            // 6244
        h.ip = (ip + 1) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      case FOP_ACCEPT_CALLS:
        // C0/624B -- its partner: `LDA #00 / STA $1C01,X / BRA ->6247`, joining 0x08's own tail.
        r[FV_OBJ_CALL_BUSY + idx] = 0x00;                            // 624F
        h.ip = (ip + 1) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      case FOP_SET_SOLID:
        // C0/4867: set the solidity byte $1B01,X from the operand (4869 / 486F). Two INYs (4867, 4872) and a bare TYX /
        // SEC exit: ip+2. $1B01 is what C0/5B95's actor-collision scan tests at 5BDB; the object loaders set it to 1.
        // collision.md.
        r[FV_OBJ_SOLID + idx] = script[((ip + 1) & 0xFFFF)];   // 4869 / 486F
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      case FOP_SET_SCRIPT_PERIOD: {
        // C0/4876: set the scheduler period. Branchless, ip+2, SEC. 487E INC A is 8-bit, so operand $FF wraps to $00;
        // $01D9 gets the value before the bit-7 merge; $1000 (the period) and $1001 (the live countdown) both take
        // (old & 0x80) | v, keeping the halted flag in bit 7 and restarting the countdown at once.
        int v = (script[((ip + 1) & 0xFFFF)] + 1) & 0xFF;
        r[TMP_SCHED_PERIOD] = (uint8_t)v;                 // 487F, pre-merge
        int old = r[FV_OBJ_SCHED_PERIOD + idx];                        // 4881
        r[FV_OBJ_SCHED_PERIOD + idx] = (uint8_t)((old & 0x80) | v);    // 4888
        r[FV_OBJ_SCHED_COUNTDOWN + idx] = (uint8_t)((old & 0x80) | v);    // 488B
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_SET_COLLISION_FLAGS:
        // C0/6295: set the per-object collision gate $1C80,X from the operand (6299-629F). Two bytes, ip+2, carry set
        // (62A2 BRA ->62B1). $1C80 bit 0 is what C0/ACFD tests (ADA1-ADA6) to decide whether the bounce arm exists.
        // collision.md.
        r[FV_OBJ_COLLISION_FLAGS + idx] = script[((ip + 1) & 0xFFFF)];
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      case FOP_SET_SNAP_FLAGS:
        // C0/62A4: op 0x0D with STA $1C81,X, and its own tail (`BB E8 38 60`). $1C81 bit 0 is op 0x96's
        // snap-to-tile-centre opt-in (C0/4F90 BIT #01).
        r[FV_OBJ_SNAP_FLAGS + idx] = script[((ip + 1) & 0xFFFF)];
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      case FOP_SET_PLAYER_CONTROL:                        // C0/3C05 -- the control-lock flag $011F
        // 3C0B STA $1F with A 8-bit: one byte (a 16-bit store would spill into $0120, which C0/8840 tests to gate
        // the player collision). The operand is stored as is (values 2/3/4 occur).
        r[FR_PLAYER_CONTROL] = script[((ip + 1) & 0xFFFF)];
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      default: return 0;
  }
  *out = h;
  return 1;
}

// 0x8B / 0x8C / 0x8D / 0x8E (C0/4B74, 4BC3, 4C27, 4C74) -- placement at a tile, at two locals' tile, at a raw pixel
// word, and the OAM priority byte. One body for the graded runner and the live VM (F11); ct_vm.c mirrors the C position
// and priority (vmPlaceOp).
int CtVmPlaceFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen;
  switch (op) {
      case FOP_PLACE_AT_TILE: {
        // C0/4B74: place at an absolute tile. Three bytes, always SEC. The sub-position literals are the engine's
        // placement convention: 4B81 LDA #80 / STA $1800,X (X = tile centre) and 4B93 LDA #FF / STA $1880,X (Y =
        // tile foot).
        int tx = script[((ip + 1) & 0xFFFF)];        // 4B74 INY / 4B76 LDA $7F2001,X
        r[MR_FIELD_OBJ_X + 1 + idx] = (uint8_t)tx;                    // 4B7C
        r[TMP_PLACE_TILE] = (uint8_t)tx;                  // 4B7F STA $D9  -- DP = $0100
        r[MR_FIELD_OBJ_X + idx] = 0x80;                           // 4B83
        int ty = script[((ip + 2) & 0xFFFF)];        // 4B86 INY / 4B88 LDA $7F2001,X
        r[MR_FIELD_OBJ_Y + 1 + idx] = (uint8_t)ty;                    // 4B8E
        r[TMP_PLACE_TILE + 1] = (uint8_t)ty;              // 4B91 STA $DA
        r[MR_FIELD_OBJ_Y + idx] = 0xFF;                           // 4B95
        // 4B98 LDA $0F80,X / 4B9B BPL ->4BBF: bit 7 gates the priority block; clear = $0C00/$0C01 are left alone.
        if (r[FV_OBJ_PRIO_MODE + idx] & 0x80) {
          // 4B9D LDX $D9 is 16-bit (the runner's REP #10 at C0/5A9E stays in force), so it loads tileY*256 + tileX.
          ctVmTileAttr(r, idx, (tx | (ty << 8)) & 0xFFFF);   // 4B9F-4BBD, shared with op 0x8D
        }
        // 4BBF `TYX` with Y = ip+2 (both INYs ran) / 4BC0 INX / 4BC1 SEC.
        h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_PLACE_AT_TILE_LOCAL: {
        // C0/4BC3: op 0x8B's indirect twin: both operands index the scene-local array $7F0200 (stride 2; 4BCE ASL A is
        // 16-bit), with its own copy of the tile-attribute block (4C03-4C22: ctVmTileAttr). Three bytes, SEC. It does
        // not write $1800,X; $1880,X still gets $FF. field_op8c_place_from_vars.md.
        int vxi = script[((ip + 1) & 0xFFFF)];       // 4BC3 INY / 4BC5
        int tx = r[FV_LOCAL_VARS + ((vxi * 2) & 0xFFFF)];       // 4BCE ASL (16-bit) / 4BD2
        r[MR_FIELD_OBJ_X + 1 + idx] = (uint8_t)tx;                    // 4BD8
        r[TMP_PLACE_TILE] = (uint8_t)tx;                  // 4BDB STA $D9
        int vyi = script[((ip + 2) & 0xFFFF)];       // 4BDD INY / 4BDF
        int ty = r[FV_LOCAL_VARS + ((vyi * 2) & 0xFFFF)];       // 4BE8 ASL (16-bit) / 4BEC
        r[MR_FIELD_OBJ_Y + 1 + idx] = (uint8_t)ty;                    // 4BF2
        r[TMP_PLACE_TILE + 1] = (uint8_t)ty;              // 4BF5 STA $DA
        r[MR_FIELD_OBJ_Y + idx] = 0xFF;                           // 4BF7/4BF9 -- Y sub-position only
        if (r[FV_OBJ_PRIO_MODE + idx] & 0x80) {                     // 4BFC / 4BFF BPL ->4C23
          ctVmTileAttr(r, idx, (tx | (ty << 8)) & 0xFFFF);   // 4C01 LDX $D9 (16-bit) / 4C03-4C22
        }
        h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;   // 4C23 TYX / INX / SEC
      }
      case FOP_SET_SPRITE_PRIORITY: {
        // C0/4C74: set the priority / OAM-group byte $0F80,X. Two bytes; both arms end TYX / INX / SEC (4CB3, 4CD1):
        // ip+2, SEC. This writes the bit 7 that op 0x8B and C0/ACFD gate their tile-property blocks on. The operand is
        // stored as is, before the test.
        int v = script[((ip + 1) & 0xFFFF)];        // 4C74 INY / 4C75 TYX / 4C76 LDA $7F2001,X
        r[FV_OBJ_PRIO_MODE + idx] = (uint8_t)v;                    // 4C7C STA $0F80,X
        if (v & 0x80) {                                  // 4C7F `89 80` BIT #80 (immediate) / 4C81 BEQ ->4CB7
          // 4C83-4C8A builds the cell in the accumulator: LDA $1881,X (tile Y), XBA, then an 8-bit LDA $1801,X fills
          // the low byte and TAX moves all 16 bits: tileY*256 + tileX, unmasked.
          int cell = (r[MR_FIELD_OBJ_X + 1 + idx] | (r[MR_FIELD_OBJ_Y + 1 + idx] << 8)) & 0xFFFF;
          // Both reads are long,X, which crosses the bank boundary; r[] is one flat image.
          int a1 = ((r[FR_TILE_PROP1 + cell] & 0x40) >> 2) | 0x20;   // 4C8B/4C8F/4C91/4C92/4C93
          r[TMP_PLACE_PRIO_HIGH] = (uint8_t)a1;               // 4C95 STA $D9 -- DP = $0100
          int a2 = ((r[FR_TILE_PROP2 + cell] & 0x40) >> 2) | 0x20;   // 4C97..4C9F
          // Crossed, as in op 0x8B: the $7E7040 plane feeds $0C00 and $7E7000 feeds $0C01 (C0/ACFD assigns them the
          // other way).
          r[FV_OBJ_PRIO + idx] = (uint8_t)a2;                      // 4CA1 LDX $6D / 4CA3 STA $0C00,X
          r[FV_OBJ_PRIO + 1 + idx] = (uint8_t)a1;                      // 4CA6 LDA $D9 / 4CA8 STA $0C01,X
        } else {
          // 4CB7: fixed priority packed into the operand's nibbles, the law of C0/ADD7 (CtBuildVelocityPriority's
          // bit-7-clear arm).
          r[TMP_PRIO_MODE] = (uint8_t)v;                 // 4CB7 STA $D9 (A still holds the operand)
          r[FV_OBJ_PRIO + 1 + idx] = (uint8_t)(v & 0x30);         // 4CB9 AND #30 / 4CBB STA $0C01,X
          // 4CC0-4CC3: four 8-bit ASL A put bits 0-1 of the operand into bits 4-5.
          r[FV_OBJ_PRIO + idx] = (uint8_t)((v << 4) & 0x30);  // 4CC4 AND #30 / 4CC6 STA $0C00,X
        }
        // Both arms then clear the cached anim frame ($0F01 = $FF, the "no frame" marker C0/A8F5 also writes) and its
        // timer: 4CAB/4CAD + 4CB0, or 4CC9/4CCB + 4CCE.
        r[FV_OBJ_FRAME + idx] = 0xFF;
        r[FV_OBJ_ANIM_TIMER + idx] = 0x00;
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_PLACE_AT_POS: {
        // C0/4C27: place at an absolute pixel position. Five bytes; both coordinates are 16-bit reads (4C2B from ip+1 ->
        // 4C31 STA $1800,X; 4C37 from ip+3 -> 4C3D STA $1880,X): the low byte the sub-tile offset, the high byte the
        // tile. events.md.
        int px = script[((ip + 1) & 0xFFFF)] | (script[((ip + 2) & 0xFFFF)] << 8);
        r[MR_FIELD_OBJ_X + idx] = (uint8_t)px; r[MR_FIELD_OBJ_X + 1 + idx] = (uint8_t)(px >> 8);      // 4C31
        int py = script[((ip + 3) & 0xFFFF)] | (script[((ip + 4) & 0xFFFF)] << 8);
        r[MR_FIELD_OBJ_Y + idx] = (uint8_t)py; r[MR_FIELD_OBJ_Y + 1 + idx] = (uint8_t)(py >> 8);      // 4C3D
        // 4C42 LDA $0F80,X / BPL ->4C6F: the same bit-7 gate as op 0x8B, on the object's current tile (4C47-4C4E
        // LDA $1881,X / XBA / LDA $1801,X / TAX), the one just written.
        if (r[FV_OBJ_PRIO_MODE + idx] & 0x80)
          ctVmTileAttr(r, idx, (r[MR_FIELD_OBJ_X + 1 + idx] | (r[MR_FIELD_OBJ_Y + 1 + idx] << 8)) & 0xFFFF);
        // 4C6F `TYX` with Y = ip+3 (three INYs ran) / INX / INX / SEC.
        h.ip = (ip + 5) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      default: return 0;
  }
  *out = h;
  return 1;
}

// 0x4E / 0x4F / 0x65 / 0x66 (C0/6846, C0/68A5, C0/6B76 / 6BA4) -- the plain WRAM writes: the inline blob copy, the local
// variable = immediate, and the global flag page's set / clear bit. One body for the graded runner and the live VM (F11).
int CtVmWramOpFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen; (void)idx;
  switch (op) {
      case FOP_COPY_BYTES: {
        // C0/6846: copy an inline script blob to WRAM: `4E <dst16> <dstbank> <len16> <data...>`; 6872 MVN $7F,$7F, or
        // 6897 MVN $7E,$7F when the bank operand is $7E. The count is len - 3 (685F-6864) and MVN moves count+1; the
        // returned IP is ip+6+count. events.md.
        int dst = script[(ip + 1) & 0xFFFF] | (script[(ip + 2) & 0xFFFF] << 8);  // 684A
        int bank = script[(ip + 3) & 0xFFFF];                  // 6853 / 6857 CMP #7E
        int len4E = script[(ip + 4) & 0xFFFF] | (script[(ip + 5) & 0xFFFF] << 8); // 685E
        int cnt = (len4E - 3) & 0xFFFF;                               // 6862-6864 DEC A x3, 16-bit
        PUT16(r, TMP_RUN_LAST_BYTE, cnt);                             // 6865 STA $C1 (16-bit)
        // 6869 TXA / CLC / ADC #2001: the source is the script itself at $7F:2001 + ip + 6 (`script` is that page)
        int dbase = (bank == 0x7E) ? 0x00000 : 0x10000;               // the only difference: MVN's
        for (int k = 0; k <= cnt; k++)                                //   destination bank byte
          r[dbase + ((dst + k) & 0xFFFF)] = script[(ip + 6 + k) & 0xFFFF];
        h.ip = (ip + 6 + cnt + 1) & 0xFFFF; h.carry = 1; h.ok = 1; break;   // 6876-687B / 687E SEC
      }
      case FOP_LOCAL_SET_BYTE: {
        // C0/68A5: local variable = immediate. Three bytes: the value first (ip+1), the index second (ip+2). The index
        // is doubled (68B7 ASL A, stride 2), and the store is 8-bit (SEP #20 at 68B9).
        int v = script[(ip + 1) & 0xFFFF];          // 68A7
        r[TMP_VAR_VALUE] = (uint8_t)v;                     // 68AB STA $D9
        int vi = script[(ip + 2) & 0xFFFF];         // 68AE
        r[FV_LOCAL_VARS + ((vi * 2) & 0xFFFF)] = (uint8_t)v;     // 68BD STA $7F0200,X
        h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_GLOBAL_SET_BIT: case FOP_GLOBAL_CLEAR_BIT: {
        // C0/6B76 (0x65) and C0/6BA4 (0x66): set / clear a bit in the global flag page. Three bytes: the mask is
        // C0:$FF20 / $FF28 [operand1 & $0F], the page bit 7 of operand 1 (6B88-6B95), the byte $7F0000 + page*256 +
        // operand2. A low nibble >= 8 reads past each table's eight masks, as in the ROM (both read from `rom`).
        // events.md.
        int o1 = script[(ip + 1) & 0xFFFF];         // 6B7A
        r[TMP_BIT_OPERAND] = (uint8_t)o1;                  // 6B7E STA $DB
        int mt = (op == FOP_GLOBAL_SET_BIT) ? 0xFF20 : 0xFF28;  // 6B83 / 6BB1 LDA $FFxx,X
        int m = ctVmBitMask(rom, romLen, mt + (o1 & 0x0F));
        r[TMP_VAR_VALUE] = (uint8_t)m;                     // 6B86 STA $D9
        int a = 0x10000 + ((((o1 >> 7) & 1) << 8) | script[(ip + 2) & 0xFFFF]);
        r[a] = (uint8_t)(op == FOP_GLOBAL_SET_BIT ? (r[a] | m) : (r[a] & m));  // 6B9A ORA / 6BC8 AND
        h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      default: return 0;
  }
  *out = h;
  return 1;
}

// 0x19/0x1C/0x1A (C0/653B / 654E / 6568) -- the op-result word $7F0A80,X and the case on it.
int CtVmResultFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen; (void)idx;
  switch (op) {
      case FOP_RESULT_FROM_LOCAL: case FOP_RESULT_FROM_GLOBAL: {
        // C0/653B (0x19) and C0/654E (0x1C): load this object's result word $7F0A80,X (the join C0/655C; the store at
        // 655E is 16-bit). 0x19: a local index, the whole word (6548, stride 2); 0x1C: a 16-bit index used raw against
        // $7F0000, three bytes. events.md.
        int val;
        if (op == FOP_RESULT_FROM_LOCAL) {
          int vi = script[ip + 1];       // 653D
          int a = FV_LOCAL_VARS + ((vi * 2) & 0xFFFF);     // 6546 ASL A
          val = r[a] | (r[a + 1] << 8);                    // 6548, 16-bit
          h.ip = (ip + 2) & 0xFFFF;                        // Y = ip+1 at 6564 TYX / 6565 INX
        } else {
          int gi = script[ip + 1] | (script[ip + 2] << 8);
          val = r[B7_IMAGE(gi & 0xFFFF)] | (r[B7_IMAGE((gi + 1) & 0xFFFF)] << 8);       // 6558
          h.ip = (ip + 3) & 0xFFFF;                        // 6556's extra INY
        }
        r[FV_OBJ_RESULT + idx] = (uint8_t)val;                   // 655E STA $7F0A80,X (16-bit)
        r[FV_OBJ_RESULT + 1 + idx] = (uint8_t)(val >> 8);
        h.carry = 1; h.ok = 1; break;
      }
      case FOP_IF_RESULT_EQUALS: {
        // C0/6568: branch on the result word. Three bytes, SEC on both exits. 6570 CMP $7F2001,X / 6574 BNE ->657A
        // takes the displacement when the result does not match and falls through to ip+3 when it does. The compare is
        // 8-bit. The branch base is ip+2, the displacement's own address, as in ops 0x10/0x11.
        int got = r[FV_OBJ_RESULT + idx];                        // 656A
        if (got == script[ip + 1]) {     // 6570 -- equal falls through
          h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;   // 6576 INX / INX / SEC
        }
        int d = script[ip + 2];          // 657B
        PUT16(r, TMP_JUMP_DISTANCE, d);   // 6584 STA $D9 -- 16-bit, so $01DA
        h.ip = (ip + 2 + d) & 0xFFFF;                      // 6586-658A TXA / CLC / ADC $D9 / TAX
        h.carry = 1; h.ok = 1; break;                      //   is zeroed
      }
      default: return 0;
  }
  *out = h;
  return 1;
}

// 0x20/0x21/0x22/0x23/0x24 (C0/658F / 65AA / 65EB / 65F8 / 661F) -- the lead's char id, an object's tile pair and an
// object's facing into locals.
int CtVmObjQueryFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen; (void)idx;
  switch (op) {
      case FOP_GET_OBJECT_TILE: case FOP_GET_PARTY_TILE: {
        // C0/65AA and C0/65EB: read an object's tile pair into two scene variables. 0x22 names the object by party
        // slot and BRAs into 0x21's body at 65B2; both are four bytes. LDA $97,X indexes by the operand as is (no
        // ASL), unlike the stride-2 $7F0200 accesses here.
        int o = (op == FOP_GET_OBJECT_TILE) ? script[((ip + 1) & 0xFFFF)]
                             : ctVmPartySlotTarget(r, script[((ip + 1) & 0xFFFF)]);   // 65F4
        r[TMP_VAR_VALUE] = r[MR_FIELD_OBJ_X + 1 + o];                     // 65B3 / 65B6 (8-bit; $01DA untouched)
        r[TMP_VAR_VALUE_Y] = r[MR_FIELD_OBJ_Y + 1 + o];                   // 65B8 / 65BB (8-bit; $01DC untouched)
        int vx = script[((ip + 2) & 0xFFFF)];            // 65BF
        int vy = script[((ip + 3) & 0xFFFF)];            // 65D4
        // Both bytes are loaded before either is stored, X first, so if vx == vy the Y byte survives.
        r[FV_LOCAL_VARS + ((vx * 2) & 0xFFFF)] = r[TMP_VAR_VALUE];   // 65C8 ASL (16-bit) / 65CE
        r[FV_LOCAL_VARS + ((vy * 2) & 0xFFFF)] = r[TMP_VAR_VALUE_Y];   // 65DD ASL (16-bit) / 65E3
        h.ip = (ip + 4) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_GET_LEAD_CHARACTER: {
        // C0/658F -- copy the party byte $7E2980 into a scene variable. The family's only reader of
        // $2980, and its only member with no per-object indexing at all.
        int v = script[ip + 1];             // 6591
        r[FV_LOCAL_VARS + ((v * 2) & 0xFFFF)] = r[BR_PARTY_CHAR_ID];          // 659A ASL (16-bit) / 659E / 65A2
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_GET_OBJECT_FACING: case FOP_GET_PARTY_FACING: {
        // C0/65F8 and C0/661F -- read an object's facing into a scene variable. Same split as
        // 0x21/0x22: 0x24 names the object by party slot and BRAs into 0x23's body at 6600.
        int o = (op == FOP_GET_OBJECT_FACING) ? script[ip + 1]
                             : ctVmPartySlotTarget(r, script[ip + 1]);   // 6628
        r[TMP_VAR_VALUE] = r[FV_OBJ_FACING + o];                     // 6601 / 6604
        int vf = script[ip + 2];            // 6608
        r[FV_LOCAL_VARS + ((vf * 2) & 0xFFFF)] = r[TMP_VAR_VALUE];   // 6611 ASL (16-bit) / 6617
        h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      default: return 0;
  }
  *out = h;
  return 1;
}

// 0x10/0x11 (C0/62B5 / 62CB) -- the relative jumps; 0x12-0x16 (C0/62DE / 6313 / 6361 / 63A4 / 63E6) -- the compare and
// branch ops on locals and globals; 0x18 (C0/6442) -- the storyline branch. One body for the graded runner and the live
// VM's two runners (step and the init pass): disasm/notes/live_vm_op_gaps.md "The jump and compare family".
int CtVmJumpCmpFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen; (void)idx;
  switch (op) {
      case FOP_JUMP_FORWARD: {
        // C0/62B5: jump forward: 62C2 TXA takes X = ip+1 (the operand's own address) and 62C4 ADC $D9 adds the operand,
        // so the target is ip + 1 + operand; SEC. events.md.
        int d = script[(ip + 1) & 0xFFFF];
        // 62C0 STA $D9 is 16-bit (62BB REP #20): $01D9 and $01DA, the high byte already cleared by 62BD AND #00FF.
        PUT16(r, TMP_JUMP_DISTANCE, d);
        h.ip = (ip + 1 + d) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_JUMP_BACK: {
        // C0/62CB: jump backward: op 0x10 with SBC for ADC; 62DC BRA ->62C6 reuses op 0x10's tail.
        //   62D8 8A TXA / 62D9 38 SEC / 62DA E5 D9 SBC $D9   -> target = ip + 1 - operand
        int d = script[(ip + 1) & 0xFFFF];
        PUT16(r, TMP_JUMP_DISTANCE, d);   // 62D6, 16-bit as above
        h.ip = (ip + 1 - d) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_IF_LOCAL_BYTE: {
        // C0/62DE: branch on a scene-local variable. Five bytes: var, comparand, mode, disp. 62E9 ASL A / 62ED LDA
        // $7F0200,X: stride 2.
        int v = script[(ip + 1) & 0xFFFF];
        r[TMP_CMP_LEFT] = r[FV_LOCAL_VARS + ((v * 2) & 0xFFFF)];   // 62F1 STA $D9 (8-bit)
        r[TMP_CMP_RIGHT] = script[(ip + 2) & 0xFFFF];   // 62F5 / 62F9 STA $DB
        int mode = script[(ip + 3) & 0xFFFF];      // 62FC
        // 6301 STX $C3 (X = ip+4) is 16-bit (SEP #10 comes at 6304): $01C3 and $01C4.
        PUT16(r, TMP_JUMP_IP, ip + 4);
        // 6303 ASL A is 8-bit and 6307 JSR ($6467,X) has sixteen entries, so a mode >= $10 dispatches past the
        // table. That target is not derived, so the port traps.
        if (mode >= 0x10) { h.ip = ip; h.carry = 0; h.ok = 0; break; }
        if (ctVmCompare(r, mode)) { h.ip = (ip + 5) & 0xFFFF; h.carry = 1; h.ok = 1; break; }  // 630C-6312
        { int base = (ip + 4) & 0xFFFF, disp = script[base];                 // C0/6349: the branch taken
          PUT16(r, TMP_JUMP_DISTANCE, disp); h.ip = (base + disp) & 0xFFFF; h.carry = 1; h.ok = 1; }   // 630A BCS ->6349
        break;
      }
      case FOP_IF_LOCAL_WORD: {
        // C0/6313: op 0x12 with wider operands. Six bytes: [var][immLo][immHi][mode][disp]. It lacks op 0x12's SEP #20
        // at 62EB (its only one is at 6330), so the local read, its $D9 spill, the script fetch and its $DB spill are
        // all 16-bit, which makes operand 2 a two-byte immediate.
        int v = script[(ip + 1) & 0xFFFF];         // 6315 (8-bit) / 631E ASL / 631F TAX
        { int a = FV_LOCAL_VARS + ((v * 2) & 0xFFFF);
          r[TMP_CMP_LEFT] = r[a]; r[TMP_CMP_LEFT + 1] = r[a + 1]; }   // 6320 / 6324 STA $D9 (16-bit)
        r[TMP_CMP_RIGHT] = script[(ip + 2) & 0xFFFF];   // 6328 / 632C STA $DB (16-bit): two
        r[TMP_CMP_RIGHT + 1] = script[(ip + 3) & 0xFFFF];   //   script bytes
        int mode = script[(ip + 4) & 0xFFFF];      // 6332, after 6330 SEP #20
        // 6337 STX $C3 with X = ip+5, still 16-bit (SEP #10 at 633A): the displacement is one byte further out than
        // in the siblings.
        PUT16(r, TMP_JUMP_IP, ip + 5);
        // The off-table bound is 8: 633D JSR ($6477,X) starts at entry 8 of the C0/6467 table, and what follows its
        // last entry is handler code ($6487: A5 D9).
        if (mode >= 0x08) { h.ip = ip; h.carry = 0; h.ok = 0; break; }
        if (ctVmCompare(r, 8 | mode)) { h.ip = (ip + 6) & 0xFFFF; h.carry = 1; h.ok = 1; break; }
        { int base = (ip + 5) & 0xFFFF, disp = script[base];                 // C0/6349: the branch taken
          PUT16(r, TMP_JUMP_DISTANCE, disp); h.ip = (base + disp) & 0xFFFF; h.carry = 1; h.ok = 1; }   // 6340 BCS ->6349
        break;
      }
      case FOP_IF_LOCALS_BYTE: {
        // C0/6361: op 0x12 with the right operand a second local. Five bytes: [var1][var2][mode][disp]. Both SEP #20
        // are present (636E, 6383), so the reads and spills are 8-bit and $01DA/$01DC are untouched.
        int v1 = script[(ip + 1) & 0xFFFF];        // 6363 / 636C ASL / 636D TAX
        r[TMP_CMP_LEFT] = r[FV_LOCAL_VARS + ((v1 * 2) & 0xFFFF)];   // 6370 / 6374 STA $D9 (8-bit)
        int v2 = script[(ip + 2) & 0xFFFF];        // 6378 / 6381 ASL / 6382 TAX
        r[TMP_CMP_RIGHT] = r[FV_LOCAL_VARS + ((v2 * 2) & 0xFFFF)];   // 6385 / 6389 STA $DB (8-bit)
        int mode = script[(ip + 3) & 0xFFFF];      // 638D
        PUT16(r, TMP_JUMP_IP, ip + 4);   // 6392 STX $C3
        // Dispatched from the table base C0/6467, so the bound is $10 (as 0x12/0x16; 0x13/0x15 use 8).
        if (mode >= 0x10) { h.ip = ip; h.carry = 0; h.ok = 0; break; }
        if (ctVmCompare(r, mode)) { h.ip = (ip + 5) & 0xFFFF; h.carry = 1; h.ok = 1; break; }
        { int base = (ip + 4) & 0xFFFF, disp = script[base];                 // C0/6349: the branch taken
          PUT16(r, TMP_JUMP_DISTANCE, disp); h.ip = (base + disp) & 0xFFFF; h.carry = 1; h.ok = 1; }   // 639B BCS ->6349
        break;
      }
      case FOP_IF_LOCALS_WORD: {
        // C0/63A4: both operands are local words. Five bytes: [var1][var2][mode][disp]. Its only SEP #20 is at 63CA,
        // after both reads, so all four accesses are 16-bit.
        int v1 = script[(ip + 1) & 0xFFFF];        // 63A6 -- 8-bit, the REP #20 is at 63AA
        { int a = FV_LOCAL_VARS + ((v1 * 2) & 0xFFFF);
          r[TMP_CMP_LEFT] = r[a]; r[TMP_CMP_LEFT + 1] = r[a + 1]; }   // 63B1 / 63B5 STA $D9 (16-bit)
        // 63B9's 16-bit LDA reads script[ip+2] and [ip+3], but 63BD AND #00FF drops the upper one: the index is one
        // byte.
        int v2 = script[(ip + 2) & 0xFFFF];
        { int a = FV_LOCAL_VARS + ((v2 * 2) & 0xFFFF);
          r[TMP_CMP_RIGHT] = r[a]; r[TMP_CMP_RIGHT + 1] = r[a + 1]; }   // 63C2 / 63C6 STA $DB (16-bit)
        int mode = script[(ip + 3) & 0xFFFF];      // 63CC, after 63CA SEP #20
        PUT16(r, TMP_JUMP_IP, ip + 4);   // 63D1 STX $C3
        if (mode >= 0x08) { h.ip = ip; h.carry = 0; h.ok = 0; break; }         // the 16-bit half again
        if (ctVmCompare(r, 8 | mode)) { h.ip = (ip + 5) & 0xFFFF; h.carry = 1; h.ok = 1; break; }
        { int base = (ip + 4) & 0xFFFF, disp = script[base];                 // C0/6349: the branch taken
          PUT16(r, TMP_JUMP_DISTANCE, disp); h.ip = (base + disp) & 0xFFFF; h.carry = 1; h.ok = 1; }   // 63DA BCC ->63DF / 63DC BRL ->6349
        break;
      }
      case FOP_IF_GLOBAL_BYTE: {
        // C0/63E6: branch on a global (storyline) byte. Five bytes: index, comparand, mode byte, disp. The mode byte's
        // bit 7 selects the high page and is masked off before dispatch (63FC arm only).
        int li = script[(ip + 1) & 0xFFFF];
        r[TMP_STORY_BYTE_INDEX] = (uint8_t)li;            // 63EC STA $D9 -- overwritten at 6410/6427
        r[TMP_CMP_RIGHT] = script[(ip + 2) & 0xFFFF];   // 63EF / 63F3 STA $DB
        int mb = script[(ip + 3) & 0xFFFF];        // 63F6 / 63FA BPL ->6418
        PUT16(r, TMP_JUMP_IP, ip + 4);   // 63FD / 6419 STX $C3
        int mode = (mb & 0x80) ? (mb & 0x7F) : mb;        // 63FF AND #7F, on the bit-7 arm only
        r[TMP_CMP_MODE] = (uint8_t)mode;                  // 6401 / 641B STA $DD
        int g = (mb & 0x80) ? ((li | 0x0100) & 0xFFFF) : li;   // 640A ORA #0100
        r[TMP_CMP_LEFT] = r[B7_IMAGE(g)];                 // 6410 / 6427 LDA $7F0000,X / 642B STA $D9
        if (mode >= 0x10) { h.ip = ip; h.carry = 0; h.ok = 0; break; }   // same off-table case
        if (ctVmCompare(r, mode)) { h.ip = (ip + 5) & 0xFFFF; h.carry = 1; h.ok = 1; break; }  // 643B-6441
        { int base = (ip + 4) & 0xFFFF, disp = script[base];                 // C0/6349: the branch taken
          PUT16(r, TMP_JUMP_DISTANCE, disp); h.ip = (base + disp) & 0xFFFF; h.carry = 1; h.ok = 1; }   // 6436 BCC ->643B / 6438 BRL ->6349
        break;
      }
      case FOP_IF_STORY_BELOW: {
        // C0/6442: branch on the storyline byte ($7F0000). Three bytes, SEC on both exits; op 0x1A's twin: 6448 CMP
        // $7F2001,X / 644C BCS ->6452 takes the displacement when storyline >= operand and falls through to ip+3 when
        // it is less. The branch base is ip+2.
        if (r[B7_IMAGE(B7_STORYLINE)] < script[(ip + 1) & 0xFFFF]) {   // 644C BCS not taken
          h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;      // 644E INX / INX / SEC
        }
        int d = script[(ip + 2) & 0xFFFF];                      // 6453
        PUT16(r, TMP_JUMP_DISTANCE, d);   // 645C STA $D9 -- 16-bit
        h.ip = (ip + 2 + d) & 0xFFFF; h.carry = 1; h.ok = 1; break;    // 645E-6462
      }
      default: return 0;
  }
  *out = h;
  return 1;
}

// 0x27/0x28 (C0/662C / 6655) -- branch on an object's activation latch / on its screen box.
int CtVmObjBranchFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen; (void)idx;
  switch (op) {
      case FOP_IF_OBJECT_ACTIVE: {
        // C0/662C -- skip if the object is inactive. The active arm writes nothing at all.
        int o = script[ip + 1];             // 6630
        if (r[FV_OBJ_ACTIVE + o] != 0) {                             // 6635 / 6638 BEQ
          h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;    // 663A TYX / INX / INX
        }
        // The branch base is ip+2, the displacement's own offset (663F/6640 TYX / INX with Y = ip+1); op 0x2D has
        // no INX and bases at ip+1.
        int d = script[ip + 2];             // 6641
        PUT16(r, TMP_JUMP_DISTANCE, d);   // 664A STA $D9 -- 16-bit
        h.ip = (ip + 2 + d) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_IF_OBJECT_IN_VIEW: {
        // C0/6655: skip unless the object is inside a box around the camera. The camera halves are read 8-bit and
        // shifted right once, so the box is in half-tiles.
        int o = script[ip + 1];             // 6659
        r[TMP_VIEW_LEFT] = (uint8_t)(r[FR_CAM_LEFT] >> 1);         // 665E / 6661 LSR (8-bit) / 6662
        r[TMP_VIEW_TOP] = (uint8_t)(r[FR_CAM_TOP] >> 1);          // 6664 / 6667 / 6668
        int dx = (r[MR_FIELD_OBJ_X + 1 + o] - r[TMP_VIEW_LEFT]) & 0xFF;   // 666A / 666D SEC / 666E SBC
        int dy = (r[MR_FIELD_OBJ_Y + 1 + o] - r[TMP_VIEW_TOP]) & 0xFF;    // 667A / 667D SEC / 667E SBC
        // Six separate branches, all landing on 668F: dx==0, dx==1, dx>=$0E, dy==0, dy==1, dy>=$0D.
        // So the box is dx in [2,$0D] and dy in [2,$0C], one smaller on the Y axis.
        if (dx >= 0x02 && dx <= 0x0D && dy >= 0x02 && dy <= 0x0C) {
          h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;    // 668A TYX / INX / INX
        }
        int d = script[ip + 2];             // 6691
        PUT16(r, TMP_JUMP_DISTANCE, d);   // 669A (16-bit)
        h.ip = (ip + 2 + d) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      default: return 0;
  }
  *out = h;
  return 1;
}

// 0x30/0x31/0x34-0x39/0x3B/0x3C/0x3F-0x44/0x47 (C0/66B2..6788) -- the pad branches and the drain deadline.
int CtVmPadBranchFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen; (void)idx;
  switch (op) {
      case FOP_IF_ANY_INPUT_HELD: {
        // C0/66A5 -- skip if nothing is held. $00F8 is the button latch and $00F9 the direction
        // latch; either one non-zero falls through, and only both-zero branches.
        if (r[BR_JOYPAD_HELD_WORD] != 0 || r[BR_JOYPAD_HELD_WORD + 1] != 0) {               // 66A6/66A9 BNE, 66AB/66AE BEQ
          h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;    // 6701 INY / TYX
        }
        // The base is ip+1: C0/66D0 is a bare TYX with no INX (ops 0x27/0x28 do TYX / INX), which also makes this
        // op two bytes where they are three.
        int d = script[((ip + 1) & 0xFFFF)];             // 66D1
        PUT16(r, TMP_JUMP_DISTANCE, d);   // 66DA (16-bit)
        h.ip = (ip + 1 + d) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_IF_DASH_HELD: case FOP_IF_CONFIRM_HELD: case FOP_IF_A_HELD: case FOP_IF_B_HELD: case FOP_IF_X_HELD:
      case FOP_IF_Y_HELD: case FOP_IF_L_HELD: case FOP_IF_R_HELD:
      case FOP_IF_DASH_PRESSED: case FOP_IF_CONFIRM_PRESSED: case FOP_IF_A_PRESSED: case FOP_IF_B_PRESSED: case FOP_IF_X_PRESSED:
      case FOP_IF_Y_PRESSED: case FOP_IF_L_PRESSED: case FOP_IF_R_PRESSED:
      case FOP_SET_ANIM_DEADLINE: {
        // C0/66B2..6790: the button-branch family, each testing one bit of one byte: bit clear -> 66D0 jumps to
        // ip+1+disp (SEC), bit set -> 6701 / 6784 fall through to ip+2. Ops 0x30-0x39 read the live pad ($7E:00F2 /
        // $00F8), ops 0x3B-0x44 the latched edge ($0150 / $0151) and consume their bit (TRB). 0x47 (C0/6788) stores the
        // operand to $016B. events.md.
        if (op == FOP_SET_ANIM_DEADLINE) {
          r[FV_DRAIN_RASTER_DEADLINE] = script[ip + 1];               // 678A / 678E STA $6B
          h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;     // 6790 BRA ->6784
        }
        int src, bit, latched = (op >= FOP_IF_DASH_PRESSED);
        if (op == FOP_IF_DASH_HELD)      { src = 0x00F8; bit = 0x02; }  // 66B3 LDA $00F8 / BIT #02
        else if (op == FOP_IF_CONFIRM_HELD) { src = 0x00F8; bit = 0x80; }  // 66BD
        else if (op == FOP_IF_A_HELD) { src = 0x00F2; bit = 0x80; }   // 66C7
        else if (op == FOP_IF_B_HELD) { src = 0x00F2; bit = 0x08; }   // 66E6
        else if (op == FOP_IF_X_HELD) { src = 0x00F2; bit = 0x40; }   // 66F0
        else if (op == FOP_IF_Y_HELD) { src = 0x00F2; bit = 0x04; }   // 66FA
        else if (op == FOP_IF_L_HELD) { src = 0x00F2; bit = 0x20; }   // 6706
        else if (op == FOP_IF_R_HELD) { src = 0x00F2; bit = 0x10; }   // 6710
        else if (op == FOP_IF_DASH_PRESSED) { src = 0x0150; bit = 0x02; }  // 671A LDA $50 / AND #02
        else if (op == FOP_IF_CONFIRM_PRESSED) { src = 0x0150; bit = 0x80; }  // 6725
        else if (op == FOP_IF_A_PRESSED) { src = 0x0151; bit = 0x80; }  // 6733 LDA $51 / AND #80
        else if (op == FOP_IF_B_PRESSED) { src = 0x0151; bit = 0x08; }  // 6741
        else if (op == FOP_IF_X_PRESSED) { src = 0x0151; bit = 0x40; }  // 674F
        else if (op == FOP_IF_Y_PRESSED) { src = 0x0151; bit = 0x04; }  // 675D
        else if (op == FOP_IF_L_PRESSED) { src = 0x0151; bit = 0x20; }  // 676B
        else                 { src = 0x0151; bit = 0x10; }            // 6779 (0x44)
        if (r[src] & bit) {
          if (latched) r[src] = (uint8_t)(r[src] & ~bit);             // 6720/672E/673C/... TRB
          h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;     // 6701 INY / TYX / SEC
        }
        int disp = script[ip + 1];                  // 66D1 (X = ip+1 after TYX)
        PUT16(r, TMP_JUMP_DISTANCE, disp);   // 66DA STA $D9, 16-bit after
        h.ip = (ip + 1 + disp) & 0xFFFF; h.carry = 1; h.ok = 1; break;   // AND #00FF; 66DE ADC $D9
      }
      default: return 0;
  }
  *out = h;
  return 1;
}

// ---- The caption plane's consumers (disasm/notes/field_caption_plane.md) ----
// The host's VRAM, if it keeps one: a DMA the ROM fires into VRAM (word address, source bytes, byte count). NULL in
// hosts without one (the sweeps, --vm); the WRAM side of every routine below is the same either way.
CtVramSinkFn g_ctVramSink = NULL;
CtSramSinkFn g_ctSramSink = NULL;
static void vmVramDma(int word, const uint8_t* src, int bytes) { if (g_ctVramSink) g_ctVramSink(word, src, bytes); }

// C0/75A0 -- the caption buffer's fill: seven MVNs in a doubling ladder, 0x20 bytes from $D2:0000 into $7E:C800, then
// each block copied onto its own tail (0x20, 0x40, 0x80, 0x100, 0x200, 0x400) until $C800-$CFFF are covered. $D2:0000-001F
// is thirty-two zero bytes, so this is a 2048-byte zero fill, read from that source.
void CtVmBgWramMark(int lo, int hi, int known);
static void vmFill75A0(uint8_t* r, const uint8_t* rom, int romLen) {
  CtVmBgWramMark(FV_TILEMAP_STAGE, FV_TILEMAP_STAGE + 0x800, 0);                            // (the caption plane's: gBgKnownW)
  for (int q = 0; q < 0x800; q++)
    r[FV_TILEMAP_STAGE + q] = (rom && 0x120000 + (q & 0x1F) < romLen) ? MR(0x120000 + (q & 0x1F)) : 0;   // a dat-only live run has no ROM
}

// C0/27EB -- a caption line's VRAM address. X (the byte that ended the line) + 1 is the next line's start; the column is
// $0BE3's low five bits, the row $0BE4's low six (the 16-bit `LDA $0BE4` reads $0BE5 too, and `AND #003F` drops it).
static void vm27EB(uint8_t* r, int x) {
  x = (x + 1) & 0xFFFF;                                              // 27EB INX
  r[FV_CAPTION_CURSOR] = (uint8_t)x; r[FV_CAPTION_CURSOR + 1] = (uint8_t)(x >> 8);             // 27EC STX $0BE1
  int col = r[FV_CAPTION_COLUMN] & 0x1F;                                        // 27EF-27F4 (16-bit AND #001F)
  PUT16(r, TMP_CAPTION_COL, col);                                    // 27F7 STA $D9 (D = $0100, 16-bit)
  int va = (((r[FV_CAPTION_ROW] & 0x3F) << 5) + col + 0x7000) & 0xFFFF;      // 27F9-280A ASL x5 / ADC $D9 / ADC #7000
  r[FV_CAPTION_VRAM_ADDR] = (uint8_t)va; r[FV_CAPTION_VRAM_ADDR + 1] = (uint8_t)(va >> 8);           // 280B STA $0BE5
  int n = (0x40 - col - col) & 0xFFFF;                               // 280E-2815 #0040 - $D9 - $D9: the row's bytes
  r[FV_CAPTION_UPLOAD_LEN] = (uint8_t)n; r[FV_CAPTION_UPLOAD_LEN + 1] = (uint8_t)(n >> 8);             // 2817 STA $0BE7   from that column on
  r[FV_CAPTION_ROW] = (uint8_t)(r[FV_CAPTION_ROW] + 1);                              // 281C INC $0BE4 (8-bit)
  r[FR_NMI_TILEMAP_JOB] = (uint8_t)(r[FR_NMI_TILEMAP_JOB] | 0x20);                           // 281F LDA #20 / TSB $46: the NMI's EC77
}

// C0/274D, the main loop's C0/00B4 leg: the caption requests ops 0x2A/0x2B/0x32 leave in $0154 bits 2/3/4 (a line
// first, one line a frame; the clears wait for a frame without one). With none of them, bit 5 (a chest's box) takes
// C0/2758, which closes the box ($0129 = $0D) once the chest's tile $5D/$5E is outside the camera.
// disasm/notes/field_caption_plane.md sec. 2 and 8 trace both. Returns 1 when it ran an arm.
int CtVmCaption274D(uint8_t* r, const uint8_t* rom, int romLen) {
  uint8_t a = r[FR_SCRIPT_REQUEST_FLAGS];
  if (!(a & 0x1C)) {                                                 // 274F BIT #1C / BNE
    if (!(a & 0x20)) return 0;                                       // 2753 BIT #20 / BNE 2758 / RTS
    uint8_t tx = r[FR_CHEST_REQUEST_TILE], ty = r[FR_CHEST_REQUEST_TILE + 1];
    if ((r[FR_CAM_LEFT] >> 1) >= tx || (r[FR_CAM_RIGHT] >> 1) < tx ||           // 2758-2766
        (r[FR_CAM_TOP] >> 1) >= ty || (r[FR_CAM_BOTTOM] >> 1) < ty)             // 2768-2776
      r[MR_FIELD_TEXTBOX_STATE] = 0x0D;                                              // 2779 LDA #0D / STA $29
    return 1;
  }
  if (!(a & 0x10)) {                                                 // 277E BIT #10 / BNE 278F
    r[FR_NMI_TILEMAP_JOB] = (uint8_t)(r[FR_NMI_TILEMAP_JOB] | ((a & 0x0C) << 1));            // 2782 AND #0C / ASL / TSB $46
    vmFill75A0(r, rom, romLen);                                      // 2787 JSR C0/75A0
    r[FR_SCRIPT_REQUEST_FLAGS] = (uint8_t)(r[FR_SCRIPT_REQUEST_FLAGS] & ~0x0C);                        // 278A LDA #0C / TRB $54
    return 1;
  }
  CtVmBgWramMark(FV_TILEMAP_STAGE + 0x1000, FV_TILEMAP_STAGE + 0x1800, 0);                                 // (C0/278F's line: gBgKnownW)
  for (int k = 0; k < 0x40; k++)                                     // 2792-27A4: two MVNs of $20 from $D2:0000, the
    r[FV_TILEMAP_STAGE + 0x1000 + k] = (rom && 0x120000 + (k & 0x1F) < romLen) ? MR(0x120000 + (k & 0x1F)) : 0;   // second at Y = $D820
  int x = r[FV_CAPTION_CURSOR] | (r[FV_CAPTION_CURSOR + 1] << 8), w = FV_TILEMAP_STAGE + 0x1000;                  // 27AA-27B5 WMADD = $7E:D800, LDX $0BE1
  for (;;) {
    long at = ROM_CAPTION_TEXT + x;                                         // 27B8 LDA $FDA000,X (long,X: no bank wrap)
    uint8_t c = (rom && at < romLen) ? MR(at) : 0x80;               // (no ROM: no table -- the record ends here)
    if (c & 0x80) {                                                  // 27BC BMI 27E0
      r[FR_SCRIPT_REQUEST_FLAGS] = (uint8_t)(r[FR_SCRIPT_REQUEST_FLAGS] & ~0x10);                      // 27E0 LDA #10 / TRB $54
      vm27EB(r, x);                                                  // 27E4 JSR 27EB
      r[FV_CAPTION_ROW] = (uint8_t)(r[FV_CAPTION_ROW] + 1);                          // 27E7 INC $0BE4
      return 1;
    }
    if (c == 0x2F) { vm27EB(r, x); return 1; }                       // 27BE CMP #2F / BEQ 27EB (27EB's RTS is 274D's)
    uint8_t t = (c == 0x2E) ? 0x1B : (c == 0x20) ? 0x00 : (uint8_t)(c - 0x40);   // 27C2-27D3
    r[w & 0x1FFFF] = t; w++;                                         // 27D5 STA $2180
    r[w & 0x1FFFF] = 0x2C; w++;                                      // 27D8 LDA #2C / STA $2180
    x = (x + 1) & 0xFFFF;                                            // 27DD INX / BRA 27B8
  }
}

// The field NMI's caption arms, C0/EAD1-EB77, by $46's bits: EB46 (08: C0/7F5D, VRAM $7000 <- $7E:C800), EB5A (10:
// C0/7F58, VRAM $7400), EB6E (20: C0/EC77, VRAM $0BE5 <- $7E:D800). One arm per NMI; the 08/10 arms skip
// C0/EB79-EC13. Returns the arm (8, 0x10, 0x20) or 0. field_caption_plane.md.
int CtVmCaptionNmi(uint8_t* r) {
  uint8_t v = r[FR_NMI_TILEMAP_JOB];
  if (!v || v <= 4) return 0;                                        // EAD3 BNE / EAD8-EB31 the style arms
  if (v & 0x08) { vmVramDma(0x7000, r + FV_TILEMAP_STAGE, 0x800); r[FR_NMI_TILEMAP_JOB] = (uint8_t)(v & ~0x08); return 0x08; }
  if (v & 0x10) { vmVramDma(0x7400, r + FV_TILEMAP_STAGE, 0x800); r[FR_NMI_TILEMAP_JOB] = (uint8_t)(v & ~0x10); return 0x10; }
  if (v & 0x20) {
    int va = r[FV_CAPTION_VRAM_ADDR] | (r[FV_CAPTION_VRAM_ADDR + 1] << 8), n = r[FV_CAPTION_UPLOAD_LEN] | (r[FV_CAPTION_UPLOAD_LEN + 1] << 8);   // EC77 LDX $0BE5 / EC97 LDX $0BE7
    vmVramDma(va, r + FV_TILEMAP_STAGE + 0x1000, n ? n : 0x10000);                      // (DAS = 0 moves 64 KB; 27EB never leaves it 0)
    r[FR_NMI_TILEMAP_JOB] = (uint8_t)(v & ~0x20); return 0x20;
  }
  return 0;
}

// ============================================================================================================
// The field's BG tilemaps in VRAM: the entry's fill and the camera's edge streamer
// (disasm/notes/field_bg_tilemap.md sec. 7)
// ============================================================================================================
// The entry fills a 32x32 window at the camera (C0/75E9 / 78EC / 7CB5, DMA'd by C0/7F62); then each layer crossing an
// 8-pixel boundary gets one row or column built from the WRAM map and DMA'd at the next NMI into its own ring
// ($1D99-$1D9E), the map cells being the camera window's. D = $1D00 (`d`; DPG() is a name's place in it); the scratch and the $74-$F7 cells
// are listed in the note.
#define DPG(cell) ((cell) - MR_FIELD_WINDOW_PAGE)         // a named cell's place in the direct page $1D00
// The scratch of the builders (C0/7612 ..) and of C0/7F9A, by what it holds; the lead's step uses the same bytes (FR_PROBE_*).
enum {
  TMP_BUILD_META_COL     = 0x1D52,   // the metatile column: the chip column / 2 under the layer's mask (C0/7612's head)
  TMP_BUILD_META_ROW     = 0x1D54,   // the metatile row: the chip row / 2 under the mask
  TMP_BUILD_CHIP_COL     = 0x1D58,   // the first chip column (a column's: the column)
  TMP_BUILD_CHIP_ROW     = 0x1D5A,   // the chip row (a column's: the first)
  TMP_BUILD_METATILES    = 0x1D5C,   // the metatiles left to write (`DEC $5C`)
  TMP_BUILD_ROWS_LEFT    = 0x1D5E,   // the chip rows left of a whole tilemap, from 20 (C0/75F8, 7915, 7CCD)
  TMP_ADDR_ROW_WORDS     = 0x1D52,   // word: the tilemap row * 20 (C0/8145, 81A9, 81E0, 8220)
  TMP_ADDR_COL           = 0x1D62,   // word: the tilemap column, 0..3F (C0/813D, 81A1, 81D6, 8218)
  TMP_ADDR_ROW           = 0x1D64,   // word: the tilemap row (C0/81D9)
  TMP_ADDR_BYTES1        = 0x1D6C,   // word: the first run's bytes, words until they are doubled (C0/815F, 818A; 820A, 8215)
  TMP_ADDR_BYTES2        = 0x1D6E,   // word: the second run's (C0/8188, 819A, 8213)
  TMP_ADDR_BYTES3        = 0x1D6A,   // word: the third run's, 2 or 0 (C0/818F, 819E)
  TMP_ADDR_RUN3          = 0x1D5E,   // word: where the third run goes, from the tilemap's start (C0/8196)
};
static uint8_t* gBgW;                                    // $2180's cursor ($2181-$2183 = the buffer, bank $7E)
int g_ctVramMapDma = 0;                                  // 1 while the sink is handed tilemap words built from the WRAM map,
                                                         //   2 for the words of a column's DMA past what its builder wrote
// A word read from a cell OUTSIDE the layer's own map ($0BCB-$0BD5, under a mask that reaches further, $1D1E..) is
// whatever earlier rooms left in $7E:3000 there, not the cartridge's in the port's WRAM: such words go to the image
// marked (g_ctVramMapDma 2), one flag a buffer word. field_bg_tilemap.md.
static uint8_t gBgOut[FV_TILEMAP_STAGE_BYTES / 2];       // per word of $7E:C800-$DFFF
static uint8_t gBgCellOut;                               // the cell bgRec last read is outside the layer's map
// Which words of $7E:C800-$DFFF the port's WRAM holds as the cartridge's (one flag a word; a static, since a CtScene
// member would break every saved state): 1 where the last writer was one the port follows, 0 where it was not (a
// fight, a menu, the overworld, a stage, the caption plane's C0/75A0 / C0/278F). A column's DMA ships 32 words, more
// than its builder wrote: the rest are known exactly when this flag says so. field_bg_tilemap.md.
static uint8_t gBgKnownW[FV_TILEMAP_STAGE_BYTES / 2];
// A fight: the host forgets every word at the boot (fieldMapVouchForget) and keeps, at the ack, those the fight left as
// they were (the port's battle writes this RAM as the cartridge's does: CD/1052's fill, CD/107D's blocks).
// field_bg_tilemap.md.
static uint8_t gBgKnownFight[FV_TILEMAP_STAGE_BYTES / 2], gBgWramFight[FV_TILEMAP_STAGE_BYTES];
void CtVmBgKnownFightEnter(const uint8_t* r) { memcpy(gBgKnownFight, gBgKnownW, sizeof gBgKnownW); memcpy(gBgWramFight, r + FV_TILEMAP_STAGE, sizeof gBgWramFight); }
void CtVmBgKnownFightLeave(const uint8_t* r) {
  for (int i = 0; i < FV_TILEMAP_STAGE_BYTES / 2; i++)
    if (gBgKnownFight[i] && r[FV_TILEMAP_STAGE + i * 2] == gBgWramFight[i * 2] && r[FV_TILEMAP_STAGE + 1 + i * 2] == gBgWramFight[i * 2 + 1]) gBgKnownW[i] = 1;
  memset(gBgKnownFight, 0, sizeof gBgKnownFight);
}
void CtVmBgWramMark(int lo, int hi, int known) {                // bytes [lo, hi) of bank $7E: a word is marked known
  for (int a = FV_TILEMAP_STAGE; a < FV_TILEMAP_STAGE + FV_TILEMAP_STAGE_BYTES; a += 2) {                    //   when both its bytes are in the range, not known
    int in = a >= lo && a + 2 <= hi, touch = a + 2 > lo && a < hi;   //   when either is
    if (known ? in : touch) gBgKnownW[(a - FV_TILEMAP_STAGE) >> 1] = (uint8_t)(known != 0);
  }
}
// ...unless the host has seen every writer of that byte since a moment its WRAM was the cartridge's: one flag a byte of
// $7E:3000-$7FFF (the host fieldMapVouch*: a seed's whole image; the load's six character packets, which C0/6D2F
// decompresses to $7E:3000 one over the other before C0/A33B lays the map's own cells; the cells themselves -- and none
// after a fight, a menu, the overworld or a stage, which use that RAM for their own). All zero = no byte vouched for.
uint8_t g_ctMapVouch[FV_MAP_CELLS_BYTES];
static void bgPutW(const uint8_t* r, int a) {
  gBgOut[(gBgW - (r + FV_TILEMAP_STAGE)) >> 1] = gBgCellOut;
  gBgKnownW[(gBgW - (r + FV_TILEMAP_STAGE)) >> 1] = (uint8_t)!gBgCellOut;
  *gBgW++ = r[a]; *gBgW++ = r[a + 1];
}
// `bytes` of the buffer at $7E:<buf> to the VRAM word `word`, the marked words apart.
static void bgDma(const uint8_t* r, int word, int buf, int bytes) {
  const uint8_t* o = gBgOut + ((buf - FV_TILEMAP_STAGE) >> 1);
  for (int i = 0, n = bytes / 2; i < n; ) {
    int j = i + 1;
    while (j < n && o[j] == o[i]) j++;
    g_ctVramMapDma = o[i] ? 2 : 1;
    g_ctVramSink(word + i, r + buf + i * 2, (j - i) * 2);
    i = j;
  }
  g_ctVramMapDma = 1;
}
// A metatile's record: four words, TL TR BL BR. The cell is `$7E:3000,X` with X = row << 8 | col (XBA), the layer's
// plane +$00 / +$40 / +$80; BG1 and BG2 take a ninth bit from the plane at +$C0 (bit 0 / bit 1) and index $7E:B000,
// BG3 is eight bits (`AND #00FF`) into $7E:C000.
static int bgRec(const uint8_t* r, int L, int row, int col) {
  int X = ((row & 0xFF) << 8) | (col & 0xFF);
  gBgCellOut = (uint8_t)((col & 0xFF) >= r[FR_MAP_BG1_WIDTH + L * 4] || (row & 0xFF) >= r[FR_MAP_BG1_HEIGHT + L * 4]);
  if (gBgCellOut && X + 0xC0 < FV_MAP_CELLS_BYTES && g_ctMapVouch[X + L * 0x40] && (L == 2 || g_ctMapVouch[X + 0xC0])) gBgCellOut = 0;
  if (L == 0) return FR_BG12_METATILES + (((r[FR_TILE_PROP0 + X] & 1) << 8) | r[FR_MAP_BG1_CELLS + X]) * 8;
  if (L == 1) return FR_BG12_METATILES + ((((r[FR_TILE_PROP0 + X] >> 1) & 1) << 8) | r[FR_MAP_BG2_CELLS + X]) * 8;
  return FR_BG3_METATILES + r[FR_MAP_BG3_CELLS + X] * 8;
}
// C0/7612 (BG1) / C0/79CF (BG2) / C0/7D66 (BG3) -- one chip row: $5A the chip row, $58 the first chip column, $5C the
// metatiles, under the layer's masks ($1E,$1F / $20,$21 / $22,$23). From an odd column BG1 and BG2 end on the next
// metatile's RIGHT chip again (C0/76DB), BG3 goes on with all $5C metatiles (7DBB). field_bg_tilemap.md.
static void bgRow(uint8_t* r, int L) {
  uint8_t* d = r + MR_FIELD_WINDOW_PAGE;
  int mc = d[DPG(FR_MAP_MASK_X) + L * 2], mr = d[DPG(FR_MAP_MASK_Y) + L * 2];
  int bot = (d[DPG(TMP_BUILD_CHIP_ROW)] & 1) ? 4 : 0;
  d[DPG(TMP_BUILD_META_ROW)] = (uint8_t)((d[DPG(TMP_BUILD_CHIP_ROW)] >> 1) & mr);
  int odd = d[DPG(TMP_BUILD_CHIP_COL)] & 1;
  d[DPG(TMP_BUILD_META_COL)] = (uint8_t)((d[DPG(TMP_BUILD_CHIP_COL)] >> 1) & mc);
  if (odd) {
    bgPutW(r, bgRec(r, L, d[DPG(TMP_BUILD_META_ROW)], d[DPG(TMP_BUILD_META_COL)]) + bot + 2);
    if (L != 2) d[DPG(TMP_BUILD_METATILES)]--;                                           // 7690 / 7774 (BG3: none)
    d[DPG(TMP_BUILD_META_COL)] = (uint8_t)((d[DPG(TMP_BUILD_META_COL)] + 1) & mc);
  }
  for (;;) {
    int a = bgRec(r, L, d[DPG(TMP_BUILD_META_ROW)], d[DPG(TMP_BUILD_META_COL)]) + bot;
    bgPutW(r, a); bgPutW(r, a + 2);
    d[DPG(TMP_BUILD_META_COL)] = (uint8_t)((d[DPG(TMP_BUILD_META_COL)] + 1) & mc);
    if (--d[DPG(TMP_BUILD_METATILES)] == 0) break;
  }
  if (odd && L != 2) bgPutW(r, bgRec(r, L, d[DPG(TMP_BUILD_META_ROW)], d[DPG(TMP_BUILD_META_COL)]) + bot + 2);   // 76DB / 77BF
}
// C0/77E4 (BG1) / C0/7BA9 (BG2) / C0/7E60 (BG3) -- one chip column: $5A the first chip row, $58 the chip column, $5C
// the metatiles (top chip, bottom chip). From an odd row the first metatile's bottom chip comes first and all $5C
// metatiles follow (C0/787E `BRL ->77FE`): 2 x $5C + 1 words.
static void bgCol(uint8_t* r, int L) {
  uint8_t* d = r + MR_FIELD_WINDOW_PAGE;
  int mc = d[DPG(FR_MAP_MASK_X) + L * 2], mr = d[DPG(FR_MAP_MASK_Y) + L * 2];
  int right = (d[DPG(TMP_BUILD_CHIP_COL)] & 1) ? 2 : 0;
  d[DPG(TMP_BUILD_META_ROW)] = (uint8_t)((d[DPG(TMP_BUILD_CHIP_ROW)] >> 1) & mr);
  d[DPG(TMP_BUILD_META_COL)] = (uint8_t)((d[DPG(TMP_BUILD_CHIP_COL)] >> 1) & mc);
  if (d[DPG(TMP_BUILD_CHIP_ROW)] & 1) {
    bgPutW(r, bgRec(r, L, d[DPG(TMP_BUILD_META_ROW)], d[DPG(TMP_BUILD_META_COL)]) + 4 + right);
    d[DPG(TMP_BUILD_META_ROW)] = (uint8_t)((d[DPG(TMP_BUILD_META_ROW)] + 1) & mr);
  }
  for (;;) {
    int a = bgRec(r, L, d[DPG(TMP_BUILD_META_ROW)], d[DPG(TMP_BUILD_META_COL)]) + right;
    bgPutW(r, a); bgPutW(r, a + 4);
    if (--d[DPG(TMP_BUILD_METATILES)] == 0) break;
    d[DPG(TMP_BUILD_META_ROW)] = (uint8_t)((d[DPG(TMP_BUILD_META_ROW)] + 1) & mr);
  }
}
// The twelve edge builders, C0/8243-8442. A row is 18 metatiles from the chip left of the window, at the window's top
// ($0E) or bottom ($10) row; a column 15 metatiles from the chip row above the window, at its left ($0A) or right ($0C)
// column. BG2's half-camera twins (8285 / 8305 / 8385 / 8405) read its own window $12 / $14 / $16 / $18.
static void bgEdgeRow(uint8_t* r, int L, int up, int half) {
  uint8_t* d = r + MR_FIELD_WINDOW_PAGE;
  int own = (L == 1 && half);
  gBgW = r + FV_TILEMAP_STAGE + L * 0x800;
  d[DPG(TMP_BUILD_CHIP_COL)] = (uint8_t)(d[own ? DPG(FV_BG2_HALF_CAM_LEFT) : DPG(FR_CAM_LEFT)] - 1);
  d[DPG(TMP_BUILD_METATILES)] = 0x12;
  d[DPG(TMP_BUILD_CHIP_ROW)] = own ? d[up ? DPG(FV_BG2_HALF_CAM_TOP) : DPG(FV_BG2_HALF_CAM_BOTTOM)] : d[up ? DPG(FR_CAM_TOP) : DPG(FR_CAM_BOTTOM)];
  bgRow(r, L);
  d[up ? DPG(FR_EDGE_BUILT_UP) : DPG(FR_EDGE_BUILT_DOWN)] |= (uint8_t)(1 << L);
}
static void bgEdgeCol(uint8_t* r, int L, int left, int half) {
  uint8_t* d = r + MR_FIELD_WINDOW_PAGE;
  int own = (L == 1 && half);
  gBgW = r + FV_TILEMAP_STAGE + 0x80 + L * 0x800;
  d[DPG(TMP_BUILD_CHIP_COL)] = own ? d[left ? DPG(FV_BG2_HALF_CAM_LEFT) : DPG(FV_BG2_HALF_CAM_RIGHT)] : d[left ? DPG(FR_CAM_LEFT) : DPG(FR_CAM_RIGHT)];
  d[DPG(TMP_BUILD_METATILES)] = 0x0F;
  d[DPG(TMP_BUILD_CHIP_ROW)] = (uint8_t)(d[own ? DPG(FV_BG2_HALF_CAM_TOP) : DPG(FR_CAM_TOP)] - 1);
  bgCol(r, L);
  d[left ? DPG(FR_EDGE_BUILT_LEFT) : DPG(FR_EDGE_BUILT_RIGHT)] |= (uint8_t)(1 << L);
}

static int  bgG16(const uint8_t* d, int a) { return d[a] | (d[a + 1] << 8); }
static void bgP16(uint8_t* d, int a, int v) { d[a] = (uint8_t)v; d[a + 1] = (uint8_t)(v >> 8); }
// C0/7F9A -- where this tick's rows and columns go, for the three layers alike (A = 16 bits): 813D the row at the
// origin's row ($9F / $A1 / $A3, bytes $DB / $DD / $DF), 81A1 the same 28 rows down ($A5 / $A7 / $A9), 81D6 the column
// at the origin ($AB / $AD, $E1 / $E3), C0/8218 the same 32 columns on ($AF / $B1). field_bg_tilemap.md.
static void bgAddr(uint8_t* d, int org, int base, int up, int rowLen, int down, int left, int colLen, int right) {
  int bs = bgG16(d, base);
  // 7F9C-7FC9
  int row = bgG16(d, org + 1) & 0x1F, col = (bgG16(d, org) - 1) & 0x3F, X, Y;
  bgP16(d, DPG(TMP_ADDR_COL), col); bgP16(d, DPG(TMP_ADDR_ROW_WORDS), row << 5);
  if (col < 0x20) { X = col + (row << 5); Y = (row << 5) + 0x400; bgP16(d, DPG(TMP_ADDR_BYTES1), 0x20 - col); }
  else { X = col - 0x20 + (row << 5) + 0x400; Y = row << 5; bgP16(d, DPG(TMP_ADDR_BYTES1), 0x40 - col); }
  { int a = (0x22 - bgG16(d, DPG(TMP_ADDR_BYTES1))) & 0xFFFF;
    if (a >= 0x21) { bgP16(d, DPG(TMP_ADDR_BYTES2), 0x40); bgP16(d, DPG(TMP_ADDR_BYTES1), bgG16(d, DPG(TMP_ADDR_BYTES1)) << 1); bgP16(d, DPG(TMP_ADDR_BYTES3), 2); bgP16(d, DPG(TMP_ADDR_RUN3), X - 0x1F); }
    else { bgP16(d, DPG(TMP_ADDR_BYTES2), a << 1); bgP16(d, DPG(TMP_ADDR_BYTES1), bgG16(d, DPG(TMP_ADDR_BYTES1)) << 1); bgP16(d, DPG(TMP_ADDR_BYTES3), 0); } }
  bgP16(d, up, X + bs); bgP16(d, up + 2, Y + bs); bgP16(d, up + 4, bgG16(d, DPG(TMP_ADDR_RUN3)) + bs);
  bgP16(d, rowLen, bgG16(d, DPG(TMP_ADDR_BYTES1))); bgP16(d, rowLen + 2, bgG16(d, DPG(TMP_ADDR_BYTES2))); bgP16(d, rowLen + 4, bgG16(d, DPG(TMP_ADDR_BYTES3)));
  // 7FCB-7FE8
  { int a;
    row = (bgG16(d, org + 1) + 0x1C) & 0x1F;
    bgP16(d, DPG(TMP_ADDR_COL), col); bgP16(d, DPG(TMP_ADDR_ROW_WORDS), row << 5);
    if (col < 0x20) { X = col + (row << 5); a = (row << 5) + 0x400; }
    else { X = col - 0x20 + (row << 5) + 0x400; a = row << 5; }
    Y = X - 0x1F;
    bgP16(d, down + 2, a + bs); bgP16(d, down, X + bs); bgP16(d, down + 4, Y + bs); }
  // 7FEA-800C
  row = (bgG16(d, org + 1) - 1) & 0x1F; col = bgG16(d, org) & 0x3F;
  bgP16(d, DPG(TMP_ADDR_COL), col); bgP16(d, DPG(TMP_ADDR_ROW), row); bgP16(d, DPG(TMP_ADDR_ROW_WORDS), row << 5);
  if (col < 0x20) { X = col + (row << 5); Y = col; }
  else { X = col - 0x20 + (row << 5) + 0x400; Y = col + 0x3E0; }
  bgP16(d, DPG(TMP_ADDR_BYTES1), 0x20 - row); bgP16(d, DPG(TMP_ADDR_BYTES2), (0x20 - bgG16(d, DPG(TMP_ADDR_BYTES1))) << 1); bgP16(d, DPG(TMP_ADDR_BYTES1), bgG16(d, DPG(TMP_ADDR_BYTES1)) << 1);
  bgP16(d, left, X + bs); bgP16(d, left + 2, Y + bs);
  bgP16(d, colLen, bgG16(d, DPG(TMP_ADDR_BYTES1))); bgP16(d, colLen + 2, bgG16(d, DPG(TMP_ADDR_BYTES2)));
  // 800E-8024
  { int a;
    col = (bgG16(d, org) + 0x20) & 0x3F;
    bgP16(d, DPG(TMP_ADDR_COL), col); bgP16(d, DPG(TMP_ADDR_ROW_WORDS), row << 5);
    if (col < 0x20) { X = col + (row << 5); a = col; }
    else { X = col - 0x20 + (row << 5) + 0x400; a = col + 0x3E0; }
    bgP16(d, right + 2, a + bs); bgP16(d, right, X + bs); }
}
void CtVmBgAddr7F9A(uint8_t* r) {
  uint8_t* d = r + MR_FIELD_WINDOW_PAGE;
  bgAddr(d, DPG(FR_TILEMAP_ORIGIN), DPG(FR_TILEMAP_VRAM_ADDR), DPG(FR_EDGE_ROW_UP_WORD), DPG(FR_EDGE_ROW_BYTES), DPG(FR_EDGE_ROW_DOWN_WORD), DPG(FR_EDGE_COL_LEFT_WORD), DPG(FR_EDGE_COL_BYTES), DPG(FR_EDGE_COL_RIGHT_WORD));
  bgAddr(d, DPG(FR_TILEMAP_ORIGIN + 2), DPG(FR_TILEMAP_VRAM_ADDR + 2), DPG(FR_EDGE_ROW_UP_WORD + 0x14), DPG(FR_EDGE_ROW_BYTES + 0xA), DPG(FR_EDGE_ROW_DOWN_WORD + 0x14), DPG(FR_EDGE_COL_LEFT_WORD + 0x14), DPG(FR_EDGE_COL_BYTES + 0xA), DPG(FR_EDGE_COL_RIGHT_WORD + 0x14));
  bgAddr(d, DPG(FR_TILEMAP_ORIGIN + 4), DPG(FR_TILEMAP_VRAM_ADDR + 4), DPG(FR_EDGE_ROW_UP_WORD + 0x28), DPG(FR_EDGE_ROW_BYTES + 0x14), DPG(FR_EDGE_ROW_DOWN_WORD + 0x28), DPG(FR_EDGE_COL_LEFT_WORD + 0x28), DPG(FR_EDGE_COL_BYTES + 0x14), DPG(FR_EDGE_COL_RIGHT_WORD + 0x28));
}

// C0/9420-9448, the tail of the camera's commit (C0/93E1): the crossings the committers left in $74-$77 become rows and
// columns -- up (98C1), down (985F), left (97FD), right (979B); BG1, BG2, BG3 in each, the layer's origin stepped after
// its builder -- then C0/7F9A.
void CtVmBgEdgeStream(uint8_t* r) {
  uint8_t* d = r + MR_FIELD_WINDOW_PAGE;
  int half = (r[FR_BG2_HALF_CAMERA] & 0x80) != 0;
  d[DPG(FR_EDGE_BUILT_DOWN)] = d[DPG(FR_EDGE_BUILT_UP)] = d[DPG(FR_EDGE_BUILT_RIGHT)] = d[DPG(FR_EDGE_BUILT_LEFT)] = 0;
  for (int L = 0; L < 3; L++) if (d[DPG(FV_EDGE_CROSS_UP)] & (1 << L)) { bgEdgeRow(r, L, 1, half); d[DPG(FR_TILEMAP_ORIGIN + 1) + L * 2] = (uint8_t)((d[DPG(FR_TILEMAP_ORIGIN + 1) + L * 2] - 1) & 0x1F); }
  for (int L = 0; L < 3; L++) if (d[DPG(FV_EDGE_CROSS_DOWN)] & (1 << L)) { bgEdgeRow(r, L, 0, half); d[DPG(FR_TILEMAP_ORIGIN + 1) + L * 2] = (uint8_t)((d[DPG(FR_TILEMAP_ORIGIN + 1) + L * 2] + 1) & 0x1F); }
  for (int L = 0; L < 3; L++) if (d[DPG(FV_EDGE_CROSS_LEFT)] & (1 << L)) { bgEdgeCol(r, L, 1, half); d[DPG(FR_TILEMAP_ORIGIN) + L * 2] = (uint8_t)((d[DPG(FR_TILEMAP_ORIGIN) + L * 2] - 1) & 0x3F); }
  for (int L = 0; L < 3; L++) if (d[DPG(FV_EDGE_CROSS_RIGHT)] & (1 << L)) { bgEdgeCol(r, L, 0, half); d[DPG(FR_TILEMAP_ORIGIN) + L * 2] = (uint8_t)((d[DPG(FR_TILEMAP_ORIGIN) + L * 2] + 1) & 0x3F); }
  CtVmBgAddr7F9A(r);
}

// The NMI's twelve uploaders, C0/EB91-EC13 -> C0/8445..87BF: a row is up to three DMAs a word apart (VMAIN $80,
// C0/84A7), a column two DMAs 32 words apart (VMAIN $81, C0/86DD). A column's words past what its builder wrote, and
// any word the port does not vouch for (gBgKnownW), go to the image marked g_ctVramMapDma 2. field_bg_tilemap.md.
static void bgNmiRow(const uint8_t* r, const uint8_t* d, int buf, int len, int adr) {
  int n0 = bgG16(d, len), n1 = bgG16(d, len + 2), n2 = bgG16(d, len + 4);
  if (n0) bgDma(r, bgG16(d, adr), buf, n0);
  if (n1) bgDma(r, bgG16(d, adr + 2), buf + n0, n1);
  if (n2) bgDma(r, bgG16(d, adr + 4), buf + n0 + n1, n2);
}
static void bgNmiCol(const uint8_t* r, const uint8_t* d, int buf, int len, int adr) {
  int n0 = bgG16(d, len), n1 = bgG16(d, len + 2);
  const uint8_t* o = gBgKnownW + ((buf - FV_TILEMAP_STAGE) >> 1);
  for (int i = 0; i < n0 / 2; i++) {
    g_ctVramMapDma = o[i] ? 1 : 2;
    g_ctVramSink(bgG16(d, adr) + i * 32, r + buf + i * 2, 2);
  }
  for (int i = 0; i < n1 / 2; i++) {
    g_ctVramMapDma = o[n0 / 2 + i] ? 1 : 2;
    g_ctVramSink(bgG16(d, adr + 2) + i * 32, r + buf + n0 + i * 2, 2);
  }
  g_ctVramMapDma = 1;
}
// ...and the NMI's `EC03 REP #20 / EC05 STZ $78 / EC07 STZ $7A` after them: the four flag bytes are spent, so a later
// NMI does not send the buffers again (they are other builds' scratch by then: a style's C0/75E9 fills $7E:C800 whole).
void CtVmBgEdgeNmi(uint8_t* r) {
  uint8_t* d = r + MR_FIELD_WINDOW_PAGE;
  if (!g_ctVramSink) { d[DPG(FR_EDGE_BUILT_DOWN)] = d[DPG(FR_EDGE_BUILT_UP)] = d[DPG(FR_EDGE_BUILT_RIGHT)] = d[DPG(FR_EDGE_BUILT_LEFT)] = 0; return; }
  g_ctVramMapDma = 1;
  static const int rowLen[3] = { DPG(FR_EDGE_ROW_BYTES), DPG(FR_EDGE_ROW_BYTES + 0xA), DPG(FR_EDGE_ROW_BYTES + 0x14) },
                  dn[3] = { DPG(FR_EDGE_ROW_DOWN_WORD), DPG(FR_EDGE_ROW_DOWN_WORD + 0x14), DPG(FR_EDGE_ROW_DOWN_WORD + 0x28) },
                  up[3] = { DPG(FR_EDGE_ROW_UP_WORD), DPG(FR_EDGE_ROW_UP_WORD + 0x14), DPG(FR_EDGE_ROW_UP_WORD + 0x28) };
  static const int colLen[3] = { DPG(FR_EDGE_COL_BYTES), DPG(FR_EDGE_COL_BYTES + 0xA), DPG(FR_EDGE_COL_BYTES + 0x14) },
                  rt[3] = { DPG(FR_EDGE_COL_RIGHT_WORD), DPG(FR_EDGE_COL_RIGHT_WORD + 0x14), DPG(FR_EDGE_COL_RIGHT_WORD + 0x28) },
                  lf[3] = { DPG(FR_EDGE_COL_LEFT_WORD), DPG(FR_EDGE_COL_LEFT_WORD + 0x14), DPG(FR_EDGE_COL_LEFT_WORD + 0x28) };
  for (int L = 0; L < 3; L++) if (d[DPG(FR_EDGE_BUILT_DOWN)] & (1 << L)) bgNmiRow(r, d, FV_TILEMAP_STAGE + L * 0x800, rowLen[L], dn[L]);   // 8445 84C1 8523
  for (int L = 0; L < 3; L++) if (d[DPG(FR_EDGE_BUILT_UP)] & (1 << L)) bgNmiRow(r, d, FV_TILEMAP_STAGE + L * 0x800, rowLen[L], up[L]);   // 8585 85E7 8649
  for (int L = 0; L < 3; L++) if (d[DPG(FR_EDGE_BUILT_RIGHT)] & (1 << L)) bgNmiCol(r, d, FV_TILEMAP_STAGE + 0x80 + L * 0x800, colLen[L], rt[L]);   // 86AB 86F7 8729
  for (int L = 0; L < 3; L++) if (d[DPG(FR_EDGE_BUILT_LEFT)] & (1 << L)) bgNmiCol(r, d, FV_TILEMAP_STAGE + 0x80 + L * 0x800, colLen[L], lf[L]);   // 875B 878D 87BF
  g_ctVramMapDma = 0;
  d[DPG(FR_EDGE_BUILT_DOWN)] = d[DPG(FR_EDGE_BUILT_UP)] = d[DPG(FR_EDGE_BUILT_RIGHT)] = d[DPG(FR_EDGE_BUILT_LEFT)] = 0;                          // EC05 STZ $78 / EC07 STZ $7A (16 bits each)
}

// A layer's whole tilemap into $7E:C800: C0/75E9 (BG1), C0/78EC (BG2), C0/7CB5 (BG3): from the camera, 32 chip rows
// of 16 metatiles from the window's top-left ($0A, $0E); the half-camera BG2 (C0/792F) and the from-the-map arms
// ($1D35 bit 1 / 2) are in field_bg_tilemap.md. Returns the bytes the entry DMAs.
int CtVmBgBuildLayer(uint8_t* r, int L) {
  uint8_t* d = r + MR_FIELD_WINDOW_PAGE;
  gBgW = r + FV_TILEMAP_STAGE;
  if (L == 0 || !(d[DPG(FR_LAYER_MAP_BUILT)] & (1 << L))) {
    if (L == 1 && (r[FR_BG2_HALF_CAMERA] & 0x80)) {                               // 792F
      d[DPG(TMP_BUILD_CHIP_COL)] = d[DPG(FV_BG2_HALF_CAM_LEFT)]; d[DPG(TMP_BUILD_CHIP_ROW)] = d[DPG(FV_BG2_HALF_CAM_TOP)];
      for (;;) { d[DPG(TMP_BUILD_METATILES)] = 0x10; bgRow(r, L); d[DPG(TMP_BUILD_CHIP_COL)] = d[DPG(FV_BG2_HALF_CAM_LEFT)];
                 int a = (d[DPG(TMP_BUILD_CHIP_ROW)] + 1) & 0xFF; if (a > d[DPG(FV_BG2_HALF_CAM_BOTTOM)]) break; d[DPG(TMP_BUILD_CHIP_ROW)] = (uint8_t)a; }
      return 0x800;
    }
    d[DPG(TMP_BUILD_CHIP_ROW)] = d[DPG(FR_CAM_TOP)]; d[DPG(TMP_BUILD_ROWS_LEFT)] = 0x20;                                // 75F8 / 7915 / 7CCD
    do { d[DPG(TMP_BUILD_CHIP_COL)] = d[DPG(FR_CAM_LEFT)]; d[DPG(TMP_BUILD_METATILES)] = 0x10; bgRow(r, L); d[DPG(TMP_BUILD_CHIP_ROW)]++; } while (--d[DPG(TMP_BUILD_ROWS_LEFT)]);
    return 0x800;
  }
  int wide = r[L == 1 ? FR_MAP_BG2_WIDTH : FR_MAP_BG3_WIDTH] != 0x10, tall = r[L == 1 ? FR_MAP_BG2_HEIGHT : FR_MAP_BG3_HEIGHT] != 0x10;
  d[DPG(TMP_BUILD_CHIP_COL)] = 0;                                                       // 794E / 7CE7
  for (int a = 0;; ) { d[DPG(TMP_BUILD_CHIP_ROW)] = (uint8_t)a; d[DPG(TMP_BUILD_METATILES)] = 0x10; bgRow(r, L); d[DPG(TMP_BUILD_CHIP_COL)] = 0; a = d[DPG(TMP_BUILD_CHIP_ROW)] + 1; if (a > 0x1F) break; }
  if (wide) {                                                        // 7991 / 7D28
    d[DPG(TMP_BUILD_CHIP_COL)] = 0x20;
    for (int a = 0;; ) { d[DPG(TMP_BUILD_CHIP_ROW)] = (uint8_t)a; d[DPG(TMP_BUILD_METATILES)] = 0x10; bgRow(r, L); d[DPG(TMP_BUILD_CHIP_COL)] = 0x20; a = d[DPG(TMP_BUILD_CHIP_ROW)] + 1; if (a > 0x1F) break; }
  } else if (tall) {                                                 // 79AE / 7D45
    d[DPG(TMP_BUILD_CHIP_COL)] = 0;
    for (int a = 0x20;; ) { d[DPG(TMP_BUILD_CHIP_ROW)] = (uint8_t)a; d[DPG(TMP_BUILD_METATILES)] = 0x10; bgRow(r, L); d[DPG(TMP_BUILD_CHIP_COL)] = 0; a = d[DPG(TMP_BUILD_CHIP_ROW)] + 1; if (a > 0x3F) break; }
    d[L == 1 ? DPG(FR_TILEMAP_SIZE_BITS + 1) : DPG(FR_TILEMAP_SIZE_BITS + 2)] = 0x02;
  } else {                                                           // 7976 / 7D0D
    d[DPG(TMP_BUILD_CHIP_COL)] = 0;
    for (int a = 0;; ) { d[DPG(TMP_BUILD_CHIP_ROW)] = (uint8_t)a; d[DPG(TMP_BUILD_METATILES)] = 0x10; bgRow(r, L); d[DPG(TMP_BUILD_CHIP_COL)] = 0; a = d[DPG(TMP_BUILD_CHIP_ROW)] + 1; if (a > 0x1F) break; }
  }
  return 0x1000;
}
// C0/7F62 (`$0800` bytes) / C0/7F77 (`$1000`): the layer CtVmBgBuildLayer just built, $7E:C800 on, to the VRAM word
// `word` -- the entry's fill and the NMI's `$46` arms (a style's tilemap).
void CtVmBgTilemapDma(const uint8_t* r, int word, int bytes) {
  if (!g_ctVramSink) return;
  bgDma(r, word, FV_TILEMAP_STAGE, bytes);
  g_ctVramMapDma = 0;
}
// C0/87F1: the right edge's columns for the layers that follow the camera, and C0/7F9A -- the entry's last step (and
// op 0xE5's styles'), so the first NMI lays the 33rd column down beside the window.
void CtVmBgRightCols87F1(uint8_t* r) {
  uint8_t* d = r + MR_FIELD_WINDOW_PAGE;
  bgEdgeCol(r, 0, 0, 0);
  if (!(d[DPG(FR_LAYER_MAP_BUILT)] & 0x02)) bgEdgeCol(r, 1, 0, (r[FR_BG2_HALF_CAMERA] & 0x80) != 0);
  if (!(d[DPG(FR_LAYER_MAP_BUILT)] & 0x04)) bgEdgeCol(r, 2, 0, 0);
  CtVmBgAddr7F9A(r);
}
// C0/0A96-0AF3, the entry: BG1 (one half, C0/7F62), BG2 (both halves when it is built from the map, C0/7F77), BG3 when
// the room has one and no stage holds it (`$0BCA & 1`, `$01BB == 0`), each into the tilemap its word names
// ($1D7C / $1D7E / $1D80), then C0/87F1.
void CtVmBgEntryFill(uint8_t* r) {
  uint8_t* d = r + MR_FIELD_WINDOW_PAGE;
  int n = CtVmBgBuildLayer(r, 0);
  CtVmBgTilemapDma(r, bgG16(d, DPG(FR_TILEMAP_VRAM_ADDR)), n);
  n = CtVmBgBuildLayer(r, 1);
  CtVmBgTilemapDma(r, bgG16(d, DPG(FR_TILEMAP_VRAM_ADDR + 2)), n);
  if ((r[FR_MAP_HAS_BG3] & 1) && !r[FR_NO_BG3_TILESET]) {
    n = CtVmBgBuildLayer(r, 2);
    CtVmBgTilemapDma(r, bgG16(d, DPG(FR_TILEMAP_VRAM_ADDR + 4)), n);
  }
  CtVmBgRightCols87F1(r);
}

// 0x29/0x2A/0x2B/0x32/0x2C/0x2F (C0/3E84 / 3ED6 / 3EDE / 3EE2 / 3EE6 / 3F12) -- the staff roll's caption plane.
int CtVmCaptionFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen; (void)idx;
  switch (op) {
      case FOP_CAPTION_BEGIN: {
        // C0/3E84: arm the BG3 caption/credits plane, then point $0BE1 at record N of the ASCII table at $FD:A000.
        // Length 2, carry set. It calls C0/6E27 (the caption font: JSL $C3:0002, then C0/2DC8) and C0/75A0 (zero the
        // staging buffer). field_caption_plane.md.
        r[FR_LAYER_DETACHED] = (uint8_t)(r[FR_LAYER_DETACHED] | 0x04);         // 3E87 TSB -- test-and-set, not an assign
        r[FR_LAYER_MAP_BUILT] = (uint8_t)(r[FR_LAYER_MAP_BUILT] | 0x04);         // 3E8A TSB
        r[FV_LAYER_OWN_SPEED + 2] = 0x00;                                // 3E8D STZ, 8-bit: it does not touch $1D3A
        r[FV_LAYER_OWN_SPEED + 3] = 0x00;                                // 3E90 STZ -- a separate instruction
        // 3E93 JSR C0/6E27: the caption font, $FD:0000 -> $7F:5080, then DMA to VRAM $5000.
        r[WR_LZ_SRC_PTR] = 0x00; r[WR_LZ_SRC_PTR + 1] = 0x00;              // 6E2A STX $0300 (16-bit) -- source $FD:0000
        r[WR_LZ_DEST_PTR] = 0x80; r[WR_LZ_DEST_PTR + 1] = 0x50;              // 6E30 STX $0303 (16-bit) -- dest $7F:5080
        r[WR_LZ_SRC_PTR + 2] = 0xFD;                                // 6E35
        r[WR_LZ_DEST_PTR + 2] = 0x7F;                                // 6E3A
        {
          static uint8_t scr29[BANK_BYTES];
          int sz29 = (int)ct_lz_decompress_bounded(rom, (size_t)romLen, scr29,
                                                   sizeof scr29, (size_t)ROM_BANK_FD);
          r[BR_LZ_OUTPUT_LENGTH] = (uint8_t)sz29; r[BR_LZ_OUTPUT_LENGTH + 1] = (uint8_t)(sz29 >> 8);   // C3/0002's size report
          for (int q = 0; q < sz29 && 0x5080 + q < BANK_BYTES; q++)
            r[FV_BG3_CHARS_STAGE + q] = scr29[q];                   // $7F:5080 upward
        }
        // 6E27 ignores the size report: unlike the object loader (C0/466B) it does not advance $71, and the DMA
        // length is the literal $0400.
        r[FV_DMA_VRAM_ADDR] = 0x00; r[FV_DMA_VRAM_ADDR + 1] = 0x50;              // 6E44 STX $48 = $5000 (VRAM word address)
        r[FR_DMA_ABUS_ADDR] = 0x80; r[FR_DMA_ABUS_ADDR + 1] = 0x50;              // 6E49 STX $4B = $5080 (A-bus address)
        r[FR_DMA_ABUS_BANK] = 0x7F;                                // 6E4D STA $4D = A-bus bank
        r[FV_DMA_DMAP] = 0x01;                                // 6E51 STA $4A = DMAP7
        r[FR_DMA_COUNT] = 0x00; r[FR_DMA_COUNT + 1] = 0x04;              // 6E56 STX $4E = $0400 bytes
        // 6E58 JSR C0/2DC8 -- PPU and DMA registers only, no WRAM write: the $0400 bytes go to VRAM $5000 at once (the
        // BG3 characters, tiles 0-63 -- where C0/6DCF put the location's BG3 tileset), to the host's VRAM if it keeps one.
        vmVramDma(0x5000, r + FV_BG3_CHARS_STAGE, 0x400);
        // 3E96 JSR C0/75A0: clear the BG3 staging buffer $7E:C800-$7E:CFFF.
        vmFill75A0(r, rom, romLen);
        // 3E9C: the operand's bit 7 picks the mode, its low seven bits the record.
        int b29 = script[ip + 1];      // 3E9C LDA $7F2001,X
        r[FR_BG3_SIZE_REQUEST] = (uint8_t)((b29 & 0x80) ? 0x02 : 0x01);   // 3EA6 / 3EB1 -- the only difference
        r[TMP_CAPTION_RECORD] = (uint8_t)(b29 & 0x7F);   // 3EA2 / 3EAD: the clear arm stores the raw
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)(ip + 1);                   //   byte, which already has bit 7 clear, so
        r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)((ip + 1) >> 8);            //   both arms leave b & $7F. 3EB4 (16-bit)
        // 3EB6: walk records until the counter reaches $D9. A record ends at the first byte with bit 7 set, and the
        // INX at 3ECA steps past it, so X lands on the next record's start. Operand 0 exits before the first compare
        // with X = 0.
        int x29 = 0;                                     // 3EB6 LDX #0000
        r[TMP_CAPTION_COUNT] = 0x00;                     // 3EB9 STZ $DD
        while ((r[TMP_CAPTION_RECORD] & 0xFF) != (r[TMP_CAPTION_COUNT] & 0xFF) && ROM_CAPTION_TEXT + x29 < romLen) {   // 3EBB/3EBD/3EBF CMP / BEQ (no ROM: no table)
          int by29 = (ROM_CAPTION_TEXT + x29 < romLen) ? MR(ROM_CAPTION_TEXT + x29) : 0;   // 3EC1
          x29 = (x29 + 1) & 0xFFFF;                                  // 3EC7 or 3ECA -- both INX
          if (by29 & 0x80) r[TMP_CAPTION_COUNT] = (uint8_t)(r[TMP_CAPTION_COUNT] + 1);   // 3ECB INC $DD, 8-bit
        }
        r[FV_CAPTION_CURSOR] = (uint8_t)x29; r[FV_CAPTION_CURSOR + 1] = (uint8_t)(x29 >> 8);   // 3ECF STX $0BE1 (16-bit)
        // The loop exits only through a taken BEQ (CMP sets carry on equality) and nothing after it touches carry,
        // so carry is set on every path, operand 0 included.
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;      // 3ED2 LDX $C7 / 3ED4 INX
      }
      case FOP_CAPTION_CLEAR_PAGE_0: case FOP_CAPTION_CLEAR_PAGE_1: case FOP_CAPTION_WRITE:
        // C0/3ED6 (0x2A) / 3EDE (0x2B) / 3EE2 (0x32): set bit $04 / $08 / $10 of $0154 (3ED8 TSB $54). One-byte ops; the
        // tail exits CLC (yield). Op 0xDA tests bit 0 of the same latch. events.md.
        r[FR_SCRIPT_REQUEST_FLAGS] = (uint8_t)(r[FR_SCRIPT_REQUEST_FLAGS] | (op == FOP_CAPTION_CLEAR_PAGE_0 ? 0x04 : op == FOP_CAPTION_CLEAR_PAGE_1 ? 0x08 : 0x10));   // 3ED8
        h.ip = (ip + 1) & 0xFFFF; h.carry = 0; h.ok = 1; break;        // 3EDA TYX / INX / CLC
      case FOP_SET_BG3_SCROLL: {
        // C0/3EE6: clear three scroll/window bytes, then store two operands shifted left by three. The STZs run with
        // A 8-bit (one byte each); STA $1D8F / STA $1D91 are 16-bit (REP #20 at 3EF7). $1D92 is written twice: by the
        // STZ at 3EEC and as the high half of 3F0A's store, which wins.
        r[FR_SCROLL_FRAC + 4] = 0x00;                                   // 3EE6 STZ (8-bit)
        r[FR_SCROLL_FRAC + 5] = 0x00;                                   // 3EE9
        r[BR_FIELD_SCROLL_COUNTERS + 11] = 0x00;                                   // 3EEC
        int v1 = (script[ip + 1] * 8) & 0xFFFF;    // 3EF3 / 3EF9 ASL x3
        r[BR_FIELD_SCROLL_COUNTERS + 8] = (uint8_t)v1; r[BR_FIELD_SCROLL_COUNTERS + 9] = (uint8_t)(v1 >> 8);     // 3EFC STA $1D8F (16-bit)
        // 3F00's LDA is 16-bit (two script bytes) but 3F04 AND #00FF drops the upper one: the operand is one byte.
        int v2 = (script[ip + 2] * 8) & 0xFFFF;    // 3F00 / 3F07 ASL x3
        r[BR_FIELD_SCROLL_COUNTERS + 10] = (uint8_t)v2; r[BR_FIELD_SCROLL_COUNTERS + 11] = (uint8_t)(v2 >> 8);     // 3F0A STA $1D91 (16-bit)
        h.ip = (ip + 3) & 0xFFFF; h.carry = 0; h.ok = 1; break;      // 3F0F INX / CLC
      }
      case FOP_CAPTION_SET_POSITION:
        // C0/3F12: two operand bytes into $0BE3/$0BE4 (the caption column and row, see vm27EB). Branchless, ip+3,
        // SEC.
        r[FV_CAPTION_COLUMN] = script[ip + 1];       // 3F14 / 3F18
        r[FV_CAPTION_ROW] = script[ip + 2];       // 3F1C / 3F20
        h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;      // 3F23 INX / SEC
      default: return 0;
  }
  *out = h;
  return 1;
}

// 0x33 (C0/3711) -- the script takes an OBJ palette slot and uploads its 24 bytes.
int CtVmPalOp33(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen; (void)idx;
  switch (op) {
      case FOP_SET_SELF_PALETTE: {
        // C0/3711: assign this object's palette slot, pal = (operand & 7) * 2 (371E ASL A / 371F AND #0E), into $0F81,X
        // and upload it by op 0x88's restore tail (48DE-490B). It opens with LDA #80 / TSB $54. Two bytes (371C STX $C7
        // spills ip+2), SEC. field_op88_objslot.md.
        r[FR_SCRIPT_REQUEST_FLAGS] = (uint8_t)(r[FR_SCRIPT_REQUEST_FLAGS] | 0x80);                       // 3711 LDA #80 / TSB $54
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)(ip + 2); r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)((ip + 2) >> 8);   // 371C (16-bit)
        int pal33 = (script[ip + 1] << 1) & 0x0E;    // 371E ASL / 371F AND #0E
        r[FV_OBJ_PALETTE + idx] = (uint8_t)pal33;                              // 3723 STA $0F81,X
        int dst33 = (BR_CGRAM_BASE + 0x102 + pal33 * 16) & 0xFFFF;                    // 372B-3735 (*16, +2, +$2100)
        int src33 = r[FV_OBJ_PAL_OFFSET + idx] | (r[FV_OBJ_PAL_OFFSET + 1 + idx] << 8);          // 3738 LDA $1400,X (16-bit)
        for (int k = 0; k < 0x18; k++) {                               // 373D LDA #0017 -> 24 bytes
          int s = 0x240000 + ((src33 + k) & 0xFFFF);
          r[(dst33 + k) & 0xFFFF] = (s < romLen) ? MR(s) : 0;         // 3740 MVN $7E,$E4
        }
        for (int k = 0; k < 0x18; k++) {                               // 3743 PLX/PLA -- the same
          int s = 0x240000 + ((src33 + k) & 0xFFFF);                   //   source again, dest + $200
          r[(dst33 + CGRAM_LIVE_AFTER_BASE + k) & 0xFFFF] = (s < romLen) ? MR(s) : 0; // 374D MVN $7E,$E4
        }
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;        // 3753 LDX $C7 / 3755 SEC
      }
      default: return 0;
  }
  *out = h;
  return 1;
}

// 0x7F (C0/6D09) -- a local from the $FE00 random table.
int CtVmRandOp7F(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen; (void)idx;
  switch (op) {
      case FOP_LOCAL_RANDOM: {
        // C0/6D09: step the $01F8 cursor and read the $C0:FE00 table into a scene variable. The increment comes
        // first and is stored back, so two calls read two entries (the cursor and table of C0/ACFD's bounce).
        // DB = $00, and $00:$FE00 mirrors $C0:$FE00 = file offset $FE00.
        int t = (r[FR_RANDOM_CURSOR] + 1) & 0xFF;                     // 6D0B LDA $F8 / 6D0D INC A (8-bit)
        r[FR_RANDOM_CURSOR] = (uint8_t)t;                             // 6D0E STA $F8
        int b = CtRomByte(rom, romLen, 0xFE00 + t);                 // 6D11 LDA $FE00,X
        r[TMP_VAR_VALUE] = (uint8_t)b;                      // 6D14 STA $D9
        int v = script[ip + 1];           // 6D18
        r[FV_LOCAL_VARS + ((v * 2) & 0xFFFF)] = (uint8_t)b;       // 6D21 ASL A / 6D27 STA $7F0200,X (8-bit)
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;      // 6D2B INY / TYX / SEC
      }
      default: return 0;
  }
  *out = h;
  return 1;
}

// 0xE6/0xF4/0xE7 (C0/3DF4 / 3D84 / 3E30) -- the layer drift, the auto-scroll mode and the camera scroll-to.
int CtVmScrollFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen; (void)idx;
  switch (op) {
      case FOP_SCROLL_TO:
        // C0/3E30: a three-state op on the counter $1D00: 0 -> 3E41 arms (both operands doubled into $1D02/$1D03, INC
        // the counter, clear $011F) and parks (3E59); 1 -> parks, no writes; otherwise 3E38 clears the counter, ip+3,
        // SEC. events.md.
        if (r[FV_CAM_SEEK_STATE] == 0) {
          r[FV_CAM_SEEK_TARGET_X] = (uint8_t)(script[((ip + 1) & 0xFFFF)] << 1);   // 3E43-3E48
          r[FV_CAM_SEEK_TARGET_Y] = (uint8_t)(script[((ip + 2) & 0xFFFF)] << 1);   // 3E4C-3E51
          r[FV_CAM_SEEK_STATE] = (uint8_t)(r[FV_CAM_SEEK_STATE] + 1);                           // 3E54 INC $1D00
          r[FR_PLAYER_CONTROL] = 0x00;                                               // 3E57 STZ $1F
          h.ip = ip; h.carry = 0; h.ok = 1; break;
        }
        if (r[FV_CAM_SEEK_STATE] == 1) { h.ip = ip; h.carry = 0; h.ok = 1; break; }  // 3E36 -> 3E59
        r[FV_CAM_SEEK_STATE] = 0x00;                                                 // 3E38 STZ $1D00
        h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      case FOP_SET_SCROLL_DRIFT: {
        // C0/3DF4: write one 16-bit value into up to three scroll registers selected by a mask. Five bytes: the value
        // at ip+1, the mask at ip+3, and a byte at ip+4 for $1D4D. Mask bits 0/1/2 gate $1D24/$1D26/$1D28, each a
        // 16-bit LDY $DB / STY with the same value.
        int v = script[ip + 1] | (script[ip + 2] << 8);
        int mask = script[ip + 3];
        PUT16(r, TMP_DRIFT_SPEED, v);                                   // 3DFC STA $DB (16-bit)
        r[TMP_DRIFT_MASK] = (uint8_t)mask;                              // 3E06 STA $D9 (8-bit)
        r[FV_SCROLL_DRIFT_FRAMES] = script[ip + 4];                   // 3E0D STA $1D4D
        if (mask & 0x01) { r[FV_SCROLL_DRIFT] = (uint8_t)v; r[FV_SCROLL_DRIFT + 1] = (uint8_t)(v >> 8); }   // 3E18 STY
        if (mask & 0x02) { r[FV_SCROLL_DRIFT + 2] = (uint8_t)v; r[FV_SCROLL_DRIFT + 3] = (uint8_t)(v >> 8); }   // 3E21
        if (mask & 0x04) { r[FV_SCROLL_DRIFT + 4] = (uint8_t)v; r[FV_SCROLL_DRIFT + 5] = (uint8_t)(v >> 8); }   // 3E2A
        h.ip = (ip + 5) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_SET_AUTO_SCROLL: {
        // C0/3D84: set $01BC. STA $BC / BNE ->3D94 skips the next two stores for a non-zero operand, so $1D4E/$1D4F
        // are cleared (with A = 0) only by an operand of 0. Two bytes, ip+2, SEC.
        int v = script[ip + 1];          // 3D86
        r[FV_AUTO_SCROLL_ON] = (uint8_t)v;                            // 3D8A STA $BC
        if (v == 0) { r[FV_AUTO_SCROLL_DELTA] = 0x00; r[FV_AUTO_SCROLL_DELTA + 1] = 0x00; }             // 3D8E / 3D91
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      default: return 0;
  }
  *out = h;
  return 1;
}

// See move.h. The order is the order of --sweepops' per-opcode report lines.
const CtVmOpInfo g_ctVmOps[CT_VM_NOPS] = {
  { FOP_RETURN, 0x5F74, "return"    }, { FOP_POKE_BYTE, 0x67D7, "poke24"   }, { FOP_SET_STORY, 0x6A12, "storyline" },
  { FOP_SET_SCRIPT_PERIOD, 0x4876, "period"    }, { FOP_SET_SPEED, 0x4B49, "speed"    }, { FOP_ANIM_LOOP, 0x2E67, "animeset"  },
  { FOP_ANIM_ONCE, 0x2E9A, "animeonce" }, { FOP_WAIT, 0x2F96, "wait"     }, { FOP_ANIM_LOOP_0, 0x2E87, "animeset0" },
  { FOP_SET_PLAYER_CONTROL, 0x3C05, "ctllock"   },
  { FOP_PLACE_AT_TILE, 0x4B74, "placetile" }, { FOP_WALK_HEADING, 0x4E73, "movehdg"  }, { FOP_ANIM_LOOP_1, 0x2E8B, "animeset1" },
  { FOP_WAIT_SONG_END, 0x3CC5, "waitsound" }, { FOP_REMOVE_OBJECT, 0x6254, "despawn"  }, { FOP_HIDE, 0x4CE0, "hide"      },
  { FOP_WALK_TO_TILE, 0x4F61, "movetile"  }, { FOP_SET_SPRITE_PRIORITY, 0x4C74, "setprio"  },
  { FOP_WALK_TO_TILE_TIMED, 0x4FEA, "steptile"  }, { FOP_MOVE_TO_TILE, 0x5129, "paceto"   },
  { FOP_JUMP_FORWARD, 0x62B5, "jmpfwd"   }, { FOP_JUMP_BACK, 0x62CB, "jmpback"  },
  { FOP_SET_COLLISION_FLAGS, 0x6295, "collgate" }, { FOP_SET_SNAP_FLAGS, 0x62A4, "snapopt"  },
  { FOP_ANIM_FRAME, 0x2F71, "animasm"  },
  { FOP_SHOW, 0x4CD5, "show"     }, { FOP_HIDE_SELF_FOR_BATTLE, 0x4CE6, "hide80"   },
  { FOP_IF_LOCAL_BYTE, 0x62DE, "brlocal"  }, { FOP_IF_GLOBAL_BYTE, 0x63E6, "brglobal" }, { FOP_TEXTBOX_AUTO, 0x3570, "textreq"  },
  { FOP_TEXTBOX_TOP, 0x35B5, "textreq1" }, { FOP_TEXTBOX_BOTTOM, 0x35FC, "textreq2" },
  { FOP_LOAD_NPC, 0x4590, "loadnpc"  }, { FOP_CALL_WAIT_END, 0x6109, "callwait" },
  { FOP_PLACE_AT_POS, 0x4C27, "placepix" }, { FOP_ANIM_AUTO, 0x2E8F, "animeoff" },
  { FOP_LOAD_PC, 0x421E, "loadpc"   },
  { FOP_FACE_UP, 0x5535, "face0"    }, { FOP_FACE_DOWN, 0x5539, "face1"    }, { FOP_FACE_LEFT, 0x553D, "face2"   },
  { FOP_FACE_RIGHT, 0x5541, "face3"    }, { FOP_SET_FACING, 0x5545, "faceop"   },
  { FOP_LOCAL_INC_BYTE, 0x6C69, "locinc"   }, { FOP_LOCAL_INC_WORD, 0x6C85, "locinc16" }, { FOP_LOCAL_DEC_BYTE, 0x6CA1, "locdec"  },
  { FOP_LOCAL_SET_ONE_BYTE, 0x6CBD, "locset1"  }, { FOP_LOCAL_SET_ONE_WORD, 0x6CD6, "locset1w" },
  { FOP_LOCAL_SET_ZERO_BYTE, 0x6CF0, "locset0" },
  { FOP_LOAD_CRONO, 0x41E4, "loadpc0"  }, { FOP_LOAD_MARLE, 0x41EC, "loadpc1"  }, { FOP_LOAD_LUCCA, 0x41F4, "loadpc2" },
  { FOP_LOAD_ROBO, 0x4204, "loadpc3"  }, { FOP_LOAD_FROG, 0x41FC, "loadpc4"  }, { FOP_LOAD_AYLA, 0x420C, "loadpc5" },
  { FOP_LOAD_MAGUS, 0x4214, "loadpc6"  },
  { FOP_REFUSE_CALLS, 0x6240, "busyset"  }, { FOP_ACCEPT_CALLS, 0x624B, "busyclr"  },
  { FOP_PAUSE_OBJECT, 0x6269, "objoff"   }, { FOP_RESUME_OBJECT, 0x6282, "objon"    },
  { FOP_CALL, 0x5FB6, "call2"    }, { FOP_CALL_WAIT_START, 0x607E, "call3"    }, { FOP_CALL_PARTY, 0x61E9, "pcall2" },
  { FOP_CALL_PARTY_WAIT_START, 0x61FE, "pcall3"   }, { FOP_CALL_PARTY_WAIT_END, 0x6214, "pcallwait" },
  { FOP_WAIT_COLOR_MATH_FADE, 0x3D7A, "waitbit"  }, { FOP_SET_AUTO_SCROLL, 0x3D84, "setBC"    },
  { FOP_FADE_COLOR_MATH, 0x3D07, "colormath" },
  { FOP_WALK_PARTY_TO_TILES, 0x326C, "scatter3" }, { FOP_REGROUP_PARTY, 0x345A, "scatter2" },
  { FOP_PALETTE_COLOR_EFFECT, 0x4A4E, "slot/blob" },
  { FOP_POKE_WORD, 0x67FB, "poke24w"  }, { FOP_POKE_LOCAL_BYTE, 0x680C, "pokevar"  }, { FOP_POKE_LOCAL_WORD, 0x6829, "pokevarw" },
  { FOP_CHANGE_LOCATION, 0x3AB7, "chglocfade" }, { FOP_CHANGE_LOCATION_LOCAL, 0x3B9E, "chglocvars" },
  { FOP_WAIT_4, 0x2FC6, "wait4"     }, { FOP_CAPTION_CLEAR_PAGE_0, 0x3ED6, "setbit54a" },
  { FOP_CAPTION_CLEAR_PAGE_1, 0x3EDE, "setbit54b" },
  { FOP_CAPTION_WRITE, 0x3EE2, "setbit54c" }, { FOP_SET_SELF_PALETTE, 0x3711, "palupload" },
  { FOP_CAPTION_BEGIN, 0x3E84, "captionrec" }, { FOP_LOAD_ENEMY, 0x46DF, "loadenemy" },
  { FOP_IF_HAS_ITEM, 0x3780, "hasitem"   }, { FOP_ADD_ITEM, 0x37B1, "additem"   },
  { FOP_ADD_ITEM_LOCAL, 0x37C7, "additemvar"}, { FOP_REMOVE_ITEM, 0x37E3, "delitem"   },
  { FOP_IF_HAS_GOLD, 0x3827, "hasgold"   }, { FOP_ADD_GOLD, 0x385B, "addgold"   },
  { FOP_REMOVE_GOLD, 0x3874, "subgold"   },
  { FOP_IF_PC_IN_PARTY, 0x38E8, "inparty"   }, { FOP_IF_PC_IN_ROSTER, 0x388D, "inroster"  },
  { FOP_ADD_PC_TO_RESERVE, 0x38BE, "addreserve"}, { FOP_REMOVE_PC_FROM_ROSTER, 0x38D3, "dropparty" },
  { FOP_ADD_PC_TO_PARTY, 0x3919, "joinparty" }, { FOP_MOVE_PC_TO_RESERVE, 0x394E, "leaveparty"},
  { FOP_DROP_PC_FROM_PARTY, 0x3A07, "leaveslot" },
  { FOP_COUNT_ITEM, 0x37F9, "itemcount" }, { FOP_OPEN_MENU, 0x3757, "reqack"    },
  { FOP_SET_LOCATION, 0x3B1B, "chgloc"    }, { FOP_SET_LOCATION_NO_RAMP, 0x3B45, "chgloc1"   },
  { FOP_IF_DASH_HELD, 0x66B2, "brF8b1"    }, { FOP_IF_CONFIRM_HELD, 0x66BC, "brF8b7"    },
  { FOP_IF_A_HELD, 0x66C6, "brF2b7"    }, { FOP_IF_B_HELD, 0x66E5, "brF2b3"    },
  { FOP_IF_X_HELD, 0x66EF, "brF2b6"    }, { FOP_IF_Y_HELD, 0x66F9, "brF2b2"    },
  { FOP_IF_L_HELD, 0x6705, "brF2b5"    }, { FOP_IF_R_HELD, 0x670F, "brF2b4"    },
  { FOP_IF_DASH_PRESSED, 0x6719, "br50b1"    }, { FOP_IF_CONFIRM_PRESSED, 0x6724, "br50b7"    },
  { FOP_IF_A_PRESSED, 0x6732, "br51b7"    }, { FOP_IF_B_PRESSED, 0x6740, "br51b3"    },
  { FOP_IF_X_PRESSED, 0x674E, "br51b6"    }, { FOP_IF_Y_PRESSED, 0x675C, "br51b2"    },
  { FOP_IF_L_PRESSED, 0x676A, "br51b5"    }, { FOP_IF_R_PRESSED, 0x6778, "br51b4"    },
  { FOP_SET_ANIM_DEADLINE, 0x6788, "set016B"   }, { FOP_COPY_BYTES, 0x6846, "blobcopy"  },
  { FOP_HEAL_ALL_PCS, 0x3E5C, "healall"   }, { FOP_HEAL_ALL_PCS_HP, 0x3E6E, "healhp"    },
  { FOP_HEAL_ALL_PCS_MP, 0x3E75, "healmp"    },
  { FOP_PLAY_SOUND, 0x3C11, "sfxpost"   }, { FOP_PLAY_SONG, 0x3C2F, "songpost"  },
  { FOP_FADE_MUSIC, 0x3C4C, "sndtriple" }, { FOP_SOUND_COMMAND, 0x3C98, "sndraw"    },
  { FOP_OBJECT_FACE_UP, 0x556C, "facetgt0"  }, { FOP_OBJECT_FACE_DOWN, 0x5579, "facetgt1"  },
  { FOP_OBJECT_FACE_LEFT, 0x5586, "facetgt2"  }, { FOP_OBJECT_FACE_RIGHT, 0x5593, "facetgt3"  },
  { FOP_SET_FACING_LOCAL, 0x5557, "faceind"   },
  { FOP_CAPTION_SET_POSITION, 0x3F12, "set0BE3"   }, { FOP_SET_SPEED_LOCAL, 0x4B58, "speedind"  },
  { FOP_QUAD_WINDOW, 0x3F26, "interp8"   },
  { FOP_LOAD_PC_AS_NPC, 0x4476, "loadnpc81" }, { FOP_SET_BG3_SCROLL, 0x3EE6, "scrollset2" },
  { FOP_LOCAL_RANDOM, 0x6D09, "fe00step" },
  { FOP_PLACE_AT_TILE_LOCAL, 0x4BC3, "placeind" }, { FOP_IF_LOCAL_WORD, 0x6313, "brloc16i" },
  { FOP_IF_LOCALS_BYTE, 0x6361, "brloc8loc8" },
  { FOP_IF_LOCALS_WORD, 0x63A4, "brloc16loc16" }, { FOP_CHOICE_AUTO, 0x3643, "choice0" }, { FOP_CHOICE_TOP, 0x36AA, "choice1" },
  { FOP_CHOICE_BOTTOM, 0x36DD, "choice2" },
  { FOP_GET_LEAD_CHARACTER, 0x658F, "rdparty"  }, { FOP_GET_OBJECT_TILE, 0x65AA, "rdtile"   },
  { FOP_GET_PARTY_TILE, 0x65EB, "rdtileslot" },
  { FOP_GET_OBJECT_FACING, 0x65F8, "rdface"   }, { FOP_GET_PARTY_FACING, 0x661F, "rdfaceslot" },
  { FOP_IF_OBJECT_ACTIVE, 0x662C, "skipinact" },
  { FOP_IF_OBJECT_IN_VIEW, 0x6655, "skipfarcam" }, { FOP_IF_ANY_INPUT_HELD, 0x66A5, "skipnoinput" },
  { FOP_WALK_TO_TILE_LOCAL, 0x5084, "movetileind" }, { FOP_MOVE_TO_TILE_LOCAL, 0x5191, "movetilesil" },
  { FOP_MOVE_HEADING_LOCAL, 0x4F0A, "movehdgind" },
  { FOP_MOVE_TO_OBJ, 0x52C0, "movetoobj" }, { FOP_MOVE_TO_PARTY, 0x54F5, "movetoslot" },
  { FOP_WALK_TO_OBJ_TIMED, 0x534A, "movetoobjd" },
  { FOP_WALK_TO_PARTY_TIMED, 0x550E, "movetoslotd" }, { FOP_WALK_TO_PARTY_OR_VIEW, 0x5429, "movetopc" },
  { FOP_WALK_TO_OBJ, 0x5215, "movetoactor" }, { FOP_WALK_TO_PARTY, 0x5410, "movetoactorS" },
  { FOP_FOLLOW_OBJ, 0x3546, "movetoactorP" }, { FOP_FOLLOW_PARTY, 0x354F, "movetoactorPS" },
  { FOP_COPY_TILES, 0x3D97, "tilecopy" }, { FOP_SCREEN_MODE, 0x3FAF, "screenmode" },
  { FOP_COPY_TILES_REDRAW, 0x3DC5, "copyreq"  }, { FOP_SET_SCROLL_DRIFT, 0x3DF4, "scrollset" },
  { FOP_SCROLL_TO, 0x3E30, "scrollwait" },
  { FOP_SET_SOLID, 0x4867, "setsolid" }, { FOP_SHOW_OBJECT, 0x4CEC, "showobj"  }, { FOP_HIDE_OBJECT, 0x4CF9, "hideobj" },
  { FOP_LOCAL_SET_BYTE, 0x68A5, "locsetimm" }, { FOP_RESULT_FROM_LOCAL, 0x653B, "resfromloc" },
  { FOP_RESULT_FROM_GLOBAL, 0x654E, "resfromglb" },
  { FOP_IF_RESULT_EQUALS, 0x6568, "brresult" }, { FOP_GLOBAL_SET_BIT, 0x6B76, "glbset"   },
  { FOP_GLOBAL_CLEAR_BIT, 0x6BA4, "glbclr" },
  { FOP_IF_STORY_BELOW, 0x6442, "brstory"  }, { FOP_WAIT_MUSIC_FADE, 0x3CBC, "waitapu1" },
  { FOP_FADE_BRIGHTNESS, 0x3CD0, "fadeset"  }, { FOP_WAIT_BRIGHTNESS_FADE, 0x3CFD, "fadewait" },
  { FOP_MOVE_HEADING, 0x4EC7, "slide"    }, { FOP_FACE_OBJ, 0x55A0, "faceobj"  }, { FOP_FACE_PARTY, 0x5605, "facepc" },
  { FOP_LOCAL_SET_WORD, 0x68C6, "loc=imm16" }, { FOP_LOCAL_COPY_BYTE, 0x68E9, "loc=loc8" },
  { FOP_LOCAL_COPY_WORD, 0x6913, "loc=loc16" },
  { FOP_LOCAL_FROM_GLOBAL_BYTE, 0x693D, "loc=glb8"  }, { FOP_LOCAL_FROM_GLOBAL_WORD, 0x6964, "loc=glb16"},
  { FOP_LOCAL_FROM_STORY, 0x698B, "loc=story" },
  { FOP_GLOBAL_SET_BYTE, 0x69A6, "glb=imm8"  }, { FOP_GLOBAL_FROM_LOCAL_BYTE, 0x69C4, "glb=loc8" },
  { FOP_GLOBAL_FROM_LOCAL_WORD, 0x69EB, "glb=loc16" },
  { FOP_LOCAL_ADD_BYTE, 0x6A1F, "loc+=i8"  }, { FOP_LOCAL_ADD_LOCAL_WORD, 0x6A74, "loc+=l16" },
  { FOP_LOCAL_SUB_BYTE, 0x6AA3, "loc-=i8"  },
  { FOP_LOCAL_SUB_WORD, 0x6AC9, "loc-=i16" }, { FOP_LOCAL_SUB_LOCAL_BYTE, 0x6AF1, "loc-=l8"  },
  { FOP_LOCAL_SET_BIT, 0x6B20, "locbitset" },
  { FOP_LOCAL_CLEAR_BIT, 0x6B4B, "locbitclr"}, { FOP_LOCAL_AND_BYTE, 0x6BD2, "loc&=i8"  },
  { FOP_LOCAL_OR_BYTE, 0x6BF7, "loc|=i8"  },
  { FOP_LOCAL_XOR_BYTE, 0x6C1C, "loc^=i8"  }, { FOP_LOCAL_SHIFT_RIGHT, 0x6C41, "loc>>=i8" },
  { FOP_SET_STRING_TABLE, 0x3557, "textstage" }, { FOP_LOCAL_PEEK_BYTE, 0x6792, "peek8"   },
  { FOP_LOCAL_PEEK_WORD, 0x67C7, "peek16" },
  { FOP_OBJ_COLOR_EFFECT, 0x4892, "colorfx"  }, { FOP_START_BATTLE, 0x3A83, "rendezvous" },
  { FOP_ANIM_REPEAT, 0x2F01, "animerep" }, { FOP_WAIT_8, 0x2FCA, "wait08"   },
  { FOP_WAIT_16, 0x2FD2, "wait10"   }, { FOP_WAIT_32, 0x2FCE, "wait20"   },
  { FOP_LEAP_TO_TILE, 0x4D06, "movetick" },
  { FOP_PC_CONTROLLER, 0x3002, "pcctl"    }, { FOP_PC_CONTROLLER_ONCE, 0x2FFD, "pcctlstep" },
};

static int ctObjLoadS(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int idx, int ip, int state);

// The object loaders -- the PC loaders 0x80 (C0/421E, party-aware) and 0x57 / 0x5C / 0x62 / 0x68 / 0x6A / 0x6C / 0x6D (C0/41E4..
// 4214, the char id hardwired), the NPC loaders 0x81 (C0/4476, ROM-direct) and 0x82 (C0/4590, allocated), and the field
// enemy 0x83 (C0/46DF). One body for the graded runner (`ct.exe --sweepops` / `--sweeploader`) and ct_vm.c's step() and
// init pass (F11); the live VM mirrors its C fields from the bytes this body stores. pc_loader_op80.md, object_loader.md.
int CtVmLoaderFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 0; h.ok = 0;
  switch (op) {
      case FOP_LOAD_PC: {
        // C0/421E: load a PC, party-aware. Two bytes, SEC on every path (disasm/notes/pc_loader_op80.md). Not the
        // same as op 0x81 (C0/4476), the always-NPC loader.
        int id = script[(ip + 1) & 0xFFFF];           // 4220 LDA $7F2001,X
        r[TMP_CHAR_ID] = (uint8_t)id;                        // 4224 STA $D9 (8-bit)
        // 4226-4268: a seven-way CMP #n / BNE chain storing this object's index into $018D + id (which object holds
        // PC id); there is no default arm, so an id > 6 stores nothing.
        if (id <= 6) r[FV_PC_OBJECT + id] = (uint8_t)idx;          // 422A LDA $6D / STA $8D (8-bit)
        ctVmPcLoad(r, rom, romLen, idx, id, (ip + 1) & 0xFFFF, &h);   // 421E INY, then join 426A
        break;
      }
      case FOP_LOAD_CRONO: case FOP_LOAD_MARLE: case FOP_LOAD_LUCCA: case FOP_LOAD_FROG: case FOP_LOAD_ROBO: case FOP_LOAD_AYLA:
      case FOP_LOAD_MAGUS: {
        // C0/41E4 / 41EC / 41F4 / 41FC / 4204 / 420C / 4214: seven one-byte siblings of op 0x80 with the PC id
        // hardwired: LDA $6D / STA $8D+id / LDA #id / BRA ->421A (STA $D9 / BRA ->426A, op 0x80's party test). Y stays
        // the op's own IP, so C0/448D's INY gives ip+1. The op -> id mapping is not in address order: op 0x68
        // (C0/41FC) is id 4 and op 0x6A (C0/4204) id 3.
        static const struct { int op, id; } PCIMM[7] = {
          { FOP_LOAD_CRONO, 0 }, { FOP_LOAD_MARLE, 1 }, { FOP_LOAD_LUCCA, 2 }, { FOP_LOAD_ROBO, 3 },  // 41E4 / 41EC / 41F4 / 4204
          { FOP_LOAD_FROG, 4 }, { FOP_LOAD_AYLA, 5 }, { FOP_LOAD_MAGUS, 6 },  // 41FC / 420C / 4214
        };
        int id = 0;
        for (int k = 0; k < 7; k++) if (PCIMM[k].op == op) { id = PCIMM[k].id; break; }
        r[FV_PC_OBJECT + id] = (uint8_t)idx;                     // 41E4/41E6 LDA $6D / STA $8D+id
        r[TMP_CHAR_ID] = (uint8_t)id;                      // 421A STA $D9
        ctVmPcLoad(r, rom, romLen, idx, id, ip, &h);       // 421C BRA ->426A, with Y unmoved
        break;
      }
      case FOP_LOAD_PC_AS_NPC: {
        // C0/4476: the always-NPC object loader: straight-line, ip+2, carry set; a four-store prologue ($1100,X = 3, the
        // always-NPC marker) that falls into the descriptor walk at C0/448D (ctPcLoad, record base $E4:F000). Nothing
        // overwrites $1600,X afterwards. pc_loader_op80.md.
        r[FV_OBJ_STATE + idx] = 0x03;                             // 4476 LDA #03 / 4478 LDX $6D / 447A
        r[FV_OBJ_SOLID + idx] = 0x01;                             // 447D LDA #01 / 447F -- before the id
        int id = script[(ip + 1) & 0xFFFF];          // 4482 INY / 4483 TYX / 4484
        r[FV_OBJ_LOAD_ID + idx] = (uint8_t)id;                      // 4488 LDX $6D / 448A -- the raw operand
        // Y is ip+1 at the fall-through; ctPcLoad does 4490's own INY, so the exit is ip+2.
        h.ip = ctPcLoad(r, rom, romLen, idx, id, (ip + 1) & 0xFFFF);
        h.carry = 1; h.ok = 1; break;                       // 4555 SEC
      }
      case FOP_LOAD_NPC: {
        // C0/4590: load an NPC: LDA #04 / JSR C0/4557 (the $1100,X state, 4559), then the object loader CtObjLoad
        // (`ct.exe --sweeploader`). Two bytes (459A STY $C7; 4667 / 46DB LDX $C7), carry always set. Op 0x83 (C0/46DF) is
        // a separate handler. object_loader.md.
        h.ip = ctObjLoadS(r, rom, romLen, script, idx, ip, 4) & 0xFFFF;
        h.carry = 1; h.ok = 1; break;
      }
      case FOP_LOAD_ENEMY: {
        // C0/46DF: load a field enemy / big sprite. Body C0/46DF..4866, three bytes, one RTS (47FD), carry always set.
        // Its first half is the object loader: C0/4557 is shared (JSR at 46E1 with A = 5), and C0/46E4-476A is
        // C0/4595-461B with the stride and five table offsets changed. The tail differs: no ctLoaderPartySlot and no
        // INC $73. The only out-of-bank transfer is 4825 JSL $C3:0002, the shared LZ.
        r[FV_OBJ_STATE + idx] = 0x05;                                  // 4559 -- state 5 = enemy
        int ip831 = (ip + 1) & 0xFFFF, ip832 = (ip + 2) & 0xFFFF;
        int id83 = script[ip831];                           // 455E
        r[FV_OBJ_LOAD_ID + idx] = (uint8_t)id83;                         // 4564
        r[FV_OBJ_GFX_ADDR + idx] = r[FV_SPRITE_HEAP_CURSOR]; r[FV_OBJ_GFX_ADDR + 1 + idx] = r[FV_SPRITE_HEAP_CURSOR + 1]; // 456C (16-bit) -- staging address
        r[FV_OBJ_PRIO + idx] = 0x20; r[FV_OBJ_PRIO + 1 + idx] = 0x20;          // 4571
        r[FV_OBJ_GFX_BANK + idx] = 0x7F;                                  // 4579 -- the graphics bank
        r[FV_OBJ_FACING + idx] = 0x01;                                  // 457E
        r[FV_OBJ_ANIM_MODE + idx] = 0x00; r[FV_OBJ_ANIM_PHASE + idx] = 0x00;          // 4583 / 4588
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip832; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip832 >> 8);  // 46E9 STY $C7, 16-bit --
        r[FV_OBJ_SOLID + idx] = 0x01;                                  // 46EF    the only surviving IP
        int rec83 = ctLoaderWalk(r, rom, romLen, idx, id83, ROM_FIELD_RECS, 10);   // 46E4-476A
        int e383 = (romLen > rec83) ? MR(rec83) : 0;            // 476F $E4F600,X
        r[TMP_SPRITE_ID] = (uint8_t)e383;                        // 4773 STA $E3
        // The three graphics arms. 4777 LDA $1101,X / CMP #F8 / BCC; the walk above has already run for every id.
        if (id83 >= 0xF8) {
          // 4845 ROM-direct: the sheet is read straight out of a ROM bank, not staged in $7F, so 4861 overwrites the
          // prologue's $1200,X = $7F. 8 of 1471 sites.
          PUT16(r, TMP_TABLE_ENTRY, e383);                       // 484C (16-bit, high byte zeroed)
          int a83 = ctLoaderTbl(r, rom, romLen, 0xAF, e383 * 3, 1);          // 4858
          r[FV_OBJ_GFX_ADDR + idx] = (uint8_t)a83; r[FV_OBJ_GFX_ADDR + 1 + idx] = (uint8_t)(a83 >> 8);
          r[FV_OBJ_GFX_BANK + idx] = (uint8_t)ctLoaderTbl(r, rom, romLen, 0xAF, e383 * 3 + 2, 0);  // 4861
        } else {
          int k83; for (k83 = 0; k83 < 16; k83++) if (r[FV_GFX_SLOT_SPRITE_ID + k83] == (uint8_t)e383) break;
          if (k83 < 16) {
            // 4781 dedup hit: share the owner's staging address. C0/5C90 writes nothing on a hit, and unlike op
            // 0x82's hit arm (4639-4663) there is no party-slot store.
            int own83 = r[FR_GFX_SLOT_OWNER + k83];                         // 5CC2 LDA $0930,X
            r[FV_OBJ_GFX_ADDR + idx] = r[FV_OBJ_GFX_ADDR + own83];                 // 4794 (16-bit)
            r[FV_OBJ_GFX_ADDR + 1 + idx] = r[FV_OBJ_GFX_ADDR + 1 + own83];
          } else {
            // 47FE dedup miss: claim a slot, decompress, advance the cursor.
            for (k83 = 0; k83 < 16; k83++) if (r[FV_GFX_SLOT_SPRITE_ID + k83] == 0xFF) break;   // 5CA5 CMP #FF
            if (k83 >= 16) { h.ip = ip; h.carry = 0; h.ok = 0; break; }  // 5CB0 LDX #4010 / BRL
            r[FV_GFX_SLOT_SPRITE_ID + k83] = (uint8_t)e383;                     // 5CB6-5CBD    C0/2E1E: SEI, force
            r[FR_GFX_SLOT_OWNER + k83] = (uint8_t)idx;                      //   blank, then `2E65 BRA ->2E65`
            PUT16(r, TMP_TABLE_ENTRY, e383);                     // 4805 -- the second $D9 spill
            int sLo83 = ctLoaderTbl(r, rom, romLen, 0xAF, e383 * 3, 1);       // 480F
            int sBk83 = ctLoaderTbl(r, rom, romLen, 0xAF, e383 * 3 + 2, 0);   // 481D
            int cur83 = r[FV_SPRITE_HEAP_CURSOR] | (r[FV_SPRITE_HEAP_CURSOR + 1] << 8);
            r[WR_LZ_SRC_PTR] = (uint8_t)sLo83; r[WR_LZ_SRC_PTR + 1] = (uint8_t)(sLo83 >> 8);
            r[WR_LZ_SRC_PTR + 2] = (uint8_t)sBk83;
            r[WR_LZ_DEST_PTR] = (uint8_t)cur83; r[WR_LZ_DEST_PTR + 1] = (uint8_t)(cur83 >> 8);    // 4814
            r[WR_LZ_DEST_PTR + 2] = 0x7F;                                                 // 4822
            if (sBk83 >= 0xC0) {
              static uint8_t scr83[BANK_BYTES];
              int src83 = ((sBk83 - 0xC0) << 16) | (sLo83 & 0xFFFF);
              if (src83 + 2 <= romLen) {
                int sz83 = (int)ct_lz_decompress_bounded(rom, (size_t)romLen, scr83,
                                                         sizeof scr83, (size_t)src83);
                r[BR_LZ_OUTPUT_LENGTH] = (uint8_t)sz83; r[BR_LZ_OUTPUT_LENGTH + 1] = (uint8_t)(sz83 >> 8);  // 4825 JSL $C3:0002
                g_ctLzSpriteCycles += ct_lz_rom_cycles(rom, (size_t)romLen, (size_t)src83, 1);   // the load's black window
                for (int q = 0; q < sz83 && cur83 + q < BANK_BYTES; q++)
                  r[B7_IMAGE(cur83) + q] = scr83[q];
                cur83 = (cur83 + sz83) & 0xFFFF;                              // 4831 $71 += $0306
                r[FV_SPRITE_HEAP_CURSOR] = (uint8_t)cur83; r[FV_SPRITE_HEAP_CURSOR + 1] = (uint8_t)(cur83 >> 8);
              }
            }
            // 4833 CMP #8000 / BPL (16-bit): the halt fires when the cursor is below $8000, i.e. the staging heap
            // wrapped past $FFFF.
            if (cur83 < 0x8000) { h.ip = ip; h.carry = 0; h.ok = 0; break; }  // 4838 / BRL C0/2E1E
          }
        }
        // Common tail, C0/4799-47FD; all three arms converge here.
        int op283 = script[ip832];                          // 479B, read back via the $C7 spill
        r[TMP_OBJ_SLOT_OPERAND] = (uint8_t)op283;                // 479F
        int n83 = ((op283 & 0x7F) + 1) & 0xFF;                   // 47A1/47A3 -- INC A is 8-bit
        // No allocation here: 47A9 claims $0B88+n unconditionally (`E2 10 AA A5 6D 9D 88 0B`: no scan, no test, no
        // branch).
        r[FV_OBJ_SLOT_OWNER + n83] = (uint8_t)idx;                          // 47A9 STA $0B88,X
        int v83 = ((n83 & 0xFE) << 4) & 0xFFFF;                  // 47AF-47B5 AND #00FE / ASL x4
        PUT16(r, TMP_TILE_BASE_ROW, v83);                                     // 47B6 STA $D9, 16-bit
        int dv83 = (v83 + ((n83 & 1) << 3)) & 0xFFFF;            // 47B9-47C0 AND #0001 / ASL x3 / ADC
        // 47C2 STX $D9 runs under SEP #10, so only $01D9 is written; $01DA keeps the high half of the store above.
        r[TMP_OBJ_SLOT] = (uint8_t)n83;                                       // 47C2 STX $D9, 8-bit
        r[FV_OBJ_TILE_BASE + idx] = (uint8_t)dv83; r[FV_OBJ_TILE_BASE + 1 + idx] = (uint8_t)(dv83 >> 8);   // 47C6, 16-bit
        int tv83 = (n83 << 5) & 0xFFFF;                          // 47CF AND #00FF (clears B) / 47D2 ASL x5
        r[FV_OBJ_TEMPLATE_OFFSET + idx] = (uint8_t)tv83;
        r[FV_OBJ_TEMPLATE_OFFSET + 1 + idx] = (uint8_t)(tv83 >> 8);
        if ((r[FV_OBJ_CLASS + idx] & 0x03) == 0x03) {                  // 47DC-47E3
          // 47E5: the big-sprite arm: STX $AE (8-bit X, $01AF untouched), then JSR C0/E12A (frame 0's chips staged and
          // their DMA to VRAM word $0400, the live records: CtObjStageBig). Reached by 10 of the 1471 sites (record
          // byte+4 = $23). object_loader.md (THE BIG SPRITE'S STAGING).
          CtObjStageBig(r, rom, romLen, idx);
        }
        if (op283 & 0x80) r[FV_OBJ_STATE + idx] = 0x06;                // 47EC-47F4 -- 73 of 1471 sites
        h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;  // 47F9 LDX $C7 / INX / 47FC SEC
      }
      default:
        return 0;
  }
  *out = h; return 1;
}

// ---- The party followers' arms, C0/A26B (member 2) and C0/A2CE (member 3), and their facing / animation arm ----
// C0/9ED1 (after A26B's advance), C0/9F20 (after A2CE's: the same body, only its branch targets differ) and C0/9F6F (a
// hold, both members). X = the ring entry; the arm's Y is $6D (9ED3 / 9F22 LDY $6D), the visiting object, while the
// velocity stores before it go to the member's own slot ($99 / $9B). `y` = $6D. party_follower_ring.md sec. 2, 8.
static void ctFolAnimArm(uint8_t* w, const uint8_t* rom, int romLen, int x, int ys, int cur, int advanced) {
  int y = advanced ? x : ys;                                  // 9ED3 / 9F22 LDY $6D; 9F6F keeps A26B's / A2CE's Y
  w[FV_ANIM_RUN] = 0;                                              // 9ED1 / 9F20 / 9F6F  STZ $E5
  int shape = w[FV_RING_SHAPE + cur];                               // LDA $7F0F00,X
  if (advanced) {
    if (shape != 0 && (shape & 0x04)) {                       // 9ED9 BEQ ->9EFC / 9EDB BIT #04 / BNE ->9EE1
      if (w[FV_RING_PREADJ_Y + cur] == 0) { w[FV_OBJ_ANIM_PHASE + y] = 0; w[FV_OBJ_ANIM_TIMER + y] = 0; return; }   // 9EE1-9EE5 -> 9EF1-9EFB
      CtAnimModeSet(w, y, 0x1B); return;                      // 9EE7-9EEE: fold, CMP #18, BRL ->A254 (unconditional)
    }
    int bx = w[FV_RING_PREADJ_X + cur];                                // 9EFC LDA $7F0D00,X
    if (bx & 0x80) bx = ((bx ^ 0xFF) + 0x21) & 0xFF;          // 9F00 BPL / 9F02 EOR #FF / CLC / ADC #21
    int sh = (bx >> 3) & 0xFF; w[FV_ANIM_SHIFT] = (uint8_t)sh;       // 9F07 LSR x3 / 9F0A STA $DB
    int by = w[FV_RING_PREADJ_Y + cur];                                // 9F0C LDA $7F0D80,X
    if (by & 0x80) by = ((by ^ 0xFF) + 0x21) & 0xFF;          // 9F10 BPL / 9F12 EOR #FF / CLC / ADC #21
    CtAnimDispatch9FF7(w, rom, romLen, y, (by | sh) & 0x7E);  // 9F17 ORA $DB / AND #7E / TAX / JSR ($9FF7,X)
    return;
  }
  if (shape == 0) { ctAnimDispatchXY(w, rom, romLen, x, y, 0); return; }   // 9F75 BEQ ->9FF2 = slot 0 = LDX $6D / BRL ->A1E9
  if (shape & 0x04) {                                         // 9F77 BIT #04 / 9F79 BNE ->9FD3
    int d = w[FV_RING_PREADJ_Y + cur], v = w[FV_RING_VEL_Y + cur];
    if (d == 0 || v == 0 || ((v - d) & 0xFF) == 0) { w[FV_OBJ_ANIM_PHASE + y] = 0; w[FV_OBJ_ANIM_TIMER + y] = 0; }   // 9FD3-9FE4 -> 9FE7
    return;                                                   // 9FE6 RTS
  }
  int ax = w[FV_RING_VEL_X + cur];                                  // 9F7B LDA $7F0C00,X
  if (ax & 0x80) { if (ax & 0x08) ax = (ax - 8) & 0xFF; }     // 9F7F BPL / 9F81 BIT #08 / 9F85 SEC / SBC #08
  else           { if (ax & 0x08) ax = (ax + 8) & 0xFF; }     // 9F8A BIT #08 / 9F8E CLC / ADC #08
  int tx = ((ax ^ 0xFF) + 1 + w[FV_RING_PREADJ_X + cur]) & 0xFF;       // 9F91 EOR #FF / INC A / CLC / ADC $7F0D00,X
  if (tx & 0x80) tx = ((tx ^ 0xFF) + 0x21) & 0xFF;            // 9F99 BPL / 9F9B EOR #FF / CLC / ADC #21
  int sh = (tx >> 3) & 0xFF; w[FV_ANIM_SHIFT] = (uint8_t)sh;         // 9FA0 LSR x3 / 9FA3 STA $DB
  int ay = w[FV_RING_VEL_Y + cur];                                  // 9FA5 LDA $7F0C80,X
  if (ay & 0x80) { if (ay & 0x08) ay = (ay - 8) & 0xFF; }     // 9FA9-9FB2
  else           { if (ay & 0x08) ay = (ay + 8) & 0xFF; }     // 9FB4-9FB9
  int ty = ((ay ^ 0xFF) + 1 + w[FV_RING_PREADJ_Y + cur]) & 0xFF;       // 9FBB EOR #FF / INC A / CLC / ADC $7F0D80,X
  if (ty & 0x80) ty = ((ty ^ 0xFF) + 0x21) & 0xFF;            // 9FC3 BPL / 9FC5 EOR #FF / CLC / ADC #21
  ctAnimDispatchXY(w, rom, romLen, x, y, (ty | sh) & 0x7E);   // 9FCA ORA $DB / AND #7E / TAX / JSR ($9FF7,X)
}
// C0/A26B (member = 1: slot $99, cursor $AC measured against $AB) and C0/A2CE (member = 2: slot $9B, cursor $AD against
// $AC). Both run under C0/300B's SEP #10, so the slot and cursor loads are 8-bit. The default is no velocity
// (A26D-A272 / A2D0-A2D5); the threshold is $18 while the lead moves ($1D32|$1D33, A275-A27B) and $10 when he stands.
// An advance takes the next entry's velocity and its priority pair (A29D-A2C8 / A30A-A335); a hold keeps the entry
// (A288 / A298 LDX $AC; A2CE's still-lead hold re-zeroes the velocity at A2FB-A302, a store of the same 0). Returns the
// entry the arm read; *adv = advanced. y = $6D, the visiting object.
int CtVmFollowerStep(uint8_t* w, const uint8_t* rom, int romLen, int member, int y, int* adv, int* gapOut) {
  int slot = w[member == 1 ? FV_PARTY_MEMBER2 : FV_PARTY_MEMBER3];                // A26B LDY $99 / A2CE LDY $9B
  int curAddr = FV_RING_HEAD + member, prevAddr = curAddr - 1;      // $AC / $AD, against $AB / $AC
  w[FV_OBJ_VEL_X + slot] = 0; w[FV_OBJ_VEL_Y + slot] = 0;                 // A26F / A272 (A2D2 / A2D5)
  int leadMoving = (w[FV_LEAD_VEL_X] | w[FV_LEAD_VEL_X + 1]) != 0;              // A275 LDA $1D32 / ORA $1D33 / BEQ
  int gap = (w[prevAddr] - w[curAddr]) & 0x7F;                // A27D / A28D: SEC / SBC / AND #7F
  int advanced = gap >= (leadMoving ? 0x18 : 0x10);           // A284 CMP #18 / A294 CMP #10, BCS -> advance
  int c;
  if (advanced) {
    c = (w[curAddr] + 1) & 0x7F;                              // A29D LDA $AC / INC A / AND #7F / STA $AC / TAX
    w[curAddr] = (uint8_t)c;
    w[FV_OBJ_VEL_X + slot] = w[FV_RING_VEL_X + c];                        // A2A7-A2BA: the entry's velocity (a zero skips its
    w[FV_OBJ_VEL_Y + slot] = w[FV_RING_VEL_Y + c];                        //   store, over the 0 already there)
    w[FV_OBJ_PRIO + slot] = w[FV_RING_PRIO + c];                        // A2BD / A2C1
    w[FV_OBJ_PRIO + 1 + slot] = w[FV_RING_PRIO2 + c];                        // A2C4 / A2C8
  } else c = w[curAddr];                                      // A288 / A298 LDX $AC
  if (rom && romLen >= 0x10000) ctFolAnimArm(w, rom, romLen, y, slot, c, advanced);   // BRL 9ED1 / 9F20, or 9F6F
  if (adv) *adv = advanced;
  if (gapOut) *gapOut = gap;
  return c;
}

// ---- Ops 0xB0 / 0xAF, the PC controller: C0/3002 (0xB0) and C0/2FFD (0xAF: `JSR C0/3002 / INX / RTS`) ----
// 3002: $0138 non-zero -> TYX / CLC, nothing applied. Else 3009 STY $C7 (16-bit: the op's own IP, 0xAF's too), and by
// $1100,X: 0 -> 3040 ($1A01 = 1, JSR C0/9E29, then the touch probe C0/5B8D / C0/3154), 1 -> 3030 ($1A01 = 1, JSR C0/A26B),
// 2 -> 3020 ($1A01 = 1, JSR C0/A2CE), >= 3 nothing. Every exit is CLC (a yield); 3002 returns the IP unchanged (B0 parks)
// and 2FFD's INX steps over the op. The lead's arm 3040-3054 is `hk->lead` when a host steps the lead itself (the live
// VM: its step is the host's CtPlayerControl, C0/881E); NULL runs the ROM's: C0/9E84 + C0/9E29's apply + the probe.
// field_touch_preempt.md, party_follower_ring.md.
int CtVmPlayerCtlFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx,
                        const CtVmPlayerCtlHooks* hk, CtHRet* out) {
  int op = script[ip];
  if (op != FOP_PC_CONTROLLER_ONCE && op != FOP_PC_CONTROLLER) return 0;
  if (r[FV_CAMERA_ALIGN_BUSY] == 0) {                                       // 3002 LDA $38 / BEQ
    r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);  // 3009 STY $C7
    int st = r[FV_OBJ_STATE + idx];                                 // 300D LDX $6D / 300F LDA $1100,X
    if (st <= 2) r[FV_OBJ_STEP_TICKET + idx] = 1;                         // 3040 / 3030 / 3020 LDA #01 / STA $1A01,X
    if (st == 0) {
      if (hk && hk->lead) hk->lead(hk->ctx, idx);
      else {
        // C0/9E29 starts with JSR C0/9E84, the facing selector (the player's only writer of $1600), before the
        // velocity copy. romLen = 0x10000: only bank $C0 is read ($9FF7's table and $FE00's blink table).
        CtPlayerAnimSelect(r, rom, 0x10000, idx);             // 3047 JSR C0/9E29 -> 9E84
        ct9E29Apply(r, idx);                                  // 9E2C onward
        if (!(r[FV_TOUCH_LATCH] & 0x80)) CtVmTouchRedirect(r);        // 304A-3054: C0/5B8D's carry, then C0/3154
      }
    } else if (st == 1 || st == 2) {
      int adv, gap;
      CtVmFollowerStep(r, rom, romLen, st, idx, &adv, &gap);  // 3037 JSR C0/A26B / 3027 JSR C0/A2CE
      if (hk && hk->follower) hk->follower(hk->ctx, idx, st, adv, gap);
    }
  }
  CtHRet h;
  h.ip = (op == FOP_PC_CONTROLLER_ONCE) ? ((ip + 1) & 0xFFFF) : ip;  // 2FFD's INX vs 3002's bare RTS
  h.carry = 0; h.ok = 1; *out = h;                            // both exits are CLC = yield
  return 1;
}

int CtFieldRunnerOne(uint8_t* r, const uint8_t* rom, int romLen, int idx, int ip, CtHRet* out) {
  // 5A9C STX $6D with DP = $0100 writes $016D. X is still 8-bit here (5A9E's REP #10 comes after), so $016E is
  // left alone.
  r[FR_CURRENT_OBJECT] = (uint8_t)idx;
    int op = r[FV_SCRIPT_IMAGE + 1 + ip];                             // fetch opcode from $7F2001 + IP
    CtHRet h;
    switch (op) {
      case FOP_RETURN: case FOP_CALL: case FOP_CALL_WAIT_START: case FOP_CALL_WAIT_END: case FOP_CALL_PARTY:
      case FOP_CALL_PARTY_WAIT_START: case FOP_CALL_PARTY_WAIT_END:
        CtVmSchedFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c step()
      case FOP_LOAD_NPC:
        CtVmLoaderFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_POKE_BYTE: case FOP_POKE_WORD: case FOP_POKE_LOCAL_BYTE: case FOP_POKE_LOCAL_WORD: {
        // C0/67D7 / 67FB / 680C / 6829, the poke family; the body (CtVmPokeFamily) is shared with the live VM. SEC
        // on every exit.
        int ni = ip;
        CtVmPokeFamily(r, r + FV_SCRIPT_IMAGE + 1, ip, &ni);
        h.ip = ni & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_SET_STORY:
        CtVmStageFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_REFUSE_CALLS: case FOP_ACCEPT_CALLS: case FOP_SET_SOLID: case FOP_SET_SCRIPT_PERIOD: case FOP_SET_PLAYER_CONTROL:
      case FOP_SET_COLLISION_FLAGS: case FOP_SET_SNAP_FLAGS:
        CtVmObjByteFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_SET_SPEED: case FOP_SET_SPEED_LOCAL:
        CtVmSpeedFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_PLACE_AT_TILE: case FOP_PLACE_AT_TILE_LOCAL: case FOP_PLACE_AT_POS: case FOP_SET_SPRITE_PRIORITY:
        CtVmPlaceFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_ANIM_LOOP:
      case FOP_ANIM_AUTO:
        CtVmAnimFamily(r, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c step() -- see the definition
      case FOP_ANIM_LOOP_0:
      case FOP_ANIM_LOOP_1:
        CtVmAnimFamily(r, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c step() -- see the definition
      case FOP_LEAP_TO_TILE:
        // C0/4D06; the body (CtVmOp7A) is shared with the live VM.
        CtVmOp7A(r, rom, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;
      case FOP_WAIT: case FOP_WAIT_4: case FOP_WAIT_8: case FOP_WAIT_16: case FOP_WAIT_32:
        CtVmWaitFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_ANIM_REPEAT:
      case FOP_ANIM_ONCE:
        CtVmAnimFamily(r, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c step() -- see the definition
      case FOP_LOAD_PC:
        CtVmLoaderFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_LOAD_CRONO: case FOP_LOAD_MARLE: case FOP_LOAD_LUCCA: case FOP_LOAD_FROG: case FOP_LOAD_ROBO: case FOP_LOAD_AYLA:
      case FOP_LOAD_MAGUS:
        CtVmLoaderFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_JUMP_FORWARD: case FOP_JUMP_BACK: case FOP_IF_LOCAL_BYTE: case FOP_IF_LOCAL_WORD: case FOP_IF_LOCALS_BYTE:
      case FOP_IF_LOCALS_WORD: case FOP_IF_GLOBAL_BYTE: case FOP_IF_STORY_BELOW:
        CtVmJumpCmpFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_REMOVE_OBJECT: case FOP_PAUSE_OBJECT: case FOP_RESUME_OBJECT:
        CtVmObjEnableFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_TEXTBOX_AUTO: case FOP_TEXTBOX_TOP: case FOP_TEXTBOX_BOTTOM:
        CtVmTextFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c step()
      case FOP_GET_LEAD_CHARACTER: case FOP_GET_OBJECT_FACING: case FOP_GET_PARTY_FACING:
        CtVmObjQueryFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_GET_OBJECT_TILE: case FOP_GET_PARTY_TILE:
        CtVmObjQueryFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_IF_ANY_INPUT_HELD:
        CtVmPadBranchFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_IF_OBJECT_ACTIVE: case FOP_IF_OBJECT_IN_VIEW:
        CtVmObjBranchFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_CHOICE_AUTO: case FOP_CHOICE_TOP: case FOP_CHOICE_BOTTOM:
        CtVmTextFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c step()
      case FOP_START_BATTLE:
        CtVmBattleReqFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c step()
      case FOP_OBJ_COLOR_EFFECT:
        CtVmColorFx(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c step()
      case FOP_SET_STRING_TABLE:
        CtVmStageFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_LOCAL_PEEK_BYTE: case FOP_LOCAL_PEEK_WORD: {
        // C0/6792 / C0/67C7 -- the pointer read; the body is CtVmReadPtrFamily (the live VM runs it too). SEC.
        int ni = ip;
        CtVmReadPtrFamily(r, r + FV_SCRIPT_IMAGE + 1, ip, &ni);
        h.ip = ni & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_LOCAL_ADD_BYTE: case FOP_LOCAL_ADD_LOCAL_WORD: case FOP_LOCAL_SUB_BYTE: case FOP_LOCAL_SUB_WORD:
      case FOP_LOCAL_SUB_LOCAL_BYTE:
      case FOP_LOCAL_SET_BIT: case FOP_LOCAL_CLEAR_BIT: case FOP_LOCAL_AND_BYTE: case FOP_LOCAL_OR_BYTE: case FOP_LOCAL_XOR_BYTE:
      case FOP_LOCAL_SHIFT_RIGHT: {
        // C0/6A1F..6C68 -- the local arithmetic; the body is CtVmLocalArithFamily (the live VM runs it too). SEC.
        int ni = ip;
        CtVmLocalArithFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, &ni);
        h.ip = ni & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_LOCAL_SET_WORD: case FOP_LOCAL_COPY_BYTE: case FOP_LOCAL_COPY_WORD: case FOP_LOCAL_FROM_GLOBAL_BYTE:
      case FOP_LOCAL_FROM_GLOBAL_WORD:
      case FOP_LOCAL_FROM_STORY: case FOP_GLOBAL_SET_BYTE: case FOP_GLOBAL_FROM_LOCAL_BYTE: case FOP_GLOBAL_FROM_LOCAL_WORD: {
        // C0/68C6..6A11, the variable-assignment grid; the body (CtVmVarFamily) is shared with the live VM's step()
        // and init pass. SEC on every exit.
        int ni = ip;
        CtVmVarFamily(r, r + FV_SCRIPT_IMAGE + 1, ip, &ni);
        h.ip = ni & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_FACE_OBJ: case FOP_FACE_PARTY:
        CtVmFaceToFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_WAIT_MUSIC_FADE: case FOP_WAIT_SONG_END:
        CtVmApuPollFamily(r + FV_SCRIPT_IMAGE + 1, ip, ctVmApuPortHost, NULL, &h); break;   // one body, shared with ct_vm.c step()
      case FOP_LOCAL_SET_BYTE:
        CtVmWramOpFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_RESULT_FROM_LOCAL: case FOP_RESULT_FROM_GLOBAL: case FOP_IF_RESULT_EQUALS:
        CtVmResultFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_GLOBAL_SET_BIT: case FOP_GLOBAL_CLEAR_BIT:
        CtVmWramOpFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_FADE_BRIGHTNESS: case FOP_WAIT_BRIGHTNESS_FADE: case FOP_WAIT_COLOR_MATH_FADE:
        CtVmFadeFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_CHANGE_LOCATION:
        CtVmChangeLocFade(r, r + FV_SCRIPT_IMAGE + 1, ip, &h); break;             // C0/3AB7, shared with ct_vm.c step()
      case FOP_CHANGE_LOCATION_LOCAL:
        CtVmChangeLocVars(r, r + FV_SCRIPT_IMAGE + 1, ip, &h); break;             // C0/3B9E, shared with ct_vm.c step()
      case FOP_PALETTE_COLOR_EFFECT:
        CtVmColorSlotOp(r, r + FV_SCRIPT_IMAGE + 1, ip, &h); break;   // one body, shared with ct_vm.c step() + the init pass
      case FOP_WALK_PARTY_TO_TILES: case FOP_REGROUP_PARTY:
        CtVmPartyWalkFamily(r, r + FV_SCRIPT_IMAGE + 1, ip, NULL, &h); break;   // one body, shared with ct_vm.c step()
      case FOP_FADE_COLOR_MATH: case FOP_QUAD_WINDOW:
        // C0/3D07 / C0/3F26; the bodies (CtVmScreenFxOp) are shared with the live VM.
        CtVmScreenFxOp(r, r + FV_SCRIPT_IMAGE + 1, ip, &h); break;
      case FOP_SCREEN_MODE:
        CtVmScreenModeFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, NULL, &h); break;   // one body, shared with ct_vm.c step()
      case FOP_COPY_TILES:
        // C0/3D97: the immediate scripted tile copy (CtVmTileCopyE4, shared with the live VM); this runner keeps the
        // script at $7F:2001.
        CtVmTileCopyE4(r, r + FV_SCRIPT_IMAGE + 1, ip);
        h.ip = (ip + 8) & 0xFFFF; h.carry = 0; h.ok = 1; break;       // 3DC0 LDX $C7 / INX / CLC
      case FOP_COPY_TILES_REDRAW:
        // C0/3DC5: stage a tile copy (CtVmTileStageE5, shared with the live VM): $013E-$0145 and $0117 bit 5; the main
        // loop's C0/1770 copies (ct_vm.c, the $0117 bit-5 service). Exits CLC.
        CtVmTileStageE5(r, r + FV_SCRIPT_IMAGE + 1, ip);
        h.ip = (ip + 8) & 0xFFFF; h.carry = 0; h.ok = 1; break;
      case FOP_SET_SCROLL_DRIFT: case FOP_SET_AUTO_SCROLL: case FOP_SCROLL_TO:
        CtVmScrollFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_ANIM_FRAME:
        CtVmAnimFamily(r, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c step() -- see the definition
      case FOP_SHOW: case FOP_HIDE: case FOP_SHOW_OBJECT: case FOP_HIDE_OBJECT: case FOP_HIDE_SELF_FOR_BATTLE:
        CtVmShowFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_SET_FACING:                                 // SET_FACING (C0/5545) -- CtVmFacingFamily, with its nine
      case FOP_FACE_UP: case FOP_FACE_DOWN: case FOP_FACE_LEFT: case FOP_FACE_RIGHT:  //   siblings: one tail, C0/554B-5556, which also zeroes
      case FOP_OBJECT_FACE_UP: case FOP_OBJECT_FACE_DOWN: case FOP_OBJECT_FACE_LEFT: case FOP_OBJECT_FACE_RIGHT:
      case FOP_SET_FACING_LOCAL: {   // the anim timer $1601,X
        int ni, tg; CtVmFacingFamily(r, r + FV_SCRIPT_IMAGE + 1, ip, idx, &ni, &tg);
        h.ip = ni; h.carry = 0; h.ok = 1; break; }
      case FOP_LOAD_PC_AS_NPC:
        CtVmLoaderFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_LOCAL_RANDOM:
        CtVmRandOp7F(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_SET_SELF_PALETTE:
        CtVmPalOp33(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_CAPTION_BEGIN: case FOP_CAPTION_CLEAR_PAGE_0: case FOP_CAPTION_CLEAR_PAGE_1: case FOP_CAPTION_WRITE:
      case FOP_SET_BG3_SCROLL: case FOP_CAPTION_SET_POSITION:
        CtVmCaptionFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_ADD_ITEM_LOCAL: case FOP_IF_HAS_ITEM: case FOP_ADD_ITEM: case FOP_REMOVE_ITEM: case FOP_IF_HAS_GOLD:
      case FOP_ADD_GOLD: case FOP_REMOVE_GOLD: {
        // The $C1 item and gold family; the body (CtVmItemFamily) is shared with the live VM
        // (disasm/notes/vm_two_implementations.md). Carry is set on every exit.
        int ni = ip;
        CtVmItemFamily(r, r + FV_SCRIPT_IMAGE + 1, ip, &ni);
        h.ip = ni & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_IF_PC_IN_ROSTER: case FOP_ADD_PC_TO_RESERVE: case FOP_REMOVE_PC_FROM_ROSTER: case FOP_IF_PC_IN_PARTY:
      case FOP_COUNT_ITEM:
      case FOP_ADD_PC_TO_PARTY: case FOP_MOVE_PC_TO_RESERVE: case FOP_EQUIP_ITEM: case FOP_DROP_PC_FROM_PARTY:
      case FOP_HEAL_ALL_PCS: case FOP_HEAL_ALL_PCS_HP: case FOP_HEAL_ALL_PCS_MP:
        // The $C2 party family; the body (CtVmPartyGateFamily) is shared with the live VM and sets ip, carry and ok
        // itself (the carry varies).
        CtVmPartyGateFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, &h);
        break;
      case FOP_COPY_BYTES:
        CtVmWramOpFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_OPEN_MENU:
        CtVmMenuReqFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_SET_LOCATION: case FOP_SET_LOCATION_NO_RAMP:
        CtVmChangeLocNow(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_IF_DASH_HELD: case FOP_IF_CONFIRM_HELD: case FOP_IF_A_HELD: case FOP_IF_B_HELD: case FOP_IF_X_HELD:
      case FOP_IF_Y_HELD: case FOP_IF_L_HELD: case FOP_IF_R_HELD:
      case FOP_IF_DASH_PRESSED: case FOP_IF_CONFIRM_PRESSED: case FOP_IF_A_PRESSED: case FOP_IF_B_PRESSED: case FOP_IF_X_PRESSED:
      case FOP_IF_Y_PRESSED: case FOP_IF_L_PRESSED: case FOP_IF_R_PRESSED:
      case FOP_SET_ANIM_DEADLINE:
        CtVmPadBranchFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_LOAD_ENEMY:
        CtVmLoaderFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_PLAY_SOUND: case FOP_PLAY_SONG: case FOP_FADE_MUSIC: case FOP_SOUND_COMMAND:
        CtVmSoundFamily(r, r + FV_SCRIPT_IMAGE + 1, ip, ctVmSoundPostHook, NULL, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_LOCAL_INC_BYTE: case FOP_LOCAL_INC_WORD: case FOP_LOCAL_DEC_BYTE: case FOP_LOCAL_SET_ONE_BYTE:
      case FOP_LOCAL_SET_ONE_WORD: case FOP_LOCAL_SET_ZERO_BYTE: {
        // C0/6C69..6CF0 -- the local INC/DEC/SET; the body is CtVmLocalIncFamily (the live VM runs it too). SEC.
        int ni = ip;
        CtVmLocalIncFamily(r, r + FV_SCRIPT_IMAGE + 1, ip, &ni);
        h.ip = ni & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_YIELD: case FOP_HALT:
        CtVmYieldFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_WALK_TO_PARTY_OR_VIEW: case FOP_WALK_HEADING: case FOP_WALK_TO_OBJ: case FOP_WALK_TO_PARTY: case FOP_WALK_TO_TILE:
      case FOP_WALK_TO_TILE_LOCAL: case FOP_WALK_TO_OBJ_TIMED: case FOP_WALK_TO_PARTY_TIMED: case FOP_WALK_TO_TILE_TIMED:
      case FOP_MOVE_HEADING: case FOP_MOVE_HEADING_LOCAL: case FOP_MOVE_TO_OBJ: case FOP_MOVE_TO_PARTY: case FOP_MOVE_TO_TILE:
      case FOP_MOVE_TO_TILE_LOCAL: case FOP_FOLLOW_OBJ: case FOP_FOLLOW_PARTY:
        CtVmMoverFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c step()
      case FOP_PC_CONTROLLER_ONCE: case FOP_PC_CONTROLLER:  // C0/2FFD / C0/3002, the PC controller
        CtVmPlayerCtlFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, NULL, &h); break;
      default:                                             // not ported -> trap
        h.ip = ip; h.carry = 0; h.ok = 0; break;
    }
  *out = h;
  return h.ok ? -1 : op;
}

int g_ctVmTraceIdx = -1, g_ctVmTraceFrame = -1;

// The SPC's output mailbox port 3, supplied by the host (see op 0xEE, C0/3CC5). Default 0 = low nibble clear, the arm
// that lets the script advance, so a host that never sets it does not wedge the script.
uint8_t g_ctApuPort3 = 0;
uint8_t g_ctApuOut[4] = { 0, 0, 0, 0 };                     // ops 0x48 / 0x49 on $2140-$2143; see move.h
uint8_t g_ctApuPort1 = 0;                                   // op 0xED (C0/3CBD); see move.h

int CtFieldRunner(uint8_t* r, const uint8_t* rom, int romLen, int idx) {
  // C0/5A93 LDA $68 / STA $67, with DP = $0100: the reload is $0168 and the live counter $0167. A budget of 0 wraps
  // to $FF at the first DEC $67, i.e. 256 ops.
  int budget = r[FV_RUNNER_OP_BUDGET];                                 // 5A93 LDA $68
  r[FV_RUNNER_OPS_LEFT] = (uint8_t)budget;                            // 5A95 STA $67 -- the counter is in memory
  int ip = r[FV_OBJ_IP + idx] | (r[FV_OBJ_IP + 1 + idx] << 8);      // 16-bit script IP
  // The $6D latch (5A9C) is written by CtFieldRunnerOne.
  int trapped = -1;
  for (;;) {
    CtHRet h;
    if (idx == g_ctVmTraceIdx)
      printf("  PDISP  f%-3d op %02X  budget=%02X ip=%04X\n", g_ctVmTraceFrame, r[FV_SCRIPT_IMAGE + 1 + ip], budget, ip);
    int op = CtFieldRunnerOne(r, rom, romLen, idx, ip, &h);
    if (!h.ok) { trapped = op; ip = h.ip; break; }
    if (!h.carry) { ip = h.ip; break; }                   // yield -> end the tick (5AB4 BCC ->5ABA)
    ip = h.ip;                                             // continue -> next opcode
    budget = (budget - 1) & 0xFF;                          // 5AB6 DEC $67 -- 8-bit (SEP #20 at 5AAF)
    r[FV_RUNNER_OPS_LEFT] = (uint8_t)budget;
    if (budget == 0) break;                                // 5AB8 BNE ->5AA3
  }
  r[FV_OBJ_IP + idx] = (uint8_t)ip; r[FV_OBJ_IP + 1 + idx] = (uint8_t)(ip >> 8);   // write the IP back
  return trapped;
}

// ---- C0/E952 - C0/EA62: the four-slot sprite-assembly arena; C0/CAD9: the drain's per-object visit ----
// $0BC0..$0BC3 = the owner table (bit 7 set = free, else the owner's $6D); a grant writes $3800 + slot*$200 into
// $0D80,X. The pool is not frame-scoped (C0/CA76's $09A0 gate and raster budget). disasm/notes/anim_drain_cad9.md.

int CtArenaAlloc(uint8_t* r, int idx, int n) {
  // C0/E952 (n=1) / C0/E97A (n=2) / C0/E9AA (n=3). The scan bound is 4/3/2 (4-(n-1)), and a multi-slot claim needs
  // consecutive slots (E984 / E9B4 / E9B9 each BPL back to the INX on the first occupied follower).
  for (int k = 0; k + n <= 4; k++) {                      // E974 CPX #04 / E9A4 #03 / E9DC #02
    int free = 1;
    for (int j = 0; j < n; j++) if (!(r[FV_ARENA_OWNER + k + j] & 0x80)) { free = 0; break; }  // BPL = occupied
    if (!free) continue;
    for (int j = 0; j < n; j++) r[FV_ARENA_OWNER + k + j] = (uint8_t)idx;   // owner := $6D
    int a = 0x3800 + k * 0x200;                           // E95E-E967 TXA/XBA/AND #FF00/ASL/ADC #3800
    r[FV_OBJ_ARENA_BASE + idx] = (uint8_t)a;                         // E96A LDX $6D / E96C STA $0D80,X (16-bit)
    r[FV_OBJ_ARENA_BASE + 1 + idx] = (uint8_t)(a >> 8);
    return 1;                                             // E971 / E9A1 / E9D9 SEC = granted
  }
  return 0;                                               // E978 / E9A8 / E9E0 CLC = pool full
}

void CtArenaFree(uint8_t* r, int idx, int n) {
  // C0/E9E2 (n=1) / C0/E9FF (n=2) / C0/EA1F (n=3), called from C0/B701 once the object's staged-pass
  // count $1B00,X reaches the class arity. Note: once it finds k the ROM frees slots k..k+n-1 without checking that
  // the followers are owned by $6D.
  int bound = 4 - (n - 1);                                // E9F0 #04 / EA0D #03 / EA2D #02
  for (int k = 0; k < bound; k++) {
    if (r[FV_ARENA_OWNER + k] != (uint8_t)idx) continue;          // E9EB / EA08 / EA28 CMP $6D
    for (int j = 0; j < n; j++) r[FV_ARENA_OWNER + k + j] = 0x80; // E9F9 / EA16-EA19 / EA36-EA3C
    return;
  }
  // not found -> silent no-op (E9F4 / EA11 / EA31)
}

void CtArenaFreeRun(uint8_t* r, int idx) {
  // C0/EA42: the class-agnostic release: free every consecutive slot owned by $6D (1 to 4). Used by the camera-window
  // falling edge (C0/A918) and the scene-entry sweep (C0/B117); not the same as CtArenaFree(r, idx, 1), which would
  // leak a class-2 object's other two slots. EA42 has no SEP/REP; X is 8-bit on entry.
  int k = 0;
  for (; k < 4; k++) if (r[FV_ARENA_OWNER + k] == (uint8_t)idx) break;   // EA44-EA4E
  if (k == 4) return;                                            // EA50 RTS
  for (;;) {
    r[FV_ARENA_OWNER + k] = 0x80;                                        // EA51-EA53
    if (++k == 4) return;                                        // EA56-EA59
    if (r[FV_ARENA_OWNER + k] != (uint8_t)idx) return;                   // EA5B-EA60
  }
}

// A 24-bit read as the handlers' `LDA [$D3],Y` sees it. HiROM: banks $C0-$FF are ROM at file offset (bank-$C0)<<16;
// $7E/$7F are WRAM; banks $00-$3F (and $80-$BF) expose $7E:0000-1FFF below $2000. Anything else is not modelled and
// returns 0 (the live sprite tables use banks $D2/$D3/$D4).
static int romRead24(const uint8_t* r, const uint8_t* rom, int romLen, int bank, int addr) {
  bank &= 0xFF; addr &= 0xFFFF;
  if (bank >= 0xC0) { int off = ((bank - 0xC0) << 16) | addr; return off < romLen ? MR(off) : 0; }
  if (bank == 0x7E || bank == 0x7F) return r[((bank - 0x7E) << 16) | addr];
  if ((bank <= 0x3F || (bank >= 0x80 && bank <= 0xBF)) && addr < 0x2000) return r[addr];
  return 0;
}

// The same read as a flat 24-bit address, for the two copiers' `[$CD],Y` / `$D20000,X` forms, both
// of which can carry out of their base bank.
static int romRead24Flat(const uint8_t* r, const uint8_t* rom, int romLen, int a24) {
  return romRead24(r, rom, romLen, (a24 >> 16) & 0xFF, a24 & 0xFFFF);
}

// C0/CC3F-CC76: the pixel copy and its two copiers, by bit 14 of each tile word: C0/E534 (set: through $2180 and
// the bit-reversal table $C0:FD00, the horizontal flip) and C0/E687 (clear: direct, DB = $7F). CtBlitSeg: one staging
// run of `n` tiles from tile-word offset `wOff`, written at the arena base + `dOff`; `wIdx` = the run reads $0D80,X
// with the word $6D/$6E (the second run of a two-segment leg). anim_drain_cad9.md sec. 11.
typedef struct { int dOff; int wOff; int n; int wIdx; } CtBlitSeg;

static void ctAnimBlit(uint8_t* r, const uint8_t* rom, int romLen, int idx,
                       int rec, int recBank, const CtBlitSeg* seg) {
  int gfxBank = r[FV_OBJ_GFX_BANK + idx];                            // $CF
  int gfxAddr = r[FV_OBJ_GFX_ADDR + idx] | (r[FV_OBJ_GFX_ADDR + 1 + idx] << 8);   // $CD/$CE
  int bi = seg->wIdx ? (r[FR_CURRENT_OBJECT] | (r[FR_CURRENT_OBJECT + 1] << 8)) : idx;                    // see CtBlitSeg
  int dst = ((r[FV_OBJ_ARENA_BASE + bi] | (r[FV_OBJ_ARENA_BASE + 1 + bi] << 8)) + seg->dOff) & 0xFFFF;    // $D0 (CC1B / D5C4..)
  for (int t = 0; t < seg->n; t++) {
    int wo = seg->wOff + t * 2;
    int w = romRead24(r, rom, romLen, recBank, rec + wo)
          | (romRead24(r, rom, romLen, recBank, rec + wo + 1) << 8);      // CC5D LDA [$D3],Y
    int off = (w & 0x07FF) << 5;
    int d = (dst + t * 0x20) & 0xFFFF;
    if (w & 0x4000) {                                       // CC5F BIT #4000 -> C0/E534
      // `LDA [$CD],Y` is a 24-bit add, so it can carry out of $CF into the next bank.
      int base = ((gfxBank & 0xFF) << 16) | gfxAddr;
      for (int i = 0; i < 32; i++)
        r[B7_IMAGE((d + i) & 0xFFFF)] =
            MR(0xFD00 + romRead24Flat(r, rom, romLen, base + off + i));   // E546 LDA $FD00,X
    } else {                                                // C0/E687
      int sb = (gfxBank == 0x7F || gfxBank == 0xD2 || gfxBank == 0xD3 || gfxBank == 0xD4)
             ? gfxBank : 0xD5;                              // E699-E6B3, else E6B6's hardcoded $D5
      int x = (gfxAddr + off) & 0xFFFF;                     // E691 CLC / ADC $CD -- a 16-bit add
      for (int i = 0; i < 32; i++)
        r[B7_IMAGE((d + i) & 0xFFFF)] =
            (uint8_t)romRead24Flat(r, rom, romLen, ((sb & 0xFF) << 16) + x + i);
    }
  }
}

// C0/CC17-CDBE, the tile half, shared by the three classes: CC17-CC3B the frame record pointer (ctAnimRec),
// CC3F-CC76 the pixel copy (ctAnimBlit), CC78-CCB4 the upload queue append (ctAnimAppend), CCB6-CDBE the OBJ template
// (ctAnimTemplate). ctAnimRec: $1380,X + frame * stride ($28 / $50 / $78 by class), bank $1300,X. anim_drain_cad9.md.
static int ctAnimRec(const uint8_t* r, int idx, int stride) {
  return ((r[FV_OBJ_ASM_ADDR + idx] | (r[FV_OBJ_ASM_ADDR + 1 + idx] << 8)) + r[FV_OBJ_FRAME + idx] * stride) & 0xFFFF;
}

// CC78-CCB4: the upload-queue append, once per sprite by the pass that returns CLC (CCA8, CFA8, D380, D858, DB17):
// seven 16-bit tables $0940-$09A0, cursor $79 by 2. The B offsets and lengths differ per class. anim_drain_cad9.md.
static void ctAnimAppend(uint8_t* r, int idx, int dstBOff, int srcBOff, int lenA, int lenB) {
  int dstA = ((r[FV_OBJ_TILE_BASE + idx] | (r[FV_OBJ_TILE_BASE + 1 + idx] << 8)) & 0x01FF) << 4;   // CC7C-CC85
  int srcA = r[FV_OBJ_ARENA_BASE + idx] | (r[FV_OBJ_ARENA_BASE + 1 + idx] << 8);                     // CC94, the arena base
  int q = r[FV_ANIM_UPLOAD_CURSOR] & 0xFF;                                               // $79, the 2-byte cursor
  #define CT_QW(tbl, v) do { r[(tbl) + q] = (uint8_t)(v); r[(tbl) + q + 1] = (uint8_t)((v) >> 8); } while (0)
  CT_QW(FR_OBJ_UPLOAD_DST_A, dstA);                                                    // CC88
  CT_QW(FR_OBJ_UPLOAD_DST_A + 0x20, (dstA + dstBOff) & 0xFFFF);                               // CC8C-CC8F
  CT_QW(FR_OBJ_UPLOAD_SRC_A, srcA);                                                    // CC99
  CT_QW(FR_OBJ_UPLOAD_SRC_A + 0x20, (srcA + srcBOff) & 0xFFFF);                               // CC9D-CCA0
  CT_QW(FR_OBJ_UPLOAD_LEN_A, lenA);                                                    // CCA3-CCA6
  CT_QW(FR_OBJ_UPLOAD_LEN_B, lenB);                                                    // CCA9
  int used = ((r[FR_OBJ_UPLOAD_USED + q] | (r[FR_OBJ_UPLOAD_USED + 1 + q] << 8)) + 1) & 0xFFFF;        // CCAC INC, 16-bit
  r[FR_OBJ_UPLOAD_USED + q] = (uint8_t)used; r[FR_OBJ_UPLOAD_USED + 1 + q] = (uint8_t)(used >> 8);
  q = (q + 2) & 0xFF;                                                     // CCAF/CCB0 INX INX
  r[FR_OBJ_UPLOAD_USED + q] = 0; r[FR_OBJ_UPLOAD_USED + 1 + q] = 0;                                   // CCB1 STZ, also 16-bit
  r[FV_ANIM_UPLOAD_CURSOR] = (uint8_t)q;                                                 // CCB4 STX $79
  #undef CT_QW
}

// CCB6-CDBE: the OBJ template at $7F4802 + $1700,X, once per sprite: `pieces` 8-byte entries, +2/+3, +4, +6 and +7
// written; `recOff` = past the tile words ($20 / $40 / $60 by class). Class 0 picks the priority by each piece's +4
// against #E8, classes 1 and 2 by piece index. g_ctAnimShown: `$0F01,X` as it stood when the template was last
// written (FF = none since the scene's init), what CtAnimShownFrame returns. anim_drain_cad9.md.
static uint8_t g_ctAnimShown[64];
// ...and what each record ($7F:4802 / $7F:4BC2, 8 bytes a piece, [its offset / 8]) holds: the object whose template or rebuild
// (the drain's, or C0/CB0A's after a fight) wrote it last, that object's `$0F01,X` then, and the piece. By the record, not by the
// reader: two enemies may stand in one slot (`$1700,X` equal), and a 12-piece sprite's records run over the next two sets
// (loc 145). by -1 = nobody has written it since the objects were set up. A 24-piece sprite (class 3) is not here: both
// writers leave it alone (C0/CAFF, C0/CB2F `CLC / RTS`), and the one that is its own, C0/E12A, stages frame 0 only.
typedef struct { int16_t by; uint8_t frame, piece; } CtRecordOf;
static CtRecordOf g_ctRecord[128];
static CtRecordOf* ctRecord(const uint8_t* r, int idx, int e) {
  return &g_ctRecord[(((r[FV_OBJ_TEMPLATE_OFFSET + idx] | (r[FV_OBJ_TEMPLATE_OFFSET + 1 + idx] << 8)) >> 3) + e) & 0x7F];
}
static void ctRecordsForget(void) { for (int k = 0; k < 128; k++) g_ctRecord[k] = (CtRecordOf){ -1, 0xFF, 0 }; }
// The records of a WRAM that came from elsewhere (a snapshot, a seed): each drawn object's hold the frame it committed,
// but one between its commit and its last staging visit (`$1B00,X`), whose template is still the frame before.
void CtObjRecordsFromImage(const uint8_t* r) {
  ctRecordsForget(); CtDrawListClear();
  for (int o = 0; o < 64; o++) {
    const int idx = o * 2, cls = r[FV_OBJ_CLASS + idx] & 3, staged = r[MR_FIELD_OBJ_STAGED_PASSES + idx] & 0x7F;
    if ((r[FV_OBJ_DRAW_UNLINKED + idx] & 0x80) || cls == 3 || r[FV_OBJ_FRAME + idx] == 0xFF || (staged && staged <= cls)) continue;
    for (int e = 0; e < 4 * (cls + 1); e++) *ctRecord(r, idx, e) = (CtRecordOf){ (int16_t)o, r[FV_OBJ_FRAME + idx], (uint8_t)e };
  }
}
uint8_t CtAnimShownFrame(int obj) { return (obj >= 0 && obj < 64) ? g_ctAnimShown[obj] : 0xFF; }
// ...and the priority pair its pieces took: each record's attribute (+7) is written by the template alone -- `$0F81,Y |
// $0D01,Y` and one of `$0C00,Y` / `$0C01,Y` (CD47.. / D4C6..) -- and the emitters store only the position (+0 / +1). So a
// change of `$0C00,X` / `$0C01,X` (the mover's C0/AD90, op 0x8E) reaches the screen at the object's NEXT template.
static uint8_t g_ctAnimShownPrio[64][2], g_ctAnimShownOk[64];
int CtAnimShownPrio(int obj, uint8_t* p0, uint8_t* p1) {
  if (obj < 0 || obj >= 64 || !g_ctAnimShownOk[obj]) return 0;
  *p0 = g_ctAnimShownPrio[obj][0]; *p1 = g_ctAnimShownPrio[obj][1];
  return 1;
}

// `dst` = where the record set goes, at its +2: $7F:4802 + $1700,X for the drain's template (CD47..), $7F:4BC2 for the
// live records C0/CB0A's arms rebuild (CDF0..); `track` = whether the port's "shown template" trackers follow it.
static void ctAnimTemplateTo(uint8_t* r, const uint8_t* rom, int romLen, int idx, int rec, int recBank, int pieces,
                             int recOff, int e8Test, int jumpAt, int dst, int track);
static void ctAnimTemplate(uint8_t* r, const uint8_t* rom, int romLen, int idx,
                           int rec, int recBank, int pieces, int recOff, int e8Test, int jumpAt) {
  ctAnimTemplateTo(r, rom, romLen, idx, rec, recBank, pieces, recOff, e8Test, jumpAt, B7_OBJ_PIECES_STAGED, 1);
}
static void ctAnimTemplateTo(uint8_t* r, const uint8_t* rom, int romLen, int idx, int rec, int recBank, int pieces,
                             int recOff, int e8Test, int jumpAt, int dst, int track) {
  if (track && idx >= 0 && idx < 0x80 && !(idx & 1)) g_ctAnimShown[idx >> 1] = r[FV_OBJ_FRAME + idx];   // (THE TEMPLATE'S FRAME)
  int base = r[FV_OBJ_TEMPLATE_OFFSET + idx] | (r[FV_OBJ_TEMPLATE_OFFSET + 1 + idx] << 8);   // CCB8 8-bit LDX / CCBA 16-bit LDA / CCBF TAX
  int y16 = r[FR_CURRENT_OBJECT] | (r[FR_CURRENT_OBJECT + 1] << 8);                // CD2C LDY $6D, Y 16-bit (REP #10 at CCBD)
  if (track && idx >= 0 && idx < 0x80 && !(idx & 1)) {   // (THE TEMPLATE'S PRIORITY)
    g_ctAnimShownPrio[idx >> 1][0] = r[FV_OBJ_PRIO + y16]; g_ctAnimShownPrio[idx >> 1][1] = r[FV_OBJ_PRIO + 1 + y16]; g_ctAnimShownOk[idx >> 1] = 1; }
  int tile = r[FV_OBJ_TILE_BASE + y16] & 0xFF;                     // CD2E, an 8-bit load
  int attr = (r[FV_OBJ_PALETTE + y16] | r[FV_OBJ_TILE_BASE + 1 + y16]) & 0xFF; // CD47-CD4D -> $D9
  for (int e = 0; e < pieces; e++) {
    *ctRecord(r, idx, e) = (CtRecordOf){ (int16_t)(idx >> 1), r[FV_OBJ_FRAME + idx], (uint8_t)e };        // (THE RECORD'S WRITER)
    int p = (dst + base + e * 8) & 0xFFFF;
    int xd = romRead24(r, rom, romLen, recBank, rec + recOff + e * 2);     // CCC5 LDA [$D3],Y
    int yd = romRead24(r, rom, romLen, recBank, rec + recOff + 1 + e * 2); // CCD8
    r[B7_IMAGE(p)]     = (uint8_t)xd;                                     // +2
    r[B7_IMAGE(p) + 1] = (uint8_t)((xd & 0x80) ? 0xFF : 0x00);            // +3, CCCB BPL sign-extend
    r[B7_IMAGE(p) + 2] = (uint8_t)yd;                                     // +4
    // +6: the tile advances by 2 per piece, plus one extra $10 in class 2 only, at a point that differs between its
    // geometries (DA02, non-$68: before piece 8; DCA9, $68: before piece 4). `jumpAt` < 0 means none.
    int tn = tile + e * 2 + ((jumpAt >= 0 && e >= jumpAt) ? 0x10 : 0);
    r[B7_IMAGE(p) + 4] = (uint8_t)(tn & 0xFF);                            // CD35 / DA00-DA03
    int pr = e8Test ? ((r[B7_IMAGE(p) + 2] >= 0xE8) ? r[FV_OBJ_PRIO + 1 + y16] : r[FV_OBJ_PRIO + y16])
                    : ((e < 4) ? r[FV_OBJ_PRIO + y16] : r[FV_OBJ_PRIO + 1 + y16]);
    r[B7_IMAGE(p) + 5] = (uint8_t)(attr | pr);                            // +7
  }
}

// C0/CBDC: class 0 (4 OBJ pieces): resolve, guard, allocate, commit, then the tile half (CC17-CDBE). Class 0 never
// returns SEC (its three RTS, CC03/CC09/CDC7, are all carry-clear), so the drain pops it after one visit; the
// resumable SEC protocol is classes 1 and 2's. `ct.exe --sweepcad9` checks it against the ROM.
static int ctAnimClass0(uint8_t* r, const uint8_t* rom, int romLen, int idx) {
  // CBF2-CBFE. CtFieldFrameLookup already folds in the $1780,X == 3 -> $1301,X short-circuit, so it is not
  // repeated here.
  int fb = CtFieldFrameLookup(r, rom, romLen, idx);
  if (fb < 0) return 0;                                   // CC01 BCS not taken -> CC03 RTS, C clear
  if (fb == r[FV_OBJ_FRAME + idx]) return 0;                    // CC04 CMP / CC07 BNE -> CC09 CLC/RTS
  r[TMP_ANIM_NEW_FRAME] = (uint8_t)fb;                    // CC0B STA $EE (DP = $0100)
  if (!CtArenaAlloc(r, idx, 1)) return 0;                 // CC0D JSR E952 / CC10 BCC -> CC09:
                                                          //   pool full -> the frame is dropped and
                                                          //   $0F01 keeps its old value
  r[FV_OBJ_FRAME + idx] = (uint8_t)fb;                          // CC12-CC14: the commit
  { static const CtBlitSeg SEG = { 0x000, 0x00, 16, 0 };  // CC17-CDBE, the whole tile half
    int rec = ctAnimRec(r, idx, 0x28), bk = r[FV_OBJ_ASM_BANK + idx];
    ctAnimBlit(r, rom, romLen, idx, rec, bk, &SEG);
    ctAnimAppend(r, idx, 0x100, 0x100, 0x0100, 0x0100);
    ctAnimTemplate(r, rom, romLen, idx, rec, bk, 4, 0x20, 1, -1); }
  // CDBF LDX $6D runs with X 16-bit (REP #10 at CCBD; SEP #10 only at CDC4), so the INC uses the word $6D/$6E.
  int x16 = r[FR_CURRENT_OBJECT] | (r[FR_CURRENT_OBJECT + 1] << 8);                 // DP = $0100
  r[MR_FIELD_OBJ_STAGED_PASSES + x16] = (uint8_t)(r[MR_FIELD_OBJ_STAGED_PASSES + x16] + 1);       // CDC1 INC $1B00,X (staged-pass count)
  return 0;                                               // CDC6 CLC / CDC7 RTS
}

// C0/CEF5: class 1 (8 OBJ pieces, a $50-byte record, two consecutive arena slots). CF0B-CF1E: $1780,X == 3 -> CF21
// (one visit, 32 tiles, CLC); ($1B00,X & $7F) == 0 -> D28A, pass 1 (SEC); otherwise D30D, pass 2 (CLC).
// anim_drain_cad9.md sec. 8.
static int ctAnimClass1(uint8_t* r, const uint8_t* rom, int romLen, int idx) {
  int mode3 = (r[FV_OBJ_ANIM_PLAY + idx] == 3);                     // CF0B-CF12 CMP #03
  int x16 = r[FR_CURRENT_OBJECT] | (r[FR_CURRENT_OBJECT + 1] << 8);                 // DP = $0100
  int rec = ctAnimRec(r, idx, 0x50), bk = r[FV_OBJ_ASM_BANK + idx];   // class-1 record stride $50
  if (!mode3 && (r[MR_FIELD_OBJ_STAGED_PASSES + idx] & 0x7F) != 0) {          // CF14-CF1B -> D30D, pass 2
    static const CtBlitSeg S2 = { 0x200, 0x20, 16, 0 };   // D30F: base + $200, tile words 16..31
    ctAnimBlit(r, rom, romLen, idx, rec, bk, &S2);
    ctAnimAppend(r, idx, 0x100, 0x200, 0x0200, 0x0200);   // D380: dstB +$100 but srcB +$200
    ctAnimTemplate(r, rom, romLen, idx, rec, bk, 8, 0x40, 0, -1);   // D3B9 LDY #0040, 8 pieces
    r[MR_FIELD_OBJ_STAGED_PASSES + x16] = (uint8_t)(r[MR_FIELD_OBJ_STAGED_PASSES + x16] + 1);     // D4F0, word-indexed
    return 0;                                             // D4F5 CLC / D4F6 RTS
  }
  // CF21 (mode 3) and D28A (pass 1) share the resolve/guard/allocate/commit. CtFieldFrameLookup
  // already folds the `$1780 == 3 -> $1301,X` case, which is exactly what CF21 reads directly.
  int fb = CtFieldFrameLookup(r, rom, romLen, idx);       // CF21 / D28A JSR C0/CB3A
  if (fb < 0) return 0;                                   // D28D BCS not taken -> D28F RTS
  if (fb == r[FV_OBJ_FRAME + idx]) return 0;                    // CF24-CF2A / D290-D296
  r[TMP_ANIM_NEW_FRAME] = (uint8_t)fb;                    // CF2B / D297 STA $EE
  if (!CtArenaAlloc(r, idx, 2)) return 0;                 // CF2D / D299 JSR C0/E97A -- two slots;
                                                          //   CF30 / D29C BCC -> drop the frame
  r[FV_OBJ_FRAME + idx] = (uint8_t)fb;                          // CF32-CF34 / D29E-D2A0
  rec = ctAnimRec(r, idx, 0x50);   // CC22/D2A3: the multiplier reads $0F01 after the commit, so
                                   // the record must be re-resolved here. Pass 2 has no commit
                                   // and correctly keeps the value resolved at entry.
  if (mode3) {
    static const CtBlitSeg S = { 0x000, 0x00, 32, 0 };    // CF6B #0020: both slots in one visit
    ctAnimBlit(r, rom, romLen, idx, rec, bk, &S);
    ctAnimAppend(r, idx, 0x100, 0x200, 0x0200, 0x0200);   // CFA8
    ctAnimTemplate(r, rom, romLen, idx, rec, bk, 8, 0x40, 0, -1);   // CFE3 LDY #0040
    r[MR_FIELD_OBJ_STAGED_PASSES + x16] = (uint8_t)(r[MR_FIELD_OBJ_STAGED_PASSES + x16] + 1);     // D11A  -- two increments in one visit,
    r[MR_FIELD_OBJ_STAGED_PASSES + x16] = (uint8_t)(r[MR_FIELD_OBJ_STAGED_PASSES + x16] + 1);     // D11D     so B701 sees the arity at once
    return 0;                                             // D122 CLC / D123 RTS
  }
  { static const CtBlitSeg S1 = { 0x000, 0x00, 16, 0 };   // D2A7: base, tile words 0..15.
    ctAnimBlit(r, rom, romLen, idx, rec, bk, &S1); }      //   Pass 1 does not append or build.
  r[MR_FIELD_OBJ_STAGED_PASSES + idx] = (uint8_t)(r[MR_FIELD_OBJ_STAGED_PASSES + idx] + 1);       // D308, byte-indexed (D304 SEP #30)
  return 1;                                               // D30B SEC -- "call me again"
}

// C0/D4F7: class 2 (12 OBJ pieces, a $78-byte record, three consecutive arena slots). Anim mode 3 returns SEC having
// done nothing (D50D-D514); $1B00,X & $7F picks the pass (D515-D51E) and $0D00,X == $68 one of two staging
// geometries. Phase 0 holds the lookup, guard, allocation and commit. anim_drain_cad9.md sec. 9.
static int ctAnimClass2(uint8_t* r, const uint8_t* rom, int romLen, int idx) {
  if (r[FV_OBJ_ANIM_PLAY + idx] == 3) return 1;                     // D510-D514: SEC, and NO work done
  int n = r[MR_FIELD_OBJ_STAGED_PASSES + idx] & 0x7F;                         // D515-D518
  int x16 = r[FR_CURRENT_OBJECT] | (r[FR_CURRENT_OBJECT + 1] << 8);
  // D520/D52D/D539: the low byte of $0D00,X picks one of two staging geometries (where each run lands and which tile
  // words it takes).
  int v68 = ((r[FV_OBJ_TILE_BASE + idx] & 0xFF) == 0x68);
  int rec = ctAnimRec(r, idx, 0x78), bk = r[FV_OBJ_ASM_BANK + idx];   // class-2 record stride $78
  //                                     dOff  wOff  n
  static const CtBlitSeg P0A[2] = { { 0x000, 0x00, 8, 0 }, { 0x200, 0x10, 8, 1 } };  // D546 / D5C4 (word)
  static const CtBlitSeg P0B[1] = { { 0x000, 0x00, 16, 0 } };                        // D608
  static const CtBlitSeg P1A[2] = { { 0x100, 0x20, 8, 0 }, { 0x300, 0x30, 8, 1 } };  // D68F / D6F4 (word)
  static const CtBlitSeg P1B[2] = { { 0x200, 0x20, 8, 0 }, { 0x400, 0x30, 8, 1 } };  // D73C / D7A1 (word)
  static const CtBlitSeg P2A[1] = { { 0x400, 0x40, 16, 0 } };                        // D7E7
  static const CtBlitSeg P2B[2] = { { 0x300, 0x40, 8, 0 }, { 0x500, 0x50, 8, 1 } };  // DA6B / DACE (word)
  if (n == 0) {                                           // D51A BEQ -> D52D -> D546 / D608
    int fb = CtFieldFrameLookup(r, rom, romLen, idx);     // D546 / D608 JSR C0/CB3A
    if (fb < 0) return 0;                                 // D549 BCS not taken -> D54B RTS
    if (fb == r[FV_OBJ_FRAME + idx]) return 0;                  // D54C-D552 the equality guard
    r[TMP_ANIM_NEW_FRAME] = (uint8_t)fb;                  // D553 / D615 STA $EE
    if (!CtArenaAlloc(r, idx, 3)) return 0;               // D555 / D617 JSR C0/E9AA -- three slots
    r[FV_OBJ_FRAME + idx] = (uint8_t)fb;                        // D55A-D55C / D61C-D61E
    rec = ctAnimRec(r, idx, 0x78);                        // the commit moved $0F01, so re-resolve
    if (v68) ctAnimBlit(r, rom, romLen, idx, rec, bk, &P0B[0]);
    else { ctAnimBlit(r, rom, romLen, idx, rec, bk, &P0A[0]);
           ctAnimBlit(r, rom, romLen, idx, rec, bk, &P0A[1]); }
    r[MR_FIELD_OBJ_STAGED_PASSES + idx] = (uint8_t)(r[MR_FIELD_OBJ_STAGED_PASSES + idx] + 1);     // D603 / D686, byte-indexed
    return 1;                                             // SEC
  }
  if (n == 1) {                                           // D51C CMP #01 / D51E BEQ -> D539
    const CtBlitSeg* p1 = v68 ? P1B : P1A;
    ctAnimBlit(r, rom, romLen, idx, rec, bk, &p1[0]);
    ctAnimBlit(r, rom, romLen, idx, rec, bk, &p1[1]);
    r[MR_FIELD_OBJ_STAGED_PASSES + idx] = (uint8_t)(r[MR_FIELD_OBJ_STAGED_PASSES + idx] + 1);     // D733 / D7E0, byte-indexed
    return 1;                                             // SEC
  }
  if (v68) { ctAnimBlit(r, rom, romLen, idx, rec, bk, &P2B[0]);
             ctAnimBlit(r, rom, romLen, idx, rec, bk, &P2B[1]);
             ctAnimAppend(r, idx, 0x100, 0x100, 0x0100, 0x0500); }   // DB07
  else     { ctAnimBlit(r, rom, romLen, idx, rec, bk, &P2A[0]);
             ctAnimAppend(r, idx, 0x300, 0x500, 0x0500, 0x0100); }   // D848 -- note the swap
  ctAnimTemplate(r, rom, romLen, idx, rec, bk, 12, 0x60, 0, v68 ? 4 : 8);  // D893/DB52 LDY #0060;
                                                          // DCA9 jumps at piece 4, DA02 at 8
  r[MR_FIELD_OBJ_STAGED_PASSES + x16] = (uint8_t)(r[MR_FIELD_OBJ_STAGED_PASSES + x16] + 1);       // DA62 / DD21, word-indexed
  return 0;                                               // CLC -- the object is finally popped
}

int CtAnimDrainVisit(uint8_t* r, const uint8_t* rom, int romLen, int idx) {
  // C0/CAD9. Four gate tests, all returning CLC (CLC makes C0/CA76 pop the object; SEC would keep it at the head).
  if (r[FV_OBJ_STATE + idx] & 0x80) return 0;                   // CADE BPL: bit 7 set = destroyed/inactive
  int a = r[FV_OBJ_VISIBLE + idx];
  if (a == 0 || (a & 0x80)) return 0;                     // CAE5 BEQ / CAE7 BMI (any $01-$7F passes)
  if (r[FV_OBJ_ACTIVE + idx] == 0) return 0;                     // CAEC: outside the camera window
  switch (r[FV_OBJ_CLASS + idx] & 3) {                          // CAEE-CAFD: the sprite's piece count
    case 0:  return ctAnimClass0(r, rom, romLen, idx);    // CAF3 BEQ / CB01 BRL C0/CBDC -- 4 pieces
    case 1:  return ctAnimClass1(r, rom, romLen, idx);    // CAF9 BRA / CB04 BRL C0/CEF5 -- 8 pieces
    case 2:  return ctAnimClass2(r, rom, romLen, idx);    // CAFD BEQ / CB07 BRL C0/D4F7 -- 12 pieces
    default: return 0;                                    // CAFF CLC/RTS -- class 3 is never drawn
                                                          // by this pass (C0/E12A handles it).
  }
}

// ---- C0/B701 (the release) and C0/CA76 (the FIFO drain) ----
// With the enqueue (C0/C98A, from C0/00D3's A810) and the visit (C0/CAD9, from C0/00D6) they close the arena's
// lifecycle within one frame; the free is the draw pass's (C0/00DB -> B271 -> B309 -> B701, the only caller of
// E9E2 / E9FF / EA1F). anim_drain_cad9.md.

// C0/B788 (reposition) and C0/B8CA (instantiate): class 0's two OAM emitters (anim_drain_cad9.md sec. 13-14). They
// write +0/+1 of the record; B7D9/B836 classify the screen Y ($C5/$C6): path A >= $100, B $80..$FF, C <= $7F.
// ctOamClamp: the Y clamp per class and path; `d` = the record's Y displacement, `sy` = the screen Y.
static int ctOamClamp(int cls, int mode, int isRep, int d, int sy) {
  int t = d + (sy & 0xFF), c = t > 0xFF, y = t & 0xFF;      // CLC / ADC $C5
  if (cls == 0) {
    if (mode == 0) return (c && y >= 0xE0) ? y : 0xE0;      // B7DD/B922: BCC->E0, >=E0 keep
    if (mode == 1) return (!c || y < 0xE0) ? y : 0xE0;      // B83A/B9A5: BCC keep, <E0 keep
    return ((y & 0x80) == 0 || y >= 0xE0) ? y : 0xE0;       // B882/B9F7: BPL keep, >=E0 keep
  }
  if (cls == 1) {
    if (mode == 0) return (c && y >= 0xE0) ? y : 0xE0;      // BC50/BF1C -- same as class 0's A
    if (mode == 1) return (y < 0xE0) ? y : 0xE0;            // BB00/BD80 -- no carry test
    // Mode 2 differs between the emitters: only the reposition one pre-tests the displacement's sign (BB7F BMI
    // ->BB88), so a non-negative d that does not carry is kept (BB84 BCC ->BB93). BE46 has no pre-test.
    if (isRep && !(d & 0x80) && !c) return y;
    return ((y & 0x80) == 0 || y >= 0xE0) ? y : 0xE0;       // BB8B / BE49
  }
  if (cls == 3) {   // C0/C73A's three paths, each read at its own entry (they match class 2's)
    if (mode == 0) return (!c && (y & 0x80) == 0) ? y : 0xE0; // C826 BCS ->#E0 / C828 BPL keep
    if (mode == 1) return y;                                  // C7E2-C7E8: no clamp
    return ((y & 0x80) == 0 || y >= 0xE0) ? y : 0xE0;         // C805 BPL keep / C807 CMP #E0 BCS keep
  }
  if (mode == 0) return (!c && (y & 0x80) == 0) ? y : 0xE0; // C209/C5C1: BCS->E0, BPL keep
  if (mode == 1) return y;                                  // C0CD/C3A5: no clamp
  return ((y & 0x80) == 0 || y >= 0xE0) ? y : 0xE0;         // C13B/C483
}

static void ctOamEmit(uint8_t* r, int cls, int pieces, int instantiate) {
  int w = r[FR_CURRENT_OBJECT] | (r[FR_CURRENT_OBJECT + 1] << 8);                       // $6D/$6E, X 16-bit throughout
  int sy = (r[FV_OBJ_SCREEN_Y + w] | (r[FV_OBJ_SCREEN_Y + 1 + w] << 8)) & 0x01FF;   // B78F $C5 = screen Y, 9 bits
  int sx = r[FV_OBJ_SCREEN_X + w] | (r[FV_OBJ_SCREEN_X + 1 + w] << 8);              // B798 $C3 = screen X
  int base = r[FV_OBJ_TEMPLATE_OFFSET + w] | (r[FV_OBJ_TEMPLATE_OFFSET + 1 + w] << 8);            // B7A0 $D9 = the record base
  // These three are stores into the direct page (D = $0100), all 16-bit (REP #20 from B78D). $01D9 is the byte a
  // frame ends on (the last emit's record base); $01C6 is the mode the Y half reads back as $C6 != 0.
  PUT16(r, TMP_PIECE_SCREEN_Y, sy);                           // B796 STA $C5
  PUT16(r, TMP_PIECE_SCREEN_X, sx);                           // B79C STA $C3
  r[TMP_PIECE_HIGH_BITS] = 0;             r[TMP_PIECE_X_BIT8] = 0;   // B79E STZ $E5 (16-bit: clears the pair)
  PUT16(r, TMP_PIECE_GROUP, base);                            // B7A4 STA $D9
  #define CT_LIVE(o)  r[B7_IMAGE((B7_OBJ_PIECES_LIVE + base + (o)) & 0xFFFF)]
  #define CT_STAGE(o) r[B7_IMAGE((B7_OBJ_PIECES_STAGED + base + (o)) & 0xFFFF)]
  // The X half runs in groups of four, each walking its pieces backwards and ending in its own ORA #$AA and
  // high-table store. The destinations are not contiguous: class 2's third byte goes to $4B40 (C0BA / C310 family).
  static const int HIDST[3][3] = { { B7_OBJ_HIGH_PAIR_A, 0, 0 }, { B7_OBJ_HIGH_PAIR_A, B7_OBJ_HIGH_PAIR_A + 1, 0 },
                                   { B7_OBJ_HIGH_PAIR_A, B7_OBJ_HIGH_PAIR_A + 1, B7_OBJ_HIGH_PAIR_C } };
  for (int g = 0; g * 4 < pieces; g++) {
  // The accumulator is in the direct page: B7B9 STA $E6 (this piece's X bit 8), B7BB-B7BF A = ($E5 << 2) | $E6,
  // and B7C5 STA $E5 for every piece but the group's last (CPX $D9 / BEQ comes first). So a group leaves $E5 = the
  // bits of its first three pieces and $E6 = the last piece's bit.
  int hi = 0, hiBeforeLast = 0, bit = 0;
  // From the second group on the loop's end is a direct-page word too: BAB6 `STZ $E5`, then BABA-BAC0 `LDA $D9 / CLC /
  // ADC #0020 / STA $E7` (16-bit; the third group's C087 adds #0040), the `CPX $E7` the group's last piece meets.
  if (g) { int eb = (base + 0x20 * g) & 0xFFFF; PUT16(r, TMP_PIECE_GROUP_END, eb); }
  for (int e = g * 4 + 3; e >= g * 4; e--) {                  // B7A6 starts at the last piece
    int o = e * 8;
    int xd;
    if (instantiate) {                                        // B8ED LDA $4802,X / STA $4BC2,X
      xd = CT_STAGE(o) | (CT_STAGE(o + 1) << 8);
      CT_LIVE(o + 2) = (uint8_t)xd; CT_LIVE(o + 3) = (uint8_t)(xd >> 8);
    } else {                                                  // B7AB LDA $4BC2,X
      xd = CT_LIVE(o + 2) | (CT_LIVE(o + 3) << 8);
    }
    int s = (xd + sx) & 0xFFFF;                               // B7AF ADC $C3
    CT_LIVE(o) = (uint8_t)s;                                  // B7B3 STA $4BC0,X -> +0
    bit = (s >> 8) & 1;                                       // B7B6 XBA / B7B7 AND #01 / B7B9 STA $E6
    hiBeforeLast = hi;
    hi = ((hi << 2) | bit) & 0xFF;                            // B7BB-B7BF, 2 bits per sprite
  }
  r[TMP_PIECE_HIGH_BITS] = (uint8_t)hiBeforeLast; r[TMP_PIECE_X_BIT8] = (uint8_t)bit;   // B7C5 STA $E5 (not on the last) / B7B9 STA $E6
  r[B7_IMAGE((HIDST[cls][g] + w) & 0xFFFF)] = (uint8_t)(hi | 0xAA);     // B7D0 ORA / B7D4 STA
  }
  // The Y half. `mode` 0 = B7DD/B922 ($C6 != 0), 1 = B83A/B9A5 ($C6 == 0 and screen-Y bit7 set),
  // 2 = B882/B9F7 ($C6 == 0, bit7 clear). All three clamp to #$E0 but on different conditions.
  int mode = ((sy >> 8) & 1) ? 0 : ((sy & 0x80) ? 1 : 2);     // B7D9 LDA $C6 / B836 LDA $C5 BPL
  // The spare record is class 0's alone, on path A (5/4/4 records for class 0, 8/8/8 for class 1, 12/12/12 for
  // class 2).
  int yPieces = pieces + (cls == 0 && mode == 0);
  for (int e = 0; e < yPieces; e++) {
    int o = e * 8;
    int yd;
    if (instantiate && e < pieces) { yd = CT_STAGE(o + 2); CT_LIVE(o + 4) = (uint8_t)yd; }  // B922
    else if (instantiate) yd = CT_LIVE(o + 4);            // no staged record for the spare
    else               yd = CT_LIVE(o + 4);                                   // B7DD
    CT_LIVE(o + 1) = (uint8_t)ctOamClamp(cls, mode, !instantiate, yd, sy);   // -> +1
  }
  if (instantiate)                                            // B983 LDA $4806,X / STA $4BC6,X --
    for (int e = 0; e < pieces; e++) {                        //   a 16-bit copy moving +6 AND +7
      int o = e * 8;
      CT_LIVE(o + 6) = CT_STAGE(o + 4); CT_LIVE(o + 7) = CT_STAGE(o + 5);
    }
  #undef CT_LIVE
  #undef CT_STAGE
}

// ---- C0/C73A: class 3's emitter and its whole release (anim_drain_cad9.md sec. 15) ----
// A tail call from B701 (B712 BNE ->B785 / B785 BRL C73A): one emitter (C0/C6E7, six groups of four pieces, the live
// records $4BC2,X), no free, no $80 stamp. The carry: path A (C820) the last record's ADC $C5 (C97D); paths B and C
// the final 16-bit ADC #0008 on X (C7EF / C814).
static int ctOamEmitClass3(uint8_t* r) {
  int w = r[FR_CURRENT_OBJECT] | (r[FR_CURRENT_OBJECT + 1] << 8);                       // C741 LDX $6D -- X 16-bit (C0/00D9)
  int sy = (r[FV_OBJ_SCREEN_Y + w] | (r[FV_OBJ_SCREEN_Y + 1 + w] << 8)) & 0x01FF;   // C743 LDA $000A80,X / C747 AND #01FF
  int sx = r[FV_OBJ_SCREEN_X + w] | (r[FV_OBJ_SCREEN_X + 1 + w] << 8);              // C74C LDA $000A00,X
  int base = r[FV_OBJ_TEMPLATE_OFFSET + w] | (r[FV_OBJ_TEMPLATE_OFFSET + 1 + w] << 8);            // C752 LDA $001700,X / C756 TAX
  PUT16(r, TMP_PIECE_SCREEN_Y, sy);                           // C74A STA $C5 -- 16-bit, bit 8 -> $C6
  PUT16(r, TMP_PIECE_SCREEN_X, sx);                           // C750 STA $C3
  #define CT_LIVE3(o) r[B7_IMAGE((B7_OBJ_PIECES_LIVE + base + (o)) & 0xFFFF)]
  static const int HIDST3[6] = { B7_OBJ_HIGH_PAIR_A, B7_OBJ_HIGH_PAIR_A + 1, B7_OBJ_HIGH_PAIR_C, B7_OBJ_HIGH_PAIR_C + 1, B7_OBJ_HIGH_PAIR_E, B7_OBJ_HIGH_PAIR_E + 1 };
  for (int g = 0; g < 6; g++) {
    int gb = (base + g * 0x20) & 0xFFFF;                      // C765-C76A TXA / CLC / ADC #0020
    PUT16(r, TMP_PIECE_GROUP, gb);                            // C75A STX $D9 (after the JSR, 16-bit)
    int hi = 0;
    for (int e = 0; e < 4; e++) {                             // C6E7, FORWARD over the group's four
      int o = g * 0x20 + e * 8;
      int xd = CT_LIVE3(o + 2) | (CT_LIVE3(o + 3) << 8);      // C6E7 LDA $4BC2,X (live, 16-bit)
      int s = (xd + sx) & 0xFFFF;                             // C6EA CLC / C6EB ADC $C3
      CT_LIVE3(o) = (uint8_t)s;                               // C6EF STA $4BC0,X -> +0
      int b8 = (s >> 8) & 1;                                  // C6F2 XBA / C6F3 AND #01
      if (e < 3) r[TMP_PIECE_GROUP_BIT8 + e] = (uint8_t)b8;   // C6F5/C707/C719 STA $E5 / $E6 / $E7
      hi |= b8 << (2 * e);                                    // C72B-C735: piece 0 lands in bits 0-1
    }
    r[B7_IMAGE((HIDST3[g] + w) & 0xFFFF)] = (uint8_t)(hi | 0xAA);     // C737 ORA #AA / C75E STA
  }
  // C7C5-C7DD: X reloads from $1700,X and the Y-range classifier runs on the screen Y as in the other emitters
  // ($C6 != 0 -> path A, then $C5 bit 7 picks B over C).
  int mode = ((sy >> 8) & 1) ? 0 : ((sy & 0x80) ? 1 : 2);     // C7D0 LDA $C6 / C7D7 LDA $C5 BMI
  for (int e = 0; e < 24; e++) {                              // 24 on every path (C820 unrolled, #18)
    int o = e * 8;
    CT_LIVE3(o + 1) = (uint8_t)ctOamClamp(3, mode, 1, CT_LIVE3(o + 4), sy);   // -> +1
  }
  if (mode == 0)                                              // path A: the last ADC $C5 is the flag
    return ((CT_LIVE3(23 * 8 + 4) + (sy & 0xFF)) > 0xFF) ? 1 : 0;             // C97C-C97F
  r[TMP_PIECE_RECORDS_LEFT] = 0;                              // C7E0/C7FD STA $C9 = #18, C7F5/C81A
  return ((base + 24 * 8) > 0xFFFF) ? 1 : 0;                  //   DEC it to 0; C7EF/C814 ADC #0008
  #undef CT_LIVE3
}

int CtAnimRelease(uint8_t* r, int idx) {
  // C0/B701, called only by C0/B309 (B30C BCC = the draw gate: SEC = no OAM this frame). T = (class & 3) + 1 slots;
  // ($1B00,X & $7F) < T: bit 7 set -> the reposition emitter, CLC, else SEC; otherwise the instantiate emitter, free T
  // slots, $1B00,X = $80, CLC. anim_drain_cad9.md.
  int T = (r[FV_OBJ_CLASS + idx] & 3) + 1;                       // B703-B714 (class 3 falls out below)
  // Class 3: B712 BNE ->B785 / B785 BRL C0/C73A, a tail call (see ctOamEmitClass3); its carry is data-dependent.
  if ((r[FV_OBJ_CLASS + idx] & 3) == 3) return ctOamEmitClass3(r);
  int n = r[MR_FIELD_OBJ_STAGED_PASSES + idx];                                 // B716 / B737 / B75E
  int cls = r[FV_OBJ_CLASS + idx] & 3;
  if ((n & 0x7F) < T) {
    if (n & 0x80) {                                        // B732/B759/B780 emit, then CLC
      ctOamEmit(r, cls, (cls + 1) * 4, 0);                 // B788 / BA65 / BFF2 -- reposition
      return 0;
    }
    return 1;                                              // B71B/B73C/B763 SEC -- not fully staged
  }
  ctOamEmit(r, cls, (cls + 1) * 4, 1);                     // B8CA / BCDC / C2BF -- instantiate
  CtArenaFree(r, idx, T);                                  // B722 E9E2 / B747 E9FF / B76E EA1F
  r[MR_FIELD_OBJ_STAGED_PASSES + idx] = 0x80;                                  // B727-B729 / B74C-B74E / B773-B775
  return 0;                                                // B72C / B751 / B778 CLC
}

// ---- C0/B271: the draw pass, ported for the arena lifecycle ----
// Ported: the per-group cursor init (B271-B2A3), the bucket walk (B2A5-B2C2), the B701 gate (C0/B309), stage 2's
// cursor bookkeeping (B341 / B397 / B3BB) and the hide-the-stale-tail loops (B2C4-B306). `unresolved` (may be NULL)
// counts objects whose B701 gate could not be decided. oam.md.
int gCtDrawSkipped;   // objects the B701 gate refused (SEC) on the last pass -- see --sweepdraw
// Cumulative trips of the draw walk's non-convergence guard, reported by Belthasar's worldtest so the guard cannot
// hide a corrupted list.
int gCtDrawRunaway;
int gCtDrawClsMask;   // bitmask of the sprite classes that reached the draw list, i.e. the classes whose OAM bytes
                      // a lockstep check can compare
// The state the movers, the animations and the sound ops keep outside the WRAM, as one block (ct_vm.c CtSceneHdmaAheadFrame: the next pass run on a copy of the WRAM
// puts it back afterwards). save = 1 copies it into buf, 0 copies buf back; returns the block's size (buf NULL: the size only).
size_t CtVmMoveStatics(uint8_t* buf, int save) {
  struct { void* p; size_t n; } v[] = {
    { &gBgW, sizeof gBgW }, { gBgOut, sizeof gBgOut }, { &gBgCellOut, sizeof gBgCellOut }, { gBgKnownW, sizeof gBgKnownW },
    { g_ctMapVouch, sizeof g_ctMapVouch }, { &g_ctVramMapDma, sizeof g_ctVramMapDma },
    { g_ctAnimShown, sizeof g_ctAnimShown }, { g_ctRecord, sizeof g_ctRecord }, { g_ctAnimShownPrio, sizeof g_ctAnimShownPrio },
    { g_ctAnimShownOk, sizeof g_ctAnimShownOk },
    { &g_ctApuPort3, sizeof g_ctApuPort3 }, { g_ctApuOut, sizeof g_ctApuOut }, { &g_ctApuPort1, sizeof g_ctApuPort1 },
    { &gCtDrawSkipped, sizeof gCtDrawSkipped }, { &gCtDrawRunaway, sizeof gCtDrawRunaway },
    { &gCtDrawClsMask, sizeof gCtDrawClsMask }, { &g_ctVmTraceIdx, sizeof g_ctVmTraceIdx },
    { &g_ctVmTraceFrame, sizeof g_ctVmTraceFrame } };
  size_t at = 0;
  for (size_t k = 0; k < sizeof v / sizeof v[0]; k++) {
    if (buf) { if (save) memcpy(buf + at, v[k].p, v[k].n); else memcpy(v[k].p, buf + at, v[k].n); }
    at += v[k].n;
  }
  return at;
}
// C0/B309's stage 2, the copy (oam.md "C0/B309's stage 2 is a copy"): an accepted object's records at $7F:4BC0 +
// $1700,X go to the OAM mirror at the group's main cursor (B36E / B374 / B37A / B380; 4 / 8 / 12 / 24 pieces by
// class) and one high byte a group of four to the high cursor.
static void ctOamStage2Copy(uint8_t* r, int obj, int cls, int ent, int mc, int hc) {
  // What the records show: one writer's run of pieces, or nobody can say (its frame FF).
  CtRecordOf of = cls == 3 ? (CtRecordOf){ (int16_t)(obj >> 1), 0, 0 } : *ctRecord(r, obj, 0);
  for (int e = 1; cls != 3 && e < 4 * ent; e++) {
    const CtRecordOf* q = ctRecord(r, obj, e);
    if (q->by != of.by || q->frame != of.frame || q->piece != of.piece + e) of.by = -1;
  }
  if (of.by < 0) of = (CtRecordOf){ -1, 0xFF, 0 };
  static const int HIDST[4][6] = { { B7_OBJ_HIGH_PAIR_A },
                                   { B7_OBJ_HIGH_PAIR_A, B7_OBJ_HIGH_PAIR_A + 1 },
                                   { B7_OBJ_HIGH_PAIR_A, B7_OBJ_HIGH_PAIR_A + 1, B7_OBJ_HIGH_PAIR_C },
                                   { B7_OBJ_HIGH_PAIR_A, B7_OBJ_HIGH_PAIR_A + 1, B7_OBJ_HIGH_PAIR_C, B7_OBJ_HIGH_PAIR_C + 1, B7_OBJ_HIGH_PAIR_E, B7_OBJ_HIGH_PAIR_E + 1 } };
  int base = r[FV_OBJ_TEMPLATE_OFFSET + obj] | (r[FV_OBJ_TEMPLATE_OFFSET + 1 + obj] << 8);
  for (int e = 0; e < 4 * ent; e++) {
    int o = B7_IMAGE((B7_OBJ_PIECES_LIVE + base + e * 8) & 0xFFFF), m = (mc + e * 4) & 0xFFFF;
    r[m] = r[o]; r[(m + 1) & 0xFFFF] = r[o + 1]; r[(m + 2) & 0xFFFF] = r[o + 6]; r[(m + 3) & 0xFFFF] = r[o + 7];
  }
  for (int g = 0; g < ent; g++) r[(hc + g) & 0xFFFF] = r[B7_IMAGE((HIDST[cls][g] + obj) & 0xFFFF)];
  CtDrawListPlaced(r, (CtFieldDraw){ (int16_t)(obj >> 1), of.by, of.frame, of.piece, (uint8_t)((mc - BR_OAM_MIRROR) >> 2), (uint8_t)(4 * ent) });          // (here, not at the pass's end: the next object may write these records)
}
int CtAnimDrawPass(uint8_t* r, int* unresolved) {
  int drawn = 0, unres = 0; gCtDrawSkipped = 0; gCtDrawClsMask = 0;
  r[FV_OAM_HIGH_CURSOR_GROUP_C] = 0x01; r[FV_OAM_HIGH_CURSOR_GROUP_C + 1] = 0x09;                      // B271 LDX #0901 / B274 STX $89
  // ($83 / $84, $87 / $88 and $8B / $8C keep their numbers: the ROM proves no single meaning for them.)
  r[0x018B] = 0x00; r[0x018C] = 0x00;                      // B276 / B279
  r[FV_OAM_HIGH_CURSOR_MAIN] = 0x07; r[FV_OAM_HIGH_CURSOR_MAIN + 1] = 0x09;                      // B27B LDX #0907 / B27E STX $81
  r[0x0183] = 0x00; r[0x0184] = 0x00;                      // B280 / B283
  r[FV_OAM_HIGH_CURSOR_GROUP_B] = 0x1A; r[FV_OAM_HIGH_CURSOR_GROUP_B + 1] = 0x09;                      // B285 LDX #091A / B288 STX $85
  r[0x0187] = 0x00; r[0x0188] = 0x00;                      // B28A / B28D
  r[TMP_OAM_CURSOR_GROUP_C] = 0x10; r[TMP_OAM_CURSOR_GROUP_C + 1] = 0x07;   // B28F LDX #0710 / B292 STX $DF
  r[TMP_OAM_CURSOR_MAIN] = 0x70; r[TMP_OAM_CURSOR_MAIN + 1] = 0x07;   // B294 LDX #0770 / B297 STX $DB
  r[FR_CURRENT_OBJECT + 1] = 0x00;                                        // B299 LDA #00 / B29E STA $6E ($2183 is a PPU reg)
  r[TMP_OAM_CURSOR_GROUP_B] = 0xA0; r[TMP_OAM_CURSOR_GROUP_B + 1] = 0x08;   // B2A0 LDX #08A0 / B2A3 STX $DD
  CtDrawListBegin(r);
  for (int Y = 0x7E; Y >= 0; Y -= 2) {                     // B2A5 LDY #007E ... B2C0 DEY DEY / BPL
    int obj = r[FV_DRAW_BUCKET_HEAD + Y];                               // B2A8 LDA $0E00,Y
    if (obj & 0x80) continue;                              // B2AB BMI ->B2C0: empty bucket
    int guard = 0;
    for (;;) {
      // Port-side non-convergence guard, not ROM behaviour: the ROM's B2B2 loop is unbounded because its $0E81 chain
      // is always well-formed. If the port's chain is ever corrupted (unlink/relink leaving stale heads), this makes
      // a counted wrong frame (gCtDrawRunaway) instead of a hang; 128 is above any real chain (at most 64 objects).
      if (++guard > 128) { gCtDrawRunaway++; if (unresolved) *unresolved = unres; return -1; }
      r[FR_CURRENT_OBJECT] = (uint8_t)obj;                            // B2AD / B2B9 STA $6D (8-bit)
      int c = CtAnimRelease(r, obj);                        // B309 JSR C0/B701
      if (c < 0) unres++;                                  // an undecided gate (no class produces one now)
      else if (c == 0) {                                   // B30C BCC ->B30F: CLC = draw it
        int prio = r[FV_OBJ_PRIO_MODE + obj] & 0x0C;                 // B334 LDA $0F80,X / B337 AND #0C
        int hi, mn;                                        // the group's (high, main) cursor pair
        if (prio == 0)          { hi = FV_OAM_HIGH_CURSOR_MAIN; mn = TMP_OAM_CURSOR_MAIN; }   // B339 BEQ ->B341
        else if (prio & 0x04)   { hi = FV_OAM_HIGH_CURSOR_GROUP_B; mn = TMP_OAM_CURSOR_GROUP_B; }   // B33B BIT #04 / BNE ->B397
        else                    { hi = FV_OAM_HIGH_CURSOR_GROUP_C; mn = TMP_OAM_CURSOR_GROUP_C; }   // B33F BRA ->B3BB
        // The stride is per class (B309 dispatches on it: B316 / B31C / B323). Group-0 arms: class 0 (B341) writes one
        // high byte and advances $10; class 1 (B3FB) two and $20; class 2 (B4D4) three and $30; class 3 (B5CB) six and
        // $60. So the entry count is 1/2/3/6 by class. oam.md.
        static const int ENT[4] = { 1, 2, 3, 6 };               // B341 / B3FB / B4D4 / B5CB
        int cls = r[FV_OBJ_CLASS + obj] & 3;
        int ent = ENT[cls];                                     // OAM entries this object emits
        gCtDrawClsMask |= 1 << cls;                             // the coverage denominator, see above
        int hc = r[hi] | (r[hi + 1] << 8), mc = r[mn] | (r[mn + 1] << 8);
        ctOamStage2Copy(r, obj, cls, ent, mc, hc);              // (THE OAM MIRROR) the copy, in the same walk
        int h = hc + ent;                                       // B34B/B40A+B40F/B4E8+B4ED+B4F2 INX
        r[hi] = (uint8_t)h; r[hi + 1] = (uint8_t)(h >> 8);
        int m = (mc + 0x10 * ent) & 0xFFFF;                     // B35D / B421 / B4F9-family
        r[mn] = (uint8_t)m; r[mn + 1] = (uint8_t)(m >> 8);
        drawn++;
      }
      else { gCtDrawSkipped++; CtDrawListRefused(obj >> 1); }   // B30E RTS: SEC = this object emits nothing
      obj = r[FV_OBJ_DRAW_NEXT + r[FR_CURRENT_OBJECT]];                         // B2B2 LDX $6D / B2B4 LDA $0E81,X -- re-read
      if (obj & 0x80) break;                               // B2B7 BMI ->B2C0: chain end   $6D, as the ROM does
    }
  }
  // B2C4-B306. Per group: blank the Y byte of every OAM entry between this frame's cursor and the
  // PREVIOUS frame's high-water mark ($017B/$017D/$017F), then publish the new mark. `LDA #E0` is the
  // off-screen Y, `STA $0001,X` is the entry's Y byte, and each loop has its own upper bound so it
  // cannot run into the next group's block.
  { static const int CUR[3] = { TMP_OAM_CURSOR_MAIN, TMP_OAM_CURSOR_GROUP_B, TMP_OAM_CURSOR_GROUP_C };   // B2C4 / B2DC / B2F2, in that order
    static const int MARK[3] = { FR_OAM_MAIN_END_MARK, FR_OAM_GROUP_B_END_MARK, FR_OAM_GROUP_C_END_MARK };
    static const int LIM[3] = { BR_OAM_MIRROR + 0x1A0, BR_OAM_MIRROR + 0x200, BR_OAM_MIRROR + 0x70 };   // B2D3 / B2E9 / B2FF
    for (int g = 0; g < 3; g++) {
      int x = r[CUR[g]] | (r[CUR[g] + 1] << 8);
      int mk = r[MARK[g]] | (r[MARK[g] + 1] << 8);
      for (; x < mk && x < LIM[g]; x += 4)                    // B2C8-B2D6
        r[(x + 1) & 0xFFFF] = 0xE0;
      x = r[CUR[g]] | (r[CUR[g] + 1] << 8);                 // B2D8 LDX $DB (re-read: the loop used a copy)
      r[MARK[g]] = (uint8_t)x; r[MARK[g] + 1] = (uint8_t)(x >> 8);            // B2DA STX $7B
    } }
  CtDrawListEnd(r);
  if (unresolved) *unresolved = unres;
  return drawn;
}

int CtAnimDrainPass(uint8_t* r, const uint8_t* rom, int romLen, int scanline) {
  // C0/CA76. Pops the FIFO head into $6D and calls C0/CAD9 until the queue empties or the raster
  // deadline expires. SEC keeps the object at the head (a resumable multi-pass stage), CLC pops it.
  if (r[FR_OBJ_UPLOAD_USED] != 0) return 0;                            // CA76 LDA $09A0 / BEQ / RTS -- the whole
                                                           //   pass is skipped while the VRAM upload
                                                           //   queue holds work. An 8-bit read: $09A1
                                                           //   collects stale values because B201's
                                                           //   clear is STZ $A0, also 8-bit.
  r[FV_ANIM_UPLOAD_CURSOR] = 0;                                           // CA80 STZ $79 (the upload cursor; DP=$0100)
  int visits = 0;
  for (;;) {
    // CA85-CA9B, the raster deadline: the 9-bit V from two $213D reads (CA88-CA91); CA94 CMP #00F0 / BPL (vblank: no
    // limit), CA99 CMP $6B / BCS against the word $6B/$6C. The clock is the virtual beam (scanline < 0): V =
    // CT_DRAIN_VBEAM_ENTRY + visits * CT_DRAIN_VBEAM_STEP (src/core/room/ct_vbeam.h); a fixed `scanline` (0xF0) drains the
    // queue fully. anim_drain_cad9.md sec. 16.
    int v = scanline < 0 ? CT_DRAIN_VBEAM_ENTRY + visits * CT_DRAIN_VBEAM_STEP : (scanline & 0x1FF);
    int budget = r[FV_DRAIN_RASTER_DEADLINE] | (r[FV_DRAIN_RASTER_DEADLINE + 1] << 8);
    if (v < 0xF0 && v >= budget) return visits;            // CA9B BCS -> CAD6 SEP #20 / RTS
    int h = r[FV_ANIM_QUEUE_HEAD];                                     // CAA2 LDA $76
    if (h & 0x80) return visits;                           // CAA4 BMI -> CAD5 RTS: queue empty
    r[FR_CURRENT_OBJECT] = (uint8_t)h;                                // CAA6 STA $6D
    int last = (h == r[FV_ANIM_QUEUE_TAIL]);                           // CAA8-CAAC: head == tail = last element
    int c = CtAnimDrainVisit(r, rom, romLen, h);
    visits++;
    if (c < 0) return -1;                                  // an unported class: refuse, do not guess
    // Note: this SEC branch is derived, not checked: --sweepdrain cannot queue a class-1 object (on a fresh-boot
    // state C0/E687 falls through to the C0/E6B6 copier and writes bank 0), so only --sweepcad9 checks the SEC
    // return itself.
    if (c) {                                               // CAB1 / CAC5 BCS -> CA85: SEC, do not pop
      if (visits > 64) return -2;                          // port-side guard: C0/D50D-D514 returns SEC
      continue;                                            //   doing nothing for a class-2 object in
    }                                                      //   anim mode 3, so only the raster
                                                           //   deadline ends the ROM's spin
    if (last) {                                            // CAC7-CAD3: empty the list
      r[FV_OBJ_ANIM_QUEUE_NEXT + h] = 0x80; r[FV_ANIM_QUEUE_HEAD] = 0x80; r[FV_ANIM_QUEUE_TAIL] = 0x80;
    } else {                                               // CAB3-CAC0: pop the head
      r[FV_ANIM_QUEUE_HEAD] = r[FV_OBJ_ANIM_QUEUE_NEXT + h];
      r[FV_OBJ_ANIM_QUEUE_NEXT + h] = 0x80;
    }
    if (visits > 64) return -2;                            // same guard on the pop path
  }
}

// ---- C0/4557 + C0/4590: the object loader's WRAM-field half (disasm/notes/object_loader.md) ----
// It fills the tables the C0/CAD9 tree reads, walking the sprite id's 5-byte descriptor through four bank-$E4 pointer
// tables whose bases C0/0BB0-0C0E load from $E4:FFE0 into $AF / $B2 / $B5 / $B8 ($E4:2000 / 2300 / 2600 / 2800).
// Descriptors live at $E4:F000; records 0..6 are the seven PCs, so the NPC path indexes from $E4:F023 = $F000 + 7*5.

// `[$dp],Y` on one of the four base pointers: a 24-bit add that can carry out of the base bank.
static int ctLoaderTbl(const uint8_t* r, const uint8_t* rom, int romLen, int dp, int y, int wide) {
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
static int ctLoaderWalk(uint8_t* r, const uint8_t* rom, int romLen, int idx, int id, int recBase,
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

static int ctObjLoadS(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int idx, int ip, int state) {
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
static int ctPcLoad(uint8_t* r, const uint8_t* rom, int romLen, int idx, int id, int yIn) {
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
static void ctPcPlaceDefault(uint8_t* r, int idx) {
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

// ---- C0/A98A / C0/A9CD: the Y-sorted sprite list's unlink and link ----
// They bracket C0/AB45 in the movement pass (A835 / A83B, again at A878-A881). $0E00,Y = the bucket heads (bucket =
// ($0A80,X >> 1) & $FE), $0E01,X = the out-of-the-list flag, $0E80,X / $0E81,X = the prev / next links; $80 = none.
// The list is maintained incrementally (`ct.exe --checksort`). field_draw_list_order.md.

// C0/A98A. Removes the object from its bucket. Returns 1 if it did work, 0 if it was already out
// (`$0E01,X` negative -> A991 BMI, an immediate RTS).
int CtObjListUnlink(uint8_t* r, int idx) {
  if (r[FV_OBJ_DRAW_UNLINKED + idx] & 0x80) return 0;                    // A98E/A991: already unlinked
  int prev = r[FV_OBJ_DRAW_PREV + idx];                              // A993
  if (prev & 0x80) {                                       // A996 BPL: negative = we are the head
    int bucket = (r[FV_OBJ_SCREEN_Y + idx] >> 1) & 0xFE;            // A998-A99E (8-bit: the low byte only)
    int next = r[FV_OBJ_DRAW_NEXT + idx];                            // A99F
    r[FV_DRAW_BUCKET_HEAD + bucket] = (uint8_t)next;                    // A9A2: the head becomes our next
    int a = next;
    if (!(next & 0x80)) { a = 0x80; r[FV_OBJ_DRAW_PREV + next] = 0x80; }   // A9A5-A9AC: next is the head now
    r[FV_OBJ_DRAW_NEXT + idx] = (uint8_t)a;                          // A9AD -- `a` is the next value when next was
    r[FV_OBJ_DRAW_UNLINKED + idx] = (uint8_t)a;                          // A9B0    already negative, else $80
    return 1;
  }
  int next = r[FV_OBJ_DRAW_NEXT + idx];                              // A9B6
  r[FV_OBJ_DRAW_NEXT + prev] = (uint8_t)next;                        // A9B9: prev.next = next
  // A9BC-A9C0 TAY / STA $0E80,Y has no sign test, so for the tail (next = $80) the ROM writes prev into $0E80+$80 =
  // $0F00, object 0's activation latch. Kept as the ROM has it.
  r[FV_OBJ_DRAW_PREV + next] = (uint8_t)prev;                        // A9BE: next.prev = prev
  r[FV_OBJ_DRAW_PREV + idx] = 0x80;                                  // A9C3
  r[FV_OBJ_DRAW_NEXT + idx] = 0x80;                                  // A9C6
  r[FV_OBJ_DRAW_UNLINKED + idx] = 0x80;                                  // A9C9
  return 1;
}

// C0/A9CD: inserts the object at the head of the bucket its current screen Y selects. Returns 1 if it linked, 0 if
// it was already in a list ($0E01,X non-negative -> A9D4 BPL). The non-empty arm never writes $0E80,X: our prev is
// $80 from the unlink that preceded.
int CtObjListLink(uint8_t* r, int idx) {
  if (!(r[FV_OBJ_DRAW_UNLINKED + idx] & 0x80)) return 0;                 // A9D1/A9D4: already linked
  int bucket = (r[FV_OBJ_SCREEN_Y + idx] >> 1) & 0xFE;              // A9D6-A9DC
  int head = r[FV_DRAW_BUCKET_HEAD + bucket];                           // A9DD
  if (head & 0x80) {                                       // A9E0 BPL: negative = the bucket is empty
    r[FV_DRAW_BUCKET_HEAD + bucket] = (uint8_t)idx;                     // A9E3
    r[FV_OBJ_DRAW_UNLINKED + idx] = 0x00;                                // A9E6 STZ
    r[FV_OBJ_DRAW_PREV + idx] = 0x80;                                // A9EB
    r[FV_OBJ_DRAW_NEXT + idx] = 0x80;                                // A9EE
    return 1;
  }
  r[FV_OBJ_DRAW_PREV + head] = (uint8_t)idx;                         // A9F6: oldHead.prev = us
  r[FV_OBJ_DRAW_NEXT + idx] = (uint8_t)head;                         // A9FA: our next = oldHead
  r[FV_DRAW_BUCKET_HEAD + bucket] = (uint8_t)idx;                       // AA00: we are the head
  r[FV_OBJ_DRAW_UNLINKED + idx] = 0x00;                                  // AA03 STZ
  return 1;
}

// C0/AB45: the per-object screen position, called from the movement pass (C0/A838, C0/A87E) and from C0/B101: the
// object's $1800/$1880 >> 4 minus the camera ($1D0A/$1D0E * 8 + $1D87/$1D89 & 7), kept to nine bits with bit 8
// forced on a borrow (the >= $100 arm of the OAM emitters' Y clamps). frame_wiring.md.
void CtObjScreenPos(uint8_t* r, int idx) {
  int phx = (r[BR_FIELD_SCROLL_COUNTERS] | (r[BR_FIELD_SCROLL_COUNTERS + 1] << 8)) & 7;                          // AB49 LDA $1D87/AND #0007
  int phy = (r[BR_FIELD_SCROLL_COUNTERS + 2] | (r[BR_FIELD_SCROLL_COUNTERS + 3] << 8)) & 7;                          // AB51
  int camX = ((((r[FR_CAM_LEFT] | (r[FR_CAM_LEFT + 1] << 8)) & 0xFF) << 3) + phx) & 0xFFFF;   // AB59 ASL x3 + $D9
  int camY = ((((r[FR_CAM_TOP] | (r[FR_CAM_TOP + 1] << 8)) & 0xFF) << 3) + phy) & 0xFFFF;   // AB67
  PUT16(r, TMP_SCROLL_PIXEL_X, phx);                                     // the DP scratch the ROM
  PUT16(r, TMP_SCROLL_PIXEL_Y, phy);                                     // leaves behind
  PUT16(r, TMP_CAMERA_X, camX);
  PUT16(r, TMP_CAMERA_Y, camY);
  int wx = (r[MR_FIELD_OBJ_X + idx] | (r[MR_FIELD_OBJ_X + 1 + idx] << 8)) >> 4;              // AB75 LSR A x4
  int sx = (wx - camX) & 0xFFFF;
  if (wx < camX) sx |= 0x0100;                                           // AB7F BCC -> ORA #0100
  sx &= 0x01FF;                                                          // AB84 AND #01FF
  r[FV_OBJ_SCREEN_X + idx] = (uint8_t)sx; r[FV_OBJ_SCREEN_X + 1 + idx] = (uint8_t)(sx >> 8);   // AB87
  int wy = (r[MR_FIELD_OBJ_Y + idx] | (r[MR_FIELD_OBJ_Y + 1 + idx] << 8)) >> 4;              // AB8A
  int sy = (wy - camY) & 0xFFFF;
  if (wy < camY) sy |= 0x0100;                                           // AB94
  sy &= 0x01FF;                                                          // AB99
  r[FV_OBJ_SCREEN_Y + idx] = (uint8_t)sy; r[FV_OBJ_SCREEN_Y + 1 + idx] = (uint8_t)(sy >> 8);   // AB9C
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

// ---- The animation family: C0/2E67 (0xAA), 2E8F (0xAE), 2E87 (0xB3), 2E8B (0xB4), 2E9A (0xAB), 2F01 (0xB7),
// 2F71 (0xAC) ----
// Shared with the live VM (ct_vm.c step()). The blocking ops complete on $7F0B01,X (C0/2E9C), which the frame legs
// drive 2 -> 1. Returns 1 if `script[ip]` is in the family (and fills *out). anim_family_delegation.md.
int CtVmAnimFamily(uint8_t* r, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  if (op != FOP_ANIM_LOOP && op != FOP_ANIM_ONCE && op != FOP_ANIM_FRAME && op != FOP_ANIM_AUTO && op != FOP_ANIM_LOOP_0 &&
      op != FOP_ANIM_LOOP_1 && op != FOP_ANIM_REPEAT)
    return 0;
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 0;
  switch (op) {
      case FOP_ANIM_LOOP:                                 // C0/2E67 -- looping animeset (operand id)
        // Five unconditional writes; op 0xB3 below is the same tail entered with A = 0 and without the leading INY,
        // so its IP delta is one less.
        r[FV_OBJ_ANIM_MODE + idx] = script[(ip + 1) & 0xFFFF];   // 2E6F
        r[FV_OBJ_ANIM_PLAY + idx] = 0x01;                               // 2E74
        r[FV_OBJ_ANIM_TIMER + idx] = 0x00;                               // 2E77
        r[FV_OBJ_ANIM_OP_STATE + idx] = 0x00;                              // 2E7C
        r[FV_OBJ_ANIM_PHASE + idx] = 0x00;                               // 2E80
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      case FOP_ANIM_AUTO:
        // C0/2E8F: a fourth entry into the same tail: it stores $1680,X = 0 itself (2E93) and branches to 2E74 past 2E72
        // LDA #01, so $1780,X receives 0 (0xB3: $1680=0, $1780=1; 0xB4: 1, 1; 0xAE: 0, 0). $1780 is the anim mode.
        // anim_family_delegation.md.
        r[FV_OBJ_ANIM_MODE + idx] = 0x00;                               // 2E93
        r[FV_OBJ_ANIM_PLAY + idx] = 0x00;                               // 2E74, with A = 0 and not 1
        r[FV_OBJ_ANIM_TIMER + idx] = 0x00;                               // 2E77
        r[FV_OBJ_ANIM_OP_STATE + idx] = 0x00;                              // 2E7C
        r[FV_OBJ_ANIM_PHASE + idx] = 0x00;                               // 2E80
        h.ip = (ip + 1) & 0xFFFF; h.carry = 1; h.ok = 1; break;   // one byte: no INY anywhere
      case FOP_ANIM_LOOP_0:                               // C0/2E87 -- animeset 0. `LDA #00 / BRA ->2E6D`
        r[FV_OBJ_ANIM_MODE + idx] = 0x00;                               // the shared 2E6D tail, A = 0
        r[FV_OBJ_ANIM_PLAY + idx] = 0x01;
        r[FV_OBJ_ANIM_TIMER + idx] = 0x00;
        r[FV_OBJ_ANIM_OP_STATE + idx] = 0x00;
        r[FV_OBJ_ANIM_PHASE + idx] = 0x00;
        h.ip = (ip + 1) & 0xFFFF; h.carry = 1; h.ok = 1; break;   // one byte: no operand
      case FOP_ANIM_LOOP_1:                               // C0/2E8B -- animeset 1. `LDA #01 / BRA ->2E6D`
        // The third entry into the shared tail 2E6D-2E83 (STA $1680,X, the only difference; $1780,X = 1; STZ $1601,X;
        // $7F0B01,X = 0; STZ $1681,X; TYX / INX / SEC). 0xAA (2E67) opens with INY (ip+2); 0xB3 (2E87) and 0xB4 (2E8B)
        // leave Y alone (ip+1). No operand. anim_family_delegation.md.
        r[FV_OBJ_ANIM_MODE + idx] = 0x01;                               // 2E6F with A = 1
        r[FV_OBJ_ANIM_PLAY + idx] = 0x01;                               // 2E74
        r[FV_OBJ_ANIM_TIMER + idx] = 0x00;                               // 2E77
        r[FV_OBJ_ANIM_OP_STATE + idx] = 0x00;                              // 2E7C
        r[FV_OBJ_ANIM_PHASE + idx] = 0x00;                               // 2E80
        h.ip = (ip + 1) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      case FOP_ANIM_REPEAT:
      case FOP_ANIM_ONCE: {
        // C0/2E9A: anime once. Four arms on $7F0B01,X; the handler never executes INY, so only the completion arm
        // (TYX/INX at its exit) consumes the op's bytes. The others re-park on the op, so a one-shot animation
        // blocks the script until the drain reports it finished.
        int st = r[FV_OBJ_ANIM_OP_STATE + idx];                        // 2E9C -- the only arm selector
        int oper = script[(ip + 1) & 0xFFFF];
        if (st == 1) {                                    // 2EA2 DEC A / 2EA3 BEQ ->2EB4: complete
          r[FV_OBJ_ANIM_OP_STATE + idx] = 0x00;                        // 2EB6
          r[FV_OBJ_ANIM_TIMER + idx] = 0x00;                         // 2EBA
          r[FV_OBJ_ANIM_PHASE + idx] = 0x00;                         // 2EBD
          int was = r[FV_OBJ_ANIM_MODE + idx];
          if (was == 0xFF) r[FV_OBJ_ANIM_MODE + idx] = 0x00;        // 2ECB, only when the $FF marker is there
          r[FV_OBJ_ANIM_PLAY + idx] = (uint8_t)((was == 0xFF) ? 0 : 1);   // 2ED0
          // Op 0xB7 (C0/2F01) has one extra INX (2F3D) before its SEC, so it advances three bytes (the third is
          // consumed and ignored here).
          h.ip = (ip + (op == FOP_ANIM_REPEAT ? 3 : 2)) & 0xFFFF; h.carry = 1; h.ok = 1; break;  // 2ED3 / 2F3D
        }
        if (st >= 2 && oper == r[FV_OBJ_ANIM_ONCE_ID + idx]) {         // park: the same anim is already running
          h.ip = ip; h.carry = 0; h.ok = 1; break;        // no writes
        }
        // Arm (st == 0) and re-arm (st >= 2 with a different id) are the same code at 2EE0-2F00.
        r[FV_OBJ_ANIM_ONCE_ID + idx] = (uint8_t)oper;                  // 2EE0
        r[FV_OBJ_ANIM_PHASE + idx] = 0x00;                           // 2EE3
        r[FV_OBJ_ANIM_TIMER + idx] = 0x00;                           // 2EE6
        if (r[FV_OBJ_ANIM_PLAY + idx] == 0) r[FV_OBJ_ANIM_MODE + idx] = 0xFF; // 2EF0, conditional
        r[FV_OBJ_ANIM_PLAY + idx] = 0x02;                           // 2EF5 / 2F5D -- the same in both
        // Here 0xB7 differs: 0xAB stores the literal 2 (2EF8 LDA #02 / 2EFA STA $7F0B01,X); 0xB7 does 2F60 TYX / INX
        // / INX / 2F63 LDA $7F2001,X / 2F67 INC A / 2F6A STA $7F0B01,X, storing its third operand + 1 (the repeat
        // count).
        r[FV_OBJ_ANIM_OP_STATE + idx] = (op == FOP_ANIM_REPEAT)
                           ? (uint8_t)(script[(ip + 2) & 0xFFFF] + 1)   // 2F63-2F6A
                           : 0x02;                                             // 2EF8-2EFA
        h.ip = ip; h.carry = 0; h.ok = 1; break;          // 2EFE / 2F6E TYX / CLC
      }
      case FOP_ANIM_FRAME: {
        // C0/2F71: animeset from a sprite-assembly id, the $1780 = 3 member (0xAA/0xB3/0xB4 use mode 1, 0xAB 2). Two
        // bytes, ip+2, carry clear (it yields, unlike the mode-1 ops). It never executes INY: 2F71 TYX / 2F72 INX
        // reads the operand, and the exit 2F91 TYX / INX / INX gives ip+2.
        r[FV_OBJ_STATIC_FRAME + idx] = script[(ip + 1) & 0xFFFF];   // 2F73/2F79 STA $1301,X
        r[FV_OBJ_ANIM_PHASE + idx] = 0x00;                               // 2F7C STZ $1681,X
        r[FV_OBJ_ANIM_TIMER + idx] = 0x00;                               // 2F7F STZ $1601,X
        if (r[FV_OBJ_ANIM_PLAY + idx] == 0) r[FV_OBJ_ANIM_MODE + idx] = 0xFF;     // 2F82/2F85 BNE ->2F8C / 2F87/2F89
        r[FV_OBJ_ANIM_PLAY + idx] = 0x03;                               // 2F8C/2F8E
        h.ip = (ip + 2) & 0xFFFF; h.carry = 0; h.ok = 1; break;   // 2F91 TYX/INX/INX + 2F94 CLC
      }
    default: break;
  }
  *out = h;
  return 1;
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
