// battle_fxwide.h - the widescreen's (a mod) circles: a window's circle the game stops growing at the limit of its own screen
// goes on at its pace until the wide picture has it whole (battle_fxwide.c). The game reads none of this.
#ifndef CT_BATTLE_FXWIDE_H
#define CT_BATTLE_FXWIDE_H
#include "battle.h"
#include "frame.h"
// The picture the next fill is for, in the view's columns and the effects' lines: [x0, x1) x [y0, y1). x0 >= x1: the SNES's own,
// nothing goes on.
void CtBattleFxPicture(int x0, int y0, int x1, int y1);
int battleFxPictureWide(void);          // it is wider than the game's 256 columns
int battleFxPictureAbove(void);         // it shows lines over the screen's first
// What the effect program does to the windows: op 8B draws shape record k (slot X's program), a window is emptied (`hard`: or
// takes something that is no circle).
void battleFxGoOnDrawn(const uint8_t* s, int frame, int X, int k);
void battleFxGoOnEmptied(int w, int hard);
void battleFxGoOnCarried(int w);                // op B2: the window keeps what the last picture had
void battleFxGoOnForget(void);
// Once a picture, after its lines are read: the circles that go on take their windows' edges. `lines`: the rows whose edges come
// from the program's line buffers. 1: some do.
int battleFxGoOnApply(CtFrameFight* o, const uint8_t* s, int frame, const uint8_t* lines);
#endif
