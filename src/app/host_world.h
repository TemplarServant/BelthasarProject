// host_world.h - what the host uses from host_world.c. Private to the Belthasar program.
#ifndef CT_HOST_WORLD_H
#define CT_HOST_WORLD_H
#include "field_canvas.h"
#include "frame.h"
#include "world.h"
#include "ct_owobj.h"
#include "assets.h"   // CtAssets
#include "world_load.h"
#include "world_cost.h"
#include "world_lead.h"

// BG3's H scroll on screen row y: the one `$24`, or -- while a per-line object (C2/7759 / C2/7652, world.c
// owBg3WaveTick) has HDMA channel 1 armed -- a word of its $2111 table. Two things are not the NMI's latch (`cs`):
//   * the WORDS are the table's own, as the pass that is running left them (`live`): HDMA reads the RAM table while
//     the picture is drawn, and the object rewrote it at the top of the frame, before the lines. Only the channel's
//     enable ($4A bit 1 -> HDMAEN) and, for C2/7652, the entries' address (`$7E:A916`, copied into the table by the
//     NMI, C2/030A-0316) are the latch's.
//   * a word written in a line's H-blank is the NEXT line's: scanline L holds word L - 1, so row y (scanline
//     y + OW_BG_VLINE) shows word y.
// MEASURED, the rule's cartridge (`ct.exe --hdma <state>` with HDMA_TRACE_BG=1 against the WRAM of the frames around
// it): the 2300 A.D. map (world 1F2, C2/7759, playthrough leg 131 f4950) -- line 0 is the latch's `$24` (775), lines
// 1.. are E, E+S(p), E, E+S(p+1).. with E = 772, the NEXT pass's `$24`, and that pass's phase; the 600 A.D. map (world
// 1F1, C2/7652, leg 68's end) -- lines 1..8 = 5 11 17 22 27 32 37 41, the table's words 0..7 as the running pass left
// them, line 65 word 0 again. With the latched table and word y + 1 the dust of leg 131's end was 3,648 px away.
static inline int owBg3HLine(const CtWorldShow* cs, const CtWorldCam* live, int y) {
  if (!cs->bg3hLineOn) return cs->bg3h;
  if (y < 0) y = 0;
  if (live->waveTop)                                 // C2/7652: 64 words, read from the latched top
    return live->bg3hLine[((y & 63) + (((int)cs->waveTop - (int)live->waveTop) >> 1)) & 63];
  return live->bg3hLine[y < 240 ? y : 239];
}

#define OW_EXIT_SPC_LEAD 3868L          // master cycles from the $83's RTL (C2/2505) to C0/1B73's JSL (the world's exit)

extern int g_owNoMarker;
extern uint8_t g_owZpShow[0x100];
// The overworld's frame (frame.h CtFrameWorld), and what its filler is told of the frame besides the world itself.
typedef struct OwFrameAsk {
  int kind;            // the screen the world's sub-programs are in (CT_WORLD_*)
  int scripted;        // none of them runs: a script's mode 7 is the world map's screen
  int level;
  int W, H;            // the picture asked for (the mods; 256 x 224 without them)
  int land;            // the whole world as a map (frame.h CtFrameWorldLand), asked for by itself: a larger picture brings it
  int ext;             // the scene adjustments' geography past a map's edge (a mod)
} OwFrameAsk;
void owFrameFill(CtFrameWorld* fr, const World* w, const CtFrameWindows* win, const OwFrameAsk* ask);
long owLandCompare(const CtFrameWorld* fr);
void owLeadPoseFrame(World* w);
extern int g_owZpHave;
extern int g_owExitPosted;
extern long g_owExitWall;

void owLatchShow(World* w);
void owWorldEntered(World* w);   // g_ctWorldEntered: no gull of the last world goes on, and the picture is the empty list's
void owExtGrids(const World* w, const uint8_t* out[2]);
int owWin1Line(const uint8_t* wram, int en, int wh0, int wh1, int line, int* l, int* r);
void owExitSoundPosts(uint8_t* m);
int owSoundJsl(uint8_t* mem7E);
void owDirtyHook(void);

#endif
