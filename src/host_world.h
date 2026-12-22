// host_world.h - what the host (field.c) uses from host_world.c. Private to the Belthasar program.
#ifndef CT_HOST_WORLD_H
#define CT_HOST_WORLD_H
#include "field_host.h"
#include "world.h"
#include "ct_owobj.h"

// ---- Overworld mode: a field 'world' exit switches here; talk on a location-entry record loads that field
// scene. State from CT_ASSET_WORLD. ----
typedef struct OwLeadPose { int block, pick, dx, dy, flip; } OwLeadPose;   // the lead's block (-1: none), its atlas sprite (-1), offset, flips
typedef struct {
  uint8_t* wram; uint8_t* vram;      // synthetic views the world engine reads
  CtWorldCam cam; CtWorldMover mv;
  // What the NMI latched for the picture (C2/01DA-0211 writes BG1-3 HOFS/VOFS from the $20.. shadows before the object
  // pass at C2/0333): the camera and lead position the last pass left. worldCompose draws with these once haveShow is set.
  CtWorldCam camShow; uint16_t posShowX, posShowY; int haveShow;
  CtWorldStream stm;
  uint16_t cgw[256];                 // CGRAM as the NMI uploaded it from the shadow $0920 (C2/01A6); the picture reads
                                     //   it as the frame's palette part (g_owFramePalette, worldPalRefresh)
  uint16_t entryLatch;
  int have;
  uint8_t world;                     // world index (era tag)
  int extOn;                         // 1999 A.D. (world 7): the sides past its map show another era's geography (a mod)
  const uint8_t* extSrc[8][2];       // (each world's block grids in the assets, BG1 / BG2: the fill's possible sources)
  // the player sprite atlas (CT_ASSET_WORLDSPR; zero-copy into the .dat)
  struct { uint8_t fac, par, mov, w, h; int8_t ox, oy; const uint8_t* px; } spr[16];
  int sprN;
  struct { uint8_t w, h; int8_t ox, oy; const uint8_t* px; } bird[4];   // gull wing frames (id 1)
  int birdN;
  struct { uint8_t w, h; int8_t ox, oy; const uint8_t* px; } boat[4];   // coastal boat bob frames (id 2)
  int boatN;
  struct { uint8_t tile, pal, w, h; int8_t ox, oy; const uint8_t* px; } balloon[16];  // Leene fair balloons (id 3)
  int balloonN;
  uint8_t pfac, ppar, prevPhase;     // viewer-side facing / step parity / arrival tracking
  int owLastDesc;                    // CT_OWDBG: the last pose descriptor printed
  int owDescPrev;                    // the lead block's descriptor one compose ago: C2/0CEA's OAM shadow built in NMI N
                                     //   is DMA'd at NMI N+1 (C2/0184 runs before the object pass), so the raster
                                     //   shows the previous frame's pose
  OwLeadPose owPose;                 // the pose this frame's picture shows (owLeadPoseFrame)
  int owFlipF[8], owFlipD[8], owFlipN, owComposeN;   // the first visible pose changes (frame, descriptor)
  // the pristine flock snapshot, restored on each world entry (the spawner object then launches the birds, world.c
  // obNative 754D/7598)
  uint8_t objSnap[0x1000];           // pristine packed object blocks (base = the interactive seed)
  uint8_t introSnap[0x1000];         // the new-game intro object blocks (flock and fair spawner master);
  int haveIntroSnap;                 //   overlaid on $0B30 only for the --newgame 496-pan entry
  int haveBg3;                       // fmt 4: BG3 ocean/cloud layer present
  uint8_t oamShow[0x220];            // the OAM the raster shows: the shadow C2/0CEA built LAST frame, DMA'd by C2/0184
  int oamKeyShow[128];               // which object each entry is (world.h CtWorldOamKeys: the frames between)
  int16_t oamPosShow[128][2];        // that object's place on screen
  CtWorldPiece wideShow[CT_OW_WIDE_MAX]; int wideShowN;   // every piece of that build, uncut (the widescreen)
  uint8_t cmath[5];                  // fmt 5: the $0045-$0049 colour-math shadows (CGWSEL, CGADSUB,
  int haveCmath;                     //   fixed B/R/G) this world's load script sets -- applied at
} World;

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
static inline int owBg3HLine(const CtWorldCam* cs, const CtWorldCam* live, int y) {
  if (!cs->bg3hLineOn) return cs->bg3h;
  if (y < 0) y = 0;
  if (live->waveTop)                                 // C2/7652: 64 words, read from the latched top
    return live->bg3hLine[((y & 63) + (((int)cs->waveTop - (int)live->waveTop) >> 1)) & 63];
  return live->bg3hLine[y < 240 ? y : 239];
}

// The overworld's frames between, drawn natively (a mod: settings.h interpolate) -- what owRasterNative needs of a composed
// frame: the world and the tilemaps it was drawn from, the scroll latch, the layer/math registers, and the OBJ layer's
// pixels (each the line's winning sprite pixel, before the map covered it) with the object they belong to.
#define OW_NAT_MAX 49152

typedef struct { int16_t x, y; uint8_t ci, pri, tag; } OwNatSpx;

