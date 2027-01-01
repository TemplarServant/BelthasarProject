// field_frameloop.h - more of field.c main()'s frame-loop blocks (field_frameloop.c): a fight's frame and its layers'
// drift, the text reveal, the picture, the gate warp, the play script, the debug keys, the selftest's end and a $C3
// sequence stage's frame. Moved out of field.c (docs/ROADMAP.md D8). Private to the Belthasar program; needs
// field_main.h (FieldMain) before it.
#ifndef CT_FIELD_FRAMELOOP_H
#define CT_FIELD_FRAMELOOP_H
#include "seq_race.h"   // CtRaceIo
#include "seq_pic.h"   // CtSeqPicRec, CtSeqPicArtFn
#include "field_main.h"   // FieldMain

void fieldPokeList(int frameNo);           // CT_POKEWRAM_LIST (a test hook)
void fieldBattleFrame(FieldMain* fm);
void fieldTextRevealFrame(FieldMain* fm);
void fieldPictureFrame(FieldMain* fm);
void fieldBattleDriftFrame(FieldMain* fm);
void fieldArenaLines(int16_t* d, uint8_t* row);
void fieldDebugMenuKeys(FieldMain* fm);
void fieldGateWarpRequest(FieldMain* fm);
void fieldGateWarpFrame(FieldMain* fm);
void fieldPlayScriptFrame(FieldMain* fm);
void fieldDebugSaveKeys(FieldMain* fm);
void fieldSelftestEnd(FieldMain* fm, const CtFrameWindows* fw);
void fieldSeqFrame(FieldMain* fm, Field* fq, uint8_t* fb);

// field.c's, used here
extern CtSeqStagePic g_stagePic;       // a $C3 stage's picture
extern int g_bDriftAdj[4];             // a fight's drifting layers: the records' counter less the live one
extern int g_seqWideW;
extern CtGwarp g_gwarp;                // the gate warp's machine and its WRAM
extern uint8_t g_gwWram[0x20000];
extern uint8_t g_e5Hold[CAMW * CAMH * 3];
extern long g_battleSndFrames;
void stageWideBegin(int skip, int skipModes, CtSeqPicArtFn art);
void stageWideEnd(void);
void stagePicOpen(void);
void seqNmiCount(void);
void raceSndDeferredFlush(uint8_t* w);
CtRaceIo raceIoFor(uint8_t* w);
void hostTitleDrew(const CtFrameTitle* ti);
void hostDebugPictures(int n);
void footPrio(const Coll* c, int wx, int wy, int* topF, int* botF);
void fieldWaitEC60(uint8_t* w);
void fieldBattleSndPost(CtAudio* a, uint8_t* bs, const char* site, int entry);
#endif
