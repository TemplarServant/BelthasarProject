// field_sound.h - the host's sound hooks (field_sound.c): the location song, the sound posts and their SPC time, the
// cold init, the load's sound sink, the tapes, the race's sound hooks and a stage's opening. Private to the Belthasar program.
#ifndef CT_FIELD_SOUND_H
#define CT_FIELD_SOUND_H
#include "audio.h"   // CtAudio

extern CtAudio* g_fieldAudio;
extern int g_sndTraceFrame;            // CT_SNDTRACE: the field loop's frame
extern int g_loadSpcLead;              // this iteration loads a location
extern int g_titleOpenSpc;             // this iteration opens the title
extern int g_dfRebootLoad;             // op 0xDF / 0xE1 rebooted this iteration
extern int g_stageRebootLoad;          // an overlay machine's END rebooted this iteration
extern int g_loadPostLine;             // a load's queued JSL: the line it begins on
extern uint8_t g_raceDeferred[8][4];
extern int g_raceDeferredN;
extern uint32_t g_loadSpcBase;         // a field load's SPC cycle at that vblank
extern int g_loadSpcBaseOn, g_loadSpcBaseF;
extern int g_raceOpening;              // the race opens: its posts are inside the setup's stretch
extern long long g_raceOpenPostMaster;

void menuPreludeSpc(int phase);
void fieldSoundPost(void* ctx, uint8_t* mem7E);
int fieldSoundPostBattleRule(void* ctx, uint8_t* mem7E, int nmiLine, int padLatch);
void fieldSoundFrameSpc(void* ctx);
uint8_t* fieldColdInit(CtAudio* audio, const char* why, int frameNo, long* cyc, long* wall);
long loadSinkWall(int sp);
int fieldTapeNext(const char* env, int frame);
int fieldLitTapeNext(int frame);
int fieldClkTapeNext(int frame);
int fieldSoundSongBytes(void* ctx, const uint8_t* mem7E, uint8_t out[2]);
int fieldSoundPostVm(void* ctx, uint8_t* mem7E, int startLine);
void fieldSoundFlush(uint8_t* mem7E);
void stageOpenSpcLead(CtAudio* audio, int seqId);
void raceSndPost(void* c);
void raceSndSfx(void* c, uint8_t a, uint8_t b, uint8_t d);
void raceSndDeferredFlush(uint8_t* w);
void raceSndApu(void* c, uint8_t pitch);
int raceSndPostFrames(void* c);
uint8_t raceSndPort(void* c, int n);
int seqOpeningHold(long oc, long os);

#define MENU_PRELUDE_SPC_LEAD 263500L   // the menu open prelude's first store past the vblank (picture_shared.c menuShellPrelude)

// the host's, used here
extern int g_fieldIrqLine;             // the field's V-IRQ line this frame (211, or -1)
#endif
