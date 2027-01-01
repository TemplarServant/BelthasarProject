// pad_latch.h - the controller as the game reads it (pad_latch.c): the NMI's latch C2/84D2, one of the three a frame. `serial` is
// the pad's word in the order the controller sends it.
#ifndef CT_PAD_LATCH_H
#define CT_PAD_LATCH_H
#include <stdint.h>

extern uint16_t g_padAutoRead;         // the battle's $4218 | $4219 << 8: the previous frame's controller
extern uint16_t g_padNow;              // (CT_WS_BATTLE_LEAD=1) this frame's word
extern int g_padSoftReset;             // C2/851B's soft reset: the latch met L+R+Select+Start alone
extern int g_padResetAsk;              // the options' "Restart the game" waits for that latch: the frames so far, 0 = not asked
void fieldPadNmi(uint8_t* m, uint16_t serial);                        // C2/84EC: what is held, new, repeated
void fieldPadNmiDeaf(uint16_t serial);                                // an NMI that reads no pad: the register alone
void fieldPadMenuNmi(uint8_t* m, uint16_t serial, uint16_t serial2);    // ...under the menu's NMI, which sets the repeat's rate
#endif