typedef struct OwNat {
  const World* w; const CtWorldStream* stm; CtWorldCam cs; int W, X0;
  const CtFramePalette* pal;          // the frame's palette part (g_owFramePalette)
  const CtFrameLines* lines;          // the frame's line records (g_owFrameLines): the registers it is drawn with
  int n; OwNatSpx s[OW_NAT_MAX];
} OwNat;

#define CT_OW_2C93_REST (1733474L - 303976L)

#define OW_MAP_FIXLINE 0

#define OW_EXIT_SPC_LEAD 3868L          // master cycles from the $83's RTL (C2/2505) to C0/1B73's JSL (the world's exit)

// ---- The lead's visit in the overworld's object pass ----
// The lead (class $3404) is a block of the pass (C2/0535) and its handler C2/3404 runs in its slot, after the blocks
// before it. Its free roam -- module 0, `$0280` = 0: the input frame C2/3567 and the step C2/36ED -- is the host's mover,
// and world.c CtWorldAmbientFrame calls it HERE, in that slot. What an earlier block wrote in this pass is what the
// handler reads: the frame the world's script opens free roam (`13 7C 02 01`) the lead already takes its input frame
// (measured, the rule's cartridge: leg 68's start with Right held across the opening -- `$0283` moves on the frame
// `$027C` turns 1, and `$02B1` is 01 there with no button).
// The main loop fills the pad the iteration latched and its own states before the pass, and reads `enterReq` after it.
typedef struct {
  World* wd;
  int up, down, left, right;          // the d-pad of this iteration (C2/031B's latch), before the handler's own gate
  int fade, menuPhase, exitWait;      // the host's states under which the handler only ticks
  int* eventModule; int* vehicleModule;   // the main loop's "the last visit was an event's / a vehicle's module"
  int hostRan;                        // the main loop ran the lead before the pass (no $3404 block: a replayed snapshot)
  int enterReq;                       // out: C2/35E5, the input frame read A held on an entrance
  int enterOk;                        // in: the main loop will take an entrance this iteration (its debounce is over)
  int gate;                           // out: the visit read the pad (`$027C` = 1 in its slot)
} OwLeadSlot;

extern int g_owObjFromCapture;
extern int g_owCaptureStart;
extern int g_owNoMarker;
extern int g_owPlacardDx, g_owPlacardDy, g_owPlacardN, g_owPlacardName[8];
extern int g_owWide;
extern OwNat g_owNat[2];
extern OwNat* g_owNatRec;
extern uint8_t g_owZpShow[0x100];
// The overworld's palette part (frame.h CtFramePalette): World.cgw, word for word and as RGB888, filled wherever cgw is
// written (worldPalRefresh: the NMI's upload C2/01A6, the loader's DMA, a capture's seed). The picture's only colours.
extern CtFramePalette g_owFramePalette;
// The overworld's line records (frame.h CtFrameLines): the registers the NMI pushed and the HDMA tables' words line by
// line, filled once a frame after the world's pass (owFrameLinesFill) and read by every reader of the picture.
extern CtFrameLines g_owFrameLines;
// The overworld's sprite part (frame.h CtFrameWorldObjs), filled once a frame before the first compose.
extern CtFrameWorldObjs g_owFrameObjs;
void owLeadPoseFrame(World* w);
void owFrameObjsFill(CtFrameWorldObjs* fo, const World* w, const CtFramePalette* fp);
void owFrameLinesFill(CtFrameLines* fl, const World* w);
void owWipeRowsFill(CtFrameWindows* fw, const World* w, const CtFramePalette* fp, const CtFrameLines* fl);   // (after it)
extern int g_owZpHave;
extern int g_owExitPosted;
extern long g_owExitWall;
extern OwLeadSlot g_owLead;

void owLatchShow(World* w);
void worldPalRefresh(World* w, int from, int to);
void owExtGrids(const World* w, const uint8_t* out[2]);
int worldInit(CtAssets* a, World* w, int id);
void worldReloadVram(CtAssets* a, World* w);
void worldReloadMenuScratch(CtAssets* a, World* w);
int owBootstrapObjects(void);
long owBlackOmenCyc(World* w);
void worldEnterAt(World* w, int px, int py);
void worldOverlayIntroSeed(World* w);
int owWin1Line(const uint8_t* wram, int en, int wh0, int wh1, int line, int* l, int* r);
int owWindowCallHook(uint8_t* ram128, uint32_t target);
void worldComposeGauge(World* w, uint8_t* fb, const CtFramePalette* pal, const CtFrameLines* fl);
int owNmiOffFrames(long cyc, int* early);
long owRebuildCycles(int world);
long owMapLzCycles(const uint8_t* rom, size_t rl, int world);
void worldComposeMap(World* w, uint8_t* fb, const CtFramePalette* pal, const CtFrameLines* fl);
void worldComposeAt(World* w, uint8_t* fb, int W, int X0, const CtWorldStream* stm, const CtFramePalette* pal, const CtFrameLines* fl,
                    const CtFrameWindows* fw, const CtFrameWorldObjs* fo);
void worldCompose(World* w, uint8_t* fb);
int owRasterNative(const CtMotFrame* cur, const CtMotFrame* prev, const uint8_t* fb, int w1, int t, int k, uint8_t* out);
void owExitSoundPosts(uint8_t* m);
int owSoundJsl(uint8_t* mem7E);
void owDirtyHook(void);
void owLeadSlotVisit(void* ctx);

#endif
