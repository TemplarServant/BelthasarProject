// host_screen.h -- what the host's own files share of the clock, the window and the picture on it (host_pace.c, host_screen.c,
// host_present.c). The rest of the game asks for less: field_host.h, field_state.h.
#ifndef CT_HOST_SCREEN_H
#define CT_HOST_SCREEN_H
#include <SDL.h>
#include <stdint.h>
#include "field_host.h"
#include "present.h"
#include "title_pic.h"
#include "seq_pic.h"

#define HOST_FRAME_MS (1000.0 / 60.0)   // the frame the SPC's 17088 cycles are defined at (32040*32/60)
extern long g_hostFrames;
extern int g_hostSkipPresent;
extern double g_hostT0;
void hostSwap(CtPresenter* pr);
extern const CtFrameTitle* g_hostTi;
extern int g_hostTiPrevOk, g_hostTiChain;
extern const uint8_t* g_lastShown;
extern int g_lastShownW;
int hostRefreshHz(CtPresenter* pr);
void hostUploadPicture(CtPresenter* pr, const uint8_t* fb);
void hostUploadPictureAt(CtPresenter* pr, const uint8_t* fb, int w, int t, int interp);
extern Uint32 g_hostCursorMoveMs;
extern int g_hostInOptions, g_tallCur;
extern const uint8_t* g_hostLastUp;
extern int g_hostLastUpW, g_hostLastUpH;
extern uint8_t* g_hostPic;
extern size_t g_hostPicN;
void hostCursorUpdate(CtPresenter* pr);
void hostDrawPicture(CtPresenter* pr);
const uint8_t* hostFitWidth(const uint8_t* img, int* w);
void hostMarginsNotice(void);
void hostObjLimits(void);
const uint8_t* hostPadH(const uint8_t* pic, int w, int* h);
void hostUpload(CtPresenter* pr, const uint8_t* pic, int w, int h);
void hostUploadWhole(CtPresenter* pr, const uint8_t* pic, int w, int h);
#endif
