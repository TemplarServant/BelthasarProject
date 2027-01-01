// field_state.h - field.c's process state and small host helpers (field_state.c): the $7E image, the SRAM, a scene's
// free, the title's sound mailbox, the location song, the X-menu resume snapshot, the loader's menu host, the window
// wipe and the wide picture's assembly. Moved out of field.c (docs/ROADMAP.md D8). Private to the Belthasar program;
// needs field_main.h before it.
#ifndef CT_FIELD_STATE_H
#define CT_FIELD_STATE_H
#include <stdint.h>
#include "field_collide.h"   // Field
#include "field_main.h"   // MtSnap

extern int g_sramForceFresh;           // the attract vehicle from cold: a blank cart
extern int g_wramLifeOn;               // CT_WRAMLIFE / --wramlife
extern uint8_t* g_titleMail;           // the title sequence's mailbox
extern int g_titleSpinFrames;
extern long long g_titleWall;
extern int g_titlePosts;               // how many `JSL $C7:0004` the sequence has issued
extern int g_titlePostFrames;
extern int g_placardFlipN, g_placardFirstShown, g_placardPrevShown;
extern int g_placardShowAt;
extern int g_placardFlipF[8];
extern uint8_t g_placardFlipTo[8];
extern int g_placardEra, g_placardX, g_placardW, g_placardPx;
extern uint8_t g_wipeNext[0x20000];
uint8_t* fieldSram(void);
void fieldSramStore(void);
void fieldSaveRepair(int slot, uint8_t* wram);    // `slot` was just unpacked there: what an earlier version lost, put back (save_repair.h)
void fieldSramSink(int off, int v);     // g_ctSramSink: op FF 9F's store
void fieldFree(Field* f);
void titleSoundMail(void* ctx, int off, uint8_t v);
void titleSoundWait(void* ctx);
void titleSoundPost(void* ctx);
int fieldSoundVoices(void* ctx);
uint8_t fieldSoundPort(void* ctx, int k);
int fieldLocationSong(int loc);
void mtSnapshot(CtScene* vm, double px, double py, int pz, int pfac, MtSnap* o);
void fieldLoaderHost(CtMenuHost* o);
int fieldWipeWindow(const uint8_t* wram, const uint8_t* tab, int setA, int line, int* l, int* r);
void fieldWipeFill(CtFrameWindows* fw, const uint8_t* wram, const CtFramePalette* pal);
void owCurtainFill(CtFrameWindows* fw, const uint8_t* wram, const CtFrameLines* fl);   // the overworld's curtain, as an intent
void fieldWipeDraw(const CtFrameWindows* fw, uint8_t* fb);
int wideWipeEdge(int e, int w);
void fieldWideAssemble(uint8_t* out, const uint8_t* wpic, const uint8_t* view, int w, int x0, int xc,
                       const CtFrameScreen* scr, CtMotFrame* m, const CtFrameWindows* fw);

// field.c's, used here
#endif
