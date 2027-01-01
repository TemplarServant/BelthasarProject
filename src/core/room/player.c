// player.c -- the field player's input -> velocity half (player.h): the joypad poll C2/84F0 + C2/8545, the
// controller C0/881E, the d-pad dispatch C0/88EE/8902 and the edge clamp C0/9175. The $9FF7 table sets the
// facing, not the velocity; velocity is the accumulator $1D2E/$1D30 -> $1D32/$1D33.
#include "player.h"
#include "collision.h"
#include "field_ram.h"
#include "battle_ram.h"
#include "menu_ram.h"
#include "field_vm.h"

// The $4218 word (low byte $4218, high byte $4219) of a pad word in the controller's serial order (B Y Select Start Up
// Down Left Right A X L R from bit 0): the auto-read shifts the first button in at bit 15.
uint16_t CtJoypadPort(uint16_t serial) {
  uint16_t port = 0;
  for (int i = 0; i < 16; i++) if (serial & (1u << i)) port |= (uint16_t)(1u << (15 - i));
  return port;
}

// C2/8555, the decode of one raw byte ($F0, $F2 or $F4) through the button map: bit 7 = $2993 ... bit 0 = $2998
// (player.h CT_PAD_*). Y is 0 for all three passes (C2/854C `LDY #00`), so each mask is the plain $7E2993-$299A byte.
static uint8_t ctJoyDecode(const uint8_t* r, uint8_t raw) {
  // The masks in the ROM's order: the first term rotates furthest and lands in bit 0, $2993 in bit 7.
  static const int MASK[8] = { 0x2998, 0x2996, 0x2997, 0x2994, 0x2999, 0x299A, 0x2995, 0x2993 };
  uint8_t res = 0;                                        // 28555 STZ $F6,X
  for (int b = 0; b < 8; b++) {                           // 28557 LDA $F0,X (re-read every term)
    uint8_t m = r[MASK[b]];
    // `AND m / CMP m`: carry is set only if every bit of the mask is held (a button combination).
    int carry = ((raw & m) >= m);
    res = (uint8_t)((res >> 1) | (carry ? 0x80 : 0));     // 2855F ROR $F6,X
  }
  return res;
}
// The held word $F2 | $F3 << 8 C2/84F0 packs from the auto-read word (28505 AND #F0 / STA $F2, 2850C AND #0F / STA $F3,
// 28510 LDA $4219 / LSR x4 / 28517 TSB $F2).
static uint16_t ctJoyPack(uint16_t hw) {
  uint8_t l = (uint8_t)hw, h = (uint8_t)(hw >> 8);        // $4218, $4219
  return (uint16_t)((l & 0xF0) | (h >> 4) | ((h & 0x0F) << 8));
}

int CtJoypadPoll(uint8_t* r, uint16_t hw) {
  // ---- C2/84F0: hardware -> $00F0-$00F5 -------------------------------------------------------
  int prev = r[MR_PAD_HELD] | (r[MR_PAD_HELD + 1] << 8);                // 284FE LDX $F2 / 28500 STX $FE
  r[FR_PAD_HELD_PREV] = (uint8_t)prev; r[FR_PAD_HELD_PREV + 1] = (uint8_t)(prev >> 8);
  int held = ctJoyPack(hw);
  r[MR_PAD_HELD] = (uint8_t)held; r[MR_PAD_HELD + 1] = (uint8_t)(held >> 8);
  // 2851B REP #30 / LDA $4218 / CMP #3030 / BNE ->28527 / JML C0FF00: L+R+Select+Start and nothing else is the soft
  // reset. The latch stops there ($F0/$F4/$FD and C2/8545's $F6-$FB keep last frame's); the caller takes the reset.
  if (hw == 0x3030) return 1;
  int edge = held & ~prev & 0xFFFF;                       // 28527 LDA $F2 / EOR $FE / AND $F2 -- 16-bit
  r[MR_PAD_NEW] = (uint8_t)edge;      r[MR_PAD_NEW + 1] = (uint8_t)(edge >> 8);      // 2852D STA $F0
  r[MR_PAD_NAV] = (uint8_t)edge;      r[MR_PAD_NAV + 1] = (uint8_t)(edge >> 8);      // 2852F STA $F4
  // 28531-28542 autorepeat. X is 8-bit from 28531 (SEP #10) but A stays 16-bit, so `TSB $F4` at 2853E
  // ORs the whole still-held word into $F4/$F5.
  int rep = held & prev & 0xFFFF;                         // 28535 LDA $F2 / 28537 AND $FE
  int xr;
  if (rep == 0) xr = r[FR_PAD_REPEAT_RELOAD];                           // 28539 BEQ ->28540 LDX $FC
  else {
    xr = (r[FR_PAD_REPEAT_COUNT] - 1) & 0xFF;                          // 2853B DEX
    if (xr == 0) {                                        // 2853C BNE ->28542 (else fall to 2853E)
      int f4 = (r[MR_PAD_NAV] | (r[MR_PAD_NAV + 1] << 8)) | rep;      // 2853E TSB $F4
      r[MR_PAD_NAV] = (uint8_t)f4; r[MR_PAD_NAV + 1] = (uint8_t)(f4 >> 8);
      xr = r[FR_PAD_REPEAT_RELOAD];                                     // 28540 LDX $FC
    }
  }
  r[FR_PAD_REPEAT_COUNT] = (uint8_t)xr;                                // 28542 STX $FD
  // ---- C2/8545: $00F0-$00F5 -> the decoded $00F6-$00FB ----------------------------------------
  // Two JSRs and a fall-through: three passes.
  for (int x = 0; x <= 4; x += 2) {
    r[FR_PAD_DECODED_NEW + x] = ctJoyDecode(r, r[MR_PAD_NEW + x]);
    r[FR_PAD_DECODED_NEW + 1 + x] = r[MR_PAD_NEW + 1 + x];  // 285A7 LDA $F1,X / 285A9 STA $F7,X
  }
  return 0;
}

