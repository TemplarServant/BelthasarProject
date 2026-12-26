// field_host.h - state and helpers of the host (field.c) that its parts in other files use. Private to the Belthasar
// program; the engine does not include it.
#ifndef CT_FIELD_HOST_H
#define CT_FIELD_HOST_H
#include <stdio.h>
#include <stdint.h>
#include "field_canvas.h"
#include "frame.h"

// Debug env vars, read once at main() entry so the hot loops do not call getenv (NULL = unset).
// One-shot startup probes still call getenv directly.
typedef struct {
  const char *fadeTrace, *owIdleShot, *owDbg, *worldDbg, *panShot, *bg3Dbg, *playerObj,
      *saveStateAt, *saveState, *stateRound, *talkAt, *touchAt, *activate, *callFn, *testFollow, *tbText, *nameAs,
      *actDbg, *drawListDbg, *drawListOff, *tbAutoAdv, *run, *touchDbg, *ngSkip, *trigDbg, *changeLoc, *catTrace,
      *storyDbg, *storyObj, *dumpAll, *dumpMapAt, *noAnim, *camInfo, *posAll, *noNpc, *hideObj,
      *stenDbg, *pdbg, *drawDbg, *noSten, *noFg,
      *atbSel, *atbSelShot, *atbSelShotAt, *tbTrace;
} HostDbg;
extern HostDbg dbg;
extern int g_ruleAudio;
extern int g_hostInteractive;
void hostNoticeBrief(const char* text);   // ...or three, never over a longer one
void hostNotice(const char* text);   // src/field.c: a few lines over the picture for ten seconds
void CtHostPaceReanchor(void);   // src/field.c: the frame pacing starts again from the next frame
extern CtFrameWindows g_frameWin;            // this frame's windows (frame.h; field_window.c)
extern CtFrameFight g_frameFight;            // this frame's fight, line by line (frame.h; field_frames.c)
extern CtFrameScreen g_frameScreen;          // this frame's screen level (frame.h; field_frames.c): main()'s compose, the overworld's frame
extern CtFramePalette g_framePalette;        // the field's CGRAM as shipped (frame.h; field_frames.c): wherever g_fieldCgram is written
extern CtFrameTextBox g_frameTextBox;        // this frame's text box lines (frame.h; host_text.c): the window's HDMA rows (field_window.c)
void fieldFramePaletteFill(CtFramePalette* p, const uint8_t* cgram);   // (field_frames.c) the part from the 512-byte image
extern CtAudio* g_fieldAudio;

int hostSoundInstant(void);
int hostKeepMusic(void);
uint32_t ctFnv32(const uint8_t* p, size_t n);
FILE* mapEditsOpen(void);
int hostWideW(void);
CtWram* fieldWram(void);
void fieldSoundFlush(uint8_t* mem7E);

// ---- shared with host_text.c ----
extern int g_overscanCutBottom;
extern CtMotFrame g_motBuf[2];
extern int g_motIdx;
extern int g_motViewX;
extern int g_fillBoxOn;

// ---- shared with field_window.c ----
#ifndef FIELD_WMAX
#define FIELD_WMAX CT_MOT_W
#endif
extern int g_fw, g_fx;

// ---- shared with field_caption.c ----
extern uint8_t g_ringKnown[0x1800];      // the VRAM words the field's image knows
extern int g_sndTraceFrame;              // CT_SNDTRACE: the field loop's frame                    // the picture being composed: its width and the view's left

// The game cannot go on: the report, a message to the player, and out with an error code (field.c). Does not return.
void fieldStop(const char* what);

#endif
