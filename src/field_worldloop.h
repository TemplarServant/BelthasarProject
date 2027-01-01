// field_worldloop.h - field.c main()'s world branch (field_worldloop.c): the frame on the overworld (inWorld, no menu
// phase 2/4/5) and its pass, with the overworld map stash. Moved out of field.c (docs/ROADMAP.md D8). Private to the
// Belthasar program; needs field_main.h (FieldMain) before it.
#ifndef CT_FIELD_WORLDLOOP_H
#define CT_FIELD_WORLDLOOP_H
#include "field_host.h"   // FIELD_WMAX
#include "field_main.h"   // FieldMain

void fieldWorldFrame(FieldMain* fm, uint8_t* fb, CtPresenter* pr, uint8_t* s7);
void fieldWorldPassFrame(FieldMain* fm, int owLoading, int owResumeFrame);
void fieldWorldAbandon(FieldMain* fm);

// field.c's, used here
#define NG_PAN_END NG_PAN_FRAMES
extern int g_placardFlipN, g_placardFirstShown, g_placardPrevShown;   // the era placard's show/hide timeline
extern int g_placardShowAt;
extern int g_placardFlipF[8];
extern uint8_t g_placardFlipTo[8];
extern int g_placardEra, g_placardX, g_placardW, g_placardPx;         // the era placard this OW compose drew
extern int g_tallNext;
extern uint8_t g_wfb[FIELD_WMAX * CAMH * 3];   // the wide picture (the compositor's target while it is wide)
extern uint8_t g_wide[FIELD_WMAX * CAMH * 3];  // the frame shown: the wide picture's sides around the finished view
extern uint8_t g_motPic[FIELD_WMAX * CAMH * 3];
void presentShot(const uint8_t* fb, int w, int h, int frameNo, int loc, const char* mode);
void hostPresentMot(CtPresenter* pr, const uint8_t* fb, int w, int motion);
void hostPace(void);
int hostInterp(CtPresenter* pr);
int hostBetween(CtPresenter* pr);
int hostPicH(void);
uint8_t* fieldColdInit(CtAudio* audio, const char* why, int frameNo, long* cyc, long* wall);
void fieldWideAssemble(uint8_t* out, const uint8_t* wpic, const uint8_t* view, int w, int x0, int xc,
                       const CtFrameScreen* scr, CtMotFrame* m, const CtFrameWindows* fw);
int fieldTallWorldRows(const CtFrameWorld* fr, const uint8_t* shown);
int fieldTallWorldOn(const FieldMain* fm);
#endif
