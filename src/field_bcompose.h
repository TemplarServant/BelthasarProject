// field_bcompose.h - field.c main()'s frame-loop block that draws a fight's picture (field_bcompose.c): the arena,
// the combatants, the effects, the HUD and the boxes, under `if (fm->battleCompose)`. Moved out of field.c
// (docs/ROADMAP.md D8). Private to the Belthasar program; needs field_main.h (FieldMain) before it.
#ifndef CT_FIELD_BCOMPOSE_H
#define CT_FIELD_BCOMPOSE_H
#include "field_host.h"   // FIELD_WMAX
#include "field_main.h"   // FieldMain

void fieldBattleCompose(FieldMain* fm, const CtFrameWindows* fw, Field* fq, const CtFrameMap* map, uint8_t* fb);

// field.c's, used here
extern int g_bwW, g_bwX, g_bwXc;                  // a fight's wide picture: its width, where the 256 view stands, the middle
extern uint8_t g_bwFb[FIELD_WMAX * CAMH * 3], g_bwPre[FIELD_WMAX * CAMH * 3];   // (Pre: before the brightness)
extern uint8_t g_bwBand[CAMH];                    // the rows whose wide arena borrows an arena row's scroll
// The frames between's record of a fight's view (m, 256 wide), as wide as the picture `wide` (w columns, no sprites, before
// the brightness) in which it stands at x0. `band`: the rows that show the wide picture's arena, or NULL.
void battleMotWiden(CtMotFrame* m, const uint8_t* wide, int w, int x0, const uint8_t* band);
extern uint8_t g_bWorld[CAMW * CAMH * 3];         // the battle's view before its screen-fixed boxes
extern uint8_t* g_bObjPalMask;
extern uint8_t g_bMotCanvas[CAMW * CAMH * 3];     // the battle's frames between: the arena before the combatants
extern int16_t arenaD[CAMH * 4];                  // the fight's per-row scroll records
extern uint8_t arenaRow[CAMH];
#endif
