// field_audioloop.h - field.c main()'s frame-loop block for the sound (field_audioloop.c): the frame's SPC slice and
// the sound posts around it, under `if (fm->audio)`. Moved out of field.c (docs/ROADMAP.md D8). Private to the Belthasar
// program; needs field_main.h (FieldMain) before it.
#ifndef CT_FIELD_AUDIOLOOP_H
#define CT_FIELD_AUDIOLOOP_H
#include "field_main.h"   // FieldMain

void fieldAudioFrame(FieldMain* fm, Field* fq);

// field.c's, used here
extern int g_titleOpenSpc, g_stageRebootLoad, g_loadSpcLead, g_dfRebootLoad;   // this iteration's load / title / reboot
extern long g_paceQueueB;                      // (the pace log's sound queue)
extern long g_hostPresentSkips, g_hostReanchors;
extern double g_hostDroppedMs;
extern int g_dispSyncOn;                       // the display-sync mod holds the clock this frame
extern const int FADE_STEP;                    // brightness levels per frame of the fade
int hostTrace(void);
void hostSyncSound(SDL_AudioDeviceID dev, int16_t* in, int n, Uint32 q, int frameNo);
double hostNowMs(void);
void hostPace(void);
#endif
