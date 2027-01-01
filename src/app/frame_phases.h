// frame_phases.h -- the phases of a room's frame, in the order main()'s loop runs them (the host), and what they hand one another.
#ifndef CT_FRAME_PHASES_H
#define CT_FRAME_PHASES_H
#include <stdint.h>
#include "frame.h"
#include "field_main.h"

void frameHostEvents(FieldMain* fm);
void frameTransition(FieldMain* fm);
void frameScriptedPad(FieldMain* fm);
void frameMenuRequests(FieldMain* fm);
void frameDebugKeys(FieldMain* fm);
void frameUnderMenu(FieldMain* fm);
void frameTestActions(FieldMain* fm);
void frameWhoRuns(FieldMain* fm);
void frameTextBox(FieldMain* fm);
void frameScriptRequests(FieldMain* fm);
void frameTextLines(FieldMain* fm);
void frameLoopHead(FieldMain* fm);
void frameTextAdvance(FieldMain* fm);
void frameLead(FieldMain* fm);
void frameTick(FieldMain* fm);
void frameDumps(FieldMain* fm);
void frameDumpListed(int frameNo, const void* wram, const void* vram, const CtBattleHost* fight);   // CT_DUMPLIST's, on any frame of the game
void frameTransfers(FieldMain* fm);
void frameTraces(FieldMain* fm);
void frameTileCopies(FieldMain* fm);
void frameScreenSetup(FieldMain* fm);
void frameView(FieldMain* fm);
void frameMapBake(FieldMain* fm);
void frameDraw(FieldMain* fm);         // the picture of g_frame: a room's, the overworld's or a menu's
void frameShots(FieldMain* fm);
void frameStagePicture(FieldMain* fm);
void framePresent(FieldMain* fm);

// The end every frame shares, whoever had it: the room's (field.c), the overworld's (field_worldloop.c), a menu's (field_flow.c).
void framePace(const FieldMain* fm);
void frameClose(FieldMain* fm);

// ---- Between them ----
void worldPictureDraw(FieldMain* fm);  // frameDraw's, for the overworld (field_worldloop.c)
void dbgInit(void);                    // the debug environment variables, read once
void fieldCrashContext(FieldMain* fm);
extern int g_vmTickedFrame;
int fieldShotNear(int frameNo);
extern const uint8_t* g_memmonStage;
extern int g_shotsExit;
#endif
