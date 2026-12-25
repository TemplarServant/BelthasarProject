// field_pad.h - the field host's controller (field_pad.c): the pad word in LakeSnes serial order, the keyboard, the
// controller and the touch screen as a pad (the player's bindings, settings.h), the lockstep's input word and the pad
// latch C2/84D2 (fieldPadNmi). Private to the Belthasar program.
#ifndef CT_FIELD_PAD_H
#define CT_FIELD_PAD_H
#include <stdint.h>
#include "SDL.h"
#include "settings.h"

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

extern const uint16_t PAD_OF_BTN[CT_BTN_COUNT];   // each SNES button's bit in the word above (settings.h's order)
extern SDL_GameController* g_pad;                 // the player's controller, the first connected (an interactive run only)
extern uint16_t g_padAutoRead;         // the battle's $4218 | $4219 << 8: the previous frame's controller
extern uint16_t g_padNow;              // (CT_WS_BATTLE_LEAD=1) this frame's word
extern int g_padSoftReset;             // C2/851B's soft reset: the latch met L+R+Select+Start alone
extern int g_padResetAsk;              // the options' "Restart the game" waits for that latch: the frames so far, 0 = not asked

uint16_t fieldStickPad(void);
uint16_t fieldTouchPad(void);
uint16_t fieldKeyPad(void);
uint16_t fieldKeyPadOf(SDL_Scancode sc);
uint16_t fieldPadButtonOf(int button);
void fieldPadOpen(void);
int fieldPadEvent(const SDL_Event* e);  // 1 = done with it: a controller came or went, or it is not the player's
void fieldPadTest(int inOptions);      // CT_VPADS (harness): once per poll, the frame's or the F1 window's
uint16_t fieldLockInputBits(int scripted, int dx, int dy, int a, int b, int st, int x, int frameNo);
void fieldPadNmi(uint16_t serial);
void fieldPadNmiDeaf(uint16_t serial);
void fieldPadMenuNmi(uint16_t serial, int frameNo);    // ...under the menu's NMI, which sets the repeat's rate

// field.c's, used here
extern int g_touchOn;                  // the touch screen drives the pad (touchpad.h)
extern int g_padUsed;                  // a controller moved since the last key or touch
#endif
