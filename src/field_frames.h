// field_frames.h - field.c main()'s small frame-loop blocks (field_frames.c). Moved out of field.c (docs/ROADMAP.md D8).
// Private to the Belthasar program; needs field_main.h (FieldMain) before it.
#ifndef CT_FIELD_FRAMES_H
#define CT_FIELD_FRAMES_H
#include "field_main.h"   // FieldMain

void fieldLockOracleFrame(FieldMain* fm);
void fieldTalkFrame(FieldMain* fm);
void fieldArenaApartFrame(FieldMain* fm, const CtFrameMap* map);
void fieldFrameMapFill(CtFrameMap* m, const FieldMain* fm);
void fieldWindowMapFill(CtFrameWindows* fw, const CtFrameMap* map);
void fieldAnimTickFrame(FieldMain* fm);
void fieldFrameLegsFrame(FieldMain* fm);
void fieldStageTitleFrame(FieldMain* fm);
void fieldStateRoundTrip(FieldMain* fm);
void fieldColdResetFrame(FieldMain* fm);
void fieldFightLinesFill(FieldMain* fm);
void fieldArenaScrollFrame(FieldMain* fm);
void fieldBgWindowFrame(FieldMain* fm, const CtFrameWindows* fw, const CtFrameMap* map);
void fieldBg3WindowFrame(FieldMain* fm, const CtFrameWindows* fw, const CtFrameMap* map);
void fieldLoadPostsWalked(FieldMain* fm);
void fieldLoadPostsFrame(FieldMain* fm);
void fieldLoaderFrame(FieldMain* fm);
void fieldBg3PlaneFill(FieldMain* fm);
void fieldBg3PlaneDraw(FieldMain* fm, const CtFrameMap* map, int pr);
void fieldTextBoxFill(const FieldMain* fm, CtFrameTextBox* tb);
void fieldTextBoxDraw(FieldMain* fm);
void fieldBattleHudFrame(FieldMain* fm);
void fieldBattleTestShot(FieldMain* fm);
void fieldStageEndReboot(FieldMain* fm);
void fieldStageDrop(FieldMain* fm);   // an open stage closed before its end (the debug F9)

// field.c's, used here
extern int arenaApartOk;
extern uint8_t fillArena[CAMH];              // the lines a lowered box of the fight's leaves: the arena's
#endif
