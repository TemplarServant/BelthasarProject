// field_tests.h - field.c main()'s frame-loop blocks for the test drives (field_tests.c): the --battletest end, the
// --menutest frame (declared in field_menu.h), the sprite test, the WRAM render and the overworld bootstrap. Moved out
// of field.c (docs/ROADMAP.md D8). Private to the Belthasar program; needs field_main.h (FieldMain) before it.
#ifndef CT_FIELD_TESTS_H
#define CT_FIELD_TESTS_H
#include "field_main.h"   // FieldMain

void fieldBattleTestEnd(FieldMain* fm, uint8_t* s, uint8_t* g, int locW, int ackedBack);
int fieldModeSprTest(FieldMain* fm);
int fieldModeRenderWram(FieldMain* fm, const char* rw);
int fieldModeOwBootstrap(FieldMain* fm);
int fieldModeMapBuildTest(void);
int fieldModeReturnTest(CtAssets* a);
#endif
