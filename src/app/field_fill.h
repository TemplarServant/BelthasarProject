// field_fill.h - the field's frame parts, filled before the frame's first pixel (field_fill.c). Private to the Belthasar
// program; needs field_main.h (FieldMain) before it.
#ifndef CT_FIELD_FILL_H
#define CT_FIELD_FILL_H
#include "field_main.h"   // FieldMain
void fieldFrameFill(FieldMain* fm, const CtFrameMap* map);
void fieldDrawPureBegin(const FieldMain* fm);   // CT_DRAWPURE: no game byte changes between the two
void fieldDrawPureEnd(const FieldMain* fm);
#endif
