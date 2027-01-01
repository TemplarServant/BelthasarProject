// pad_latch.h - the controller as the game reads it (pad_latch.c): the NMI's latch C2/84D2, one of the three a frame. `serial` is
// the pad's word in the order the controller sends it.
#ifndef CT_PAD_LATCH_H
#define CT_PAD_LATCH_H
#include <stdint.h>

// The buttons in that word.
#define PAD_B 0x001
#define PAD_Y 0x002
#define PAD_SEL 0x004
#define PAD_ST 0x008
#define PAD_UP 0x010
#define PAD_DOWN 0x020
#define PAD_LEFT 0x040
#define PAD_RIGHT 0x080
#define PAD_A 0x100
#define PAD_X 0x200
#define PAD_L 0x400
#define PAD_R 0x800

extern uint16_t g_padAutoRead;         // the battle's $4218 | $4219 << 8: the previous frame's controller
extern uint16_t g_padNow;              // (CT_WS_BATTLE_LEAD=1) this frame's word
extern int g_padSoftReset;             // C2/851B's soft reset: the latch met L+R+Select+Start alone
extern int g_padResetAsk;              // the options' "Restart the game" waits for that latch: the frames so far, 0 = not asked
void fieldPadNmi(uint8_t* m, uint16_t serial);                        // C2/84EC: what is held, new, repeated
void fieldPadNmiDeaf(uint16_t serial);                                // an NMI that reads no pad: the register alone
void fieldPadMenuNmi(uint8_t* m, uint16_t serial, uint16_t serial2);    // ...under the menu's NMI, which sets the repeat's rate
#endif
