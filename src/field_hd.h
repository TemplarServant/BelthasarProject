// field_hd.h - which of the field's figures take other art on the enlarged picture, and where they show (field_hd.c; the
// drawing is hdraster.c's). Private to the Belthasar program.
#ifndef CT_FIELD_HD_H
#define CT_FIELD_HD_H
#include "ct_vm.h"
#include "field_sprite.h"

void fieldHdDecide(CtHdFrame* h, const CtFrameObjs* fo, CtAssets* a, const CtFrameWindows* fw, int viewY, int plain);
void fieldHdMask(CtHdFrame* h, int e, const uint8_t* lit, int winClip, const CtStencilSrc* sten, const CtFrameWindows* fw);
#endif
