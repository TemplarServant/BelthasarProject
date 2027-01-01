// field_hd.h - which of the field's figures take other art on the enlarged picture, and where they show (field_hd.c; the
// drawing is hdraster.c's). Private to the Belthasar program.
#ifndef CT_FIELD_HD_H
#define CT_FIELD_HD_H
#include "ct_vm.h"
#include "field_sprite.h"

// The display's picture past the game's lines, above them or below: its sprites, how many lines, the map row of its first one.
typedef struct CtHdLines { const CtFrameSheetObjs* objs; int rows, camY; } CtHdLines;

void fieldHdDecide(CtHdFrame* h, const CtFrameObjs* fo, const CtFrameSheetObjs* side, const CtHdLines lines[2], const uint8_t* const kept[64], CtAssets* a,
                   const CtFrameMap* map, const CtFrameWindows* fw, int viewX, int viewY, int drawn, int plain);
void fieldHdOwner(CtHdFrame* h, CtHdSprite* s);
void fieldHdMask(CtHdFrame* h, CtHdSprite* s, const uint8_t* lit, int winClip, const CtStencilSrc* sten, const CtFrameWindows* fw);
int fieldHdSide(CtHdFrame* h, int k, uint8_t* fb, uint8_t* front, uint8_t* all, const CtStencilSrc* sten, const CtFrameWindows* fw);
#endif
