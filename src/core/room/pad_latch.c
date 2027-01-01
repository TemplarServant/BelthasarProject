// pad_latch.c - the controller as the game reads it (pad_latch.h).
#include "pad_latch.h"
#include "player.h"      // CtJoypadPort, CtJoypadPoll
#include "field_ram.h"
#include "menu_ram.h"

uint16_t g_padAutoRead = 0;   // the battle's $4218 | $4219 << 8: the previous frame's controller
// CT_WS_BATTLE_LEAD=1 (harness only, route drives): the battle takes this frame's word instead. A route drives the
// port's keys one frame after the cartridge's, so without it the battle meets each press one frame late (four at a
// menu pass's edge). Nothing changes for a human or for CT_BATTLE_SCRIPT drives.
uint16_t g_padNow = 0;
// C2/851B's soft reset: the latch met L+R+Select+Start alone (`CMP #3030` -> `JML C0FF00`); the frame loop takes the
// cold init C0/000E in the latch's own frame, the way CF/E702's `JML C0:FF00` is taken.
int g_padSoftReset = 0;
// The F1 options' "Restart the game" (field_flow.c fieldResetAsk): the next latch that listens takes it as the combo. The
// player's own buttons are left as they are.
int g_padResetAsk = 0;
static uint16_t fieldPadPort(uint16_t serial) {
  static uint16_t prevPort = 0;
  uint16_t port = CtJoypadPort(serial);
  g_padAutoRead = prevPort; g_padNow = port;
  prevPort = port;
  return port;
}

void fieldPadNmi(uint8_t* m, uint16_t serial) {
  uint16_t port = fieldPadPort(serial);
  if (CtJoypadPoll(m, port)) g_padSoftReset = 1;
  if (g_padResetAsk) g_padSoftReset = 1;
}
// ...and an NMI that reads no pad (a fight's until its band is armed, `$7E` = 0: CD/0C95 -> CD/09F1): the register alone.
void fieldPadNmiDeaf(uint16_t serial) { (void)fieldPadPort(serial); }
// C2/8473, the menu NMI's step around the same latch: the rate of the repeat. A fast-scroll request ($0D18, C2/EA5E: START held
// in a list that scrolls) makes this frame's countdown 1, so what is held repeats at once; after the latch $0D19 is 1 while
// nothing but START is held and steps down to 0 on each frame `$F4` has something, and picks the reload of C2/84D0: 32 frames
// before the first repeat, then 5. The request stands for one frame (C2/84BB). menu2_config_toggles.md, AV-4.
void fieldPadMenuNmi(uint8_t* m, uint16_t serial, uint16_t serial2) {
  static const uint8_t period[2] = { 0x05, 0x20 };                      // C2/84D0
  if (m[MR_FAST_SCROLL_REQ]) m[FR_PAD_REPEAT_RELOAD] = m[FR_PAD_REPEAT_COUNT] = 1;   // 28476-2847F
  fieldPadNmi(m, serial);                                                  // 28487 JSR C2/84EC
  const uint16_t port2 = CtJoypadPort(serial2);        // 2848A LDA $421A / STA $041F
  m[MR_PAD2_HELD] = (uint8_t)port2; m[MR_PAD2_HELD + 1] = (uint8_t)(port2 >> 8);
  if (!((m[MR_PAD_HELD] & 0xFE) | m[MR_PAD_HELD + 1])) m[MR_PAD_REPEAT_RATE] = 1;    // 28496 AND #FFFE / BEQ; 284AB
  else if (m[MR_PAD_NAV] | m[MR_PAD_NAV + 1]) m[MR_PAD_REPEAT_RATE] = 0;             // 2849E-284A7: DEC, floor 0
  m[FR_PAD_REPEAT_RELOAD] = period[m[MR_PAD_REPEAT_RATE] & 1];          // 284B2-284B8
  m[MR_FAST_SCROLL_REQ] = 0;                                            // 284BB STZ $18
}
