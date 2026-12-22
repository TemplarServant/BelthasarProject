// field_hd.h - which of the field's figures take other art on the enlarged picture, and where they show (field_hd.c; the
// drawing is hdraster.c's). Private to the Belthasar program.
#ifndef CT_FIELD_HD_H
#define CT_FIELD_HD_H
#include "ct_vm.h"
#include "field_sprite.h"

void fieldHdDecide(CtHdFrame* h, const CtFrameObjs* fo, const CtFrameSheetObjs* side, CtAssets* a, const CtFrameMap* map,
                   const CtFrameWindows* fw, int viewX, int viewY, int drawn, int plain);
void fieldHdOwner(CtHdFrame* h, CtHdSprite* s);
void fieldHdMask(CtHdFrame* h, CtHdSprite* s, const uint8_t* lit, int winClip, const CtStencilSrc* sten, const CtFrameWindows* fw);
int fieldHdSide(CtHdFrame* h, int k, uint8_t* fb, uint8_t* front, const CtStencilSrc* sten, const CtFrameWindows* fw);
#endif
