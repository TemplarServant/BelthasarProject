// battle_pc.h - what battle.c uses from battle_pc.c. Private to the battle module.
#ifndef CT_BATTLE_PC_H
#define CT_BATTLE_PC_H
#include "battle_internal.h"

// The run window's own pose tick while the walk is parked (C1/2E00 / C1/42D8-42EE): DEC the dwell; at 0
// advance the cursor, wrapping to 0 at the window terminator because op `02 06` set loop mode ($A124=2,
// C1/42DB-42E7), and reload the dwell with the raw ptrB byte (C1:42EE). Seeded cursor -1 / dwell 0 at the
// arm (C1/4D64-4D69: `TDC / STA $A12F,Y / DEC A / STA $A13A,Y`), so entry 0 publishes on the next frame.
#define CT_PC_ATK_WIN_RUN     0x18

#define CT_PC_ATK_WIN_STRIKE  0xC4

#define CT_PC_ATK_WIN_RECOVER 0x38

void battlePcAtkTick(CtBattleHost* h, int rel);
void battlePcAtkRunTick(CtBattleHost* h);
void battlePcAtkArm(CtBattleHost* h);
void battlePcWalkArm(CtBattleHost* h, int cmb, int gx, int gy);
int battlePcWalkTick(CtBattleHost* h);
int battleSlideArmSteps(int lx, int ly, int gx, int gy, int speed, int* stepX, int* stepY);
void battleGridF110(const uint8_t* s, uint8_t* g);

#endif
