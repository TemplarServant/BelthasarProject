// field_setup.h - field.c main()'s setup (field_setup.c): the option loop (fieldParseArgs), the asset and ROM-table
// reads, the seeds (load WRAM, battle WRAM, a load state, the fresh entry), the story flags, the audio and the window,
// the frame loop's starting state (fieldStateInit) and the probe modes that run instead of the game. Moved out of
// field.c (docs/ROADMAP.md D8). Private to the Belthasar program; needs field_main.h (FieldMain) before it.
#ifndef CT_FIELD_SETUP_H
#define CT_FIELD_SETUP_H
#include "title_intro.h"   // CtTitleIntro

#include "field_vm.h"   // (FV_MAP_CELLS_BYTES)
#include "field_main.h"   // FieldMain

void fieldStateInit(FieldMain* fm);
void fieldPowerOnAudio(FieldMain* fm);
void fieldWorldCaptureStart(FieldMain* fm);
int fieldModeWalkTest(FieldMain* fm);
void fieldAudioOpen(FieldMain* fm);
int fieldWindowOpen(FieldMain* fm);
int fieldModeOwBoatShot(FieldMain* fm);
int fieldModeOwEdgeTest(FieldMain* fm);
int fieldModeOwRideTest(FieldMain* fm);
void fieldFreshEntry(FieldMain* fm);
void fieldSeedFromLoadWram(FieldMain* fm);
void fieldSeedFromBattleWram(FieldMain* fm);
void fieldRestoreLoadState(FieldMain* fm);
void fieldLoadNamingAssets(FieldMain* fm);
void fieldLoadRomTables(FieldMain* fm);
int fieldModeSpriteProbe(FieldMain* fm);
int fieldModeDumpMap(FieldMain* fm);
void fieldStoryFlagsSetup(FieldMain* fm, uint8_t* gmem);
void fieldLoadUiAssets(FieldMain* fm);
int fieldModeDescTest(FieldMain* fm);
int fieldBattleTestSetup(FieldMain* fm);
int fieldParseArgs(FieldMain* fm, int argc, char** argv);

// field.c's, used here
#define LD_FRAME_MASTER 357368L        // a frame, 262 lines of 1,364 master cycles
#define POWERON_TO_C7 676798L          // power-on (c 0) -> C0/0053's JSL C7:0000: the SPC's time before the upload
#define RESET_SRAM_SCAN 102888L        // C0/0057 -> C0/005D, the blank cart's scan (CPU work in the reset's black)
#define ATTRACT_LOC 433                           // loc 1B1: where scene 0's boot script (0x001B) sends a blank cart
#define ATTRACT_FRAME0 91                         // and the power-on run's frame the cold start's frame 0 stands for
#define FIELD_ARGS_GO (-0x7FFF)                 // fieldParseArgs: no mode ran, go on into the game
extern CtTitleIntro titleIntro;              // main(): the title's intro stage
extern uint8_t* g_titleMail;
extern int g_sramForceFresh;
extern int g_presentFrame0;                   // the first present's number
extern int g_noPace;                          // CT_NOPACE: no 60fps governor / vsync (headless drives)
extern uint8_t g_ctMapVouch[FV_MAP_CELLS_BYTES];   // (move.c's)
void CtVmBgWramMark(int lo, int hi, int known);
void fieldMSaveClear(void);
void titleSoundWait(void* ctx);
void titleSoundPost(void* ctx);
void titleSoundMail(void* ctx, int off, uint8_t v);
void hostWindowSize(int* w, int* h);
void hostApplyVideo(CtPresenter* pr);
int fieldSoundVoices(void* ctx);
int fieldSoundSongBytes(void* ctx, const uint8_t* mem7E, uint8_t out[2]);
void fieldSoundPost(void* ctx, uint8_t* mem7E);
int fieldSoundPostVm(void* ctx, uint8_t* mem7E, int startLine);
int fieldSoundPostBattleRule(void* ctx, uint8_t* mem7E, int nmiLine, int padLatch);
uint8_t fieldSoundPort(void* ctx, int k);
void fieldSoundFrameSpc(void* ctx);
void fieldPassObjSlots(void);
void fieldPaletteText(uint8_t* s);
void fieldFree(Field* f);
void fieldEntryTilemapFill(Field* f, int scene);
uint8_t* fieldSram(void);
void fieldSramSink(int off, int v);     // g_ctSramSink (field_state.c)
#endif