// The HELD word alone: what C2/84F0 + C2/8545 make of the auto-read word `hw` in $F8 | $F9 << 8, without writing
// $00F0-$00FF. The NEW word alone: the same of $F6 | $F7 << 8, for a reader that runs before the frame's latch -- RAM's
// $F2 / $F3 are still the frame before's.
uint16_t CtJoypadHeldWord(const uint8_t* r, uint16_t hw) {
  int held = ctJoyPack(hw);
  return (uint16_t)(ctJoyDecode(r, (uint8_t)held) | (held & 0x0F00));        // 285A7: $F9 := $F3
}
uint16_t CtJoypadNewWord(const uint8_t* r, uint16_t hw) {
  int edge = ctJoyPack(hw) & ~(r[MR_PAD_HELD] | (r[MR_PAD_HELD + 1] << 8));  // 28527 LDA $F2 / EOR $FE / AND $F2
  return (uint16_t)(ctJoyDecode(r, (uint8_t)edge) | (edge & 0x0F00));
}

// $F0 as that latch would make it: the raw new presses, Start (bit 0) and Select (bit 1) among them.
uint8_t CtJoypadRawNew(const uint8_t* r, uint16_t hw) { return (uint8_t)(ctJoyPack(hw) & ~r[MR_PAD_HELD]); }

// The main loop's head C0/0097-009F: `LDA $00F0 / TSB $51 / LDA $00F6 / TSB $50` of the frame whose controller word is
// `hw`. For the press that opens a menu at that same head (C0/18D9): the loop latches it before it polls it.
void CtJoypadLatchNew(uint8_t* r, uint16_t hw) {
  r[FV_PAD_RAW_EDGE_LATCH] |= (uint8_t)(ctJoyPack(hw) & ~r[MR_PAD_HELD]);
  r[FV_PAD_DECODED_EDGE_LATCH] |= (uint8_t)CtJoypadNewWord(r, hw);
}

// C2/85AE, the play clock: the third routine of C2/84D2 (`JSR 85AE` after 84EC and 8545, which are
// CtJoypadPoll), so every NMI that runs the latch runs it (field, world map and battle).
//   SEP #30; D=$0400; LDA $07 BNE rts;            <- $0407 != 0 pauses the clock
//   X=0: INC $00,X; CMP $C285D0,X; BCC rts;       <- limits C2/85D0 = 3C 3C 0A 06 0A 0A
//        STZ $00,X; INX; CPX #06; BCC loop;       <- ripple carry through the six digits
//   LDA #01; STA $06                              <- overflow flag (the menu shows the 99:59 cap)
void CtMenuClockTick(uint8_t* mem) {
  static const uint8_t lim[6] = { 60, 60, 10, 6, 10, 10 };
  if (!mem || mem[FR_PLAY_CLOCK_PAUSE]) return;
  for (int i = 0; i < 6; i++) {
    if (++mem[FR_PLAY_CLOCK_FRAMES + i] < lim[i]) return;
    mem[FR_PLAY_CLOCK_FRAMES + i] = 0;
  }
  mem[MR_PLAY_CLOCK_OVERFLOW] = 1;
}

