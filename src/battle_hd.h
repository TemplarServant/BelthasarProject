// battle_hd.h - which of a fight's figures take other art on the enlarged picture, and where they show (battle_hd.c; the
// drawing is hdraster.c's). Private to the Belthasar program.
#ifndef CT_BATTLE_HD_H
#define CT_BATTLE_HD_H
#include "assets.h"
#include "battle_fxmix.h"
#include "hdraster.h"

// The fight's picture before its sprites, 256x224.
typedef struct BattleHdArena {
  const uint8_t* rgb;                      // its pixels, the effect layer's included
  const uint8_t* cov;                      // the layer of each (1 BG1, 2 BG2, 4 BG3, 0 the backdrop)
  const uint8_t* level;                    // the OBJ priority a sprite needs to show over it (field_bcompose.c)
  const CtBattleHost* host;
  int fx;                                  // the effect layer ran: its marks are this frame's
  int raise; const uint8_t* top;           // the picture is lowered by as many lines once it is drawn, and those above it
  const uint8_t* wide; int w, x, holds;    // the widescreen's arena, finished; its width; the view's place in it (NULL: none) ...
  const uint8_t* band;                     // ...and the lines whose view it does not take (`holds`: the camera stopped)
} BattleHdArena;

// The replaced figures of the picture whose sprites are `fp` (the first `under` of them behind the arena's priority tiles, the
// others over them), before a sprite is drawn. In a reference run the pieces take the art themselves.
void battleHdFrame(CtHdFrame* h, CtFramePieces* fp, int under, const CtFrameObjs* fo, CtAssets* a, const BattleHdArena* ar);
// Once the effect layer went over the finished picture `fb`: its pixels under the replaced figures go into the frames between's
// `pic` (field_host.h g_motPic), so that a figure's pixel under an effect is not taken for something drawn over the fight.
// Both 256x224, their first column at x of the presented picture.
void battleHdSettle(const CtHdFrame* h, const uint8_t* fb, uint8_t* pic, int x);
#endif