void CtPlayerDpadIntent(uint8_t* ram, uint8_t dpadNib, int strong) {
  uint8_t pos = strong ? 0x20 : 0x10, neg = strong ? 0xE0 : 0xF0;   // +mag / -mag (two's complement)
  int dpos = strong ? 0x20 : 0x10;                                  // signed accumulator delta
  switch (dpadNib & 0x0F) {   // nibble bit order: Up=8, Down=4, Left=2, Right=1
    case 0x1: ram[FV_LEAD_PREADJ_X] = pos; ram[FR_LEAD_VEL_REQ_X] += dpos; break;                                       // Right (C0/8925)
    case 0x2: ram[FV_LEAD_PREADJ_X] = neg; ram[FR_LEAD_VEL_REQ_X] -= dpos; break;                                       // Left  (C0/8944)
    case 0x4: ram[FV_LEAD_PREADJ_X + 1] = pos; ram[FR_LEAD_VEL_REQ_Y] += dpos; break;                                       // Down  (C0/8982)
    case 0x8: ram[FV_LEAD_PREADJ_X + 1] = neg; ram[FR_LEAD_VEL_REQ_Y] -= dpos; break;                                       // Up    (C0/8963)
    case 0x5: ram[FV_LEAD_PREADJ_X] = pos; ram[FV_LEAD_PREADJ_X + 1] = pos; ram[FR_LEAD_VEL_REQ_X] += dpos; ram[FR_LEAD_VEL_REQ_Y] += dpos; break; // Dn+Rt (C0/89A1)
    case 0x6: ram[FV_LEAD_PREADJ_X] = neg; ram[FR_LEAD_VEL_REQ_X] -= dpos; ram[FV_LEAD_PREADJ_X + 1] = pos; ram[FR_LEAD_VEL_REQ_Y] += dpos; break; // Dn+Lf (C0/89D2)
    case 0x9: ram[FV_LEAD_PREADJ_X] = pos; ram[FR_LEAD_VEL_REQ_X] += dpos; ram[FV_LEAD_PREADJ_X + 1] = neg; ram[FR_LEAD_VEL_REQ_Y] -= dpos; break; // Up+Rt (C0/8A07)
    case 0xA: ram[FV_LEAD_PREADJ_X] = neg; ram[FV_LEAD_PREADJ_X + 1] = neg; ram[FR_LEAD_VEL_REQ_X] -= dpos; ram[FR_LEAD_VEL_REQ_Y] -= dpos; break; // Up+Lf (C0/8A3C)
    default: break;                                                                                // 0,3,7,B-F = noop (C0/8924, a lone RTS)
  }
}

// C0/9175 screen/map edge tests (C0/5B63-5B8C): carry set on RTS = the edge blocks that axis (returns
// nonzero). X = the player's actor index ($0197). 9175 dispatches down ($1D30 > 0) -> 5B63, up -> 5B71,
// right ($1D2E > 0) -> 5B79, left -> 5B86.
static int edgeDown (const uint8_t* r, int X) { return r[MR_FIELD_OBJ_Y + 1 + X] >= (uint8_t)(r[FR_SCROLL_BOUND_BOTTOM] + 1); }   // 5B63: CMP $1881,X vs $1D1D+1
static int edgeUp   (const uint8_t* r, int X) { return (uint8_t)(r[FR_SCROLL_BOUND_TOP] + 1) >= r[MR_FIELD_OBJ_Y + 1 + X]; }   // 5B71: A=$1D1C+1 CMP $1881,X
static int edgeRight(const uint8_t* r, int X) { return r[MR_FIELD_OBJ_X + 1 + X] >= r[FR_SCROLL_BOUND_RIGHT]; }                  // 5B79: CMP $1801,X vs $1D1B
static int edgeLeft (const uint8_t* r, int X) { return r[FR_SCROLL_BOUND_LEFT] >= r[MR_FIELD_OBJ_X + 1 + X]; }                  // 5B86: A=$1D1A CMP $1801,X

void CtPlayerControl(uint8_t* ram) {
  ram[FV_TOUCH_LATCH] = 0x80;
  ram[FR_LEAD_VEL_REQ_X] = ram[FR_CONVEYOR_VEL_X];                          // C0/88E5: previous velocity -> accumulator
  ram[FR_LEAD_VEL_REQ_Y] = ram[FR_CONVEYOR_VEL_Y];
  ram[FV_LEAD_PREADJ_X] = 0; ram[FV_LEAD_PREADJ_X + 1] = 0;                   // clear the direction intent
  if (ram[FR_DECISION_STATE] == 0 && ram[FR_PLAYER_CONTROL] != 0) {         // C0/881E control gate
    if (ram[FV_CAMERA_ALIGN_BUSY] == 0)                             // C0/88EE inner gate
      CtPlayerDpadIntent(ram, ram[BR_JOYPAD_HELD_WORD + 1] & 0x0F, ram[BR_JOYPAD_HELD_WORD] & 0x02);
  }
  if (ram[FR_LEAD_COLLISION_ON] != 0) CtPlayerCollide(ram);          // C0/8847: tile-collision clamp (8A6D), zeroes
                                                        // $1D2E/$1D30 when the move walks into a wall
  // C0/9175: accumulator $1D2E/$1D30 -> velocity $1D32/$1D33, each gated to 0 at a screen edge.
  int X = ram[FV_PARTY_LEAD];
  ram[FV_LEAD_VEL_X] = 0; ram[FV_LEAD_VEL_X + 1] = 0;
  if (ram[FR_LEAD_VEL_REQ_X] != 0) {
    int blocked = ((int8_t)ram[FR_LEAD_VEL_REQ_X] < 0) ? edgeLeft(ram, X) : edgeRight(ram, X);
    if (!blocked) ram[FV_LEAD_VEL_X] = ram[FR_LEAD_VEL_REQ_X];
  }
  if (ram[FR_LEAD_VEL_REQ_Y] != 0) {
    int blocked = ((int8_t)ram[FR_LEAD_VEL_REQ_Y] < 0) ? edgeUp(ram, X) : edgeDown(ram, X);
    if (!blocked) ram[FV_LEAD_VEL_X + 1] = ram[FR_LEAD_VEL_REQ_Y];
  }
}
